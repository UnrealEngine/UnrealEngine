// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tasks/UAFStateTreeSetVariableTask.h"

#include "Param/ParamType.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeLinker.h"
#include "UAFAssetInstance.h"
#include "UAFStateTreeContext.h"
#include "Variables/UAFVariableWarnings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFStateTreeSetVariableTask)

#define LOCTEXT_NAMESPACE "UAFStateTreeSetVariableTask"

namespace UE::UAF::StateTree::Private
{
	// The compile and the write both report a value that has no single property to write.
	static FText GetValueNotSetUpText()
	{
		return LOCTEXT("NoValue", "The value to write is not set up. Select the variable again.");
	}

	// The compile and the write both report a task with no variable.
	static FText GetNoVariableText()
	{
		return LOCTEXT("NoVariable", "No variable is selected to write.");
	}

	// Whether VariablesOwner can read the variable of InstanceData that it refused to write.
	// A readable variable that can't be written is read-only inside UAF, as Input variables are.
	// Reading it tells, whatever scopes are read-only.
	// A type mismatch counts as readable: the write refuses a read-only variable before it compares types, so a stale value can still reach here.
	static bool CanReadVariable(const FUAFStateTreeSetVariableTaskInstanceData& InstanceData, const FUAFAssetInstance& VariablesOwner)
	{
		const FPropertyBagPropertyDesc* ValueDesc = InstanceData.GetValueDesc();
		if (ValueDesc == nullptr)
		{
			return false;
		}

		// The read goes to a copy, because the task's value must not change.
		FInstancedPropertyBag ScratchValue = InstanceData.Value;
		uint8* ScratchMemory = ValueDesc->CachedProperty->ContainerPtrToValuePtr<uint8>(ScratchValue.GetMutableValue().GetMemory());
		const EPropertyBagResult Result = VariablesOwner.GetVariable(InstanceData.Variable, FAnimNextParamType::FromPropertyBagPropertyDesc(*ValueDesc),
			TArrayView<uint8>(ScratchMemory, ValueDesc->CachedProperty->GetSize()), ValueDesc->CachedProperty);
		return Result == EPropertyBagResult::Success || Result == EPropertyBagResult::TypeMismatch;
	}

	// Whether the bag migration can carry a value from OldDesc to NewDesc without breaking NewDesc's base class.
	// The migration checks an object against its new class, but copies a class, soft class or soft object of the same kind unchecked.
	static bool CanMigrateValue(const FPropertyBagPropertyDesc& OldDesc, const FPropertyBagPropertyDesc& NewDesc)
	{
		const bool bCopiedUnchecked = NewDesc.ValueType == EPropertyBagPropertyType::Class || NewDesc.ValueType == EPropertyBagPropertyType::SoftClass
			|| NewDesc.ValueType == EPropertyBagPropertyType::SoftObject;
		if (!bCopiedUnchecked || OldDesc.ValueType != NewDesc.ValueType)
		{
			return true;
		}
		const UClass* OldClass = Cast<UClass>(OldDesc.ValueTypeObject);
		const UClass* NewClass = Cast<UClass>(NewDesc.ValueTypeObject);
		return OldClass != nullptr && NewClass != nullptr && OldClass->IsChildOf(NewClass);
	}

	static FString GetFailedWriteReason(EPropertyBagResult Result, const FUAFStateTreeSetVariableTaskInstanceData& InstanceData, const FUAFAssetInstance& VariablesOwner)
	{
		const FAnimNextVariableReference& Variable = InstanceData.Variable;
		switch (Result)
		{
		case EPropertyBagResult::PropertyNotFound:
			if (CanReadVariable(InstanceData, VariablesOwner))
			{
				return TEXT("The variable is read-only inside UAF, as Input variables are. Write an Internal or Output variable instead.");
			}
			// A reference from legacy content can have a name and no provider, and no Shared Variables entry can fix that.
			if (Variable.GetObject() == nullptr)
			{
				return TEXT("The variable names no provider. Select the variable again.");
			}
			// The write resolves through the variables owner, so a linked tree's own Shared Variables entries don't help it.
			return FString::Printf(TEXT("Check that the variable still exists and that '%ls' or one of the assets running it has a Shared Variables entry for '%ls'."),
				*VariablesOwner.GetAssetName().ToString(), *GetNameSafe(Variable.GetObject()));
		case EPropertyBagResult::TypeMismatch:
			return TEXT("The value's type does not match the variable's. Compile the tree to update it.");
		default:
			return FString::Printf(TEXT("The write returned error %d."), static_cast<int32>(Result));
		}
	}

