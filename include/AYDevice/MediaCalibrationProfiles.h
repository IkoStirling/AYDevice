#pragma once

#include <AYDevice/MediaCalibrationSession.h>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ayt::device {

/// Bounded, owner-thread collection of accepted manual calibration profiles.
/// The caller owns durable storage: encode() returns portable versioned bytes,
/// and decode() replaces the collection only after validating the whole input.
class MediaCalibrationProfiles {
public:
    static constexpr std::size_t Capacity = 64;

    std::size_t size() const noexcept { return _profiles.size(); }
    void clear() noexcept { _profiles.clear(); }

    /// Reject invalid/unaccepted profiles and preserve all old entries on failure.
    bool upsert(MediaCalibrationProfile profile) {
        if (!valid(profile)) return false;
        for (auto& old : _profiles) {
            if (old.route == profile.route) {
                old = std::move(profile);
                return true;
            }
        }
        if (_profiles.size() == Capacity) return false;
        _profiles.push_back(std::move(profile));
        return true;
    }

    std::optional<MediaCalibrationProfile> find(
        const MediaCalibrationRoute& route) const {
        for (const auto& profile : _profiles)
            if (profile.route == route) return profile;
        return std::nullopt;
    }

    bool erase(const MediaCalibrationRoute& route) {
        for (auto it = _profiles.begin(); it != _profiles.end(); ++it) {
            if (it->route == route) {
                _profiles.erase(it);
                return true;
            }
        }
        return false;
    }

    /// Binary format: AYMC, version 1, count, length-prefixed device IDs,
    /// little-endian IEEE-754 rate/int64 offset/uint64 jitter, sample count,
    /// then FNV-1a checksum. No file-system or device side effects.
    std::string encode() const {
        std::string out = "AYMC";
        put8(out, 1);
        put8(out, static_cast<std::uint8_t>(_profiles.size()));
        for (const auto& p : _profiles) {
            put8(out, static_cast<std::uint8_t>(p.route.inputDevice.size()));
            out += p.route.inputDevice;
            put8(out, static_cast<std::uint8_t>(p.route.outputDevice.size()));
            out += p.route.outputDevice;
            put64(out, std::bit_cast<std::uint64_t>(p.route.sourceFramesPerSecond));
            put64(out, static_cast<std::uint64_t>(p.offsetFrames));
            put64(out, p.jitterFrames);
            put8(out, static_cast<std::uint8_t>(p.samples));
        }
        put32(out, checksum(out));
        return out;
    }

    /// Reject unknown versions, truncation, duplicate routes, corrupt bytes,
    /// trailing data and invalid values; leave the old collection untouched.
    bool decode(std::string_view bytes) {
        constexpr std::size_t maxBytes = 6 + Capacity * (2 + 2 * 128 + 8 * 3 + 1) + 4;
        if (bytes.size() < 10 || bytes.size() > maxBytes ||
            bytes.substr(0, 4) != "AYMC") return false;
        std::size_t pos = 4;
        std::uint8_t version = 0, count = 0;
        if (!get8(bytes, pos, version) || version != 1 ||
            !get8(bytes, pos, count) || count > Capacity) return false;
        MediaCalibrationProfiles candidate;
        for (std::size_t i = 0; i < count; ++i) {
            MediaCalibrationProfile p;
            std::uint8_t inputLength = 0, outputLength = 0, samples = 0;
            std::uint64_t rate = 0, offset = 0, jitter = 0;
            if (!get8(bytes, pos, inputLength) || !inputLength ||
                !getString(bytes, pos, inputLength, p.route.inputDevice) ||
                !get8(bytes, pos, outputLength) || !outputLength ||
                !getString(bytes, pos, outputLength, p.route.outputDevice) ||
                !get64(bytes, pos, rate) || !get64(bytes, pos, offset) ||
                !get64(bytes, pos, jitter) || !get8(bytes, pos, samples)) return false;
            p.route.sourceFramesPerSecond = std::bit_cast<double>(rate);
            p.offsetFrames = std::bit_cast<std::int64_t>(offset);
            p.jitterFrames = jitter;
            p.samples = samples;
            if (candidate.find(p.route) || !candidate.upsert(std::move(p))) return false;
        }
        std::uint32_t stored = 0;
        if (!get32(bytes, pos, stored) || pos != bytes.size() ||
            stored != checksum(bytes.substr(0, bytes.size() - 4))) return false;
        _profiles = std::move(candidate._profiles);
        return true;
    }

private:
    static bool valid(const MediaCalibrationProfile& p) noexcept {
        return !p.route.inputDevice.empty() && !p.route.outputDevice.empty() &&
            p.route.inputDevice.size() <= 128 && p.route.outputDevice.size() <= 128 &&
            std::isfinite(p.route.sourceFramesPerSecond) &&
            p.route.sourceFramesPerSecond > 0 &&
            p.route.sourceFramesPerSecond <= 10'000'000 &&
            p.offsetFrames >= -10'000'000 && p.offsetFrames <= 10'000'000 &&
            p.jitterFrames <= 1'000'000 &&
            p.samples >= 5 && p.samples <= InputMediaCalibration::Capacity;
    }
    static void put8(std::string& out, std::uint8_t value) {
        out.push_back(static_cast<char>(value));
    }
    static void put32(std::string& out, std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) put8(out, static_cast<std::uint8_t>(value >> (i * 8)));
    }
    static void put64(std::string& out, std::uint64_t value) {
        for (unsigned i = 0; i < 8; ++i) put8(out, static_cast<std::uint8_t>(value >> (i * 8)));
    }
    static bool get8(std::string_view bytes, std::size_t& pos, std::uint8_t& value) {
        if (pos >= bytes.size()) return false;
        value = static_cast<std::uint8_t>(bytes[pos++]);
        return true;
    }
    static bool getString(std::string_view bytes, std::size_t& pos,
                          std::uint8_t length, std::string& value) {
        if (length > bytes.size() - pos) return false;
        value.assign(bytes.substr(pos, length));
        pos += length;
        return true;
    }
    static bool get32(std::string_view bytes, std::size_t& pos, std::uint32_t& value) {
        if (bytes.size() - pos < 4) return false;
        value = 0;
        for (unsigned i = 0; i < 4; ++i)
            value |= std::uint32_t(static_cast<std::uint8_t>(bytes[pos++])) << (i * 8);
        return true;
    }
    static bool get64(std::string_view bytes, std::size_t& pos, std::uint64_t& value) {
        if (bytes.size() - pos < 8) return false;
        value = 0;
        for (unsigned i = 0; i < 8; ++i)
            value |= std::uint64_t(static_cast<std::uint8_t>(bytes[pos++])) << (i * 8);
        return true;
    }
    static std::uint32_t checksum(std::string_view bytes) noexcept {
        std::uint32_t hash = 2166136261u;
        for (unsigned char byte : bytes) hash = (hash ^ byte) * 16777619u;
        return hash;
    }
    std::vector<MediaCalibrationProfile> _profiles;
};

} // namespace ayt::device
