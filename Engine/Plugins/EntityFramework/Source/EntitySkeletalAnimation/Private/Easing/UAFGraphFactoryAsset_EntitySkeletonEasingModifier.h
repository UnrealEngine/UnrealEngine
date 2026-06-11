// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityEasingModifier.h"
#include "UAFGraphFactoryAsset_SkeletonModifier.h"
#include "UAFGraphFactoryAsset_EntitySkeletonEasingModifier.generated.h"

// UAF 'factory asset' for easing_modifier(skeleton) implementation
USTRUCT(DisplayName="easing_modifier(skeleton)", meta=(Hidden))
struct FUAFGraphFactoryAsset_EntitySkeletonEasingModifier : public FUAFGraphFactoryAsset_SkeletonModifier
{
	GENERATED_BODY()

	FUAFGraphFactoryAsset_EntitySkeletonEasingModifier() = default;
	explicit FUAFGraphFactoryAsset_EntitySkeletonEasingModifier(TNonNullPtr<verse::easing_modifier> InModifier)
		: FUAFGraphFactoryAsset_SkeletonModifier(InModifier.Get())
	{}
};

