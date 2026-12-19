#pragma once

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

namespace opx::detail {

inline std::optional<std::uint64_t> import_available_temp_storage_bytes(
    const std::filesystem::path& path) noexcept {
    if (const char* override_value =
            std::getenv("OPX_IMPORT_AVAILABLE_TEMP_BYTES")) {
        std::uint64_t parsed = 0;
        const char* end = override_value;
        while (*end != '\0') {
            ++end;
        }
        const auto result = std::from_chars(override_value, end, parsed);
        if (result.ec == std::errc{} && result.ptr == end) {
            return parsed;
        }
    }

    std::error_code error;
    const std::filesystem::space_info space =
        std::filesystem::space(path, error);
    if (error) {
        return std::nullopt;
    }
    return space.available;
}

inline std::optional<std::string> import_temp_storage_guard_error(
    const std::filesystem::path& path,
    std::uint64_t required_bytes,
    std::uint64_t& available_bytes) {
    const std::optional<std::uint64_t> available =
        import_available_temp_storage_bytes(path);
    if (!available) {
        available_bytes = 0;
        return std::nullopt;
    }
    available_bytes = *available;
    if (required_bytes == 0 || required_bytes <= *available) {
        return std::nullopt;
    }
    return "Estimated temporary staging storage " +
           std::to_string(required_bytes) + " bytes exceeds " +
           std::to_string(*available) + " available bytes in " +
           path.string() + ". Choose a larger --temp-dir.";
}

} // namespace opx::detail
