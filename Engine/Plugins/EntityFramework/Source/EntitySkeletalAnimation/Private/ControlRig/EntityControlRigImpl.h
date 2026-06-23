// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRigAssetReference.h"
#include "EntitySkeletalAnimation.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "UAF/UAFAssetData.h"
#include "AnimSequence/EntityAnimationSequenceImpl.h"

#include "EntityControlRigImpl.generated.h"

UCLASS(Abstract)
class UEntityControlRigBaseImpl : public UObject, public IEntitySkeletonModifierImplInterface
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual FTopLevelAssetPath GetClassKeyType() const override PURE_VIRTUAL(UEntityControlRigBaseImpl::GetClassKeyType, return FTopLevelAssetPath(); );
	virtual void OnSkeletonModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnSkeletonModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, const FUAFWeakSystemReference& InSystem) const override;
	virtual UE::UAF::FWeakAnimGraphReference GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const override;
	virtual void HandlePlay(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void HandlePause(TInterfaceInstance<verse::modifier> InModifier) const override;
};

UCLASS()
class UEntityControlRigBlueprintImpl : public UEntityControlRigBaseImpl
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual FTopLevelAssetPath GetClassKeyType() const override;
};

UCLASS()
class UEntityControlRigRuntimeAssetImpl : public UEntityControlRigBaseImpl
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual FTopLevelAssetPath GetClassKeyType() const override;
};

USTRUCT(meta = (Hidden))
struct FUAFGraphFactoryAsset_EntityControlRig : public FUAFGraphFactoryAsset_EntitySkeletalAnimationBase
{
	GENERATED_BODY()

	FUAFGraphFactoryAsset_EntityControlRig() = default;
	FUAFGraphFactoryAsset_EntityControlRig(TNonNullPtr<verse::skeletal_animation> InSkeletalAnimation)
		: FUAFGraphFactoryAsset_EntitySkeletalAnimationBase(InSkeletalAnimation)
	{
	}
};