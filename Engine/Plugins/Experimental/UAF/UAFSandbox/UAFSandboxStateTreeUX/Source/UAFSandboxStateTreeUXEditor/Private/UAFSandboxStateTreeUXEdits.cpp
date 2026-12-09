// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFSandboxStateTreeUXEdits.h"

#include "AnimNextFunctionReference.h"
#include "AnimNextStateTreeTypes.h"
#include "AnimNode/UAFConditions/UAFBoolCompareCondition.h"
#include "AnimNode/UAFConditions/UAFEnumCompareCondition.h"
#include "AnimNode/UAFConditions/UAFFloatCompareCondition.h"
#include "AnimNode/UAFConditions/UAFIntegerCompareCondition.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Conditions/AnimNextStateTreeRigVMConditionBase.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Modules/ModuleManager.h"
#include "SStateTreeUXPicker.h"
#include "ScopedTransaction.h"
#include "StateTree.h"
#include "StateTreeConditionBase.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorModule.h"
#include "StateTreeEditorNode.h"
#include "StateTreeNodeClassCache.h"
#include "StateTreeSchema.h"
#include "StateTreeState.h"
#include "StateTreeTaskBase.h"
#include "StateTreeViewModel.h"
#include "Tasks/AnimNextStateTreeRigVMTaskBase.h"
#include "Tasks/UAFAnimationTask.h"
#include "Tasks/UAFStateTreeSetVariableTask.h"
#include "Types/ISlateMetaData.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAFAnimNodeDescFactory.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "UObject/EnumProperty.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UncookedOnlyUtils.h"
#include "Variables/AnimNextSharedVariables.h"
#include "Variables/AnimNextVariableReference.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "UAFSandboxStateTreeUXEdits"

namespace UE::UAF::StateTreeUX::Edits
{
namespace Private
{
	/**
	 * The state's post-edit only tells the view model about transition changes. Conditions, tasks and
	 * modifiers would change silently, so every edit announces the state as changed.
	 */
	void NotifyStateChanged(UStateTreeState& State, const FPropertyChangedEvent& ChangedEvent)
	{
		UStateTree* StateTree = State.GetTypedOuter<UStateTree>();
		UStateTreeEditingSubsystem* EditingSubsystem = GEditor ? GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>() : nullptr;
		if (StateTree && EditingSubsystem)
		{
			EditingSubsystem->FindOrAddViewModel(StateTree)->NotifyStatesChangedExternally({ &State }, ChangedEvent);
		}
	}

	/**
	 * Runs Edit inside one transaction, wrapped in the PreEditChange / PostEditChangeChainProperty pair the
	 * Details panel sends. UStateTreeState reacts to that pair by telling the view model which transitions
	 * moved or changed, so every State Tree view refreshes.
	 * @param PropertyPath Member names from UStateTreeState down, e.g. { "Transitions", "State" }.
	 * @param ArrayIndex Index into the first property when it is an array.
	 */
	void ModifyState(const FText& Description, UStateTreeState& State, TConstArrayView<FName> PropertyPath, int32 ArrayIndex, EPropertyChangeType::Type ChangeType, TFunctionRef<void()> Edit)
	{
		FScopedTransaction Transaction(Description);

		FEditPropertyChain PropertyChain;
		const UStruct* OwnerStruct = UStateTreeState::StaticClass();
		FProperty* RootProperty = nullptr;
		FProperty* LeafProperty = nullptr;
		for (const FName Name : PropertyPath)
		{
			FProperty* Property = OwnerStruct ? FindFProperty<FProperty>(OwnerStruct, Name) : nullptr;
			if (!ensure(Property))
			{
				return;
			}

			PropertyChain.AddTail(Property);
			RootProperty = RootProperty ? RootProperty : Property;
			LeafProperty = Property;

			const FProperty* ValueProperty = Property;
			if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
			{
				ValueProperty = ArrayProperty->Inner;
			}
			const FStructProperty* StructProperty = CastField<FStructProperty>(ValueProperty);
			OwnerStruct = StructProperty ? StructProperty->Struct.Get() : nullptr;
		}
		PropertyChain.SetActiveMemberPropertyNode(RootProperty);
		PropertyChain.SetActivePropertyNode(LeafProperty);

		State.PreEditChange(PropertyChain);
		Edit();

		// The event only keeps a view of the indices, so they must outlive every use of the event below
		TArray<TMap<FPropertyChangeEventContainerKey, int32>> ArrayIndicesPerObject;
		FPropertyChangedEvent ChangedEvent(LeafProperty, ChangeType);
		if (ArrayIndex != INDEX_NONE)
		{
			ArrayIndicesPerObject.AddDefaulted_GetRef().Add(RootProperty, ArrayIndex);
			ChangedEvent.SetArrayIndexPerObject(ArrayIndicesPerObject);
			ChangedEvent.ObjectIteratorIndex = 0;
		}

		FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangedEvent);
		State.PostEditChangeChainProperty(ChainEvent);

		NotifyStateChanged(State, ChangedEvent);
	}

	/** Where a condition or task lives: its array, and the property path ModifyState needs to announce an edit to it. */
	struct FNodeLocation
	{
		TArray<FStateTreeEditorNode>* Array = nullptr;
		int32 Index = INDEX_NONE;
		TArray<FName, TInlineAllocator<2>> PropertyPath;
		int32 PathArrayIndex = INDEX_NONE;

		FStateTreeEditorNode& GetNode() const
		{
			return (*Array)[Index];
		}

		bool IsTransitionCondition() const
		{
			return PropertyPath.Num() > 1;
		}
	};

