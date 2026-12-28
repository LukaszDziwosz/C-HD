// Bus capture to RAM, dumped to the console afterwards. Monitor mode feeds it
// from the core 1 sampler; device mode records on core 0 while core 1 drives
// the bus, so C-HD's own replies show up in the trace too.
#pragma once
#include <cstdint>
#include "iec/decoder.h"
#include "iec_monitor.h"
#include "pico/time.h"

namespace capture {
// Up to `capacity` edges: nothing is printed while the bus is busy, so fast
// protocols such as JiffyDOS lose no edges. Head mode keeps the first edges
// and stops when full; tail mode is a ring that keeps the last ones (the end
// of a long LOAD). Each entry packs the delta to the previous edge in CPU
// cycles (28 bits, saturating at ~1.8 s) above the four line states.
struct Capture {
    static constexpr std::uint32_t capacity = 49152;
    static constexpr std::uint32_t max_delta = (1u << 28) - 1;
    static constexpr std::int64_t quiet_end_us = 10000000;  // @$ pauses over 2 s between steps
    std::uint32_t entries[capacity];
    std::uint32_t count = 0, first = 0, last_cycles = 0, lost_at_start = 0;
    absolute_time_t last_edge = nil_time;
    bool armed = false, tail = false, wrapped = false;

    void arm(chd::iec::Lines now, std::uint32_t cycles, bool keep_last);
    void add(const iec_monitor::Change& c);
    bool done() const;
    void dump();

    // Device mode: samples the bus on the calling core (core 0) with its
    // interrupts off, so USB cannot leave gaps. Returns when the buffer is full
    // (head mode), after `quiet_us` without an edge, or after `idle_us` with no
    // edge at all. Then dump().
    void record(bool keep_last, std::uint32_t idle_us, std::uint32_t quiet_us);
};

extern Capture shared;  // one buffer: the two modes never run together
}
