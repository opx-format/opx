#include <opx/web_api.hpp>

#include <string>

bool test_web_api_header() {
    opx::WebApiOptions options;
    options.pretty_print = false;
    return opx::json_escape("\"OPX\"\n") == "\\\"OPX\\\"\\n" &&
           options.include_block_offsets &&
           options.include_uuids;
}