	bool LocateNode(UStateTreeState& State, const FGuid& NodeID, FNodeLocation& OutLocation)
	{
		auto TryArray = [&NodeID, &OutLocation](TArray<FStateTreeEditorNode>& Nodes)
		{
			const int32 Index = Nodes.IndexOfByPredicate([&NodeID](const FStateTreeEditorNode& Node) { return Node.ID == NodeID; });
			if (Index != INDEX_NONE)
			{
				OutLocation.Array = &Nodes;
				OutLocation.Index = Index;
			}
			return Index != INDEX_NONE;
		};

		if (TryArray(State.EnterConditions))
		{
			OutLocation.PropertyPath = { GET_MEMBER_NAME_CHECKED(UStateTreeState, EnterConditions) };
			OutLocation.PathArrayIndex = OutLocation.Index;
			return true;
		}
		if (TryArray(State.Tasks))
		{
			OutLocation.PropertyPath = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Tasks) };
			OutLocation.PathArrayIndex = OutLocation.Index;
			return true;
		}
		for (int32 TransitionIndex = 0; TransitionIndex < State.Transitions.Num(); ++TransitionIndex)
		{
			if (TryArray(State.Transitions[TransitionIndex].Conditions))
			{
				OutLocation.PropertyPath = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Transitions), GET_MEMBER_NAME_CHECKED(FStateTreeTransition, Conditions) };
				OutLocation.PathArrayIndex = TransitionIndex;
				return true;
			}
		}
		return false;
	}

	FUAFAnimNodeDescEx* FindAnimNodeDesc(UStateTreeState& State, int32& OutTaskIndex)
	{
		FAnimationTaskInfo AnimationTask;
		if (!FindAnimationTask(State, AnimationTask) || AnimationTask.Node == &State.SingleTask)
		{
			return nullptr;
		}

		OutTaskIndex = UE_PTRDIFF_TO_INT32(AnimationTask.Node - State.Tasks.GetData());
		FStateTreeEditorNode& TaskNode = State.Tasks[OutTaskIndex];
		for (TFieldIterator<FStructProperty> It(TaskNode.Node.GetScriptStruct()); It; ++It)
		{
			if (It->Struct == FUAFAnimNodeDescEx::StaticStruct())
			{
				return It->ContainerPtrToValuePtr<FUAFAnimNodeDescEx>(TaskNode.Node.GetMutableMemory());
			}
		}
		return nullptr;
	}

	bool TryGetCallFrequency(ETaskPhase Phase, EStateTreeFunctionCallFrequency& OutFrequency)
	{
		switch (Phase)
		{
		case ETaskPhase::OnEnter:
			OutFrequency = EStateTreeFunctionCallFrequency::OnEnter;
			return true;
		case ETaskPhase::OnUpdate:
			OutFrequency = EStateTreeFunctionCallFrequency::OnTick;
			return true;
		case ETaskPhase::OnCompleted:
			OutFrequency = EStateTreeFunctionCallFrequency::OnCompleted;
			return true;
		case ETaskPhase::OnExit:
			OutFrequency = EStateTreeFunctionCallFrequency::OnExit;
			return true;
		default:
			return false;
		}
	}

	void WriteCallFrequency(FStateTreeEditorNode& Node, ETaskPhase Phase)
	{
		const FEnumProperty* FrequencyProperty = FindCallFrequencyProperty(Node.Node.GetScriptStruct());
		EStateTreeFunctionCallFrequency Frequency;
		if (FrequencyProperty && TryGetCallFrequency(Phase, Frequency))
		{
			void* ValuePtr = FrequencyProperty->ContainerPtrToValuePtr<void>(Node.Node.GetMutableMemory());
			FrequencyProperty->GetUnderlyingProperty()->SetIntPropertyValue(ValuePtr, static_cast<int64>(Frequency));
		}
	}

	void CollectStates(UStateTreeState& State, TArray<UStateTreeState*>& OutStates)
	{
		OutStates.Add(&State);
		for (UStateTreeState* Child : State.Children)
		{
			if (Child)
			{
				CollectStates(*Child, OutStates);
			}
		}
	}

	/** Every selectable struct deriving from Base, filtered by the schema like the stock node picker. */
	TArray<const UScriptStruct*> GatherNodeStructs(const UStateTreeSchema* Schema, ENodePickerKind Kind)
	{
		TArray<const UScriptStruct*> Structs;
		if (Kind == ENodePickerKind::Modifier)
		{
			const UScriptStruct* BaseStruct = FUAFModifierAnimNodeDesc::StaticStruct();
			for (TObjectIterator<UScriptStruct> It; It; ++It)
			{
				if (*It != BaseStruct && It->IsChildOf(BaseStruct) && !It->HasMetaData(TEXT("Hidden")))
				{
					Structs.Add(*It);
				}
			}
			return Structs;
		}

		const UScriptStruct* BaseStruct = Kind == ENodePickerKind::EnterCondition ? FStateTreeConditionBase::StaticStruct() : FStateTreeTaskBase::StaticStruct();
		TArray<TSharedPtr<FStateTreeNodeClassData>> NodeClasses;
		FStateTreeEditorModule& EditorModule = FModuleManager::GetModuleChecked<FStateTreeEditorModule>("StateTreeEditorModule");
		EditorModule.GetNodeClassCache()->GetScripStructs(BaseStruct, NodeClasses);

		constexpr bool bSilent = true;
		for (const TSharedPtr<FStateTreeNodeClassData>& NodeClass : NodeClasses)
		{
			const UScriptStruct* Struct = NodeClass->GetScriptStruct(bSilent);
			if (Struct && Struct != BaseStruct && !Struct->HasMetaData(TEXT("Hidden")) && (Schema == nullptr || Schema->IsStructAllowed(Struct)))
			{
				Structs.Add(Struct);
			}
		}
		return Structs;
	}
}

