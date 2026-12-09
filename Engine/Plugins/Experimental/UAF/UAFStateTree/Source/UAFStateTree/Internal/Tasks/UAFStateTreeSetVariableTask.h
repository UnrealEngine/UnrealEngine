// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AnimNextStateTreeTypes.h"
#include "StateTreeLinker.h"
#include "StructUtils/PropertyBag.h"
#include "UAFStateTreeContext.h"
#include "Variables/AnimNextVariableReference.h"

#include "UAFStateTreeSetVariableTask.generated.h"

class FProperty;
struct FAnimNextParamType;
struct FStateTreeExecutionContext;
struct FStateTreeTransitionResult;

/** Instance data for FUAFStateTreeSetVariableTask. */
USTRUCT()
struct FUAFStateTreeSetVariableTaskInstanceData
{
	GENERATED_BODY()

	/** Which UAF variable to write. */
	UPROPERTY(EditAnywhere, Category = Variable)
	FAnimNextVariableReference Variable;

	/** Value to write. Automatically reshaped to match Variable's type when Variable changes. */
	UPROPERTY(EditAnywhere, Category = Variable, Meta = (FixedLayout, ShowOnlyInnerProperties))
	FInstancedPropertyBag Value;

	/** Returns the single property of Value, or null when Value isn't set up. */
	const FPropertyBagPropertyDesc* GetValueDesc() const
	{
		const UPropertyBag* BagStruct = Value.GetPropertyBagStruct();
		return BagStruct && BagStruct->GetPropertyDescs().Num() == 1 ? &BagStruct->GetPropertyDescs()[0] : nullptr;
	}
};

/**
 * StateTree task that writes a single UAF shared variable.
 * Stack multiple instances of this task in one state to write multiple variables independently.
 */
USTRUCT(MinimalAPI, DisplayName = "UAF Set Variable")
struct FUAFStateTreeSetVariableTask : public FAnimNextStateTreeTaskBase
{
	GENERATED_BODY()

	using FInstanceDataType = FUAFStateTreeSetVariableTaskInstanceData;

public:

	//~ Begin FStateTreeTaskBase Interface
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void StateCompleted(FStateTreeExecutionContext& Context, const EStateTreeRunStatus CompletionStatus, const FStateTreeActiveStates& CompletedActiveStates) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;
	//~ End FStateTreeTaskBase Interface

	//~ Begin FStateTreeNodeBase Interface
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
#if WITH_EDITOR
	virtual EDataValidationResult Compile(UE::StateTree::ICompileNodeContext& CompileContext) override;
	virtual void PostEditInstanceDataChangeChainProperty(const FPropertyChangedChainEvent& PropertyChangedEvent, FStateTreeDataView InstanceDataView) override;
#endif
	//~ End FStateTreeNodeBase Interface

#if WITH_EDITOR
	// What UpdateValueToVariable does with the old value when the value changes shape.
	enum class EValueUpdate : uint8
	{
		// Converts the old value, for a renamed or retyped variable, or for a variable that replaces the old one in every reference through Find and Replace.
		ConvertValue,
		// Discards the old value, for a different variable.
		ResetValue,
	};

	/**
	 * Fits InstanceData's value to its variable.
	 * The value takes the variable's name and VariableType, because a value set up for an older type fails every write that can't convert it.
	 * A variable counts as the same variable when its name and type match, whichever asset provides it, so the value is kept.
	 * A class, soft class or soft object value whose old base class isn't a child of the new one starts from the default.
	 * Leaves the value unchanged when VariableType is invalid, because the asset compile reports a variable it can't find.
	 * MetaDataSource is the variable's property, and only its editor metadata is used.
	 * When it is set, its metadata replaces the value's, even when the value already fits.
	 * OwnerToModify, when set, is modified before the value changes, so the change joins the open transaction and dirties its package.
	 * UAnimNextStateTree_EditorData::OnPreCompileAsset calls this with the variable's editor type, and editing, renaming or replacing the variable calls it too.
	 * @return True if the value changed.
	 */
	static UAFSTATETREE_API bool UpdateValueToVariable(FInstanceDataType& InstanceData, const FAnimNextParamType& VariableType, EValueUpdate ValueUpdate,
		const FProperty* MetaDataSource, UObject* OwnerToModify = nullptr);
#endif

public:

	UPROPERTY(EditAnywhere, Category = "Call Function")
	EStateTreeFunctionCallFrequency CallFunctionFrequency = EStateTreeFunctionCallFrequency::OnEnter;

public:

	TStateTreeExternalDataHandle<FUAFStateTreeContext> ContextHandle;

protected:

	/** Internal impl to call some RigVM function */
	EStateTreeRunStatus SetVariable(FStateTreeExecutionContext& Context) const;
};
