// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFSandboxStateTreeUXModel.h"

#include "Algo/StableSort.h"
#include "AnimNextStateTreeTypes.h"
#include "AnimNode/UAFConditions/UAFVariableConditionBase.h"
#include "StateTreeEditorNode.h"
#include "StateTreeState.h"
#include "StateTreeViewModel.h"
#include "StructUtils/PropertyBag.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "UAFSandboxStateTreeUXModel"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	const FUAFAnimNodeDescEx* FindAnimNodeDesc(const FStateTreeEditorNode& EditorNode)
	{
		const UScriptStruct* NodeStruct = EditorNode.Node.GetScriptStruct();
		const uint8* NodeMemory = EditorNode.Node.GetMemory();
		if (NodeStruct == nullptr || NodeMemory == nullptr)
		{
			return nullptr;
		}

		for (TFieldIterator<FStructProperty> It(NodeStruct); It; ++It)
		{
			if (It->Struct == FUAFAnimNodeDescEx::StaticStruct())
			{
				return It->ContainerPtrToValuePtr<FUAFAnimNodeDescEx>(NodeMemory);
			}
		}
		return nullptr;
	}

	bool FindCallFrequency(const FStateTreeEditorNode& EditorNode, EStateTreeFunctionCallFrequency& OutFrequency)
	{
		const FEnumProperty* FrequencyProperty = FindCallFrequencyProperty(EditorNode.Node.GetScriptStruct());
		const uint8* NodeMemory = EditorNode.Node.GetMemory();
		if (FrequencyProperty == nullptr || NodeMemory == nullptr)
		{
			return false;
		}

		const void* ValuePtr = FrequencyProperty->ContainerPtrToValuePtr<void>(NodeMemory);
		OutFrequency = static_cast<EStateTreeFunctionCallFrequency>(FrequencyProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(ValuePtr));
		return true;
	}

	ETaskPhase GetTaskPhase(const FStateTreeEditorNode& EditorNode)
	{
		EStateTreeFunctionCallFrequency Frequency;
		if (!FindCallFrequency(EditorNode, Frequency))
		{
			return ETaskPhase::EveryPhase;
		}

		switch (Frequency)
		{
		case EStateTreeFunctionCallFrequency::OnEnter:
			return ETaskPhase::OnEnter;
		case EStateTreeFunctionCallFrequency::OnTick:
			return ETaskPhase::OnUpdate;
		case EStateTreeFunctionCallFrequency::OnCompleted:
			return ETaskPhase::OnCompleted;
		case EStateTreeFunctionCallFrequency::OnExit:
			return ETaskPhase::OnExit;
		default:
			return ETaskPhase::EveryPhase;
		}
	}

	bool IsInvertedIn(const UStruct* Struct, const uint8* Memory)
	{
		const FProperty* InvertProperty = FindInvertProperty(Struct);
		return InvertProperty && Memory && GetInvertValue(*InvertProperty, Memory);
	}

	void AddTipLine(TArray<FText>& Lines, const FText& TaskText, const UStateTreeState& Owner, const UStateTreeState& Viewed)
	{
		const FText OwnerText = &Owner == &Viewed ? LOCTEXT("HereMark", "here") : FText::FromName(Owner.Name);
		Lines.Add(FText::Format(LOCTEXT("PropagationTipLine", "{0}. {1}  ({2})"), Lines.Num() + 1, TaskText, OwnerText));
	}

	FText MakePropagationTip(const FText& Heading, const TArray<FText>& Lines)
	{
		if (Lines.IsEmpty())
		{
			return FText::Format(LOCTEXT("PropagationTipEmpty", "{0}\nNothing applied."), Heading);
		}
		return FText::Format(LOCTEXT("PropagationTip", "{0} {1} applied:\n{2}"), Heading, Lines.Num(), FText::Join(FText::FromString(TEXT("\n")), Lines));
	}
}

// Found by reflection so any task that offers the UAF phase choice lands in the right box,
// not only the two task types that have it today
const FEnumProperty* FindCallFrequencyProperty(const UStruct* NodeStruct)
{
	if (NodeStruct == nullptr)
	{
		return nullptr;
	}

	const UEnum* FrequencyEnum = StaticEnum<EStateTreeFunctionCallFrequency>();
	for (TFieldIterator<FEnumProperty> It(NodeStruct); It; ++It)
	{
		if (It->GetEnum() == FrequencyEnum)
		{
			return *It;
		}
	}
	return nullptr;
}