namespace Private
{
	/** Runs Init on a new condition appended to the state's enter conditions, or to a transition's when TransitionID is set. */
	bool AddCondition(const FText& Description, UStateTreeState& State, const FGuid& TransitionID, const UScriptStruct& ConditionStruct, TFunctionRef<void(FStateTreeEditorNode&)> Init)
	{
		if (!TransitionID.IsValid())
		{
			static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, EnterConditions) };
			ModifyState(Description, State, PropertyPath, State.EnterConditions.Num(), EPropertyChangeType::ArrayAdd, [&State, &ConditionStruct, &Init]()
			{
				FStateTreeEditorNode& Node = State.EnterConditions.AddDefaulted_GetRef();
				Node.InitializeAs(&State, &ConditionStruct);
				Init(Node);
			});
			return true;
		}

		const int32 TransitionIndex = State.Transitions.IndexOfByPredicate([&TransitionID](const FStateTreeTransition& Transition) { return Transition.ID == TransitionID; });
		if (TransitionIndex == INDEX_NONE)
		{
			return false;
		}
		static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Transitions), GET_MEMBER_NAME_CHECKED(FStateTreeTransition, Conditions) };
		ModifyState(Description, State, PropertyPath, TransitionIndex, EPropertyChangeType::ArrayAdd, [&State, TransitionIndex, &ConditionStruct, &Init]()
		{
			FStateTreeEditorNode& Node = State.Transitions[TransitionIndex].Conditions.AddDefaulted_GetRef();
			Node.InitializeAs(&State, &ConditionStruct);
			Init(Node);
		});
		return true;
	}

	/** Runs Init on a new task appended to the state's tasks, then puts it in Phase. */
	void AddTaskWith(const FText& Description, UStateTreeState& State, const UScriptStruct& TaskStruct, ETaskPhase Phase, TFunctionRef<void(FStateTreeEditorNode&)> Init)
	{
		static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Tasks) };
		ModifyState(Description, State, PropertyPath, State.Tasks.Num(), EPropertyChangeType::ArrayAdd, [&State, &TaskStruct, Phase, &Init]()
		{
			FStateTreeEditorNode& Node = State.Tasks.AddDefaulted_GetRef();
			Node.InitializeAs(&State, &TaskStruct);
			Init(Node);
			WriteCallFrequency(Node, Phase);
		});
	}

	/**
	 * Tells a node that one of its members changed, the way the Details panel does, so it can rebuild what
	 * depends on it (a function node regenerates its parameters; Set Variable reshapes its value).
	 */
	void NotifyNodeMemberChanged(FStateTreeEditorNode& Node, const UStruct& OwnerStruct, FName MemberName, bool bInstanceData)
	{
		FProperty* Property = FindFProperty<FProperty>(&OwnerStruct, MemberName);
		if (!ensure(Property))
		{
			return;
		}

		FEditPropertyChain PropertyChain;
		PropertyChain.AddHead(Property);
		PropertyChain.SetActiveMemberPropertyNode(Property);
		PropertyChain.SetActivePropertyNode(Property);
		FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
		FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangedEvent);

		FStateTreeNodeBase& NodeBase = Node.Node.GetMutable<FStateTreeNodeBase>();
		if (bInstanceData)
		{
			NodeBase.PostEditInstanceDataChangeChainProperty(ChainEvent, Node.GetInstance());
		}
		else
		{
			NodeBase.PostEditNodeChangeChainProperty(ChainEvent, Node.GetInstance());
		}
	}

	FAnimNextFunctionReference MakeFunctionReference(const UStateTreeState& State, const Library::FFunctionEntry& Function)
	{
		const FAnimNextFunctionReference Reference = FAnimNextFunctionReference::FromHeader(Function.Header, Function.Owner.Get());
		const UStateTree* StateTree = State.GetTypedOuter<UStateTree>();
		if (StateTree && Function.Owner.Get() != Library::GetOwningAsset(*StateTree))
		{
			// Another asset's function has to be public for this tree to call it, as the stock picker ensures
			UncookedOnly::FUtils::EnsureFunctionIsPublic(Reference);
		}
		return Reference;
	}

	FAnimNextVariableReference MakeVariableReference(const UStateTreeState& State, const Library::FVariableEntry& Variable)
	{
		const UUAFRigVMAsset* Owner = Variable.Owner.Get();
		const UStateTree* StateTree = State.GetTypedOuter<UStateTree>();
		const UUAFRigVMAsset* TreeAsset = StateTree ? Library::GetOwningAsset(*StateTree) : nullptr;
		if (Owner && TreeAsset && Owner != TreeAsset)
		{
			// Same steps the bindable-value picker takes for a variable from another asset
			UncookedOnly::FUtils::EnsureVariableIsPublic(UncookedOnly::FUtils::GetEditorData(const_cast<UUAFRigVMAsset*>(Owner)), Variable.Name);
			if (const UUAFSharedVariables* SharedVariables = Cast<UUAFSharedVariables>(Owner))
			{
				UncookedOnly::FUtils::EnsureSharedVariableDependency(UncookedOnly::FUtils::GetEditorData(const_cast<UUAFRigVMAsset*>(TreeAsset)), SharedVariables);
			}
		}
		return FAnimNextVariableReference::FromName(Variable.Name, Owner);
	}

	FUAFPropertyBinding MakeVariableBinding(const UStateTreeState& State, const Library::FVariableEntry& Variable)
	{
		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::Variable;
		Binding.SourceVariable = MakeVariableReference(State, Variable);
		return Binding;
	}

	const UScriptStruct* GetCompareConditionStruct(const FAnimNextParamType& Type)
	{
		using namespace UE::UAF::StateTree;
		switch (Type.GetValueType())
		{
		case EPropertyBagPropertyType::Bool:
			return FUAFBoolCompareCondition::StaticStruct();
		case EPropertyBagPropertyType::Float:
		case EPropertyBagPropertyType::Double:
			return FUAFFloatCompareCondition::StaticStruct();
		case EPropertyBagPropertyType::Int32:
		case EPropertyBagPropertyType::Int64:
			return FUAFIntegerCompareCondition::StaticStruct();
		case EPropertyBagPropertyType::Enum:
			return FUAFEnumCompareCondition::StaticStruct();
		default:
			return nullptr;
		}
	}
}

bool AddFunctionCondition(UStateTreeState& State, const FGuid& TransitionID, const Library::FFunctionEntry& Function)
{
	if (!Function.bReturnsBool)
	{
		return false;
	}
	return Private::AddCondition(LOCTEXT("AddFunctionCondition", "Add Function Condition"), State, TransitionID, *FAnimNextStateTreeRigVMConditionBase::StaticStruct(), [&State, &Function](FStateTreeEditorNode& Node)
	{
		Node.Node.GetMutable<FAnimNextStateTreeRigVMConditionBase>().FunctionReference = Private::MakeFunctionReference(State, Function);
		Private::NotifyNodeMemberChanged(Node, *FAnimNextStateTreeRigVMConditionBase::StaticStruct(), GET_MEMBER_NAME_CHECKED(FAnimNextStateTreeRigVMConditionBase, FunctionReference), false);
	});
}

bool AddVariableCondition(UStateTreeState& State, const FGuid& TransitionID, const Library::FVariableEntry& Variable)
{
	const UScriptStruct* ConditionStruct = Private::GetCompareConditionStruct(Variable.Type);
	if (ConditionStruct == nullptr || !Library::CanTestVariable(Variable.Type))
	{
		return false;
	}

	return Private::AddCondition(LOCTEXT("AddVariableCondition", "Add Variable Condition"), State, TransitionID, *ConditionStruct, [&State, &Variable](FStateTreeEditorNode& Node)
	{
		using namespace UE::UAF::StateTree;
		const FUAFPropertyBinding Binding = Private::MakeVariableBinding(State, Variable);
		if (FUAFBoolCompareCondition* BoolCondition = Node.Node.GetMutablePtr<FUAFBoolCompareCondition>())
		{
			BoolCondition->Value.SetBinding(Binding);
		}
		else if (FUAFFloatCompareCondition* FloatCondition = Node.Node.GetMutablePtr<FUAFFloatCompareCondition>())
		{
			FloatCondition->Value.SetBinding(Binding);
		}
		else if (FUAFIntegerCompareCondition* IntegerCondition = Node.Node.GetMutablePtr<FUAFIntegerCompareCondition>())
		{
			IntegerCondition->Value.SetBinding(Binding);
		}
		else if (FUAFEnumCompareCondition* EnumCondition = Node.Node.GetMutablePtr<FUAFEnumCompareCondition>())
		{
			UEnum* Enum = Cast<UEnum>(const_cast<UObject*>(Variable.Type.GetValueTypeObject()));
			EnumCondition->Value.SetEnumClass(Enum);
			EnumCondition->CompareValue.SetEnumClass(Enum);
			EnumCondition->Value.SetBinding(Binding);
		}
	});
}

bool AddFunctionTask(UStateTreeState& State, const Library::FFunctionEntry& Function, ETaskPhase Phase)
{
	Private::AddTaskWith(LOCTEXT("AddFunctionTask", "Add Function Task"), State, *FAnimNextStateTreeRigVMTaskBase::StaticStruct(), Phase, [&State, &Function](FStateTreeEditorNode& Node)
	{
		Node.Node.GetMutable<FAnimNextStateTreeRigVMTaskBase>().FunctionReference = Private::MakeFunctionReference(State, Function);
		Private::NotifyNodeMemberChanged(Node, *FAnimNextStateTreeRigVMTaskBase::StaticStruct(), GET_MEMBER_NAME_CHECKED(FAnimNextStateTreeRigVMTaskBase, FunctionReference), false);
	});
	return true;
}

