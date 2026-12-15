#include "fs/image.h"

namespace ultrahd::fs {
namespace {
unsigned zone_sectors(unsigned track) {
    if (track <= 17) return 21;
    if (track <= 24) return 19;
    if (track <= 30) return 18;
    return 17;
}

unsigned total_sectors(const Geometry& g) {
    unsigned total = 0;
    for (unsigned t = 1; t <= g.tracks; ++t) total += g.sectors(t);
    return total;
}

unsigned popcount(std::uint8_t b) {
    unsigned n = 0;
    for (; b; b &= b - 1) ++n;
    return n;
}
}

const char* name(Format format) {
    switch (format) {
    case Format::d64: return "D64";
    case Format::d71: return "D71";
    case Format::d81: return "D81";
    case Format::dnp: return "DNP";
    }
    return "?";
}

bool Geometry::detect(std::uint64_t size, Geometry& out) {
    const Geometry candidates[] = {
        {Format::d64, 35}, {Format::d64, 40}, {Format::d71, 70}, {Format::d81, 80}};
    for (const Geometry& g : candidates) {
        const std::uint64_t sectors = total_sectors(g);
        // Images may carry one trailing error byte per sector.
        if (size == sectors * 256 || size == sectors * 257) {
            out = g;
            return true;
        }
    }
    constexpr std::uint64_t track_size = 256 * 256;
    if (size % track_size == 0 && size / track_size >= 1 && size / track_size <= 255) {
        out = {Format::dnp, static_cast<unsigned>(size / track_size)};
        return true;
    }
    return false;
}

unsigned Geometry::sectors(unsigned track) const {
    switch (format) {
    case Format::dnp: return 256;
    case Format::d81: return 40;
    case Format::d71: return zone_sectors(track > 35 ? track - 35 : track);
    case Format::d64: return zone_sectors(track);
    }
    return 0;
}

bool Geometry::valid(unsigned track, unsigned sector) const {
    return track >= 1 && track <= tracks && sector < sectors(track);
}

std::uint64_t Geometry::offset(unsigned track, unsigned sector) const {
    std::uint64_t blocks = 0;
    if (format == Format::dnp || format == Format::d81) {
        blocks = static_cast<std::uint64_t>(track - 1) * sectors(1);
    } else {
        for (unsigned t = 1; t < track; ++t) blocks += sectors(t);
    }
    return (blocks + sector) * 256;
}

unsigned Entry::name_length() const {
    unsigned n = 0;
    while (n < 16 && name[n] != 0xa0) ++n;
    return n;
}

bool Image::sector(unsigned track, unsigned sector, std::uint8_t* out) const {
    if (!geometry_.valid(track, sector)) return false;
    return source_.read(geometry_.offset(track, sector), out, 256);
}

void Image::header_location(unsigned& track, unsigned& sector, unsigned& name,
                            unsigned& id) const {
    switch (geometry_.format) {
    case Format::d64:
    case Format::d71: track = 18, sector = 0, name = 0x90, id = 0xa2; break;
    case Format::d81: track = 40, sector = 0, name = 0x04, id = 0x16; break;
    case Format::dnp: track = 1, sector = 1, name = 0x04, id = 0x16; break;
    }
}

bool Image::header(Header& out) const {
    unsigned track, sector, name, id;
    header_location(track, sector, name, id);
    std::uint8_t buffer[256];
    if (!this->sector(track, sector, buffer)) return false;
    for (unsigned i = 0; i < 16; ++i) out.name[i] = buffer[name + i];
    for (unsigned i = 0; i < 5; ++i) out.id_and_type[i] = buffer[id + i];
    return true;
}

void Image::first_directory_sector(unsigned& track, unsigned& sector) const {
    unsigned ht, hs, name, id;
    header_location(ht, hs, name, id);
    switch (geometry_.format) {
    case Format::d64:
    case Format::d71: track = 18, sector = 1; break;
    case Format::d81: track = 40, sector = 3; break;
    case Format::dnp: track = 1, sector = 34; break;
    }
    std::uint8_t buffer[256];
    if (!this->sector(ht, hs, buffer)) return;
    const unsigned t = buffer[0], s = buffer[1];
    if (geometry_.format == Format::dnp && t == 1 && s < 34) return;  // fallback
    if (geometry_.valid(t, s)) track = t, sector = s;
}

bool Image::blocks_free(unsigned& out) const {
    std::uint8_t buffer[256];
    unsigned total = 0;
    switch (geometry_.format) {
    case Format::d64:
    case Format::d71:
        if (!sector(18, 0, buffer)) return false;
        for (unsigned t = 1; t <= 35; ++t)
            if (t != 18) total += buffer[4 + (t - 1) * 4];
        if (geometry_.format == Format::d71)
            for (unsigned t = 36; t <= 70; ++t)
                if (t != 53) total += buffer[0xdd + (t - 36)];
        break;
    case Format::d81:
        for (unsigned s = 1; s <= 2; ++s) {
            if (!sector(40, s, buffer)) return false;
            for (unsigned i = 0; i < 40; ++i) {
                const unsigned t = (s - 1) * 40 + i + 1;
                if (t != 40) total += buffer[0x10 + i * 6];
            }
        }
        break;
    case Format::dnp: {
        // Bitmap of 32 bytes per track from offset 512 + 32 * track. CMD DOS
        // reserves the first 64 sectors of track 1 (bitmap bytes 0-7).
        const std::uint64_t start = 2 * 256 + 32 + 8;
        const std::uint64_t end = 2 * 256 + 32 * (geometry_.tracks + 1);
        for (std::uint64_t at = start; at < end; at += sizeof buffer) {
            const std::size_t n = end - at < sizeof buffer ? end - at : sizeof buffer;
            if (!source_.read(at, buffer, n)) return false;
            for (std::size_t i = 0; i < n; ++i) total += popcount(buffer[i]);
        }
        break;
    }
    }
    out = total;
    return true;
}

void DirectoryReader::start(const Image* image) {
    image_ = image;
    slot_ = 8;
    visited_ = 0;
    loaded_ = false;
    done_ = image == nullptr;
    if (image) image->first_directory_sector(track_, sector_);
}

bool DirectoryReader::next(Entry& out) {
    if (done_) return false;
    const Geometry& g = image_->geometry();
    for (;;) {
        if (done_) return false;
        if (slot_ == 8) {
            if (loaded_) {
                if (buffer_[0] == 0) {
                    done_ = true;
                    return false;
                }
                track_ = buffer_[0];
                sector_ = buffer_[1];
            }
            // A chain longer than the disk is a loop.
            if (++visited_ > g.tracks * g.sectors(1) || !image_->sector(track_, sector_, buffer_)) {
                done_ = true;
                return false;
            }
            loaded_ = true;
            slot_ = 0;
        }
        const std::uint8_t* e = buffer_ + 32 * slot_++;
        if (e[2] == 0) continue;
        out.type = e[2];
        out.track = e[3];
        out.sector = e[4];
        for (unsigned i = 0; i < 16; ++i) out.name[i] = e[5 + i];
        out.blocks = static_cast<std::uint16_t>(e[30] | e[31] << 8);
        return true;
    }
}

void FileReader::start(const Image* image, unsigned track, unsigned sector) {
    image_ = image;
    visited_ = 0;
    failed_ = false;
    active_ = load(track, sector);
}

bool FileReader::load(unsigned track, unsigned sector) {
    const Geometry& g = image_->geometry();
    if (++visited_ > g.tracks * g.sectors(1) || !image_->sector(track, sector, buffer_)) {
        failed_ = true;
        return false;
    }
    position_ = 2;
    // In the last sector, byte 1 is the index of the last data byte.
    last_ = buffer_[0] == 0 ? buffer_[1] : 255;
    return true;
}

bool FileReader::next(std::uint8_t& out) {
    while (active_) {
        if (position_ <= last_) {
            out = buffer_[position_++];
            return true;
        }
        if (buffer_[0] == 0) {
            active_ = false;
            break;
        }
        active_ = load(buffer_[0], buffer_[1]);
    }
    return false;
}
}
