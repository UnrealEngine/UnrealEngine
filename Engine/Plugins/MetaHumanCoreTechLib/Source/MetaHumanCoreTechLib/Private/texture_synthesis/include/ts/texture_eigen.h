// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/Math.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

class TextureEigen
{
public:
    static Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> reshape_square_cwh2hwc(Eigen::Ref<const Eigen::VectorXf> src, int rows, int cols);
    static Eigen::Map<const Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>> reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorXf> src, int rows, int cols);
    static Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> uint16_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint16_t>> in);
    static Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> uint16_to_fp_reshape_square_cwh2hwc(Eigen::Ref<const Eigen::VectorX<std::uint16_t>> in);
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
