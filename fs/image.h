#pragma once

#include <cstddef>
#include <cstdint>

// Read-only access to Commodore disk images. Layouts follow C-Dir's DiskKit
// (references/UltraHD_Project_Kickoff.md section 6.3).
namespace ultrahd::fs {
enum class Format { d64, d71, d81, dnp };

// Byte access to the image file. Implementations must not load the whole image.
class Source {
public:
    virtual ~Source() = default;
    virtual bool read(std::uint64_t offset, std::uint8_t* out, std::size_t size) = 0;
};

struct Geometry {
    Format format = Format::d64;
    unsigned tracks = 35;

    // From the file size. False if the size matches no supported format.
    static bool detect(std::uint64_t size, Geometry& out);
    unsigned sectors(unsigned track) const;
    bool valid(unsigned track, unsigned sector) const;
    std::uint64_t offset(unsigned track, unsigned sector) const;  // requires valid()
};

const char* name(Format format);

struct Header {
    std::uint8_t name[16];        // $A0 padded
    std::uint8_t id_and_type[5];  // ID, $A0, DOS type, as the drive prints them
};

struct Entry {
    std::uint8_t type;  // raw: bit 7 closed, bit 6 locked, low nibble file type
    std::uint8_t track, sector;
    std::uint8_t name[16];
    std::uint16_t blocks;

    unsigned name_length() const;  // up to the first $A0
};

class Image {
public:
    Image(Source& source, Geometry geometry) : source_(source), geometry_(geometry) {}

    const Geometry& geometry() const { return geometry_; }
    bool sector(unsigned track, unsigned sector, std::uint8_t* out) const;  // 256 bytes
    bool header(Header& out) const;
    bool blocks_free(unsigned& out) const;
    void first_directory_sector(unsigned& track, unsigned& sector) const;

private:
    void header_location(unsigned& track, unsigned& sector, unsigned& name,
                         unsigned& id) const;
    Source& source_;
    Geometry geometry_;
};

// Walks the directory chain, skipping empty slots. Stops at a bad link or loop.
class DirectoryReader {
public:
    DirectoryReader() = default;
    void start(const Image* image);
    bool next(Entry& out);

private:
    const Image* image_ = nullptr;
    std::uint8_t buffer_[256];
    unsigned track_ = 0, sector_ = 0, slot_ = 8, visited_ = 0;
    bool loaded_ = false, done_ = true;
};

// Streams a file's data by following its sector chain.
class FileReader {
public:
    FileReader() = default;
    void start(const Image* image, unsigned track, unsigned sector);
    bool next(std::uint8_t& out);  // false at the end or on a broken chain
    bool failed() const { return failed_; }

private:
    bool load(unsigned track, unsigned sector);
    const Image* image_ = nullptr;
    std::uint8_t buffer_[256];
    unsigned position_ = 0, last_ = 0, visited_ = 0;
    bool active_ = false, failed_ = false;
};
}
