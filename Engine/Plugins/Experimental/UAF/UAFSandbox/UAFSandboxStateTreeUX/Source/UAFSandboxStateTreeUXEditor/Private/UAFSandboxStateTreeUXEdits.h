// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "StateTreeTypes.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Function.h"
#include "UAFSandboxStateTreeUXLibrary.h"
#include "UAFSandboxStateTreeUXModel.h"

class FStateTreeViewModel;
class SWidget;
class UEnum;
class UScriptStruct;
struct FAssetData;
class UStateTreeState;

/**
 * Every edit the UX tabs make. Each is one undo step, and each goes through the view model or through the
 * same pre/post-edit notifications the Details panel uses, so the stock State Tree views stay in step.
 */
namespace UE::UAF::StateTreeUX::Edits
{
	/** Adds a transition owned by Owner. New transitions trigger On Tick: UAF tasks never complete, so On State Completed would never fire. */
	/** Adds an On Tick transition and returns its ID. */
	FGuid AddTransition(FStateTreeViewModel& ViewModel, UStateTreeState& Owner, const UStateTreeState* Target);

	void RemoveTransition(FStateTreeViewModel& ViewModel, UStateTreeState& Owner, const FGuid& TransitionID);

	/** Points an existing transition at another state. */
	void RetargetTransition(UStateTreeState& Owner, const FGuid& TransitionID, const UStateTreeState& NewTarget);

	/**
	 * Moves a transition before or after another one in the owner's list. List order only decides between
	 * transitions of the same priority, so a move across priorities is refused.
	 * @return false when the move was refused.
	 */
	bool MoveTransition(UStateTreeState& Owner, const FGuid& TransitionID, const FGuid& AnchorTransitionID, bool bAfterAnchor);

	void AddEnterCondition(UStateTreeState& State, const UScriptStruct& ConditionStruct);

	/** Adds a task and, when the task offers a phase choice, puts it in the given phase. */
	void AddTask(UStateTreeState& State, const UScriptStruct& TaskStruct, ETaskPhase Phase);

	/** Deletes an enter condition, task or transition condition by ID. */
	void DeleteNode(FStateTreeViewModel& ViewModel, UStateTreeState& State, const FGuid& NodeID);

	void AddTransitionCondition(UStateTreeState& Owner, const FGuid& TransitionID, const UScriptStruct& ConditionStruct);

	/**
	 * Moves a condition or task before or after another one in the same list. Order is evaluation order for
	 * conditions and run order for tasks. NewPhase also moves a task into the anchor's phase in the same step.
	 * @return false when the two are not in the same list.
	 */
	bool MoveNode(UStateTreeState& State, const FGuid& NodeID, const FGuid& AnchorNodeID, bool bAfterAnchor, TOptional<ETaskPhase> NewPhase = {});

	/** Moves a modifier of the state's animation task. Index 0 wraps the base pose first. */
	bool MoveModifier(UStateTreeState& State, int32 FromIndex, int32 ToIndex);

	/** Moves a task to another phase box by changing its call frequency. Tasks with no phase choice cannot move. */
	bool SetTaskPhase(UStateTreeState& State, const FGuid& NodeID, ETaskPhase Phase);

	/** Whether the task offers a phase choice at all. */
	bool CanChangeTaskPhase(const FStateTreeEditorNode& Node);

	/** Flips an enter condition between "must be true" and "must be false", where the condition has that switch. */
	bool ToggleConditionInverted(UStateTreeState& State, const FGuid& NodeID);
	bool CanInvertCondition(const FStateTreeEditorNode& Node);

	void AddModifier(UStateTreeState& State, const UScriptStruct& ModifierStruct);
	void RemoveModifier(UStateTreeState& State, int32 ModifierIndex);

	void RenameState(FStateTreeViewModel& ViewModel, UStateTreeState& State, const FText& NewName);

	/** A small field at the pointer to rename a state that has no name field of its own on screen (F2). */
	void ShowRenamePopup(const TSharedRef<SWidget>& Parent, FStateTreeViewModel& ViewModel, UStateTreeState& State);