const FProperty* FindInvertProperty(const UStruct* Struct)
{
	if (Struct == nullptr)
	{
		return nullptr;
	}

	if (const FBoolProperty* InvertProperty = FindFProperty<FBoolProperty>(Struct, "bInvert"))
	{
		return InvertProperty;
	}

	const UEnum* EqualityEnum = StaticEnum<UE::UAF::StateTree::EUAFEqualityOperator>();
	for (TFieldIterator<FEnumProperty> It(Struct); It; ++It)
	{
		if (It->GetEnum() == EqualityEnum)
		{
			return *It;
		}
	}
	return nullptr;
}

bool GetInvertValue(const FProperty& InvertProperty, const void* Container)
{
	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(&InvertProperty))
	{
		return BoolProperty->GetPropertyValue_InContainer(Container);
	}

	const FEnumProperty* EnumProperty = CastFieldChecked<FEnumProperty>(&InvertProperty);
	const int64 Value = EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(EnumProperty->ContainerPtrToValuePtr<void>(Container));
	return Value == static_cast<int64>(UE::UAF::StateTree::EUAFEqualityOperator::NotEqual);
}

void SetInvertValue(const FProperty& InvertProperty, void* Container, bool bInverted)
{
	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(&InvertProperty))
	{
		BoolProperty->SetPropertyValue_InContainer(Container, bInverted);
		return;
	}

	const FEnumProperty* EnumProperty = CastFieldChecked<FEnumProperty>(&InvertProperty);
	const UE::UAF::StateTree::EUAFEqualityOperator Operator = bInverted ? UE::UAF::StateTree::EUAFEqualityOperator::NotEqual : UE::UAF::StateTree::EUAFEqualityOperator::Equal;
	EnumProperty->GetUnderlyingProperty()->SetIntPropertyValue(EnumProperty->ContainerPtrToValuePtr<void>(Container), static_cast<int64>(Operator));
}

EStateKind GetStateKind(const UStateTreeState& State)
{
	if (State.Parent == nullptr)
	{
		return EStateKind::Root;
	}
	// An empty Group is still a Group: it was made to hold states, it just holds none yet
	return State.Children.IsEmpty() && State.Type != EStateTreeStateType::Group ? EStateKind::State : EStateKind::Group;
}

FText GetKindLabel(EStateKind Kind)
{
	switch (Kind)
	{
	case EStateKind::Root:
		return LOCTEXT("KindRoot", "Root");
	case EStateKind::Group:
		return LOCTEXT("KindGroup", "Group");
	default:
		return LOCTEXT("KindState", "State");
	}
}

FLinearColor GetKindColor(EStateKind Kind)
{
	switch (Kind)
	{
	case EStateKind::Root:
		return FStyle::Color("Root");
	case EStateKind::Group:
		return FStyle::Color("Group");
	default:
		return FStyle::Color("State");
	}
}

FLinearColor GetKindBarColor(EStateKind Kind)
{
	switch (Kind)
	{
	case EStateKind::Root:
		return FStyle::Color("RootBar");
	case EStateKind::Group:
		return FStyle::Color("GroupBar");
	default:
		return FStyle::Color("StateBar");
	}
}

FText GetKindGlyph(EStateKind Kind)
{
	// Right arrow for a State, down-right hook arrow for anything that holds children
	return MakeGlyph(Kind == EStateKind::State ? 0x2192 : 0x21B3);
}

FName GetKindIconName(EStateKind Kind)
{
	return Kind == EStateKind::State ? FName("state") : FName("group");
}

FText GetStatePath(const UStateTreeState& State)
{
	TArray<FText> Names;
	for (const UStateTreeState* Ancestor : GetAncestors(State, true))
	{
		Names.Add(FText::FromName(Ancestor->Name));
	}
	Names.Add(FText::FromName(State.Name));
	return FText::Join(FText::FromString(TEXT(" / ")), Names);
}

TArray<UStateTreeState*> GetAncestors(const UStateTreeState& State, bool bIncludeRoot)
{
	TArray<UStateTreeState*> Ancestors;
	for (UStateTreeState* Parent = State.Parent; Parent != nullptr; Parent = Parent->Parent)
	{
		if (bIncludeRoot || Parent->Parent != nullptr)
		{
			Ancestors.Insert(Parent, 0);
		}
	}
	return Ancestors;
}

