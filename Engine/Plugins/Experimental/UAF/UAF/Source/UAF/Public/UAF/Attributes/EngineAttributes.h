// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Animation/BuiltInAttributeTypes.h"

#include "EngineAttributes.generated.h"

// A bone transform is a special attribute type that allows for template specialization
USTRUCT(BlueprintType)
struct FBoneTransformAnimationAttribute : public FTransformAnimationAttribute
{
	GENERATED_BODY()
};

namespace UE::Anim
{
	template<>
	struct TAttributeTypeTraits<FBoneTransformAnimationAttribute> : public TAttributeTypeTraits<FTransformAnimationAttribute>
	{
		// Inherit the flags from FTransformAnimationAttribute
	};
}