	// Where the processed task runs, and whether its Failed result fails its state or tree.
	struct FTaskLocation
	{
		// Null for a global task, and when the task's state can't be found.
		const FCompactStateTreeState* State = nullptr;
		bool bIsGlobalTask = false;
		bool bIsConsideredForCompletion = true;
	};

	// Finds the task from its node index in Frame's tree.
	// The processed state can't tell, because a linked tree's global tasks start while a state of the parent tree is processed.
	static FTaskLocation FindTaskLocation(const FStateTreeExecutionContext& Context, const FStateTreeExecutionFrame* Frame)
	{
		FTaskLocation Location;
		const UStateTree* StateTree = Frame ? Frame->StateTree.Get() : nullptr;
		const int32 TaskIndex = Context.GetCurrentlyProcessedNodeIndex().AsInt32();
		if (StateTree == nullptr || TaskIndex == INDEX_NONE)
		{
			return Location;
		}

		const int32 GlobalTasksBegin = StateTree->GetGlobalTasksBegin();
		if (TaskIndex >= GlobalTasksBegin && TaskIndex < GlobalTasksBegin + StateTree->GetGlobalTasksNum())
		{
			Location.bIsGlobalTask = true;
			Location.bIsConsideredForCompletion = Frame->ActiveTasksStatus.GetStatus(TNotNull<const UStateTree*>(StateTree)).IsConsideredForCompletion(TaskIndex - GlobalTasksBegin);
			return Location;
		}

		for (int32 ActiveStateIndex = 0; ActiveStateIndex < Frame->ActiveStates.Num(); ++ActiveStateIndex)
		{
			const FCompactStateTreeState* State = StateTree->GetStateFromHandle(Frame->ActiveStates[ActiveStateIndex]);
			if (State != nullptr && TaskIndex >= State->TasksBegin && TaskIndex < State->TasksBegin + State->TasksNum)
			{
				Location.State = State;
				Location.bIsConsideredForCompletion = Frame->ActiveTasksStatus.GetStatus(*State).IsConsideredForCompletion(TaskIndex - State->TasksBegin);
				return Location;
			}
		}
		return Location;
	}

	// Only a failed write of an Input variable logs anything else.
	// Warns once per variables owner, provider and variable (see ShouldWarnOnce), because a write can run every tick.
	// The key is the asset that the reason asks to fix, so each owner that runs the tree warns.
	// VariablesOwner is null when the tree doesn't run in a UAF asset instance, and the tree is the key then.
	// Calls GetReason only when it logs the warning.
	static void WarnFailedWrite(const FStateTreeExecutionContext& Context, const FUAFAssetInstance* VariablesOwner, const FAnimNextVariableReference& Variable,
		EStateTreeFunctionCallFrequency Frequency, TFunctionRef<FString()> GetReason)
	{
#if !NO_LOGGING
		// A task in a linked tree reports the linked tree's own asset, not the root tree.
		const FStateTreeExecutionFrame* Frame = Context.GetCurrentlyProcessedFrame();
		const UStateTree* StateTree = Frame ? Frame->StateTree.Get() : static_cast<const UStateTree*>(Context.GetStateTree());
		const UObject* OwnerAsset = VariablesOwner != nullptr ? VariablesOwner->GetAssetObject() : nullptr;
		if (!ShouldWarnOnce(EVariableWarning::FailedWrite, OwnerAsset != nullptr ? OwnerAsset : StateTree, Variable))
		{
			return;
		}

		// Name the UAF State Tree asset that owns the inner State Tree, because users know that name.
		const UObject* TreeAsset = StateTree ? StateTree->GetOuter() : nullptr;
		const FTaskLocation Location = FindTaskLocation(Context, Frame);
		const FString LocationText = Location.bIsGlobalTask ? FString(TEXT("global task"))
			: Location.State ? FString::Printf(TEXT("state '%ls'"), *Location.State->Name.ToString()) : FString(TEXT("unknown state"));
		// The tree uses the result of On Enter and On Tick only, and only from a task considered for completion.
		const bool bFailureIsUsed = (Frequency == EStateTreeFunctionCallFrequency::OnEnter || Frequency == EStateTreeFunctionCallFrequency::OnTick)
			&& Location.bIsConsideredForCompletion;
		// A linked tree's global tasks start when the parent selects the linked state, so a failed On Enter write refuses that selection.
		// A failed On Tick write completes the parent's linked state, not the whole tree.
		const bool bIsLinkedTree = Context.GetCurrentlyProcessedParentFrame() != nullptr;
		const TCHAR* LinkedTreeConsequence = Frequency == EStateTreeFunctionCallFrequency::OnEnter ? TEXT("so the linked state can't be entered") : TEXT("so the linked state fails");
		const TCHAR* Consequence = !bFailureIsUsed ? TEXT("so it keeps its value")
			: !Location.bIsGlobalTask ? TEXT("so the state fails")
			: bIsLinkedTree ? LinkedTreeConsequence : TEXT("so the tree fails");
		UE_LOGF(LogAnimation, Warning, "UAF Set Variable in '%ls' (%ls) could not write variable '%ls' of '%ls', %ls. %ls",
			*GetNameSafe(TreeAsset), *LocationText, *Variable.GetName().ToString(), *GetNameSafe(Variable.GetObject()), Consequence, *GetReason());
#endif
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FUAFStateTreeSetVariableTask

bool FUAFStateTreeSetVariableTask::Link(FStateTreeLinker& Linker)
{
	Linker.LinkExternalData(ContextHandle);
	return true;
}

EStateTreeRunStatus FUAFStateTreeSetVariableTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	if (CallFunctionFrequency != EStateTreeFunctionCallFrequency::OnEnter)
	{
		return Super::EnterState(Context, Transition);
	}

	return SetVariable(Context);
}

void FUAFStateTreeSetVariableTask::StateCompleted(FStateTreeExecutionContext& Context, const EStateTreeRunStatus CompletionStatus, const FStateTreeActiveStates& CompletedActiveStates) const
{
	if (CallFunctionFrequency != EStateTreeFunctionCallFrequency::OnCompleted)
	{
		Super::StateCompleted(Context, CompletionStatus, CompletedActiveStates);
		return;
	}

	SetVariable(Context);
}

void FUAFStateTreeSetVariableTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	if (CallFunctionFrequency != EStateTreeFunctionCallFrequency::OnExit)
	{
		Super::ExitState(Context, Transition);
		return;
	}

