#include "dos/dos.h"

#include <cstdio>

namespace chd::dos {
namespace {
constexpr const char* type_names[] = {"DEL", "SEQ", "PRG", "USR", "REL", "CBM", "DIR"};

std::uint8_t printable(std::uint8_t b) { return b == 0xa0 ? 0x20 : b; }

// Splits "[drive:]name[,type[,mode]]" and returns the name part.
void file_name(const std::uint8_t* text, std::size_t length, const std::uint8_t*& name,
               std::size_t& name_length) {
    std::size_t start = 0;
    for (std::size_t i = 0; i < length; ++i)
        if (text[i] == ':') {
            start = i + 1;
            break;
        }
    std::size_t end = start;
    while (end < length && text[end] != ',') ++end;
    name = text + start;
    name_length = end - start;
}
}

bool matches(const std::uint8_t* pattern, std::size_t pattern_length,
             const std::uint8_t* name, std::size_t name_length) {
    for (std::size_t i = 0; i < pattern_length; ++i) {
        if (pattern[i] == '*') return true;
        if (i >= name_length) return false;
        if (pattern[i] != '?' && pattern[i] != name[i]) return false;
    }
    return pattern_length == name_length;
}

void Listing::start(const fs::Image* image, const std::uint8_t* pattern, std::size_t length) {
    image_ = image;
    reader_.start(image);
    pattern_length_ = length > sizeof pattern_ ? sizeof pattern_ : length;
    for (std::size_t i = 0; i < pattern_length_; ++i) pattern_[i] = pattern[i];
    // Load address $0401, then the header line.
    line_[0] = 0x01;
    line_[1] = 0x04;
    length_ = 2;
    position_ = 0;
    stage_ = Stage::header;
}

void Listing::begin_line(unsigned number) {
    put(0x01);  // dummy link: the computer relinks the program
    put(0x01);
    put(static_cast<std::uint8_t>(number));
    put(static_cast<std::uint8_t>(number >> 8));
}

void Listing::header_line() {
    fs::Header h{};
    image_->header(h);
    begin_line(0);
    put(0x12);  // reverse on
    put('"');
    for (std::uint8_t b : h.name) put(printable(b));
    put('"');
    put(' ');
    for (std::uint8_t b : h.id_and_type) put(printable(b));
    put(0);
}

bool Listing::entry_line() {
    fs::Entry e;
    for (;;) {
        if (!reader_.next(e)) return false;
        if (pattern_length_ == 0 ||
            matches(pattern_, pattern_length_, e.name, e.name_length()))
            break;
    }
    const unsigned name_length = e.name_length();
    begin_line(e.blocks);
    const unsigned start = length_;
    // Leading spaces line the names up whatever the block count's width.
    const unsigned lead = e.blocks < 10 ? 3 : e.blocks < 100 ? 2 : e.blocks < 1000 ? 1 : 0;
    for (unsigned i = 0; i < lead; ++i) put(' ');
    put('"');
    for (unsigned i = 0; i < name_length; ++i) put(e.name[i]);
    put('"');
    for (unsigned i = name_length; i < 16; ++i) put(' ');
    put(e.type & 0x80 ? ' ' : '*');
    const unsigned type = e.type & 0x0f;
    const char* label = type < 7 ? type_names[type] : "???";
    for (int i = 0; i < 3; ++i) put(static_cast<std::uint8_t>(label[i]));
    put(e.type & 0x40 ? '<' : ' ');
    while (length_ - start < 27) put(' ');  // 1541 lines are 32 bytes
    put(0);
    return true;
}

void Listing::footer_line() {
    unsigned free = 0;
    image_->blocks_free(free);
    begin_line(free > 0xffff ? 0xffff : free);
    for (const char* t = "BLOCKS FREE."; *t; ++t) put(static_cast<std::uint8_t>(*t));
    for (int i = 0; i < 13; ++i) put(' ');
    put(0);
    put(0);  // end of program
    put(0);
}

bool Listing::next(std::uint8_t& out) {
    while (position_ == length_) {
        length_ = position_ = 0;
        if (stage_ == Stage::header) {
            header_line();
            stage_ = Stage::entries;
        } else if (stage_ == Stage::entries) {
            if (!entry_line()) {
                footer_line();
                stage_ = Stage::done;
            }
        } else {
            return false;
        }
    }
    out = line_[position_++];
    return true;
}

void Dos::attach(const fs::Image* image) {
    image_ = image;
    reset();
}

void Dos::reset() {
    for (Channel& c : channels_) c.clear();
    if (image_) set_status(73, "C-HD DOS V0.1");
    else set_status(74, "DRIVE NOT READY");
}

void Dos::set_status(unsigned code, const char* text, unsigned track, unsigned sector) {
    char* out = reinterpret_cast<char*>(status_);
    const int n = std::snprintf(out, sizeof status_, "%02u,%s,%02u,%02u\r", code, text, track, sector);
    status_length_ = n < 0 ? 0 : n >= static_cast<int>(sizeof status_) ? sizeof status_ - 1 : n;
    status_position_ = 0;
}

std::uint8_t Dos::memory(std::uint16_t) { return 0; }

// "M-R" lo hi [count]: the next channel 15 read returns count bytes of drive
// memory, EOI on the last, instead of the status. No count means one byte; a
// count of 0 means 256, as the drive's byte counter would wrap.
void Dos::memory_read(const std::uint8_t* text, std::size_t length) {
    if (length < 5) {
        set_status(31, "SYNTAX ERROR");
        return;
    }
    std::uint16_t address = static_cast<std::uint16_t>(text[3] | text[4] << 8);
    const unsigned count = length < 6 ? 1 : text[5] ? text[5] : 256;
    for (unsigned i = 0; i < count; ++i) status_[i] = memory(address++);
    status_length_ = count;
    status_position_ = 0;
}

void Dos::open(unsigned channel, const std::uint8_t* name, std::size_t length) {
    if (channel == 15) {
        if (length) command(name, length);
        return;
    }
    if (channel > 14) return;
    Channel& c = channels_[channel];
    c.clear();
    if (!image_) {
        set_status(74, "DRIVE NOT READY");
        return;
    }
    if (length > 0 && name[0] == '$') {
        // "$", "$0", "$:pattern", "$0:pattern"
        const std::uint8_t* pattern = name + length;
        std::size_t pattern_length = 0;
        for (std::size_t i = 1; i < length; ++i)
            if (name[i] == ':') {
                pattern = name + i + 1;
                pattern_length = length - i - 1;
                break;
            }
        c.kind = Kind::listing;
        c.listing.start(image_, pattern, pattern_length);
        set_status(0, " OK");
        return;
    }
    // SAVE uses channel 1; OPEN with ",W" or ",A" asks to write. Read-only until M2.
    bool write = channel == 1;
    for (std::size_t i = 0; i + 1 < length; ++i)
        if (name[i] == ',' && (name[i + 1] == 'W' || name[i + 1] == 'A')) write = true;
    if (write) {
        set_status(26, "WRITE PROTECT ON");
        return;
    }
    const std::uint8_t* wanted;
    std::size_t wanted_length;
    file_name(name, length, wanted, wanted_length);
    fs::DirectoryReader reader;
    reader.start(image_);
    fs::Entry e;
    while (reader.next(e)) {
        const unsigned type = e.type & 0x0f;
        if (!(e.type & 0x80) || type < 1 || type > 3) continue;  // closed SEQ, PRG, USR
        if (!matches(wanted, wanted_length, e.name, e.name_length())) continue;
        c.kind = Kind::file;
        c.file.start(image_, e.track, e.sector);
        set_status(0, " OK");
        return;
    }
    set_status(62, "FILE NOT FOUND");
}

void Dos::close(unsigned channel) {
    if (channel < 15) channels_[channel].clear();
}

void Dos::command(const std::uint8_t* text, std::size_t length) {
    // M-R operands are binary: a trailing $0D there is an address or count.
    if (length >= 3 && text[0] == 'M' && text[1] == '-' && text[2] == 'R') {
        memory_read(text, length);
        return;
    }
    while (length && (text[length - 1] == '\r' || text[length - 1] == '\n')) --length;
    if (length == 0) return;
    if (text[0] == 'I') {
        set_status(0, " OK");
    } else if (length >= 2 && text[0] == 'U' && (text[1] == 'J' || text[1] == 'I' ||
                                                 text[1] == ':' || text[1] == '9')) {
        reset();
    } else {
        set_status(31, "SYNTAX ERROR");
    }
}

bool Dos::pull(Channel& c, std::uint8_t& out) {
    switch (c.kind) {
    case Kind::listing: return c.listing.next(out);
    case Kind::file: return c.file.next(out);
    default: return false;
    }
}

bool Dos::read(unsigned channel, std::uint8_t& out, bool& last) {
    if (channel == 15) {
        if (status_length_ == 0) return false;
        out = status_[status_position_++];
        last = status_position_ >= status_length_;
        if (last) set_status(0, " OK");  // reading the status clears it
        return true;
    }
    if (channel > 14) return false;
    Channel& c = channels_[channel];
    if (!c.primed) {
        c.has_next = pull(c, c.next);
        c.primed = true;
    }
    if (!c.has_next) return false;
    out = c.next;
    c.has_next = pull(c, c.next);
    last = !c.has_next;
    if (last && c.kind == Kind::file && c.file.failed()) set_status(66, "ILLEGAL TRACK OR SECTOR");
    return true;
}
}
