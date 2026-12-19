#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace opx {
class RangeReader;
using Sha256Digest = std::array<std::uint8_t, 32>;

// Portable content hashing, not a signature, authentication or IntegrityBlock
// extension. checksum() snapshots the state and does not consume the hasher.
class Sha256 {
public:
    void update(std::span<const std::uint8_t> bytes);
    [[nodiscard]] Sha256Digest checksum() const noexcept;
    [[nodiscard]] std::uint64_t byte_count() const noexcept { return bytes_; }
private:
    std::array<std::uint32_t, 8> state_{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
    std::array<std::uint8_t, 64> tail_{};
    std::uint64_t bytes_ = 0;
    std::uint32_t tail_size_ = 0;
    void block(const std::uint8_t* bytes) noexcept;
};

[[nodiscard]] std::string sha256_hex(const Sha256Digest& digest);
}
