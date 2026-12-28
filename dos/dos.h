#pragma once

#include <cstddef>
#include <cstdint>
#include "fs/image.h"

namespace chd::dos {
// CBM wildcard match: '*' ends the pattern, '?' matches one character.
bool matches(const std::uint8_t* pattern, std::size_t pattern_length,
             const std::uint8_t* name, std::size_t name_length);

// Streams a directory as the 1541 sends it: a BASIC program loaded at $0401
// with 32-byte entry lines.
class Listing {
public:
    void start(const fs::Image* image, const std::uint8_t* pattern, std::size_t length);
    bool next(std::uint8_t& out);

private:
    void header_line();
    bool entry_line();
    void footer_line();
    void begin_line(unsigned number);
    void put(std::uint8_t b) { line_[length_++] = b; }

    enum class Stage { header, entries, done } stage_ = Stage::done;
    const fs::Image* image_ = nullptr;
    fs::DirectoryReader reader_;
    std::uint8_t pattern_[16];
    std::size_t pattern_length_ = 0;
    std::uint8_t line_[40];
    unsigned length_ = 0, position_ = 0;
};

// Channels 0-14 for files and the directory, 15 for commands and status.
class Dos {
public:
    void attach(const fs::Image* image);  // nullptr: no disk
    void reset();                         // status 73, all channels closed
    void open(unsigned channel, const std::uint8_t* name, std::size_t length);
    void close(unsigned channel);
    void command(const std::uint8_t* text, std::size_t length);
    // Next byte to send on a channel. False if the channel has nothing (the
    // C64 then reports FILE NOT FOUND or a timeout). last marks EOI.
    bool read(unsigned channel, std::uint8_t& out, bool& last);
    bool is_open(unsigned channel) const { return channel < 15 && channels_[channel].kind != Kind::closed; }
    bool is_file(unsigned channel) const { return channel < 15 && channels_[channel].kind == Kind::file; }

    // Compatibility memory model for M-R. C-HD runs no 6502 code, so drive
    // memory is a documented fake. Every address reads $00 for now: probes
    // then see an unknown drive, not a CMD HD whose partition commands are not
    // served yet, nor an REU (CMD MCOPY reads the "31,SYNTAX ERROR" reply as
    // RAMDOS). Add identification values here as real programs need them.
    static std::uint8_t memory(std::uint16_t address);

private:
    enum class Kind { closed, listing, file };
    struct Channel {
        Kind kind = Kind::closed;
        Listing listing;
        fs::FileReader file;
        bool primed = false, has_next = false;
        std::uint8_t next = 0;
        // In place: a temporary Channel would put ~600 bytes on the stack.
        void clear() { kind = Kind::closed, primed = has_next = false; }
    };
    bool pull(Channel& c, std::uint8_t& out);
    void set_status(unsigned code, const char* text, unsigned track = 0, unsigned sector = 0);
    void memory_read(const std::uint8_t* text, std::size_t length);

    const fs::Image* image_ = nullptr;
    Channel channels_[15];
    // What channel 15 sends next: the status message, or an M-R reply.
    std::uint8_t status_[256];
    unsigned status_length_ = 0, status_position_ = 0;
};
}
