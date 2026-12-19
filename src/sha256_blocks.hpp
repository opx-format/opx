#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace opx::detail {
// Internal state words; these functions do not serialize native objects.
bool sha256_x86_features(std::uint32_t leaf1_ecx, std::uint32_t leaf7_ebx) noexcept;
bool sha256_x86_compiled() noexcept;
std::string_view sha256_backend_name() noexcept;
void sha256_portable_blocks(std::uint32_t* state, const std::uint8_t* input, std::size_t blocks) noexcept;
void sha256_compress_blocks(std::uint32_t* state, const std::uint8_t* input, std::size_t blocks) noexcept;
}
