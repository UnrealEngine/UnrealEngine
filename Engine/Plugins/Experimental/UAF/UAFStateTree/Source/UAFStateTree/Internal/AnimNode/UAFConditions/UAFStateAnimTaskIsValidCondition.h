// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "AnimNode/UAFConditions/UAFVariableConditionBase.h"

#include "UAFStateAnimTaskIsValidCondition.generated.h"

namespace UE::UAF::StateTree
{

/**
 * Enter condition: passes when every UAF anim task of the state it is on would play something.
 * A node that can decide ahead of time (a chooser player, see IUAFAnimNodeDescPrimeInstance) is primed here, and the task
 * consumes what it primed when the state is entered in the same update, so entering the state does not decide again.
 *
 * Use it as the last enter condition of the state (warned at compile time), so a state the other conditions refuse is not primed.
 * The decision is made while the state is considered for selection, before anything the transition enters has run, so its
 * inputs must already be set.
 * A Chooser Player with no table counts as having nothing to play and refuses the state.
 */
USTRUCT(MinimalAPI, DisplayName = "UAF State Anim Task Is Valid", meta = (Category = "Animation"))
struct FUAFStateAnimTaskIsValidCondition : public FUAFVariableConditionBase
{
	GENERATED_BODY()

	FUAFStateAnimTaskIsValidCondition() = default;

	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;

#if WITH_EDITOR
	virtual FText GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView,
		const IStateTreeBindingLookup& BindingLookup,
		EStateTreeNodeFormatting Formatting = EStateTreeNodeFormatting::Text) const override;
#endif

	// What to answer when the state has no enabled UAF anim task. A UAF Graph task playing a graph asset counts as one that would play.
	UPROPERTY(EditAnywhere, Category = Default)
	bool bPassWithoutAnimTask = true;
};

} // namespace UE::UAF::StateTree
