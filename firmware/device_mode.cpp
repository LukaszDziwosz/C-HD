// Device mode: C-HD answers on the IEC bus. Core 1 runs the bus, the DOS and
// the microSD card; core 0 runs the USB console and prints what happened.
#include <atomic>
#include <cstring>
#include <initializer_list>
extern "C" {
#include "ff.h"
}
#include "boards/pi1541io_rev5.h"
#include "capture.h"
#include "console.h"
#include "hardware/exception.h"
#include "hardware/irq.h"
#include "dos/device.h"
#include "dos/dos.h"
#include "fs/image.h"
#include "iec/device.h"
#include "iec_drive.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pico/util/queue.h"

namespace {
using namespace chd::board;

// ---- Events from core 1 to the console ----

struct Event {
    enum Kind : std::uint8_t { command, received, sent, opened, problem, reset, image, note } kind;
    std::uint8_t byte;
    bool eoi;
    std::uint32_t at_us;  // when core 1 posted it, for throughput
    char text[61];
};
queue_t events;
std::atomic<std::uint32_t> events_lost{0};
std::atomic<bool> next_image{false};
std::atomic<unsigned> wanted_timing{chd::iec::default_timing};  // core 0 asks, core 1 applies
std::atomic<bool> wanted_jiffy{chd::iec::default_jiffy};

// Diagnostics for a stuck bus: core 1 counts its poll() calls, and a
// HardFault records where it happened instead of freezing silently.
std::atomic<std::uint32_t> core1_polls{0};
const chd::iec::Device* core1_device = nullptr;

const char* stage_name(unsigned s) {
    static const char* const names[] = {
        "start", "poll entered", "reset", "attention (ATN bytes)", "after attention",
        "poll finished", "dropped out, waiting for ATN release", "listen: standard byte",
        "listen: JiffyDOS byte", "listen: after JiffyDOS EOI, waiting for ATN",
        "talk: turnaround, waiting for CLK release", "talk: CLK taken, reading DOS",
        "talk: JiffyDOS LOAD", "talk: standard byte", "talk: JiffyDOS byte",
        "talk: byte sent, reading next"};
    return s < sizeof names / sizeof names[0] ? names[s] : "?";
}
volatile std::uint32_t fault_pc = 0, fault_lr = 0, fault_core = 0;
volatile bool fault_seen = false;

extern "C" void __not_in_flash_func(fault_record)(const std::uint32_t* frame) {
    fault_lr = frame[5];
    fault_pc = frame[6];
    fault_core = get_core_num();
    fault_seen = true;
    for (;;) {}
}

// Picks the stack the fault was stacked on (EXC_RETURN bit 2), then records it.
extern "C" __attribute__((naked)) void __not_in_flash_func(fault_entry)() {
    asm volatile(
        "movs r0, #4\n"
        "mov r1, lr\n"
        "tst r0, r1\n"
        "beq 1f\n"
        "mrs r0, psp\n"
        "b 2f\n"
        "1: mrs r0, msp\n"
        "2: ldr r1, =fault_record\n"
        "bx r1\n");
}

void post(Event::Kind kind, std::uint8_t byte = 0, bool eoi = false, const char* text = "") {
    Event e{kind, byte, eoi, time_us_32(), {}};
    std::strncpy(e.text, text, sizeof e.text - 1);
    if (!queue_try_add(&events, &e))
        events_lost.store(events_lost.load(std::memory_order_relaxed) + 1,
                          std::memory_order_relaxed);
}

struct QueueEvents : chd::iec::Events {
    void command(std::uint8_t byte) override { post(Event::command, byte); }
    void received(std::uint8_t byte) override { post(Event::received, byte); }
    void sent(std::uint8_t byte, bool eoi) override { post(Event::sent, byte, eoi); }
    void opened(unsigned channel, const std::uint8_t* name, std::size_t n) override {
        char text[61];
        std::size_t at = static_cast<std::size_t>(
            std::snprintf(text, sizeof text, "OPEN %u \"", channel));
        for (std::size_t i = 0; i < n && at < sizeof text - 2; ++i)
            text[at++] = name[i] >= 0x20 && name[i] < 0x7f ? static_cast<char>(name[i]) : '.';
        text[at++] = '"';
        text[at] = 0;
        post(Event::opened, 0, false, text);
    }
    void problem(const char* what) override { post(Event::problem, 0, false, what); }
    void reset() override { post(Event::reset); }
    void host(bool jiffy) override {
        post(Event::note, 0, false, jiffy ? "host: JiffyDOS" : "host: standard KERNAL");
    }
};

// ---- Bus access ----

// All in RAM, like the engine. delay() is local because the SDK's
// busy_wait_us_32 runs from flash.
struct GpioPort : chd::iec::Port {
    bool CHD_RAM atn() override { return !gpio_get(atn_in); }
    bool CHD_RAM clk() override { return !gpio_get(clk_in); }
    bool CHD_RAM data() override { return !gpio_get(data_in); }
    bool CHD_RAM reset() override { return !gpio_get(reset_in); }
    void CHD_RAM set_clk(bool asserted) override { gpio_put(clk_out, asserted); }
    void CHD_RAM set_data(bool asserted) override { gpio_put(data_out, asserted); }
    std::uint32_t CHD_RAM micros() override { return time_us_32(); }
    void CHD_RAM delay(unsigned us) override {
        const std::uint32_t start = time_us_32();
        while (time_us_32() - start < us) {}
    }
};

// Answers ATN in hardware time, as the 1541's ATN acknowledge gate does. Its
// own exclusive handler: the SDK's shared GPIO dispatcher runs from flash.
void __not_in_flash_func(atn_falling)() {
    gpio_acknowledge_irq(atn_in, GPIO_IRQ_EDGE_FALL);
    gpio_put(data_out, true);
}

// ---- Images on the card ----

struct FileSource : chd::fs::Source {
    FIL file;
    bool read(std::uint64_t offset, std::uint8_t* out, std::size_t size) override {
        UINT got = 0;
        return f_lseek(&file, offset) == FR_OK && f_read(&file, out, size, &got) == FR_OK &&
               got == size;
    }
};

constexpr unsigned max_images = 48;
char names[max_images][96];
unsigned image_count = 0, current = 0;
FATFS volume;
FileSource source;
bool file_open = false;
alignas(chd::fs::Image) unsigned char image_storage[sizeof(chd::fs::Image)];
chd::fs::Image* image = nullptr;

bool supported(const char* name) {
    const std::size_t n = std::strlen(name);
    if (n < 4 || name[n - 4] != '.') return false;
    char ext[4];
    for (int i = 0; i < 3; ++i) ext[i] = static_cast<char>(name[n - 3 + i] | 0x20);
    ext[3] = 0;
    return !std::strcmp(ext, "d64") || !std::strcmp(ext, "d71") || !std::strcmp(ext, "d81") ||
           !std::strcmp(ext, "dnp");
}

int compare(const char* a, const char* b) {
    for (;; ++a, ++b) {
        const int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a;
        const int y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y || !x) return x - y;
    }
}

