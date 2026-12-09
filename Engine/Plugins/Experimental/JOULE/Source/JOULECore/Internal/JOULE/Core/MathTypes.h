// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <Eigen/Dense>
#include <Eigen/Sparse>

#include <vector>

namespace JOULE
{
	using Vec2     = Eigen::Vector2d;
	using Vec3     = Eigen::Vector3d;
	using VecX     = Eigen::VectorXd;
	using VecXi    = Eigen::VectorXi;
	using MatX     = Eigen::MatrixXd;
	using MatXi    = Eigen::MatrixXi;
	using Mat38    = Eigen::Matrix<double, 3, 8>;
	using Vec8 = Eigen::Matrix<double, 8, 1>;
	using Mat38Vec = std::vector<Mat38, Eigen::aligned_allocator<Mat38>>;
	using SpMat    = Eigen::SparseMatrix<double>;
	using Trip     = Eigen::Triplet<double>;
}
