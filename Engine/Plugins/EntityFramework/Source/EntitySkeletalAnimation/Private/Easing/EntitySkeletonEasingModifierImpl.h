// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterfaceInstance.h"
#include "UAFGraphFactoryAsset_SkeletonModifier.h"
#include "MassProcessor.h"
#include "UAF/UAFAssetData.h"
#include "EntityEasingModifier.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "EntitySkeletonEasingModifierImpl.generated.h"

struct FAnimNextGraphInstance;

namespace verse
{
	class modifier;
}

// Implementation for easing_modifier(skeleton)
UCLASS()
class UEntitySkeletonEasingModifierImpl : public UObject, public IEntityEasingModifierImplInterface, public IEntitySkeletonModifierImplInterface
{
	GENERATED_BODY()

	// IEntityEasingModifierImplInterface interface
	virtual FTopLevelAssetPath GetValueType() const override;
	virtual void OnEasingModifierDestroy(TNonNullPtr<verse::easing_modifier> InModifier) const override;
	virtual void CustomEvaluate(TNonNullPtr<verse::easing_modifier> InModifier, const FEntityModifierContext& InContext) const override;

	// IEntitySkeletonModifierImplInterface interface
	virtual FTopLevelAssetPath GetClassKeyType() const override;
	virtual void OnSkeletonModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnSkeletonModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, const FUAFWeakSystemReference& InSystem) const override;
	virtual UE::UAF::FWeakAnimGraphReference GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const override;
};

