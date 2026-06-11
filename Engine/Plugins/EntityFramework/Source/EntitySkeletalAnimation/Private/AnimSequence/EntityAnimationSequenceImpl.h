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
	virtual void OnSkeletonModifierBindToWorld(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnSkeletonModifierUnbindFromWorld(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnSkeletonModifierAdded(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const override;
	virtual void OnSkeletonModifierRemoved(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const override;
	virtual UE::UAF::FWeakAnimGraphReference GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual TOptional<double> GetLifetime(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const override;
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
