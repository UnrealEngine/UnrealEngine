// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Guid.h"

enum class EPropertyBagPropertyType : uint8;

class FEnumProperty;
class FProperty;
class FStateTreeViewModel;
class UStruct;
class UObject;
class UStateTreeState;
struct FStateTreeEditorNode;
struct FStateTreeTransition;

/**
 * Read-only answers to the questions the design asks of a state ("what type does it draw as?",
 * "which phase does this task run in?"), derived from the real UStateTreeState data.
 */
namespace UE::UAF::StateTreeUX
{
	/** How a state is drawn. Any state with children draws as a Group, whatever its Unreal type, and so does an empty Group. */
	enum class EStateKind : uint8
	{
		Root,
		Group,
		State,
	};

	EStateKind GetStateKind(const UStateTreeState& State);
	FText GetKindLabel(EStateKind Kind);

	/** Vivid type hue, used for chips, stripes and Group fills. */
	FLinearColor GetKindColor(EStateKind Kind);

	/** Muted type hue, used for header bands. */
	FLinearColor GetKindBarColor(EStateKind Kind);

	/** Glyph drawn beside the name: a hook arrow for anything that holds children, an arrow for a State. */
	/** The design's icon for a kind: "state", or "group" for anything that holds children (Root included). */
	FName GetKindIconName(EStateKind Kind);

	FText GetKindGlyph(EStateKind Kind);

	/** "Root / On Ground States / Idle States". */
	FText GetStatePath(const UStateTreeState& State);

	/** Ancestors, outermost first. The Root is included only when bIncludeRoot is set. */
	TArray<UStateTreeState*> GetAncestors(const UStateTreeState& State, bool bIncludeRoot);

	struct FAnimationTaskInfo
	{
		const FStateTreeEditorNode* Node = nullptr;
		UObject* Asset = nullptr;
		TArray<FText> ModifierNames;
	};

	/** Finds the task that plays a pose: any task holding a UAF anim node description. */
	bool FindAnimationTask(const UStateTreeState& State, FAnimationTaskInfo& OutInfo);

	/** Nearest ancestor that plays a pose, so a nested state can say who does. */
	const UStateTreeState* FindAnimationOwner(const UStateTreeState& State);

	/**
	 * Box a logical task is drawn in. UAF function and Set Variable tasks pick their phase with
	 * CallFunctionFrequency; every other task runs in all phases.
	 */
	enum class ETaskPhase : uint8
	{
		OnEnter,
		OnUpdate,
		OnCompleted,
		OnExit,
		EveryPhase,
	};

	FText GetPhaseLabel(ETaskPhase Phase);

	/** The task's CallFunctionFrequency field, or null when the task has no phase choice. */
	const FEnumProperty* FindCallFrequencyProperty(const UStruct* NodeStruct);

	/** A condition's "must be false" switch: a bInvert flag or a UAF Equal / Not Equal operator. Null when it has neither. */
	const FProperty* FindInvertProperty(const UStruct* Struct);
	bool GetInvertValue(const FProperty& InvertProperty, const void* Container);
	void SetInvertValue(const FProperty& InvertProperty, void* Container, bool bInverted);

	struct FLogicalTask
	{
		const FStateTreeEditorNode* Node = nullptr;
		ETaskPhase Phase = ETaskPhase::EveryPhase;
	};

	/** The state's tasks without its animation task, in authored order. */
	TArray<FLogicalTask> GetLogicalTasks(const UStateTreeState& State);

	/** The conditions list holding the node (enter conditions, or one transition's), or null. */
	const TArray<FStateTreeEditorNode>* FindConditionList(const UStateTreeState& State, const FGuid& NodeID);

	/** The list a new drop at the end of a conditions box goes after: the state's enter conditions, or the transition's. */
	const TArray<FStateTreeEditorNode>* GetConditionList(const UStateTreeState& State, const FGuid& TransitionID);

	/** Where a node now sits, one-based, among the rows it is listed with (a task among its phase's tasks). False when not found. */
	bool GetNodeOrder(const UStateTreeState& State, const FGuid& NodeID, int32& OutOrdinal, int32& OutCount);

	/** "Now runs 2 of 3 in On Enter" / "now evaluated 1 of 2" after a reorder. */
	void ShowReorderToast(const UStateTreeState& State, const FGuid& NodeID, const FText& Label);

	/** Counts for the "Logic Passed To Children" / "Logic Inherited From Parents" strip. */
	struct FPropagationCounts
	{
		int32 OnEnter = 0;
		int32 OnUpdate = 0;
		int32 OnExit = 0;
		FText OnEnterTip;
		FText OnUpdateTip;
		FText OnExitTip;
	};

	/**
	 * Counts the whole ancestor chain, Root included. A state that holds children adds its own tasks;
	 * a leaf counts only what is above it. Every-phase tasks count in each phase, because they run in each.
	 */
	FPropagationCounts GetPropagationCounts(const FStateTreeViewModel& ViewModel, const UStateTreeState& State);

	enum class EConditionKind : uint8
	{
		Variable,
		Function,
		BranchWindow,
	};

	EConditionKind GetConditionKind(const FStateTreeEditorNode& Node);

	/** "LINKED", "LINKED ASSET" or "SUBTREE" for those Unreal state types, "DISABLED" for a disabled state; empty otherwise. */
	FText GetStateTypeTag(const UStateTreeState& State);

	/** How strongly a state or transition draws: disabled ones are dimmed in every view. */
	constexpr float DisabledOpacity = 0.45f;

	/** What opening or browsing to an asset should reach: the Blueprint behind a generated class, else the object itself. */
	UObject* GetOpenableAsset(UObject* Asset);

	/** The design's colour for a variable type, as the Variables panel shows it. */
	FLinearColor GetValueTypeColor(EPropertyBagPropertyType ValueType);
	FLinearColor GetConditionKindColor(EConditionKind Kind);

	/** True when the condition passes on false ("Must be false"). */
	bool IsConditionInverted(const FStateTreeEditorNode& Node);

	struct FOutTransition
	{
		FGuid TransitionID;
		const FStateTreeTransition* Transition = nullptr;

		/** 1-based place in evaluation order: higher priority first, then list order. */
		int32 PriorityNumber = 0;
	};

	/** The state's transitions in the order Unreal evaluates them. */
	TArray<FOutTransition> GetOutTransitionsInEvaluationOrder(const UStateTreeState& State);

	/** What the far end of a transition reads as when it is not a state: "- no target -", "Succeeded", "Next State"... */
	FText GetTransitionTargetLabel(const FStateTreeTransition& Transition);

	FText GetNodeText(const FStateTreeViewModel& ViewModel, const FStateTreeEditorNode& Node);

	/** One-character text from a code point, so arrows and carets stay out of the ASCII-only source. */
	FText MakeGlyph(uint32 CodePoint);
}
