#include <opx/binary_io.hpp>

#include <sstream>

bool test_binary_io_header() {
    std::stringstream stream;
    opx::io::write_u16_le(stream, 1);
    return opx::io::read_u16_le(stream) == 1;
}

