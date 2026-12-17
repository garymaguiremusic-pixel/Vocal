#pragma once

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vc
{
/** Little-endian binary writer used for plug-in state and the ARA archive.
    Never used on the audio thread. */
class BinaryWriter
{
public:
    void u8 (std::uint8_t v)   { bytes.push_back (v); }
    void u32 (std::uint32_t v) { for (int i = 0; i < 4; ++i) u8 (static_cast<std::uint8_t> (v >> (8 * i))); }
    void u64 (std::uint64_t v) { for (int i = 0; i < 8; ++i) u8 (static_cast<std::uint8_t> (v >> (8 * i))); }
    void i64 (std::int64_t v)  { u64 (static_cast<std::uint64_t> (v)); }
    void f32 (float v)         { std::uint32_t u; std::memcpy (&u, &v, 4); u32 (u); }
    void f64 (double v)        { std::uint64_t u; std::memcpy (&u, &v, 8); u64 (u); }
    void boolean (bool v)      { u8 (v ? 1 : 0); }
    void str (std::string_view s)
    {
        u32 (static_cast<std::uint32_t> (s.size()));
        bytes.insert (bytes.end(), s.begin(), s.end());
    }
    void raw (std::span<const std::uint8_t> s) { bytes.insert (bytes.end(), s.begin(), s.end()); }

    std::vector<std::uint8_t> bytes;
};

/** Bounds-checked reader. After any out-of-range read, ok() is false and
    every later read returns zero values, so corrupt data never crashes. */
class BinaryReader
{
public:
    explicit BinaryReader (std::span<const std::uint8_t> d) : data (d) {}

    std::uint8_t u8()
    {
        if (! need (1)) return 0;
        return data[pos++];
    }
    std::uint32_t u32() { if (! need (4)) return 0; std::uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= std::uint32_t (data[pos++]) << (8 * i); return v; }
    std::uint64_t u64() { if (! need (8)) return 0; std::uint64_t v = 0; for (int i = 0; i < 8; ++i) v |= std::uint64_t (data[pos++]) << (8 * i); return v; }
    std::int64_t i64()  { return static_cast<std::int64_t> (u64()); }
    float f32()         { auto u = u32(); float v; std::memcpy (&v, &u, 4); return v; }
    double f64()        { auto u = u64(); double v; std::memcpy (&v, &u, 8); return v; }
    bool boolean()      { return u8() != 0; }
    std::string str()
    {
        const auto n = u32();
        if (! need (n)) return {};
        std::string s (reinterpret_cast<const char*> (data.data() + pos), n);
        pos += n;
        return s;
    }
    std::span<const std::uint8_t> rawRemaining() const { return data.subspan (pos); }

    bool ok() const noexcept { return good; }
    bool atEnd() const noexcept { return pos >= data.size(); }
    std::size_t position() const noexcept { return pos; }

private:
    bool need (std::size_t n)
    {
        if (! good || data.size() - pos < n) { good = false; return false; }
        return true;
    }

    std::span<const std::uint8_t> data;
    std::size_t pos = 0;
    bool good = true;
};
} // namespace vc