bool FindAnimationTask(const UStateTreeState& State, FAnimationTaskInfo& OutInfo)
{
	auto TryNode = [&OutInfo](const FStateTreeEditorNode& EditorNode)
	{
		const FUAFAnimNodeDescEx* AnimNode = Private::FindAnimNodeDesc(EditorNode);
		if (AnimNode == nullptr)
		{
			return false;
		}

		OutInfo.Node = &EditorNode;
		OutInfo.Asset = nullptr;
		OutInfo.ModifierNames.Reset();

		if (AnimNode->GetBase().IsValid())
		{
			if (const IUAFAnimNodeDescHasAsset* HasAsset = AnimNode->GetBase().Get().FindInterface<IUAFAnimNodeDescHasAsset>())
			{
				OutInfo.Asset = HasAsset->GetAsset();
			}
		}

		for (const TInstancedStruct<FUAFModifierAnimNodeDesc>& Modifier : AnimNode->GetModifiers())
		{
			if (const UScriptStruct* ModifierStruct = Modifier.GetScriptStruct())
			{
				OutInfo.ModifierNames.Add(ModifierStruct->GetDisplayNameText());
			}
		}
		return true;
	};

	for (const FStateTreeEditorNode& Task : State.Tasks)
	{
		if (TryNode(Task))
		{
			return true;
		}
	}
	return TryNode(State.SingleTask);
}

const UStateTreeState* FindAnimationOwner(const UStateTreeState& State)
{
	for (const UStateTreeState* Parent = State.Parent; Parent != nullptr; Parent = Parent->Parent)
	{
		FAnimationTaskInfo Info;
		if (FindAnimationTask(*Parent, Info))
		{
			return Parent;
		}
	}
	return nullptr;
}

FText GetPhaseLabel(ETaskPhase Phase)
{
	switch (Phase)
	{
	case ETaskPhase::OnEnter:
		return LOCTEXT("PhaseOnEnter", "On Enter");
	case ETaskPhase::OnUpdate:
		return LOCTEXT("PhaseOnUpdate", "On Update");
	case ETaskPhase::OnCompleted:
		return LOCTEXT("PhaseOnCompleted", "On Completed");
	case ETaskPhase::OnExit:
		return LOCTEXT("PhaseOnExit", "On Exit");
	default:
		return LOCTEXT("PhaseEvery", "Every Phase");
	}
}

TArray<FLogicalTask> GetLogicalTasks(const UStateTreeState& State)
{
	FAnimationTaskInfo AnimationTask;
	FindAnimationTask(State, AnimationTask);

	TArray<FLogicalTask> Tasks;
	for (const FStateTreeEditorNode& Task : State.Tasks)
	{
		if (&Task != AnimationTask.Node && Task.Node.IsValid())
		{
			Tasks.Add({ &Task, Private::GetTaskPhase(Task) });
		}
	}
	return Tasks;
}

FPropagationCounts GetPropagationCounts(const FStateTreeViewModel& ViewModel, const UStateTreeState& State)
{
	TArray<const UStateTreeState*> Chain;
	for (const UStateTreeState* Ancestor : GetAncestors(State, true))
	{
		Chain.Add(Ancestor);
	}
	if (!State.Children.IsEmpty())
	{
		Chain.Add(&State);
	}

	TArray<FText> EnterLines;
	TArray<FText> UpdateLines;
	TArray<FText> ExitLines;
	for (const UStateTreeState* Owner : Chain)
	{
		for (const FLogicalTask& Task : GetLogicalTasks(*Owner))
		{
			const FText TaskText = GetNodeText(ViewModel, *Task.Node);
			if (Task.Phase == ETaskPhase::OnEnter || Task.Phase == ETaskPhase::EveryPhase)
			{
				Private::AddTipLine(EnterLines, TaskText, *Owner, State);
			}
			if (Task.Phase == ETaskPhase::OnUpdate || Task.Phase == ETaskPhase::EveryPhase)
			{
				Private::AddTipLine(UpdateLines, TaskText, *Owner, State);
			}
			if (Task.Phase == ETaskPhase::OnExit || Task.Phase == ETaskPhase::EveryPhase)
			{
				Private::AddTipLine(ExitLines, TaskText, *Owner, State);
			}
		}
	}

	const bool bPassesToChildren = !State.Children.IsEmpty();
	FPropagationCounts Counts;
	Counts.OnEnter = EnterLines.Num();
	Counts.OnUpdate = UpdateLines.Num();
	Counts.OnExit = ExitLines.Num();
	Counts.OnEnterTip = Private::MakePropagationTip(bPassesToChildren ? LOCTEXT("EnterChildren", "On Enter \u2014 runs as a child is entered.") : LOCTEXT("EnterLeaf", "On Enter \u2014 runs as this state is entered."), EnterLines);
	Counts.OnUpdateTip = Private::MakePropagationTip(bPassesToChildren ? LOCTEXT("UpdateChildren", "On Update \u2014 runs every update while a child is active.") : LOCTEXT("UpdateLeaf", "On Update \u2014 runs every update while this state is active."), UpdateLines);
	Counts.OnExitTip = Private::MakePropagationTip(bPassesToChildren ? LOCTEXT("ExitChildren", "On Exit \u2014 runs as a child is exited.") : LOCTEXT("ExitLeaf", "On Exit \u2014 runs as this state is exited."), ExitLines);
	return Counts;
}