bool AddSetVariableTask(UStateTreeState& State, const Library::FVariableEntry& Variable, ETaskPhase Phase)
{
	if (!Library::CanSetVariable(Variable.Type))
	{
		return false;
	}
	Private::AddTaskWith(LOCTEXT("AddSetVariableTask", "Add Set Variable Task"), State, *FUAFStateTreeSetVariableTask::StaticStruct(), Phase, [&State, &Variable](FStateTreeEditorNode& Node)
	{
		Node.Instance.GetMutable<FUAFStateTreeSetVariableTaskInstanceData>().Variable = Private::MakeVariableReference(State, Variable);
		Private::NotifyNodeMemberChanged(Node, *FUAFStateTreeSetVariableTaskInstanceData::StaticStruct(), GET_MEMBER_NAME_CHECKED(FUAFStateTreeSetVariableTaskInstanceData, Variable), true);
	});
	return true;
}

TOptional<FCompareInfo> GetCompareInfo(const FStateTreeEditorNode& Node)
{
	using namespace UE::UAF::StateTree;
	FCompareInfo Info;
	const FBindableValueBase* Value = nullptr;
	if (const FUAFBoolCompareCondition* BoolCondition = Node.Node.GetPtr<FUAFBoolCompareCondition>())
	{
		Info.Kind = ECompareKind::Bool;
		Value = &BoolCondition->Value;
	}
	else if (const FUAFFloatCompareCondition* FloatCondition = Node.Node.GetPtr<FUAFFloatCompareCondition>())
	{
		Info.Kind = ECompareKind::Float;
		Info.Operator = FloatCondition->Operator;
		Info.Number = FloatCondition->CompareValue.GetConstantValue();
		Value = &FloatCondition->Value;
	}
	else if (const FUAFIntegerCompareCondition* IntegerCondition = Node.Node.GetPtr<FUAFIntegerCompareCondition>())
	{
		Info.Kind = ECompareKind::Integer;
		Info.Operator = IntegerCondition->Operator;
		Info.Number = static_cast<double>(IntegerCondition->CompareValue.GetConstantValue());
		Value = &IntegerCondition->Value;
	}
	else if (const FUAFEnumCompareCondition* EnumCondition = Node.Node.GetPtr<FUAFEnumCompareCondition>())
	{
		Info.Kind = ECompareKind::Enum;
		Info.Enum = EnumCondition->CompareValue.GetEnumClass();
		Info.Number = EnumCondition->CompareValue.GetConstantValue();
		Value = &EnumCondition->Value;
	}
	else
	{
		return {};
	}

	if (const FUAFPropertyBinding* Binding = Value->GetBinding())
	{
		Info.VariableName = Binding->SourceVariable.GetName();
	}
	return Info;
}

namespace Private
{
	/**
	 * Value fields also commit on focus loss, so an unchanged commit must not record a transaction and dirty the asset.
	 * Compares at the precision the value is stored with.
	 */
	bool IsSameStoredValue(EPropertyBagPropertyType ValueType, double Current, double New)
	{
		switch (ValueType)
		{
		case EPropertyBagPropertyType::Bool:
			return (Current != 0.0) == (New != 0.0);
		case EPropertyBagPropertyType::Float:
			return static_cast<float>(Current) == static_cast<float>(New);
		case EPropertyBagPropertyType::Int32:
		case EPropertyBagPropertyType::Int64:
		case EPropertyBagPropertyType::Enum:
			return FMath::RoundToInt64(Current) == FMath::RoundToInt64(New);
		default:
			return Current == New;
		}
	}
}

bool SetCompareOperator(UStateTreeState& State, const FGuid& NodeID, UE::StateTree::EComparisonOperator Operator)
{
	Private::FNodeLocation Location;
	if (!Private::LocateNode(State, NodeID, Location))
	{
		return false;
	}
	if (const TOptional<FCompareInfo> Info = GetCompareInfo(Location.GetNode()); Info.IsSet() && Info->Operator == Operator)
	{
		return false;
	}

	using namespace UE::UAF::StateTree;
	FStateTreeEditorNode& Node = Location.GetNode();
	if (!Node.Node.GetPtr<FUAFFloatCompareCondition>() && !Node.Node.GetPtr<FUAFIntegerCompareCondition>())
	{
		return false;
	}

	Private::ModifyState(LOCTEXT("SetCompareOperator", "Change Comparison"), State, Location.PropertyPath, Location.PathArrayIndex, EPropertyChangeType::ValueSet, [&Location, Operator]()
	{
		FStateTreeEditorNode& EditedNode = Location.GetNode();
		if (FUAFFloatCompareCondition* FloatCondition = EditedNode.Node.GetMutablePtr<FUAFFloatCompareCondition>())
		{
			FloatCondition->Operator = Operator;
		}
		else if (FUAFIntegerCompareCondition* IntegerCondition = EditedNode.Node.GetMutablePtr<FUAFIntegerCompareCondition>())
		{
			IntegerCondition->Operator = Operator;
		}
	});
	return true;
}

bool SetCompareValue(UStateTreeState& State, const FGuid& NodeID, double Value)
{
	Private::FNodeLocation Location;
	const TOptional<FCompareInfo> Info = Private::LocateNode(State, NodeID, Location)
		? GetCompareInfo(Location.GetNode())
		: TOptional<FCompareInfo>();
	if (!Info.IsSet())
	{
		return false;
	}
	// GetCompareInfo does not report the constant of a bool compare
	if (Info->Kind != ECompareKind::Bool)
	{
		const EPropertyBagPropertyType StoredType = Info->Kind == ECompareKind::Float
			? EPropertyBagPropertyType::Float
			: EPropertyBagPropertyType::Int64;
		if (Private::IsSameStoredValue(StoredType, Info->Number, Value))
		{
			return false;
		}
	}

	Private::ModifyState(LOCTEXT("SetCompareValue", "Change Compare Value"), State, Location.PropertyPath, Location.PathArrayIndex, EPropertyChangeType::ValueSet, [&Location, Value]()
	{
		using namespace UE::UAF::StateTree;
		FStateTreeEditorNode& EditedNode = Location.GetNode();
		if (FUAFFloatCompareCondition* FloatCondition = EditedNode.Node.GetMutablePtr<FUAFFloatCompareCondition>())
		{
			FloatCondition->CompareValue.SetConstantValue(Value);
		}
		else if (FUAFIntegerCompareCondition* IntegerCondition = EditedNode.Node.GetMutablePtr<FUAFIntegerCompareCondition>())
		{
			IntegerCondition->CompareValue.SetConstantValue(FMath::RoundToInt64(Value));
		}
		else if (FUAFEnumCompareCondition* EnumCondition = EditedNode.Node.GetMutablePtr<FUAFEnumCompareCondition>())
		{
			EnumCondition->CompareValue.SetConstantValue(FMath::RoundToInt32(Value));
		}
		else if (FUAFBoolCompareCondition* BoolCondition = EditedNode.Node.GetMutablePtr<FUAFBoolCompareCondition>())
		{
			BoolCondition->CompareValue.SetConstantValue(Value != 0.0);
		}
	});
	return true;
}

