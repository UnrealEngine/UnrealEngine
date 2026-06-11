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
	virtual FTopLevelAssetPath GetStackType() const override;
	virtual void OnEasingModifierAdded(TNonNullPtr<verse::modifier_stack> InModifierStack, TInterfaceInstance<verse::cancelable> InCancelable, TNonNullPtr<verse::easing_modifier> InModifier) const override;
	virtual void OnEasingModifierRemoved(TNonNullPtr<verse::modifier_stack> InModifierStack, TNonNullPtr<verse::easing_modifier> InModifier) const override;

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

