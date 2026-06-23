// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySkeletalAnimation.h"
#include "EntitySkeletalAnimationBase.h"
#include "UAFGraphFactoryAsset_SkeletonModifier.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "EntityAnimationSequenceImpl.generated.h"

UCLASS()
class UEntityAnimationSequenceImpl : public UObject, public IEntitySkeletonModifierImplInterface
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual FTopLevelAssetPath GetClassKeyType() const override;
	virtual void OnSkeletonModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnSkeletonModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, const FUAFWeakSystemReference& InSystem) const override;
	virtual UE::UAF::FWeakAnimGraphReference GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const override;
	virtual void HandlePlay(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void HandlePause(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void HandleSetCurrentTime(TInterfaceInstance<verse::modifier> InModifier, double InCurrentTime) const override;
};

USTRUCT(DisplayName="skeletal_animation", meta=(Hidden))
struct FUAFGraphFactoryAsset_EntityAnimSequence : public FUAFGraphFactoryAsset_EntitySkeletalAnimationBase
{
	GENERATED_BODY()

	FUAFGraphFactoryAsset_EntityAnimSequence() = default;
	FUAFGraphFactoryAsset_EntityAnimSequence(TNonNullPtr<verse::skeletal_animation> InSkeletalAnimation) 
		: FUAFGraphFactoryAsset_EntitySkeletalAnimationBase(InSkeletalAnimation.Get()) 
	{}
};
