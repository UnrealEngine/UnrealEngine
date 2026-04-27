// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "VEUVEigen.h"

namespace VEUV::Schedulers
{
	struct FAdam
	{
		void Init(int32 CoeffCount)
		{
			MomentA = Eigen::VectorXf::Zero(CoeffCount);
			MomentB = Eigen::VectorXf::Zero(CoeffCount);
		}

		Eigen::VectorXf Step(
			const Eigen::VectorXf& Gradient, 
			float LR,
			float Beta1 = 0.9f,
			float Beta2 = 0.999f)
		{
			Time += 1.0f;

			// Classical moment with variance (not really) moment
			MomentA = Beta1 * MomentA + (1.0f - Beta1) * Gradient;
			MomentB = Beta2 * MomentB.array() + (1.0f - Beta2) * Gradient.array().square();

			// Bias
			Eigen::VectorXf MAHat = MomentA / (1.0f - std::pow(Beta1, Time));
			Eigen::VectorXf MBHat = MomentB / (1.0f - std::pow(Beta2, Time));

			constexpr float Epsilon = 1e-8f;
			return LR * (MAHat.array() / (MBHat.array().sqrt() + Epsilon)).matrix();
		}

		Eigen::VectorXf MomentA;
		Eigen::VectorXf MomentB;
		float Time = 0.0f;
	};
}