	SetVariable(Context);
}

EStateTreeRunStatus FUAFStateTreeSetVariableTask::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const
{
	if (CallFunctionFrequency != EStateTreeFunctionCallFrequency::OnTick)
	{
		return Super::Tick(Context, DeltaTime);
	}

	return SetVariable(Context);
}

#if WITH_EDITOR
EDataValidationResult FUAFStateTreeSetVariableTask::Compile(UE::StateTree::ICompileNodeContext& CompileContext)
{
	using namespace UE::UAF::StateTree::Private;

	// A disabled task never runs, so it can't fail a write.
	const FInstanceDataType* InstanceData = CompileContext.GetInstanceDataView().GetPtr<FInstanceDataType>();
	if (InstanceData == nullptr || !bTaskEnabled)
	{
		return EDataValidationResult::NotValidated;
	}

	// The UAF asset compile checks whether the assets running the tree can write the variable.
	if (InstanceData->Variable.IsNone())
	{
		CompileContext.AddValidationError(GetNoVariableText());
		return EDataValidationResult::Invalid;
	}
	if (InstanceData->GetValueDesc() == nullptr)
	{
		CompileContext.AddValidationError(GetValueNotSetUpText());
		return EDataValidationResult::Invalid;
	}
	return EDataValidationResult::Valid;
}

void FUAFStateTreeSetVariableTask::PostEditInstanceDataChangeChainProperty(const FPropertyChangedChainEvent& PropertyChangedEvent, FStateTreeDataView InstanceDataView)
{
	FInstanceDataType* InstanceData = InstanceDataView.GetMutablePtr<FInstanceDataType>();
	if (!InstanceData)
	{
		return;
	}

	// Only reshape the Value bag when Variable itself has changed
	if (PropertyChangedEvent.GetMemberPropertyName() != GET_MEMBER_NAME_CHECKED(FUAFStateTreeSetVariableTaskInstanceData, Variable))
	{
		return;
	}

	const FProperty* VariableProperty = InstanceData->Variable.ResolveProperty();
	if (VariableProperty == nullptr)
	{
		InstanceData->Value.Reset();
		return;
	}

	// A different variable starts from its default value.
	UpdateValueToVariable(*InstanceData, FAnimNextParamType::FromProperty(VariableProperty), EValueUpdate::ResetValue, VariableProperty);
}

