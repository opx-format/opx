#pragma once

#include <functional>
#include <stdexcept>

namespace opx {

using ImportCancellationCallback = std::function<bool()>;

class ImportCancelledError final : public std::runtime_error {
public:
    ImportCancelledError()
        : std::runtime_error("Point cloud import cancelled.") {}
};

inline void throw_if_import_cancelled(
    const ImportCancellationCallback& cancellation_requested) {
    if (cancellation_requested && cancellation_requested()) {
        throw ImportCancelledError();
    }
}

} // namespace opx