void scan_images() {
    image_count = 0;
    DIR dir;
    if (f_opendir(&dir, "/images") != FR_OK) return;
    FILINFO info;
    while (image_count < max_images && f_readdir(&dir, &info) == FR_OK && info.fname[0]) {
        if (info.fattrib & (AM_DIR | AM_HID | AM_SYS) || info.fname[0] == '.') continue;
        if (!supported(info.fname)) continue;
        std::strncpy(names[image_count], info.fname, sizeof names[0] - 1);
        names[image_count][sizeof names[0] - 1] = 0;
        // Insertion sort, case-insensitive.
        for (unsigned i = image_count; i > 0 && compare(names[i], names[i - 1]) < 0; --i) {
            char swap[sizeof names[0]];
            std::memcpy(swap, names[i], sizeof swap);
            std::memcpy(names[i], names[i - 1], sizeof swap);
            std::memcpy(names[i - 1], swap, sizeof swap);
        }
        ++image_count;
    }
    f_closedir(&dir);
}

// Opens image `index`. Leaves image null if it fails.
void mount_image(unsigned index, chd::dos::Dos& dos) {
    dos.attach(nullptr);
    image = nullptr;
    if (file_open) f_close(&source.file);
    file_open = false;
    char text[61];
    if (index >= image_count) {
        post(Event::image, 0, false, "no image in /images");
        return;
    }
    char path[120];
    std::snprintf(path, sizeof path, "/images/%s", names[index]);
    chd::fs::Geometry geometry;
    if (f_open(&source.file, path, FA_READ) != FR_OK) {
        std::snprintf(text, sizeof text, "cannot open %.40s", names[index]);
    } else if (!chd::fs::Geometry::detect(f_size(&source.file), geometry)) {
        f_close(&source.file);
        std::snprintf(text, sizeof text, "unsupported size: %.40s", names[index]);
    } else {
        file_open = true;
        image = new (image_storage) chd::fs::Image(source, geometry);
        dos.attach(image);
        std::snprintf(text, sizeof text, "image %u/%u: %.40s (%s)", index + 1, image_count,
                      names[index], chd::fs::name(geometry.format));
    }
    post(Event::image, 0, false, text);
}