EConditionKind GetConditionKind(const FStateTreeEditorNode& Node)
{
	// The UAF condition families are told apart by name; there is no shared base to test against
	const UScriptStruct* NodeStruct = Node.Node.GetScriptStruct();
	const FString StructName = NodeStruct ? NodeStruct->GetName() : FString();
	if (StructName.Contains(TEXT("BranchWindow")))
	{
		return EConditionKind::BranchWindow;
	}
	if (StructName.Contains(TEXT("RigVM")))
	{
		return EConditionKind::Function;
	}
	return EConditionKind::Variable;
}

const TArray<FStateTreeEditorNode>* FindConditionList(const UStateTreeState& State, const FGuid& NodeID)
{
	const auto HasNode = [&NodeID](const TArray<FStateTreeEditorNode>& Nodes)
	{
		return Nodes.ContainsByPredicate([&NodeID](const FStateTreeEditorNode& Node) { return Node.ID == NodeID; });
	};
	if (HasNode(State.EnterConditions))
	{
		return &State.EnterConditions;
	}
	for (const FStateTreeTransition& Transition : State.Transitions)
	{
		if (HasNode(Transition.Conditions))
		{
			return &Transition.Conditions;
		}
	}
	return nullptr;
}

const TArray<FStateTreeEditorNode>* GetConditionList(const UStateTreeState& State, const FGuid& TransitionID)
{
	if (!TransitionID.IsValid())
	{
		return &State.EnterConditions;
	}
	const FStateTreeTransition* Transition = State.Transitions.FindByPredicate([&TransitionID](const FStateTreeTransition& Candidate) { return Candidate.ID == TransitionID; });
	return Transition ? &Transition->Conditions : nullptr;
}

bool GetNodeOrder(const UStateTreeState& State, const FGuid& NodeID, int32& OutOrdinal, int32& OutCount)
{
	if (const TArray<FStateTreeEditorNode>* Conditions = FindConditionList(State, NodeID))
	{
		OutOrdinal = Conditions->IndexOfByPredicate([&NodeID](const FStateTreeEditorNode& Node) { return Node.ID == NodeID; }) + 1;
		OutCount = Conditions->Num();
		return true;
	}

	const TArray<FLogicalTask> Tasks = GetLogicalTasks(State);
	const FLogicalTask* Moved = Tasks.FindByPredicate([&NodeID](const FLogicalTask& Task) { return Task.Node->ID == NodeID; });
	if (Moved == nullptr)
	{
		return false;
	}
	OutOrdinal = 0;
	OutCount = 0;
	for (const FLogicalTask& Task : Tasks)
	{
		if (Task.Phase == Moved->Phase)
		{
			++OutCount;
			if (Task.Node->ID == NodeID)
			{
				OutOrdinal = OutCount;
			}
		}
	}
	return true;
}

void ShowReorderToast(const UStateTreeState& State, const FGuid& NodeID, const FText& Label)
{
	int32 Ordinal = 0;
	int32 Count = 0;
	if (!GetNodeOrder(State, NodeID, Ordinal, Count))
	{
		return;
	}
	if (FindConditionList(State, NodeID))
	{
		ShowToast(FText::Format(LOCTEXT("ConditionReordered", "{0} is now evaluated {1} of {2}"), Label, Ordinal, Count));
		return;
	}
	const TArray<FLogicalTask> Tasks = GetLogicalTasks(State);
	const FLogicalTask* Moved = Tasks.FindByPredicate([&NodeID](const FLogicalTask& Task) { return Task.Node->ID == NodeID; });
	ShowToast(FText::Format(LOCTEXT("TaskReordered", "{0} now runs {1} of {2} in {3}"), Label, Ordinal, Count, GetPhaseLabel(Moved->Phase)));
}

