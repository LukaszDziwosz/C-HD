#include "dos/dos.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace chd;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

struct Memory : fs::Source {
    std::vector<std::uint8_t> bytes;
    bool read(std::uint64_t offset, std::uint8_t* out, std::size_t size) override {
        if (offset + size > bytes.size()) return false;
        std::memcpy(out, bytes.data() + offset, size);
        return true;
    }
};

struct Disk {
    fs::Geometry geometry;
    Memory memory;

    explicit Disk(fs::Geometry g) : geometry(g) {
        memory.bytes.assign(geometry.offset(g.tracks, g.sectors(g.tracks) - 1) + 256, 0);
    }
    std::uint8_t* sector(unsigned t, unsigned s) {
        return memory.bytes.data() + geometry.offset(t, s);
    }
    static void name(std::uint8_t* at, const char* text) {
        std::memset(at, 0xa0, 16);
        std::memcpy(at, text, std::strlen(text));
    }
    void entry(unsigned t, unsigned s, unsigned slot, std::uint8_t type, const char* text,
               unsigned blocks, unsigned ft = 0, unsigned fs = 0) {
        std::uint8_t* e = sector(t, s) + slot * 32;
        e[2] = type;
        e[3] = static_cast<std::uint8_t>(ft);
        e[4] = static_cast<std::uint8_t>(fs);
        name(e + 5, text);
        e[30] = static_cast<std::uint8_t>(blocks);
        e[31] = static_cast<std::uint8_t>(blocks >> 8);
    }
};

std::vector<std::uint8_t> drain(dos::Dos& dos, unsigned channel, bool& eoi_at_end) {
    std::vector<std::uint8_t> out;
    std::uint8_t b;
    bool last = false;
    while (!last && dos.read(channel, b, last)) out.push_back(b);
    eoi_at_end = last;
    return out;
}

std::vector<std::uint8_t> bytes(std::initializer_list<int> list) {
    std::vector<std::uint8_t> v;
    for (int b : list) v.push_back(static_cast<std::uint8_t>(b));
    return v;
}

void append(std::vector<std::uint8_t>& v, const std::vector<std::uint8_t>& more) {
    v.insert(v.end(), more.begin(), more.end());
}

std::vector<std::uint8_t> text(const char* s) {
    return std::vector<std::uint8_t>(s, s + std::strlen(s));
}

// The 1541 directory from the 2026-12-15 bus log, reduced to two entries.
void d64_listing_matches_1541() {
    Disk disk({fs::Format::d64, 35});
    std::uint8_t* bam = disk.sector(18, 0);
    bam[0] = 18;
    bam[1] = 1;
    bam[2] = 0x41;
    Disk::name(bam + 0x90, "80TERMINAL");
    std::memcpy(bam + 0xa2, "CN\xa0" "2A", 5);
    for (unsigned t = 1; t <= 35; ++t) bam[4 + (t - 1) * 4] = 0;
    bam[4 + 0 * 4] = 200;  // 200 + 81 = 281 free
    bam[4 + 1 * 4] = 81;
    bam[4 + 17 * 4] = 17;  // track 18 is excluded
    std::uint8_t* dir = disk.sector(18, 1);
    dir[0] = 0;
    dir[1] = 0xff;
    disk.entry(18, 1, 0, 0x82, "80TERMINAL", 29);
    disk.entry(18, 1, 1, 0x81, "PHONEBOOK", 3);

    fs::Image image(disk.memory, disk.geometry);
    dos::Dos dos;
    dos.attach(&image);
    dos.open(0, reinterpret_cast<const std::uint8_t*>("$"), 1);
    bool eoi = false;
    const auto got = drain(dos, 0, eoi);

    std::vector<std::uint8_t> want = bytes({0x01, 0x04, 0x01, 0x01, 0x00, 0x00, 0x12, 0x22});
    append(want, text("80TERMINAL      \" CN 2A"));
    append(want, bytes({0x00, 0x01, 0x01, 0x1d, 0x00}));
    append(want, text("  \"80TERMINAL\"       PRG   "));
    append(want, bytes({0x00, 0x01, 0x01, 0x03, 0x00}));
    append(want, text("   \"PHONEBOOK\"        SEQ  "));
    append(want, bytes({0x00, 0x01, 0x01, 0x19, 0x01}));
    append(want, text("BLOCKS FREE.             "));
    append(want, bytes({0x00, 0x00, 0x00}));
    check(got == want, "D64 listing bytes match the 1541");
    check(eoi, "EOI on the last listing byte");
    if (got != want) {
        for (std::size_t i = 0; i < got.size() || i < want.size(); ++i)
            if (i >= got.size() || i >= want.size() || got[i] != want[i]) {
                std::printf("  first difference at byte %zu\n", i);
                break;
            }
    }
}

