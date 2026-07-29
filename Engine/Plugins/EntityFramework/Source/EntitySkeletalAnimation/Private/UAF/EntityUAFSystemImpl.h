// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySkeletalAnimation.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "UAF/UAFAssetData.h"

#include "EntityUAFSystemImpl.generated.h"

// Skeleton-modifier implementation for a uaf_system played as a skeletal_animation. A UUAFSystem is itself a system,
// so the modifier stack runs it directly (via GetSystemAsset -> FUAFSystemFactoryAsset_System).
UCLASS()
class UEntityUAFSystemImpl : public UObject, public IEntitySkeletonModifierImplInterface
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual TNotNull<UClass*> GetModifierType() const override;
	virtual TNotNull<UStruct*> GetValueType() const override;
	virtual UClass* GetImplType() const override;
	virtual void OnRelevantWith(TInterfaceInstance<verse::modifier> InModifier, TNotNull<IEntityModifierRelevancyTarget*> InTarget) const override;
	virtual void OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const override;
	virtual void HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const override;
};