void announce_timing(const chd::iec::Timing& t) {
    char text[61];
    std::snprintf(text, sizeof text, "timing %s: bit %u+%u us, %u us between bytes", t.name,
                  t.bit_setup, t.bit_valid, t.between_bytes);
    post(Event::note, 0, false, text);
}

void core1_main() {
    static GpioPort port;
    static chd::dos::Dos dos;
    static QueueEvents reporter;
    static chd::iec::Device device(port, dos, reporter, chd::default_device);
    core1_device = &device;

    gpio_set_irq_enabled(atn_in, GPIO_IRQ_EDGE_FALL, true);  // this core's interrupts
    irq_set_exclusive_handler(IO_IRQ_BANK0, atn_falling);
    irq_set_enabled(IO_IRQ_BANK0, true);

    const FRESULT r = f_mount(&volume, "", 1);
    if (r == FR_OK) {
        scan_images();
        mount_image(0, dos);
    } else {
        dos.attach(nullptr);
        post(Event::image, 0, false, "no SD card, or it could not be mounted");
    }

    announce_timing(device.timing());
    unsigned timing = chd::iec::default_timing;
    bool jiffy = device.jiffy();
    for (;;) {
        if (const bool j = wanted_jiffy.load(); j != jiffy && !port.atn()) {
            jiffy = j;
            device.set_jiffy(j);
            post(Event::note, 0, false, j ? "JiffyDOS on" : "JiffyDOS off: standard IEC only");
        }
        // Both only while the bus is idle: poll() has finished any transfer.
        if (const unsigned t = wanted_timing.load(); t != timing && !port.atn()) {
            timing = t;
            device.set_timing(chd::iec::timings[t]);
            announce_timing(device.timing());
        }
        if (next_image.exchange(false) && !port.atn() && image_count) {
            current = (current + 1) % image_count;
            mount_image(current, dos);
        }
        device.poll();
        core1_polls.fetch_add(1, std::memory_order_relaxed);
    }
}

void help() {
    std::printf("C-HD device mode | device %u | %s, read-only\n",
                static_cast<unsigned>(chd::default_device),
                wanted_jiffy.load() ? "standard IEC + JiffyDOS" : "standard IEC only");
    std::puts("keys: i next image | j experimental JiffyDOS on/off | t talker timing | l line levels");
    std::puts("      x capture first edges | X capture last edges | m monitor mode | h help");
    const chd::iec::Timing& t = chd::iec::timings[wanted_timing.load()];
    std::printf("timing %s: bit %u+%u us, %u us between bytes\n", t.name, t.bit_setup,
                t.bit_valid, t.between_bytes);
}

chd::iec::Lines lines_now() {
    return {!gpio_get(atn_in), !gpio_get(clk_in), !gpio_get(data_in), !gpio_get(reset_in)};
}
}

