#include <opx/import_control.hpp>

bool test_import_control_header() {
    const opx::ImportCancellationCallback keep_running = [] { return false; };
    opx::throw_if_import_cancelled(keep_running);
    return true;
}