TOptional<FSetValueInfo> GetSetValueInfo(const FStateTreeEditorNode& Node)
{
	const FUAFStateTreeSetVariableTaskInstanceData* InstanceData = Node.Node.GetPtr<FUAFStateTreeSetVariableTask>() ? Node.Instance.GetPtr<FUAFStateTreeSetVariableTaskInstanceData>() : nullptr;
	if (InstanceData == nullptr)
	{
		return {};
	}

	FSetValueInfo Info;
	Info.VariableName = InstanceData->Variable.GetName();
	const UPropertyBag* BagStruct = InstanceData->Value.GetPropertyBagStruct();
	const FPropertyBagPropertyDesc* Desc = BagStruct && !BagStruct->GetPropertyDescs().IsEmpty() ? &BagStruct->GetPropertyDescs()[0] : nullptr;
	// An array or set value has no scalar to show, and the scalar getters below assert on it
	if (Desc == nullptr || !Desc->ContainerTypes.IsEmpty())
	{
		return Info;
	}

	Info.ValueType = Desc->ValueType;
	Info.Enum = Cast<UEnum>(const_cast<UObject*>(Desc->ValueTypeObject.Get()));
	switch (Desc->ValueType)
	{
	case EPropertyBagPropertyType::Bool:
		Info.Number = InstanceData->Value.GetValueBool(Desc->Name).GetValue() ? 1.0 : 0.0;
		break;
	case EPropertyBagPropertyType::Float:
		Info.Number = InstanceData->Value.GetValueFloat(Desc->Name).GetValue();
		break;
	case EPropertyBagPropertyType::Double:
		Info.Number = InstanceData->Value.GetValueDouble(Desc->Name).GetValue();
		break;
	case EPropertyBagPropertyType::Int32:
		Info.Number = InstanceData->Value.GetValueInt32(Desc->Name).GetValue();
		break;
	case EPropertyBagPropertyType::Int64:
		Info.Number = static_cast<double>(InstanceData->Value.GetValueInt64(Desc->Name).GetValue());
		break;
	case EPropertyBagPropertyType::Enum:
		Info.Number = static_cast<double>(InstanceData->Value.GetValueEnum(Desc->Name, Info.Enum).GetValue());
		break;
	default:
		break;
	}
	return Info;
}

bool SetSetVariableValue(UStateTreeState& State, const FGuid& NodeID, double Value)
{
	Private::FNodeLocation Location;
	const TOptional<FSetValueInfo> Info = Private::LocateNode(State, NodeID, Location) ? GetSetValueInfo(Location.GetNode()) : TOptional<FSetValueInfo>();
	if (!Info.IsSet() || Info->ValueType == EPropertyBagPropertyType::None || Private::IsSameStoredValue(Info->ValueType, Info->Number, Value))
	{
		return false;
	}

	Private::ModifyState(LOCTEXT("SetSetVariableValue", "Change Value"), State, Location.PropertyPath, Location.PathArrayIndex, EPropertyChangeType::ValueSet, [&Location, &Info, Value]()
	{
		FInstancedPropertyBag& Bag = Location.GetNode().Instance.GetMutable<FUAFStateTreeSetVariableTaskInstanceData>().Value;
		const FName Name = Bag.GetPropertyBagStruct()->GetPropertyDescs()[0].Name;
		switch (Info->ValueType)
		{
		case EPropertyBagPropertyType::Bool:
			Bag.SetValueBool(Name, Value != 0.0);
			break;
		case EPropertyBagPropertyType::Float:
			Bag.SetValueFloat(Name, static_cast<float>(Value));
			break;
		case EPropertyBagPropertyType::Double:
			Bag.SetValueDouble(Name, Value);
			break;
		case EPropertyBagPropertyType::Int32:
			Bag.SetValueInt32(Name, FMath::RoundToInt32(Value));
			break;
		case EPropertyBagPropertyType::Int64:
			Bag.SetValueInt64(Name, FMath::RoundToInt64(Value));
			break;
		case EPropertyBagPropertyType::Enum:
			Bag.SetValueEnum(Name, static_cast<uint8>(FMath::RoundToInt32(Value)), Info->Enum);
			break;
		default:
			break;
		}
	});
	return true;
}

bool CanUseAsAnimationAsset(const FAssetData& AssetData)
{
	FUAFAnimNodeDataFactory::FAssetFilterContext Context;
	Context.bAllowModifiers = false;
	return FUAFAnimNodeDataFactory::IsAssetAllowed(AssetData, Context);
}

TArray<UClass*> GetAnimationAssetClasses()
{
	return FUAFAnimNodeDataFactory::GetRegisteredObjectClasses();
}

bool SetAnimationAsset(UStateTreeState& State, UObject& Asset)
{
	FUAFAnimNodeDataFactory::FAssetFilterContext Context;
	Context.bAllowModifiers = false;
	if (!FUAFAnimNodeDataFactory::IsAssetRegistered(Asset.GetClass()) || !FUAFAnimNodeDataFactory::IsAssetAllowed(&Asset, Context))
	{
		// Not FUAFAnimNodeDataFactory::SpawnAssetRefusedNotification: its signature differs between engine branches
		ShowToast(FText::Format(LOCTEXT("AnimationAssetRefused", "Cannot use '{0}' here, because the node it makes does not suit this slot."),
			FText::FromString(Asset.GetName())));
		return false;
	}

	int32 TaskIndex = INDEX_NONE;
	if (Private::FindAnimNodeDesc(State, TaskIndex) == nullptr)
	{
		// No animation task yet: add one and give it the asset in the same step
		Private::AddTaskWith(LOCTEXT("AssignAnimationTask", "Assign Animation Task"), State, *FUAFAnimationTask::StaticStruct(), ETaskPhase::EveryPhase, [&Asset](FStateTreeEditorNode& Node)
		{
			FUAFAnimNodeDescEx& AnimNode = Node.Node.GetMutable<FUAFAnimationTask>().AnimNode;
			AnimNode.SetBase(FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(&Asset, AnimNode.GetBase(), false));
		});
		return true;
	}

	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Tasks) };
	Private::ModifyState(LOCTEXT("SetAnimationAsset", "Set Animation Asset"), State, PropertyPath, TaskIndex, EPropertyChangeType::ValueSet, [&State, &Asset]()
	{
		int32 Unused = INDEX_NONE;
		FUAFAnimNodeDescEx* AnimNode = Private::FindAnimNodeDesc(State, Unused);
		// Keeps the settings the old node shares with the new one, as the Details panel does
		AnimNode->SetBase(FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(&Asset, AnimNode->GetBase(), false));
	});
	return true;
}

