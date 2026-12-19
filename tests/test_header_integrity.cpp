#include <opx/integrity.hpp>

bool test_integrity_header() {
    opx::IntegrityBlock block;
    opx::IntegrityEntry entry;
    entry.algorithm = opx::IntegrityAlgorithm::CRC32;
    block.entries.push_back(entry);
    return opx::integrity_algorithm_value(entry.algorithm) == 1 &&
           opx::is_known_integrity_algorithm(1) &&
           opx::integrity_algorithm_name(opx::IntegrityAlgorithm::None) ==
               "None";
}
