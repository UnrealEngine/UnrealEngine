// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UfbxParser.h"

namespace UE::Interchange
{
	struct FAnimationPayloadQuery;
	struct FAnimationPayloadData;
}

struct FInterchangeCurve;

namespace UE::Interchange::Private
{
	struct FSkeletalAnimationPayloadContext;
	class FUfbxScene;

	class FUfbxAnimation
	{
	public:
		static void FetchSkinnedAnimation(const UE::Interchange::FAnimationPayloadQuery& PayloadQuery, const FSkeletalAnimationPayloadContext& SkeletalAnimationPayload, FAnimationPayloadData& PayloadData);
		static bool FetchMorphTargetAnimation(const FUfbxParser& Parser, const FMorphAnimationPayloadContext& Animation, TArray<FInterchangeCurve>& OutCurves);
		static bool FetchRigidAnimation(const FUfbxParser& Parser, const FRigidAnimationPayloadContext& Animation, TArray<FInterchangeCurve>& OutCurves);

		static void AddAnimation(FUfbxParser& Parser, FUfbxScene& Scene, UInterchangeBaseNodeContainer& NodeContainer, const TMap<ufbx_blend_shape*, ufbx_mesh*> MeshPerBlendShape);
	};
}