void ClearAnimationAsset(UStateTreeState& State)
{
	int32 TaskIndex = INDEX_NONE;
	if (Private::FindAnimNodeDesc(State, TaskIndex) == nullptr)
	{
		return;
	}

	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Tasks) };
	Private::ModifyState(LOCTEXT("ClearAnimationAsset", "Clear Animation Asset"), State, PropertyPath, TaskIndex, EPropertyChangeType::ValueSet, [&State]()
	{
		int32 Unused = INDEX_NONE;
		FUAFAnimNodeDescEx* AnimNode = Private::FindAnimNodeDesc(State, Unused);
		AnimNode->ResetBase();
		AnimNode->SetModifiers(TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>());
	});
}

FGuid AddTransition(FStateTreeViewModel& ViewModel, UStateTreeState& Owner, const UStateTreeState* Target)
{
	ViewModel.AddTransition(&Owner, EStateTreeTransitionTrigger::OnTick, Target ? EStateTreeTransitionType::GotoState : EStateTreeTransitionType::None, Target);
	return Owner.Transitions.IsEmpty() ? FGuid() : Owner.Transitions.Last().ID;
}

void RemoveTransition(FStateTreeViewModel& ViewModel, UStateTreeState& Owner, const FGuid& TransitionID)
{
	ViewModel.RemoveTransition(&Owner, TransitionID);
}

void RetargetTransition(UStateTreeState& Owner, const FGuid& TransitionID, const UStateTreeState& NewTarget)
{
	const int32 Index = Owner.Transitions.IndexOfByPredicate([&TransitionID](const FStateTreeTransition& Transition) { return Transition.ID == TransitionID; });
	if (Index == INDEX_NONE)
	{
		return;
	}

	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Transitions), GET_MEMBER_NAME_CHECKED(FStateTreeTransition, State) };
	Private::ModifyState(LOCTEXT("RetargetTransition", "Retarget Transition"), Owner, PropertyPath, Index, EPropertyChangeType::ValueSet, [&Owner, Index, &NewTarget]()
	{
		Owner.Transitions[Index].State = NewTarget.GetLinkToState();
	});
}

bool MoveTransition(UStateTreeState& Owner, const FGuid& TransitionID, const FGuid& AnchorTransitionID, bool bAfterAnchor)
{
	const int32 FromIndex = Owner.Transitions.IndexOfByPredicate([&TransitionID](const FStateTreeTransition& Transition) { return Transition.ID == TransitionID; });
	const int32 AnchorIndex = Owner.Transitions.IndexOfByPredicate([&AnchorTransitionID](const FStateTreeTransition& Transition) { return Transition.ID == AnchorTransitionID; });
	if (FromIndex == INDEX_NONE || AnchorIndex == INDEX_NONE || FromIndex == AnchorIndex)
	{
		return false;
	}
	if (Owner.Transitions[FromIndex].Priority != Owner.Transitions[AnchorIndex].Priority)
	{
		return false;
	}

	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Transitions) };
	Private::ModifyState(LOCTEXT("MoveTransition", "Reorder Transition"), Owner, PropertyPath, INDEX_NONE, EPropertyChangeType::ArrayMove, [&Owner, FromIndex, AnchorIndex, bAfterAnchor]()
	{
		FStateTreeTransition Moved = Owner.Transitions[FromIndex];
		Owner.Transitions.RemoveAt(FromIndex);
		const int32 AnchorAfterRemove = AnchorIndex > FromIndex ? AnchorIndex - 1 : AnchorIndex;
		Owner.Transitions.Insert(MoveTemp(Moved), bAfterAnchor ? AnchorAfterRemove + 1 : AnchorAfterRemove);
	});
	return true;
}

void AddEnterCondition(UStateTreeState& State, const UScriptStruct& ConditionStruct)
{
	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, EnterConditions) };
	Private::ModifyState(LOCTEXT("AddEnterCondition", "Add Enter Condition"), State, PropertyPath, State.EnterConditions.Num(), EPropertyChangeType::ArrayAdd, [&State, &ConditionStruct]()
	{
		State.K2_AddEnterCondition(const_cast<UScriptStruct*>(&ConditionStruct));
	});
}

void AddTask(UStateTreeState& State, const UScriptStruct& TaskStruct, ETaskPhase Phase)
{
	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Tasks) };
	Private::ModifyState(LOCTEXT("AddTask", "Add Task"), State, PropertyPath, State.Tasks.Num(), EPropertyChangeType::ArrayAdd, [&State, &TaskStruct, Phase]()
	{
		const FGuid NewID = State.K2_AddTask(const_cast<UScriptStruct*>(&TaskStruct));
		if (FStateTreeEditorNode* NewTask = State.Tasks.FindByPredicate([&NewID](const FStateTreeEditorNode& Node) { return Node.ID == NewID; }))
		{
			Private::WriteCallFrequency(*NewTask, Phase);
		}
	});
}

void DeleteNode(FStateTreeViewModel& ViewModel, UStateTreeState& State, const FGuid& NodeID)
{
	Private::FNodeLocation Location;
	if (!Private::LocateNode(State, NodeID, Location))
	{
		return;
	}

	// The view model's DeleteNode reaches enter conditions and tasks but not transition conditions
	if (!Location.IsTransitionCondition())
	{
		ViewModel.DeleteNode(&State, NodeID);
		Private::NotifyStateChanged(State, FPropertyChangedEvent(nullptr, EPropertyChangeType::ArrayRemove));
		return;
	}

	Private::ModifyState(LOCTEXT("DeleteTransitionCondition", "Delete Transition Condition"), State, Location.PropertyPath, Location.PathArrayIndex, EPropertyChangeType::ArrayRemove, [&State, &Location]()
	{
		Location.Array->RemoveAt(Location.Index);
		if (UStateTreeEditorData* EditorData = State.GetTypedOuter<UStateTreeEditorData>())
		{
			EditorData->Modify();
			EditorData->RemoveInvalidBindings();
		}
	});
}

void AddTransitionCondition(UStateTreeState& Owner, const FGuid& TransitionID, const UScriptStruct& ConditionStruct)
{
	const int32 TransitionIndex = Owner.Transitions.IndexOfByPredicate([&TransitionID](const FStateTreeTransition& Transition) { return Transition.ID == TransitionID; });
	if (TransitionIndex == INDEX_NONE)
	{
		return;
	}

	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Transitions), GET_MEMBER_NAME_CHECKED(FStateTreeTransition, Conditions) };
	Private::ModifyState(LOCTEXT("AddTransitionCondition", "Add Transition Condition"), Owner, PropertyPath, TransitionIndex, EPropertyChangeType::ArrayAdd, [&Owner, TransitionIndex, &ConditionStruct]()
	{
		Owner.Transitions[TransitionIndex].Conditions.AddDefaulted_GetRef().InitializeAs(&Owner, &ConditionStruct);
	});
}