bool FUAFStateTreeSetVariableTask::UpdateValueToVariable(FInstanceDataType& InstanceData, const FAnimNextParamType& VariableType, EValueUpdate ValueUpdate,
	const FProperty* MetaDataSource, UObject* OwnerToModify)
{
	if (!VariableType.IsValid())
	{
		return false;
	}

	// Compare types the way the write compares them.
	// Compare names too, because the name labels the value in the details panel.
	const FPropertyBagPropertyDesc* OldDesc = InstanceData.GetValueDesc();
	const bool bValueFits = OldDesc && OldDesc->Name == InstanceData.Variable.GetName() && FAnimNextParamType::FromPropertyBagPropertyDesc(*OldDesc) == VariableType;

	FPropertyBagPropertyDesc NewDesc(InstanceData.Variable.GetName(), VariableType.GetContainerType(), VariableType.GetValueType(), VariableType.GetValueTypeObject());
	bool bMetaDataFits = true;
#if WITH_EDITORONLY_DATA
	// The details panel takes the value's clamps, units and tooltip from its desc, as for a desc built from the property.
	if (MetaDataSource != nullptr)
	{
		NewDesc.MetaData = FPropertyBagPropertyDesc(NewDesc.Name, MetaDataSource).MetaData;
		bMetaDataFits = OldDesc && OldDesc->MetaData == NewDesc.MetaData;
	}
#endif
	// A correct value is left alone, so a compile doesn't rebuild it every time.
	if (bValueFits && bMetaDataFits)
	{
		return false;
	}

	// Keeping the old property's ID lets the migration copy the value across, converting it where it can.
	// A value that only needs new metadata keeps it whatever ValueUpdate is, because it is the same variable.
	// A value the migration can't check against a new base class starts from the default instead.
	if (OldDesc && (bValueFits || (ValueUpdate == EValueUpdate::ConvertValue && UE::UAF::StateTree::Private::CanMigrateValue(*OldDesc, NewDesc))))
	{
		NewDesc.ID = OldDesc->ID;
	}
	if (OwnerToModify != nullptr)
	{
		OwnerToModify->Modify();
	}
	FInstancedPropertyBag NewBag;
	NewBag.AddProperties({ NewDesc });
	InstanceData.Value.MigrateToNewBagInstance(NewBag);
	return true;
}
#endif // WITH_EDITOR

EStateTreeRunStatus FUAFStateTreeSetVariableTask::SetVariable(FStateTreeExecutionContext& Context) const
{
	using namespace UE::UAF::StateTree::Private;

	const FInstanceDataType& InstanceData = Context.GetInstanceData<FInstanceDataType>(*this);
	FUAFStateTreeContext& ExecContext = Context.GetExternalData(ContextHandle);
	FUAFAssetInstance* VariablesOwner = ExecContext.GetVariablesOwner();

	// The State Tree compile rejects a task without a variable or value.
	// These checks catch data that skipped that compile.
	if (InstanceData.Variable.IsNone())
	{
		WarnFailedWrite(Context, VariablesOwner, InstanceData.Variable, CallFunctionFrequency, [] { return GetNoVariableText().ToString(); });
		return EStateTreeRunStatus::Failed;
	}

	const FPropertyBagPropertyDesc* ValueDesc = InstanceData.GetValueDesc();
	if (ValueDesc == nullptr)
	{
		WarnFailedWrite(Context, VariablesOwner, InstanceData.Variable, CallFunctionFrequency, [] { return GetValueNotSetUpText().ToString(); });
		return EStateTreeRunStatus::Failed;
	}

	if (VariablesOwner == nullptr)
	{
		WarnFailedWrite(Context, VariablesOwner, InstanceData.Variable, CallFunctionFrequency, [] { return FString(TEXT("The tree is not running in a UAF asset instance.")); });
		return EStateTreeRunStatus::Failed;
	}

	const uint8* BagMemory = InstanceData.Value.GetValue().GetMemory();
	const uint8* PropMemory = ValueDesc->CachedProperty->ContainerPtrToValuePtr<uint8>(BagMemory);

	const FAnimNextParamType VarType = FAnimNextParamType::FromPropertyBagPropertyDesc(*ValueDesc);

	const EPropertyBagResult Result = VariablesOwner->SetVariable(InstanceData.Variable, VarType, TConstArrayView<uint8>(PropMemory, ValueDesc->CachedProperty->GetSize()));
	if (Result != EPropertyBagResult::Success)
	{
		WarnFailedWrite(Context, VariablesOwner, InstanceData.Variable, CallFunctionFrequency,
			[Result, &InstanceData, VariablesOwner] { return GetFailedWriteReason(Result, InstanceData, *VariablesOwner); });
		return EStateTreeRunStatus::Failed;
	}

	return EStateTreeRunStatus::Running;
}

#undef LOCTEXT_NAMESPACE
