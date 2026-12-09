// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	virtual TNotNull<UClass*> GetModifierType() const override;
	virtual TNotNull<UStruct*> GetValueType() const override;
	virtual UClass* GetImplType() const override PURE_VIRTUAL(UEntityControlRigBaseImpl::GetImplType, return nullptr; );
	virtual void OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const override;
	virtual void HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue, TNotNull<UObject*> InAsset) const override;
	virtual void HandlePlay(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void HandlePause(TInterfaceInstance<verse::modifier> InModifier) const override;
};

UCLASS()
class UEntityControlRigBlueprintImpl : public UEntityControlRigBaseImpl
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual UClass* GetImplType() const override;
};

UCLASS()
class UEntityControlRigRuntimeAssetImpl : public UEntityControlRigBaseImpl
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual UClass* GetImplType() const override;
};
