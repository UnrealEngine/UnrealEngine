// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EntitySkeletalAnimation.h"
#include "UAFGraphFactoryAsset_SkeletonModifier.h"

#include "EntitySkeletalAnimationBase.generated.h"

USTRUCT(DisplayName="skeletal_animation_base", meta=(Hidden))
struct FUAFGraphFactoryAsset_EntitySkeletalAnimationBase : public FUAFGraphFactoryAsset_SkeletonModifier
{
	GENERATED_BODY()

	FUAFGraphFactoryAsset_EntitySkeletalAnimationBase() = default;
	FUAFGraphFactoryAsset_EntitySkeletalAnimationBase(TNonNullPtr<verse::skeletal_animation> InSkeletalAnimation) 
		: FUAFGraphFactoryAsset_SkeletonModifier(InSkeletalAnimation.Get()) 
	{}

	TNonNullPtr<const verse::skeletal_animation> GetSkeletalAnimation() const
	{
		return CastChecked<verse::skeletal_animation>(ModifierObject.Get());
	}

	// FUAFAssetData interface
	virtual bool CompareAsset(const TConstStructView<FUAFAssetData>& Other) const override;
	virtual uint32 GetAssetTypeHash() const override;
};