bool MoveNode(UStateTreeState& State, const FGuid& NodeID, const FGuid& AnchorNodeID, bool bAfterAnchor, TOptional<ETaskPhase> NewPhase)
{
	Private::FNodeLocation From;
	Private::FNodeLocation Anchor;
	if (NodeID == AnchorNodeID || !Private::LocateNode(State, NodeID, From) || !Private::LocateNode(State, AnchorNodeID, Anchor) || From.Array != Anchor.Array)
	{
		return false;
	}

	Private::ModifyState(LOCTEXT("MoveNode", "Reorder"), State, From.PropertyPath, From.PathArrayIndex, EPropertyChangeType::ArrayMove, [&From, &Anchor, bAfterAnchor, NewPhase]()
	{
		FStateTreeEditorNode Moved = MoveTemp(From.GetNode());
		From.Array->RemoveAt(From.Index);
		const int32 AnchorIndex = Anchor.Index > From.Index ? Anchor.Index - 1 : Anchor.Index;
		const int32 InsertIndex = From.Array->Insert(MoveTemp(Moved), bAfterAnchor ? AnchorIndex + 1 : AnchorIndex);
		if (NewPhase.IsSet())
		{
			Private::WriteCallFrequency((*From.Array)[InsertIndex], NewPhase.GetValue());
		}
	});
	return true;
}

bool MoveModifier(UStateTreeState& State, int32 FromIndex, int32 ToIndex)
{
	int32 TaskIndex = INDEX_NONE;
	const FUAFAnimNodeDescEx* AnimNode = Private::FindAnimNodeDesc(State, TaskIndex);
	if (AnimNode == nullptr || FromIndex == ToIndex || !AnimNode->GetModifiers().IsValidIndex(FromIndex) || !AnimNode->GetModifiers().IsValidIndex(ToIndex))
	{
		return false;
	}

	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Tasks) };
	Private::ModifyState(LOCTEXT("MoveModifier", "Reorder Modifier"), State, PropertyPath, TaskIndex, EPropertyChangeType::ValueSet, [&State, FromIndex, ToIndex]()
	{
		int32 Unused = INDEX_NONE;
		FUAFAnimNodeDescEx* MutableAnimNode = Private::FindAnimNodeDesc(State, Unused);
		TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>> Modifiers = MutableAnimNode->GetModifiers();
		TInstancedStruct<FUAFModifierAnimNodeDesc> Moved = MoveTemp(Modifiers[FromIndex]);
		Modifiers.RemoveAt(FromIndex);
		Modifiers.Insert(MoveTemp(Moved), ToIndex);
		MutableAnimNode->SetModifiers(Modifiers);
	});
	return true;
}

bool CanChangeTaskPhase(const FStateTreeEditorNode& Node)
{
	return FindCallFrequencyProperty(Node.Node.GetScriptStruct()) != nullptr;
}

bool SetTaskPhase(UStateTreeState& State, const FGuid& NodeID, ETaskPhase Phase)
{
	Private::FNodeLocation Location;
	EStateTreeFunctionCallFrequency Frequency;
	if (!Private::LocateNode(State, NodeID, Location) || !CanChangeTaskPhase(Location.GetNode()) || !Private::TryGetCallFrequency(Phase, Frequency))
	{
		return false;
	}

	Private::ModifyState(LOCTEXT("SetTaskPhase", "Move Task To Phase"), State, Location.PropertyPath, Location.PathArrayIndex, EPropertyChangeType::ValueSet, [&Location, Phase]()
	{
		Private::WriteCallFrequency(Location.GetNode(), Phase);
	});
	return true;
}

bool CanInvertCondition(const FStateTreeEditorNode& Node)
{
	return FindInvertProperty(Node.Node.GetScriptStruct()) || FindInvertProperty(Node.Instance.GetScriptStruct());
}

bool ToggleConditionInverted(UStateTreeState& State, const FGuid& NodeID)
{
	Private::FNodeLocation Location;
	if (!Private::LocateNode(State, NodeID, Location) || !CanInvertCondition(Location.GetNode()))
	{
		return false;
	}

	Private::ModifyState(LOCTEXT("ToggleConditionInverted", "Flip Condition"), State, Location.PropertyPath, Location.PathArrayIndex, EPropertyChangeType::ValueSet, [&Location]()
	{
		FStateTreeEditorNode* Node = &Location.GetNode();
		const bool bOnNode = FindInvertProperty(Node->Node.GetScriptStruct()) != nullptr;
		FInstancedStruct& Owner = bOnNode ? Node->Node : Node->Instance;
		const FProperty* InvertProperty = FindInvertProperty(Owner.GetScriptStruct());
		SetInvertValue(*InvertProperty, Owner.GetMutableMemory(), !GetInvertValue(*InvertProperty, Owner.GetMemory()));
	});
	return true;
}

void AddModifier(UStateTreeState& State, const UScriptStruct& ModifierStruct)
{
	int32 TaskIndex = INDEX_NONE;
	if (Private::FindAnimNodeDesc(State, TaskIndex) == nullptr)
	{
		return;
	}

	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Tasks) };
	Private::ModifyState(LOCTEXT("AddModifier", "Add Modifier"), State, PropertyPath, TaskIndex, EPropertyChangeType::ValueSet, [&State, &ModifierStruct]()
	{
		int32 Unused = INDEX_NONE;
		FUAFAnimNodeDescEx* AnimNode = Private::FindAnimNodeDesc(State, Unused);
		TInstancedStruct<FUAFModifierAnimNodeDesc> Modifier;
		Modifier.InitializeAsScriptStruct(&ModifierStruct);
		AnimNode->AddModifier(Modifier);
	});
}

void RemoveModifier(UStateTreeState& State, int32 ModifierIndex)
{
	int32 TaskIndex = INDEX_NONE;
	const FUAFAnimNodeDescEx* AnimNode = Private::FindAnimNodeDesc(State, TaskIndex);
	if (AnimNode == nullptr || !AnimNode->GetModifiers().IsValidIndex(ModifierIndex))
	{
		return;
	}

	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Tasks) };
	Private::ModifyState(LOCTEXT("RemoveModifier", "Remove Modifier"), State, PropertyPath, TaskIndex, EPropertyChangeType::ValueSet, [&State, ModifierIndex]()
	{
		int32 Unused = INDEX_NONE;
		FUAFAnimNodeDescEx* MutableAnimNode = Private::FindAnimNodeDesc(State, Unused);
		TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>> Modifiers = MutableAnimNode->GetModifiers();
		Modifiers.RemoveAt(ModifierIndex);
		MutableAnimNode->SetModifiers(Modifiers);
	});
}

int32 SetStateType(UStateTreeState& State, EStateTreeStateType NewType)
{
	if (State.Type == NewType || State.Parent == nullptr)
	{
		return INDEX_NONE;
	}

	const int32 TasksCleared = NewType == EStateTreeStateType::Group ? State.Tasks.Num() : 0;
	static const FName PropertyPath[] = { GET_MEMBER_NAME_CHECKED(UStateTreeState, Type) };
	Private::ModifyState(NewType == EStateTreeStateType::Group ? LOCTEXT("MakeGroup", "Make Group") : LOCTEXT("MakeState", "Make State"), State, PropertyPath, INDEX_NONE, EPropertyChangeType::ValueSet, [&State, NewType]()
	{
		State.Type = NewType;
	});
	return TasksCleared;
}

