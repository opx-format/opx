#include <opx/uncertainty.hpp>

bool test_uncertainty_header() {
    opx::QualityBlock block;
    opx::QualityRecord record;
    record.target_kind = opx::QualityTargetKind::Dataset;
    record.covariance_type = opx::CovarianceType::Scalar;
    record.values = {1.0};
    block.records.push_back(record);

    return opx::quality_target_kind_value(record.target_kind) == 6 &&
           opx::covariance_value_count(opx::CovarianceType::Matrix3x3) == 9 &&
           opx::covariance_type_name(opx::CovarianceType::Scalar) ==
               "Scalar";
}

