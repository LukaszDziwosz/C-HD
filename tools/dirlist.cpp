// Prints a disk image's directory as device 12 sends it, decoded as the C64
// shows it. Usage: dirlist IMAGE [PATTERN]
#include <cstdio>
#include <fstream>
#include <vector>
#include "dos/dos.h"

namespace {
struct FileSource : ultrahd::fs::Source {
    std::ifstream file;
    bool read(std::uint64_t offset, std::uint8_t* out, std::size_t size) override {
        file.clear();
        file.seekg(static_cast<std::streamoff>(offset));
        file.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(size));
        return static_cast<std::size_t>(file.gcount()) == size;
    }
};
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: dirlist IMAGE [PATTERN]\n");
        return 2;
    }
    FileSource source;
    source.file.open(argv[1], std::ios::binary | std::ios::ate);
    if (!source.file) {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    ultrahd::fs::Geometry geometry;
    if (!ultrahd::fs::Geometry::detect(static_cast<std::uint64_t>(source.file.tellg()), geometry)) {
        std::fprintf(stderr, "unsupported image size\n");
        return 1;
    }
    ultrahd::fs::Image image(source, geometry);
    ultrahd::dos::Dos dos;
    dos.attach(&image);
    std::vector<std::uint8_t> name = {'$'};
    if (argc > 2) {
        name.push_back(':');
        for (const char* p = argv[2]; *p; ++p) name.push_back(static_cast<std::uint8_t>(*p));
    }
    dos.open(0, name.data(), name.size());

    std::vector<std::uint8_t> program;
    std::uint8_t b;
    bool last = false;
    while (!last && dos.read(0, b, last)) program.push_back(b);

    // Skip the load address, then print each line: number, then text.
    std::size_t i = 2;
    while (i + 4 <= program.size() && (program[i] | program[i + 1])) {
        std::printf("%u ", program[i + 2] | program[i + 3] << 8);
        for (i += 4; i < program.size() && program[i]; ++i) {
            const std::uint8_t c = program[i];
            if (c == 0x12) continue;  // reverse on
            const bool plain = c >= 0x20 && c < 0x7f;
            std::putchar(plain ? (c >= 'A' && c <= 'Z' ? c + 32 : c) : '.');
        }
        std::putchar('\n');
        ++i;
    }
    std::printf("(%zu bytes, %s, %u tracks)\n", program.size(), ultrahd::fs::name(geometry.format),
                geometry.tracks);
    return 0;
}