UObject* GetOpenableAsset(UObject* Asset)
{
	const UClass* GeneratedClass = Cast<UClass>(Asset);
	return GeneratedClass && GeneratedClass->ClassGeneratedBy ? GeneratedClass->ClassGeneratedBy.Get() : Asset;
}

FText GetStateTypeTag(const UStateTreeState& State)
{
	TArray<FText> Tags;
	switch (State.Type)
	{
	case EStateTreeStateType::Linked:
		Tags.Add(LOCTEXT("TagLinked", "LINKED"));
		break;
	case EStateTreeStateType::LinkedAsset:
		Tags.Add(LOCTEXT("TagLinkedAsset", "LINKED ASSET"));
		break;
	case EStateTreeStateType::Subtree:
		Tags.Add(LOCTEXT("TagSubtree", "SUBTREE"));
		break;
	default:
		break;
	}
	if (!State.bEnabled)
	{
		Tags.Add(LOCTEXT("TagDisabled", "DISABLED"));
	}
	return FText::Join(FText::FromString(TEXT(" \u00b7 ")), Tags);
}

FLinearColor GetValueTypeColor(EPropertyBagPropertyType ValueType)
{
	switch (ValueType)
	{
	case EPropertyBagPropertyType::Bool:
		return FStyle::Color("TypeBool");
	case EPropertyBagPropertyType::Float:
	case EPropertyBagPropertyType::Double:
		return FStyle::Color("TypeFloat");
	case EPropertyBagPropertyType::Int32:
	case EPropertyBagPropertyType::Int64:
	case EPropertyBagPropertyType::UInt32:
	case EPropertyBagPropertyType::UInt64:
		return FStyle::Color("TypeInt");
	case EPropertyBagPropertyType::Byte:
	case EPropertyBagPropertyType::Enum:
		return FStyle::Color("TypeEnum");
	case EPropertyBagPropertyType::Struct:
		return FStyle::Color("TypeVector");
	default:
		return FStyle::Color("TextDim");
	}
}

FLinearColor GetConditionKindColor(EConditionKind Kind)
{
	switch (Kind)
	{
	case EConditionKind::Function:
		return FStyle::Color("KindFunction");
	case EConditionKind::BranchWindow:
		return FStyle::Color("KindBranchWindow");
	default:
		return FStyle::Color("KindVariable");
	}
}

bool IsConditionInverted(const FStateTreeEditorNode& Node)
{
	return Private::IsInvertedIn(Node.Node.GetScriptStruct(), Node.Node.GetMemory())
		|| Private::IsInvertedIn(Node.Instance.GetScriptStruct(), Node.Instance.GetMemory());
}

TArray<FOutTransition> GetOutTransitionsInEvaluationOrder(const UStateTreeState& State)
{
	TArray<FOutTransition> Transitions;
	for (const FStateTreeTransition& Transition : State.Transitions)
	{
		Transitions.Add({ Transition.ID, &Transition, 0 });
	}

	Algo::StableSort(Transitions, [](const FOutTransition& A, const FOutTransition& B)
	{
		return A.Transition->Priority > B.Transition->Priority;
	});

	for (int32 Index = 0; Index < Transitions.Num(); ++Index)
	{
		Transitions[Index].PriorityNumber = Index + 1;
	}
	return Transitions;
}

FText GetTransitionTargetLabel(const FStateTreeTransition& Transition)
{
	if (Transition.State.LinkType == EStateTreeTransitionType::None)
	{
		return LOCTEXT("NoTarget", "- no target -");
	}
	if (Transition.State.LinkType == EStateTreeTransitionType::GotoState)
	{
		return Transition.State.Name.IsNone() ? LOCTEXT("MissingTarget", "- missing target -") : FText::FromName(Transition.State.Name);
	}
	return StaticEnum<EStateTreeTransitionType>()->GetDisplayNameTextByValue(static_cast<int64>(Transition.State.LinkType));
}

FText GetNodeText(const FStateTreeViewModel& ViewModel, const FStateTreeEditorNode& Node)
{
	const FText Description = ViewModel.GetNodeDescription(Node, EStateTreeNodeFormatting::Text);
	return Description.IsEmpty() ? FText::FromName(Node.GetName()) : Description;
}

FText MakeGlyph(uint32 CodePoint)
{
	return FText::FromString(FString::Chr(static_cast<TCHAR>(CodePoint)));
}
}

#undef LOCTEXT_NAMESPACE