void d64_file_and_status() {
    Disk disk({fs::Format::d64, 35});
    std::uint8_t* bam = disk.sector(18, 0);
    bam[0] = 18;
    bam[1] = 1;
    disk.sector(18, 1)[1] = 0xff;
    disk.entry(18, 1, 0, 0x82, "HELLO", 2, 17, 0);
    disk.entry(18, 1, 1, 0x02, "SPLAT", 1, 17, 5);  // unclosed: not loadable
    std::uint8_t* a = disk.sector(17, 0);
    a[0] = 17;
    a[1] = 10;
    for (int i = 2; i < 256; ++i) a[i] = static_cast<std::uint8_t>(i);
    std::uint8_t* b = disk.sector(17, 10);
    b[0] = 0;
    b[1] = 4;  // last data byte at index 4: three bytes
    b[2] = 0xaa;
    b[3] = 0xbb;
    b[4] = 0xcc;

    fs::Image image(disk.memory, disk.geometry);
    dos::Dos dos;
    dos.attach(&image);

    bool eoi = false;
    const auto status = drain(dos, 15, eoi);
    const std::string power_on(status.begin(), status.end());
    check(power_on == "73,C-HD DOS V0.1,00,00\r", "power-on status 73");
    check(eoi, "EOI on the status CR");
    const auto ok = drain(dos, 15, eoi);
    check(std::string(ok.begin(), ok.end()) == "00, OK,00,00\r", "status clears to 00 after read");

    dos.open(2, reinterpret_cast<const std::uint8_t*>("0:H*,P,R"), 8);
    const auto data = drain(dos, 2, eoi);
    check(data.size() == 254 + 3, "file length follows the chain");
    check(data.size() > 3 && data[0] == 2 && data[253] == 255 && data[254] == 0xaa &&
              data[256] == 0xcc,
          "file bytes follow the chain");
    check(eoi, "EOI on the last file byte");

    dos.open(3, reinterpret_cast<const std::uint8_t*>("SPLAT"), 5);
    std::uint8_t byte;
    bool last;
    check(!dos.read(3, byte, last), "unclosed file has no data");
    const auto nf = drain(dos, 15, eoi);
    check(std::string(nf.begin(), nf.end()) == "62,FILE NOT FOUND,00,00\r", "status 62");

    dos.open(1, reinterpret_cast<const std::uint8_t*>("NEW"), 3);
    const auto protect = drain(dos, 15, eoi);
    check(std::string(protect.begin(), protect.end()) == "26,WRITE PROTECT ON,00,00\r",
          "SAVE reports write protect");

    dos.command(reinterpret_cast<const std::uint8_t*>("XYZ\r"), 4);
    const auto syntax = drain(dos, 15, eoi);
    check(std::string(syntax.begin(), syntax.end()) == "31,SYNTAX ERROR,00,00\r", "status 31");
}