	/** The state picker at the pointer; picking adds an On Tick transition from Owner (T). */
	void OpenNewTransitionPicker(const TSharedRef<SWidget>& Parent, FStateTreeViewModel& ViewModel, UStateTreeState& Owner, bool bFromKey = false);

	/**
	 * Makes a state a State or a Group. Unreal clears a state's tasks when it becomes a Group, so the number cleared
	 * is returned for the caller to mention. Returns INDEX_NONE when nothing changed.
	 */
	int32 SetStateType(UStateTreeState& State, EStateTreeStateType NewType);

	/** Adds a condition that calls a UAF function returning bool. An invalid TransitionID adds an enter condition. */
	bool AddFunctionCondition(UStateTreeState& State, const FGuid& TransitionID, const Library::FFunctionEntry& Function);

	/** Adds the UAF compare condition that fits the variable's type, testing that variable. */
	bool AddVariableCondition(UStateTreeState& State, const FGuid& TransitionID, const Library::FVariableEntry& Variable);

	bool AddFunctionTask(UStateTreeState& State, const Library::FFunctionEntry& Function, ETaskPhase Phase);
	bool AddSetVariableTask(UStateTreeState& State, const Library::FVariableEntry& Variable, ETaskPhase Phase);

	enum class ECompareKind : uint8
	{
		Bool,
		Float,
		Integer,
		Enum,
	};

	/** What a UAF compare condition tests, for its row: the variable, how it compares, and against what. */
	struct FCompareInfo
	{
		ECompareKind Kind = ECompareKind::Bool;
		FName VariableName;
		UE::StateTree::EComparisonOperator Operator = UE::StateTree::EComparisonOperator::Equal;
		double Number = 0.0;
		UEnum* Enum = nullptr;
	};

	/** Unset when the node is not a UAF compare condition. */
	TOptional<FCompareInfo> GetCompareInfo(const FStateTreeEditorNode& Node);
	bool SetCompareOperator(UStateTreeState& State, const FGuid& NodeID, UE::StateTree::EComparisonOperator Operator);

	/** Sets the compare value; integers and enum entries are rounded from Value. */
	bool SetCompareValue(UStateTreeState& State, const FGuid& NodeID, double Value);

	/** What a Set Variable task writes, for its row. */
	struct FSetValueInfo
	{
		FName VariableName;
		EPropertyBagPropertyType ValueType = EPropertyBagPropertyType::None;
		double Number = 0.0;
		UEnum* Enum = nullptr;
	};

	/** Unset when the node is not a Set Variable task. */
	TOptional<FSetValueInfo> GetSetValueInfo(const FStateTreeEditorNode& Node);

	/** Sets a bool, number or enum value; bools take 0 / 1. */
	bool SetSetVariableValue(UStateTreeState& State, const FGuid& NodeID, double Value);

	/** Whether the asset can be the pose a UAF animation task plays. */
	bool CanUseAsAnimationAsset(const FAssetData& AssetData);
	TArray<UClass*> GetAnimationAssetClasses();

	/** Points the state's animation task at Asset, adding the task when the state has none. */
	bool SetAnimationAsset(UStateTreeState& State, UObject& Asset);
	void ClearAnimationAsset(UStateTreeState& State);

	enum class ENodePickerKind : uint8
	{
		EnterCondition,
		Task,
		Modifier,
	};

	/** The node types the tree's schema allows, sorted by category then name, in menu order. */
	TArray<const UScriptStruct*> GetPickableNodeStructs(const FStateTreeViewModel& ViewModel, ENodePickerKind Kind);

	/** A "Choose" menu of the node types the tree's schema allows, grouped by category. */
	TSharedRef<SWidget> MakeNodePickerMenu(const FStateTreeViewModel& ViewModel, ENodePickerKind Kind, TFunction<void(const UScriptStruct&)> OnPicked);

	/** A menu of states to pick for one end of a new transition. Includes "None" when bIncludeNone. */
	TSharedRef<SWidget> MakeStatePickerMenu(const FStateTreeViewModel& ViewModel, const FText& Heading, bool bIncludeNone, TFunction<void(UStateTreeState*)> OnPicked);
}