void RenameState(FStateTreeViewModel& ViewModel, UStateTreeState& State, const FText& NewName)
{
	const FString Trimmed = NewName.ToString().TrimStartAndEnd();
	if (!Trimmed.IsEmpty() && FName(*Trimmed) != State.Name)
	{
		ViewModel.RenameState(&State, FName(*Trimmed));
	}
}

TArray<const UScriptStruct*> GetPickableNodeStructs(const FStateTreeViewModel& ViewModel, ENodePickerKind Kind)
{
	TArray<const UScriptStruct*> Structs = Private::GatherNodeStructs(ViewModel.GetStateTreeSchema(), Kind);
	auto CategoryOf = [](const UScriptStruct& Struct)
	{
		FString Category = Struct.GetMetaData(TEXT("Category"));
		Category.Split(TEXT("|"), &Category, nullptr);
		return Category.TrimStartAndEnd();
	};
	Structs.Sort([&CategoryOf](const UScriptStruct& A, const UScriptStruct& B)
	{
		const FString CategoryA = CategoryOf(A);
		const FString CategoryB = CategoryOf(B);
		return CategoryA != CategoryB ? CategoryA < CategoryB : A.GetDisplayNameText().CompareTo(B.GetDisplayNameText()) < 0;
	});
	return Structs;
}

TSharedRef<SWidget> MakeNodePickerMenu(const FStateTreeViewModel& ViewModel, ENodePickerKind Kind, TFunction<void(const UScriptStruct&)> OnPicked)
{
	TArray<FPickerSection> Sections;
	FString CurrentCategory;
	for (const UScriptStruct* Struct : GetPickableNodeStructs(ViewModel, Kind))
	{
		FString Category = Struct->GetMetaData(TEXT("Category"));
		Category.Split(TEXT("|"), &Category, nullptr);
		Category.TrimStartAndEndInline();
		if (Sections.IsEmpty() || Category != CurrentCategory)
		{
			Sections.AddDefaulted_GetRef().Heading = Category.IsEmpty() ? LOCTEXT("Choose", "Choose") : FText::FromString(Category);
			CurrentCategory = Category;
		}
		Sections.Last().Entries.Add({ Struct->GetDisplayNameText(), FText::GetEmpty(), [OnPicked, WeakStruct = TWeakObjectPtr<const UScriptStruct>(Struct)]()
		{
			if (const UScriptStruct* PickedStruct = WeakStruct.Get())
			{
				OnPicked(*PickedStruct);
			}
		} });
	}
	return SNew(SStateTreeUXPicker).Sections(MoveTemp(Sections)).EmptyText(LOCTEXT("NothingToPick", "(nothing this schema allows)"));
}

TSharedRef<SWidget> MakeStatePickerMenu(const FStateTreeViewModel& ViewModel, const FText& Heading, bool bIncludeNone, TFunction<void(UStateTreeState*)> OnPicked)
{
	TArray<TWeakObjectPtr<UStateTreeState>> SubTrees;
	ViewModel.GetSubTrees(SubTrees);

	TArray<UStateTreeState*> States;
	for (const TWeakObjectPtr<UStateTreeState>& SubTree : SubTrees)
	{
		if (UStateTreeState* Root = SubTree.Get())
		{
			// The Root is the tree itself; transitions run between the states inside it
			for (UStateTreeState* Child : Root->Children)
			{
				if (Child)
				{
					Private::CollectStates(*Child, States);
				}
			}
		}
	}

	FPickerSection Section;
	Section.Heading = Heading;
	if (bIncludeNone)
	{
		Section.Entries.Add({ LOCTEXT("NoneTarget", "\u2014 None \u2014"), LOCTEXT("NoneTargetTip", "A transition with no target"), [OnPicked]() { OnPicked(nullptr); } });
	}
	for (UStateTreeState* State : States)
	{
		Section.Entries.Add({ GetStatePath(*State), FText::GetEmpty(), [OnPicked, WeakState = TWeakObjectPtr<UStateTreeState>(State)]()
		{
			if (UStateTreeState* PickedState = WeakState.Get())
			{
				OnPicked(PickedState);
			}
		} });
	}
	return SNew(SStateTreeUXPicker).Sections({ MoveTemp(Section) }).EmptyText(LOCTEXT("NoStates", "(no states yet)"));
}

void ShowRenamePopup(const TSharedRef<SWidget>& Parent, FStateTreeViewModel& ViewModel, UStateTreeState& State)
{
	const TSharedRef<SEditableTextBox> Field = SNew(SEditableTextBox)
		.AddMetaData<FTagMetaData>(FTagMetaData("UX.RenamePopup"))
		.Style(&FStyle::RenameTextBoxStyle())
		.Text(FText::FromName(State.Name))
		.SelectAllTextWhenFocused(true)
		.OnTextCommitted_Lambda([WeakViewModel = ViewModel.AsWeak(), WeakState = TWeakObjectPtr<UStateTreeState>(&State)](const FText& NewName, ETextCommit::Type CommitType)
		{
			const TSharedPtr<FStateTreeViewModel> PinnedViewModel = WeakViewModel.Pin();
			if (CommitType == ETextCommit::OnEnter && PinnedViewModel.IsValid() && WeakState.IsValid())
			{
				RenameState(*PinnedViewModel, *WeakState.Get(), NewName);
			}
			FSlateApplication::Get().DismissAllMenus();
		});
	ShowMenuAtCursor(Parent, SNew(SBox).MinDesiredWidth(180.0f).Padding(4.0f)[Field]);
	FSlateApplication::Get().SetKeyboardFocus(Field, EFocusCause::SetDirectly);
}

void OpenNewTransitionPicker(const TSharedRef<SWidget>& Parent, FStateTreeViewModel& ViewModel, UStateTreeState& Owner, bool bFromKey)
{
	if (Owner.Parent == nullptr)
	{
		ShowToast(LOCTEXT("RootTransition", "The root is the tree itself \u2014 transitions run between states."));
		return;
	}
	const TSharedRef<SWidget> Picker = MakeStatePickerMenu(ViewModel, LOCTEXT("NewTransitionTarget", "New transition target"), true,
		[WeakViewModel = ViewModel.AsWeak(), WeakOwner = TWeakObjectPtr<UStateTreeState>(&Owner)](UStateTreeState* Target)
		{
			const TSharedPtr<FStateTreeViewModel> MenuViewModel = WeakViewModel.Pin();
			if (MenuViewModel.IsValid() && WeakOwner.IsValid())
			{
				AddTransition(*MenuViewModel, *WeakOwner.Get(), Target);
			}
		});
	if (bFromKey)
	{
		ShowMenuForKey(Parent, Picker);
	}
	else
	{
		ShowMenuAtCursor(Parent, Picker);
	}
}
}

#undef LOCTEXT_NAMESPACE
