// Copyright Epic Games, Inc. All Rights Reserved.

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
	using Mat3     = Eigen::Matrix3d;
	using Mat38    = Eigen::Matrix<double, 3, 8>;
	using Vec8 = Eigen::Matrix<double, 8, 1>;
	using Mat38Vec = std::vector<Mat38, Eigen::aligned_allocator<Mat38>>;
	using SpMat    = Eigen::SparseMatrix<double>;
	using Trip     = Eigen::Triplet<double>;

	inline Mat3 Skew(const Vec3& V)
	{
		Mat3 S;
		S << 0, -V.z(), V.y(),
			V.z(), 0, -V.x(),
			-V.y(), V.x(), 0;
		return S;
	}
}
