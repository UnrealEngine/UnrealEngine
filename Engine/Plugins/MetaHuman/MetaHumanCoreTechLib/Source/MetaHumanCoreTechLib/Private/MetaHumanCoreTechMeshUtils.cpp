// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCoreTechMeshUtils.h"
#include <carbon/geometry/KdTree.h>

namespace UE::MetaHuman
{
	TArray<TPair<int32, float>> GetClosestUVIndices(const TArray<FVector2f>& InMeshUVs, const TArray<FVector2f>& InInputUVs)
	{
		TArray<TPair<int32, float>> CorrespondingIndices;

		const Eigen::Map<const Eigen::Matrix<float, 2, -1>> MeshUVsEigen((const float*)InMeshUVs.GetData(), 2, InMeshUVs.Num());
		const Eigen::Map<const Eigen::Matrix<float, 2, -1>> InputUVsEigen((const float*)InInputUVs.GetData(), 2, InInputUVs.Num());

		TITAN_NAMESPACE::KdTree<float, TITAN_NAMESPACE::NoCompatibility<float>, 2> MeshUVsKdTree(MeshUVsEigen.transpose());

		for (int Index = 0; Index < InputUVsEigen.cols(); ++Index)
		{
			Eigen::Vector2f InputUV = InputUVsEigen.col(Index).transpose();
			float Distance = TNumericLimits<float>::Max();
			std::pair<int64_t, float> Result = MeshUVsKdTree.getClosestPoint(InputUV, Distance);
			CorrespondingIndices.Emplace(static_cast<int32>(Result.first), Result.second);
		}
		return CorrespondingIndices;
	}
}