void run_device_mode() {
    for (unsigned pin : {atn_in, data_in, clk_in, reset_in}) {
        gpio_init(pin);
        gpio_disable_pulls(pin);  // the level shifter pulls up to 3V3
    }
    queue_init(&events, sizeof(Event), 512);
    // The SDK's default core 1 stack is 2 KB: too small for FatFs, the DOS and
    // snprintf together (overflowed at the C128's power-on reset, 2026-12-15).
    exception_set_exclusive_handler(HARDFAULT_EXCEPTION, fault_entry);  // both cores
    static std::uint32_t core1_stack[16 * 1024 / 4];
    multicore_launch_core1_with_stack(core1_main, core1_stack, sizeof core1_stack);

    console::Rows received{"RECV"}, sent{"SEND", 8};
    bool connected = false;
    char last_image[61] = "starting";
    std::uint32_t lost_reported = 0;

    for (;;) {
        const bool now_connected = stdio_usb_connected();
        if (now_connected && !connected) {
            help();
            std::puts(last_image);
            const auto levels = lines_now();
            const bool clk = iec_drive::asserted(iec_drive::Line::clk);
            const bool data = iec_drive::asserted(iec_drive::Line::data);
            console::print_lines("now ", levels);
            std::printf("C-HD outputs: CLK %s, DATA %s\n",
                        clk ? "pulling low" : "released", data ? "pulling low" : "released");
        }
        connected = now_connected;

        Event e;
        while (queue_try_remove(&events, &e)) {
            if (e.kind == Event::image) std::strcpy(last_image, e.text);
            if (!connected) continue;
            switch (e.kind) {
            case Event::command:
                received.summary();
                sent.summary();
                console::print_command(e.byte);
                break;
            case Event::received: received.add(e.byte); break;
            case Event::sent:
                sent.add(e.byte, e.eoi, e.at_us);
                if (e.eoi) sent.summary();
                break;
            case Event::opened: received.summary(); std::puts(e.text); break;
            case Event::problem:
                received.flush();
                std::printf("! %s\n", e.text);
                break;
            case Event::reset: std::puts("RESET: status 73"); break;
            case Event::image: std::puts(e.text); break;
            case Event::note: std::puts(e.text); break;
            }
        }
        if (!connected) {
            sleep_ms(10);
            continue;
        }
        if (const std::uint32_t lost = events_lost.load(); lost != lost_reported) {
            std::printf("warning: %lu console events lost\n",
                        static_cast<unsigned long>(lost - lost_reported));
            lost_reported = lost;
        }
        switch (const int c = getchar_timeout_us(1000)) {
        case 'i': next_image = true; break;
        case 'x':
        case 'X':
            // Core 1 keeps serving the bus; this core records it, then prints.
            received.summary();
            sent.summary();
            capture::shared.record(c == 'X', 60000000, 60000000);  // JiffyDOS pauses >10 s
            capture::shared.dump();
            break;
        case 'j': wanted_jiffy = !wanted_jiffy.load(); break;
        case 't': wanted_timing = (wanted_timing.load() + 1) % chd::iec::timing_count; break;
        case 'l': {
            received.flush();
            const auto levels = lines_now();
            const bool clk = iec_drive::asserted(iec_drive::Line::clk);
            const bool data = iec_drive::asserted(iec_drive::Line::data);
            console::print_lines("now ", levels);
            std::printf("C-HD outputs: CLK %s, DATA %s\n",
                        clk ? "pulling low" : "released", data ? "pulling low" : "released");
            const std::uint32_t a = core1_polls.load();
            sleep_ms(20);
            const std::uint32_t b = core1_polls.load();
            std::printf("core 1: %s (%lu polls in 20 ms)\n",
                        fault_seen ? "CRASHED" : b != a ? "polling" : "inside poll(), waiting",
                        static_cast<unsigned long>(b - a));
            if (core1_device) {
                const unsigned w = core1_device->waiting();
                std::printf("engine step %u: %s | last wait: %s %s%s\n", core1_device->stage(),
                            stage_name(core1_device->stage()), w & 1 ? "DATA" : "CLK",
                            w & 2 ? "asserted" : "released", w & 4 ? " (under ATN)" : "");
            }
            if (fault_seen)
                std::printf("HardFault on core %lu at pc %08lx, lr %08lx\n",
                            static_cast<unsigned long>(fault_core),
                            static_cast<unsigned long>(fault_pc),
                            static_cast<unsigned long>(fault_lr));
            break;
        }
        case 'h': help(); break;
        case 'm': console::switch_mode(true);
        default: break;
        }
    }
}
