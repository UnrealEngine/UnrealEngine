// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterfaceInstance.h"
#include "Mass/Processor.h"
#include "UAF/UAFAssetData.h"
#include "IEntityModifierImplInterface.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "EntitySkeletonEasingModifierImpl.generated.h"

namespace verse
{
	class modifier;
}

// Implementation for easing_modifier(skeleton)
UCLASS()
class UEntitySkeletonEasingModifierImpl : public UObject, public IEntitySkeletonModifierImplInterface
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual TNotNull<UClass*> GetModifierType() const override;
	virtual TNotNull<UStruct*> GetValueType() const override;
	virtual void OnRelevantWith(TInterfaceInstance<verse::modifier> InModifier, TNotNull<IEntityModifierRelevancyTarget*> InTarget) const override;
	virtual void OnAttachInput(TInterfaceInstance<verse::modifier> InModifier, FUAFWeakSystemReference InPrerequisiteSystem) const override;
	virtual void OnDetachInput(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const override;
};