void d81_and_dnp_headers() {
    {
        Disk disk({fs::Format::d81, 80});
        std::uint8_t* h = disk.sector(40, 0);
        h[0] = 40;
        h[1] = 3;
        Disk::name(h + 4, "FD UTILITIES");
        std::memcpy(h + 0x16, "FD\xa0" "3D", 5);
        for (unsigned s = 1; s <= 2; ++s)
            for (unsigned i = 0; i < 40; ++i) disk.sector(40, s)[0x10 + i * 6] = 40;
        disk.sector(40, 3)[1] = 0xff;
        disk.entry(40, 3, 0, 0x85, "PART", 100);
        fs::Image image(disk.memory, disk.geometry);
        fs::Header header;
        check(image.header(header) && header.name[0] == 'F' && header.id_and_type[3] == '3',
              "D81 header");
        unsigned free = 0;
        check(image.blocks_free(free) && free == 79 * 40, "D81 blocks free excludes track 40");
        fs::DirectoryReader reader;
        reader.start(&image);
        fs::Entry e;
        check(reader.next(e) && (e.type & 0x0f) == 5 && e.blocks == 100, "D81 CBM entry");
        check(!reader.next(e), "D81 directory ends");
    }
    {
        Disk disk({fs::Format::dnp, 2});
        std::uint8_t* h = disk.sector(1, 1);
        h[0] = 1;
        h[1] = 34;
        Disk::name(h + 4, "NATIVE");
        std::memcpy(h + 0x16, "ND\xa0" "1H", 5);
        // Track 1 bitmap at 544: first 64 sectors reserved, then 16 free bits.
        std::uint8_t* bitmap = disk.memory.bytes.data() + 544;
        std::memset(bitmap, 0xff, 8);
        bitmap[8] = 0xff;
        bitmap[9] = 0xff;
        std::memset(disk.memory.bytes.data() + 576, 0xff, 32);  // track 2: 256 free
        disk.sector(1, 34)[1] = 0xff;
        disk.entry(1, 34, 0, 0x86, "GAMES", 1);
        fs::Image image(disk.memory, disk.geometry);
        unsigned free = 0;
        check(image.blocks_free(free) && free == 16 + 256, "DNP blocks free from bitmap");
        fs::DirectoryReader reader;
        reader.start(&image);
        fs::Entry e;
        check(reader.next(e) && (e.type & 0x0f) == 6, "DNP DIR entry");
    }
    fs::Geometry g;
    check(fs::Geometry::detect(174848, g) && g.format == fs::Format::d64 && g.tracks == 35,
          "detect D64");
    check(fs::Geometry::detect(175531, g) && g.format == fs::Format::d64, "detect D64 + errors");
    check(fs::Geometry::detect(349696, g) && g.format == fs::Format::d71, "detect D71");
    check(fs::Geometry::detect(819200, g) && g.format == fs::Format::d81, "detect D81");
    check(fs::Geometry::detect(10485760, g) && g.format == fs::Format::dnp && g.tracks == 160,
          "detect DNP");
    check(!fs::Geometry::detect(1658880, g), "D2M not detected as a plain image");
}

void patterns() {
    auto m = [](const char* p, const char* n) {
        return dos::matches(reinterpret_cast<const std::uint8_t*>(p), std::strlen(p),
                            reinterpret_cast<const std::uint8_t*>(n), std::strlen(n));
    };
    check(m("HELLO", "HELLO") && !m("HELLO", "HELLO2") && !m("HELL", "HELLO"), "exact names");
    check(m("H*", "HELLO") && m("*", "X") && m("H?LLO", "HALLO") && !m("H?", "HELLO"),
          "wildcards");
}

// CMD MCOPY identifies drives with M-R $FEA0, 2 bytes. A "31,SYNTAX ERROR"
// reply starts "31", which it takes for an REU.
void memory_read() {
    dos::Dos dos;
    bool eoi = false;
    const std::uint8_t probe[] = {'M', '-', 'R', 0xa0, 0xfe, 0x02};
    dos.command(probe, sizeof probe);
    const auto reply = drain(dos, 15, eoi);
    check(reply == std::vector<std::uint8_t>{0, 0} && eoi, "M-R returns count bytes, EOI on last");
    const auto after = drain(dos, 15, eoi);
    check(std::string(after.begin(), after.end()) == "00, OK,00,00\r", "status 00 after M-R");

    const std::uint8_t cr_operand[] = {'M', '-', 'R', 0x0d, 0x00};  // address $000D, no count
    dos.command(cr_operand, sizeof cr_operand);
    check(drain(dos, 15, eoi).size() == 1, "M-R keeps a $0D operand; default count 1");
}
}

int main() {
    d64_listing_matches_1541();
    d64_file_and_status();
    d81_and_dnp_headers();
    patterns();
    memory_read();
    if (failures == 0) std::puts("dos tests passed");
    return failures ? 1 : 0;
}
