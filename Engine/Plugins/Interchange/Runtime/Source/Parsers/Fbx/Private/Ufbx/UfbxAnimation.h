// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::Interchange
{
	struct FAnimationPayloadQuery;
	struct FAnimationPayloadData;
}

namespace UE::Interchange::Private
{
	struct FSkeletalAnimationPayloadContext;

	class FUfbxAnimation
	{
	public:
		static void FetchSkinnedAnimation(const UE::Interchange::FAnimationPayloadQuery& PayloadQuery, const FSkeletalAnimationPayloadContext& SkeletalAnimationPayload, FAnimationPayloadData& PayloadData);
	};
}
