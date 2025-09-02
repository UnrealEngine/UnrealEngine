// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateBindingCompiler.h"
#include "Functions/SceneStateFunction.h"
#include "Misc/EnumerateRange.h"
#include "SceneStateBindingFunction.h"
#include "SceneStateBindingUtils.h"
#include "SceneStateBlueprint.h"
#include "SceneStateBlueprintCompilerContext.h"
#include "SceneStateEventSchema.h"
#include "SceneStateGeneratedClass.h"
#include "SceneStatePropertyReference.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Tasks/SceneStateBlueprintableTask.h"
#include "Tasks/SceneStateTaskBindingExtension.h"

#define LOCTEXT_NAMESPACE "SceneStateBindingCompiler"

namespace UE::SceneState::Editor
{

namespace Private
{

/** Returns whether the given BindingDesc+Path is a struct property of the given struct type */
bool IsStructPropertyOfType(const UStruct* InStruct, const FSceneStateBindingDesc& InBindingDesc, const FPropertyBindingPath& InBindingPath)
{
	TArray<FPropertyBindingPathIndirection> Indirections;
	if (InBindingPath.ResolveIndirections(InBindingDesc.Struct, Indirections) && !Indirections.IsEmpty())
	{
		const FProperty* TargetProperty = Indirections.Last().GetProperty();
		check(TargetProperty);
		if (const FStructProperty* TargetStructProperty = CastField<FStructProperty>(TargetProperty))
		{
			return TargetStructProperty->Struct->IsChildOf(InStruct);
		}
	}
	return false;
}

/**
 * Returns the preferred batching type for a given binding
 * @param InBindingCollection the collection containing the binding to check
 * @param InBinding the binding to check
 * @return the type of batching that should be performed for the given binding
 */
EDataAccessType GetBindingBatchingType(const FSceneStateBindingCollection& InBindingCollection, const FSceneStateBinding& InBinding)
{
	if (const FSceneStateBindingDesc* TargetDesc = InBindingCollection.FindBindingDesc(InBinding.TargetDataHandle))
	{
		if (IsStructPropertyOfType(FSceneStatePropertyReference::StaticStruct(), *TargetDesc, InBinding.GetTargetPath()))
		{
			return EDataAccessType::Reference;
		}
		return EDataAccessType::Copy;
	}
	return EDataAccessType::None;
}

} // UE::SceneState::Editor::Private

FBindingCompiler::FBindingCompiler(FBlueprintCompilerContext& InContext, USceneStateBlueprint* InBlueprint, USceneStateGeneratedClass* InGeneratedClass)
	: Context(InContext)
	, Blueprint(InBlueprint)
	, Class(InGeneratedClass)
	, BindingFunctionCompiler(InGeneratedClass)
{
}

void FBindingCompiler::Compile()
{
	check(Blueprint && Class);

	// Initial estimate count of the binding descs
	const int32 BindingDescInitialCount = 1 + Class->Tasks.Num() + Class->EventHandlers.Num() + Class->TransitionParameters.Num();

	// Copy Editor Bindings and reserve for the binding descs to add
	Class->BindingCollection.Bindings = Blueprint->BindingCollection.Bindings;
	Class->BindingCollection.BindingDescs.Empty(BindingDescInitialCount);

	ValidBindingMap.Reserve(BindingDescInitialCount);

	BindingFunctionCompiler.Compile();

	AddRootBindingDesc();
	AddStateMachineBindingDescs();
	AddTransitionBindingDescs();
	AddTaskBindingDescs();
	AddEventHandlerBindingDescs();
	AddFunctionBindingDescs();

	RemoveInvalidBindings();

	ResolveBindingDataHandles();

	GroupBindings();
	CompileCopies();
	CompileReferences();
}

void FBindingCompiler::AddDataView(const FSceneStateBindingDataHandle& InDataHandle, FPropertyBindingDataView InDataView)
{
	TemplateDataViewMap.Add(InDataHandle, InDataView);
}

void FBindingCompiler::AddBindingDesc(FSceneStateBindingDesc&& InBindingDesc)
{
	// Record this binding in the valid binding map. This will be used to then remove all the invalid bindings from the collection
	// The binding data view can be filled in with null memory, as only the struct is required for resolution
	ValidBindingMap.Add(InBindingDesc.ID, FPropertyBindingDataView(InBindingDesc.Struct, nullptr));

	Class->BindingCollection.BindingDescs.Add(MoveTemp(InBindingDesc));
}

void FBindingCompiler::AddRootBindingDesc()
{
	FSceneStateBindingDesc BindingDesc = Blueprint->CreateRootBinding();

	// Set the Struct to the New Class during compilation
	BindingDesc.Struct = Class;
	BindingDesc.DataHandle = FSceneStateBindingDataHandle(ESceneStateDataType::Root);

	AddBindingDesc(MoveTemp(BindingDesc));
}

void FBindingCompiler::AddStateMachineBindingDescs()
{
	for (const TPair<FGuid, uint16>& Pair : Class->StateMachineIdToIndex)
	{
		const uint16 StateMachineIndex = Pair.Value;

		const FSceneStateMachine& StateMachine = Class->StateMachines[StateMachineIndex];
		if (!StateMachine.Parameters.IsValid())
		{
			continue;
		}

		FSceneStateBindingDesc BindingDesc;
		BindingDesc.ID = Pair.Key;
		BindingDesc.Name = TEXT("State Machine Parameters");
		BindingDesc.Struct = StateMachine.Parameters.GetPropertyBagStruct();
		BindingDesc.DataHandle = FSceneStateBindingDataHandle(ESceneStateDataType::StateMachine, StateMachineIndex);

		AddBindingDesc(MoveTemp(BindingDesc));
	}
}

void FBindingCompiler::AddTransitionBindingDescs()
{
	for (const TPair<uint16, FInstancedPropertyBag>& Pair : Class->TransitionParameters)
	{
		const uint16 TransitionIndex = Pair.Key;

		const FSceneStateTransitionMetadata& TransitionMetadata = Class->TransitionMetadata[TransitionIndex];

		FSceneStateBindingDesc BindingDesc;
		BindingDesc.ID = TransitionMetadata.ParametersId;
		BindingDesc.Name = TEXT("Transition Parameters");
		BindingDesc.Struct = Pair.Value.GetPropertyBagStruct();
		BindingDesc.DataHandle = FSceneStateBindingDataHandle(ESceneStateDataType::Transition, TransitionIndex);

		AddBindingDesc(MoveTemp(BindingDesc));
	}
}

void FBindingCompiler::AddTaskBindingDescs()
{
	check(Class->Tasks.Num() == Class->TaskMetadata.Num());

	TArray<FSceneStateBindingDesc>& BindingDescs = Class->BindingCollection.BindingDescs;

	for (int32 TaskIndex = 0; TaskIndex < Class->Tasks.Num(); ++TaskIndex)
	{
		const FSceneStateTask& Task = Class->Tasks[TaskIndex].Get<FSceneStateTask>();
		const FSceneStateTaskMetadata& TaskMetadata = Class->TaskMetadata[TaskIndex];
		const FStructView TaskInstance = Class->TaskInstances[TaskIndex];

		// Task Instance Binding
		{
			FSceneStateBindingDesc BindingDesc;
			BindingDesc.ID = TaskMetadata.TaskId;
			BindingDesc.Name = FName(TEXT("Task"), TaskIndex);
			BindingDesc.Struct = TaskInstance.GetScriptStruct();
			BindingDesc.DataHandle = FSceneStateBindingDataHandle(ESceneStateDataType::Task, TaskIndex);

			AddDataView(BindingDesc.DataHandle, TaskInstance);
			AddBindingDesc(MoveTemp(BindingDesc));
		}

		const FSceneStateTaskBindingExtension* BindingExtension = Task.GetBindingExtension();
		if (!BindingExtension)
		{
			continue;
		}

		TSet<uint16> DataIndices;
		BindingExtension->VisitBindingDescs(TaskInstance,
			[&BindingDescs, TaskIndex, &DataIndices, This = this](const FTaskBindingDesc& InBindingDesc)
			{
				bool bAlreadyInSet = false;
				DataIndices.Add(InBindingDesc.DataIndex, &bAlreadyInSet);
				checkf(!bAlreadyInSet, TEXT("Data Index already being used by another Desc in this Task!"));

				FSceneStateBindingDesc BindingDesc;
				BindingDesc.ID = InBindingDesc.Id;
				BindingDesc.Name = InBindingDesc.Name;
				BindingDesc.Struct = InBindingDesc.DataView.GetStruct();
				BindingDesc.DataHandle = FSceneStateBindingDataHandle(ESceneStateDataType::TaskExtension, TaskIndex, InBindingDesc.DataIndex);

				This->AddDataView(BindingDesc.DataHandle, InBindingDesc.DataView);
				This->AddBindingDesc(MoveTemp(BindingDesc));
			});
	}
}

void FBindingCompiler::AddEventHandlerBindingDescs()
{
	for (int32 EventHandlerIndex = 0; EventHandlerIndex < Class->EventHandlers.Num(); ++EventHandlerIndex)
	{
		const FSceneStateEventHandler& EventHandler = Class->EventHandlers[EventHandlerIndex];

		const USceneStateEventSchemaObject* EventSchema = EventHandler.GetEventSchemaHandle().GetEventSchema();
		if (!EventSchema)
		{
			continue;
		}

		FSceneStateBindingDesc BindingDesc;
		BindingDesc.ID = EventHandler.GetHandlerId();
		BindingDesc.Name = EventSchema->Name;
		BindingDesc.Struct = EventSchema->Struct;
		BindingDesc.DataHandle = FSceneStateBindingDataHandle(ESceneStateDataType::EventHandler, EventHandlerIndex);

		AddBindingDesc(MoveTemp(BindingDesc));
	}
}

void FBindingCompiler::AddFunctionBindingDescs()
{
	check(Class->Functions.Num() == Class->FunctionMetadata.Num()
		&& Class->Functions.Num() == Class->FunctionInstances.Num());

	for (int32 FunctionIndex = 0; FunctionIndex < Class->Functions.Num(); ++FunctionIndex)
	{
		const FStructView FunctionInstance = Class->FunctionInstances[FunctionIndex];
		const FSceneStateFunctionMetadata& FunctionMetadata = Class->FunctionMetadata[FunctionIndex];

		FSceneStateBindingDesc BindingDesc;
		BindingDesc.ID = FunctionMetadata.FunctionId;
		BindingDesc.Name = FName(TEXT("Function"), FunctionIndex);
		BindingDesc.Struct = FunctionInstance.GetScriptStruct();
		BindingDesc.DataHandle = FSceneStateBindingDataHandle(ESceneStateDataType::Function, FunctionIndex);

		AddBindingDesc(MoveTemp(BindingDesc));
	}
}

bool FBindingCompiler::ValidateBinding(const FSceneStateBinding& InBinding) const
{
	const USceneStateBlueprint::FGetBindableStructsParams Params
		{
			.TargetStructId = InBinding.GetTargetPath().GetStructID(),
			.bIncludeFunctions = true,
		};

	// Source must be accessible by the target struct.
	// This mismatch could happen if copying an object bound to a scoped parameter and pasting it outside such scope
	TArray<TInstancedStruct<FPropertyBindingBindableStructDescriptor>> AccessibleStructs;
	Blueprint->GetBindingStructs(Params, AccessibleStructs);

	const FGuid& SourceStructId = InBinding.GetSourcePath().GetStructID();
	const bool bSourceAccessible = AccessibleStructs.ContainsByPredicate(
		[&SourceStructId](TConstStructView<FPropertyBindingBindableStructDescriptor> InBindableStruct)
		{
			return InBindableStruct.Get().ID == SourceStructId;
		});

	if (!bSourceAccessible)
	{
		const FText ErrorMessageFormat = FText::Format(LOCTEXT("InaccessibleSourceError"
			, "Source '{0}' cannot be bound to target '{1}' because it's inaccessible (in another scope)")
			, FText::FromString(InBinding.GetSourcePath().ToString())
			, FText::FromString(InBinding.GetTargetPath().ToString()));

		Context.MessageLog.Error(*ErrorMessageFormat.ToString());
		return false;
	}

	if (!InBinding.SourceDataHandle.IsValid())
	{
		const FText ErrorMessageFormat = FText::Format(LOCTEXT("InvalidSourceHandleError"
			, "Source '{0}' data handle was not found")
			, FText::FromString(InBinding.GetSourcePath().ToString()));

		Context.MessageLog.Error(*ErrorMessageFormat.ToString());
		return false;
	}

	if (!InBinding.TargetDataHandle.IsValid())
	{
		const FText ErrorMessageFormat = FText::Format(LOCTEXT("InvalidTargetHandleError"
			, "Target '{0}' data handle was not found")
			, FText::FromString(InBinding.GetTargetPath().ToString()));

		Context.MessageLog.Error(*ErrorMessageFormat.ToString());
		return false;
	}

	return true;
}

void FBindingCompiler::ResolveBindingDataHandles()
{
	for (TArray<FSceneStateBinding>::TIterator Iter(Class->BindingCollection.Bindings); Iter; ++Iter)
	{
		FSceneStateBinding& Binding = *Iter;
		Binding.SourceDataHandle = GetDataHandleById(Binding.GetSourcePath().GetStructID());
		Binding.TargetDataHandle = GetDataHandleById(Binding.GetTargetPath().GetStructID());

		if (!ValidateBinding(Binding))
		{
			Iter.RemoveCurrentSwap();
		}
	}
}

void FBindingCompiler::RemoveInvalidBindings()
{
	// Remove all the bindings not present in the valid binding map
	Blueprint->BindingCollection.RemoveInvalidBindings(ValidBindingMap);
	Class->BindingCollection.RemoveInvalidBindings(ValidBindingMap);
}

void FBindingCompiler::GroupBindings()
{
	FSceneStateBindingCollection& BindingCollection = Class->BindingCollection;

	// Sort by Batching Type (Copy,Reference) then by the Target Data.
	BindingCollection.Bindings.StableSort(
		[&BindingCollection](const FSceneStateBinding& InLeft, const FSceneStateBinding& InRight)
		{
			const EDataAccessType LeftBatchingType = Private::GetBindingBatchingType(BindingCollection, InLeft);
			const EDataAccessType RightBatchingType = Private::GetBindingBatchingType(BindingCollection, InRight);

			if (LeftBatchingType != RightBatchingType)
			{
				return LeftBatchingType < RightBatchingType;
			}

			return InLeft.TargetDataHandle.AsNumber() < InRight.TargetDataHandle.AsNumber();
		});

	BatchRangeMap.Reset();

	// Keeps track of the latest batching type to determine its range
	TOptional<EDataAccessType> LatestBatchingType;

	for (TConstEnumerateRef<FSceneStateBinding> Binding : EnumerateRange(BindingCollection.Bindings))
	{
		const EDataAccessType BatchingType = Private::GetBindingBatchingType(BindingCollection, *Binding);
		if (LatestBatchingType.IsSet() && BatchingType == *LatestBatchingType)
		{
			// Increment the count for the latest batch range
			++BatchRangeMap[*LatestBatchingType].Count;
		}
		else
		{
			LatestBatchingType = BatchingType;

			// Batch Start Index Map must not contain batching types that have been previously added as the bindings were already sorted by batching types 
			ensure(!BatchRangeMap.Contains(BatchingType));

			FBatchRange& BatchRange = BatchRangeMap.Add(BatchingType);
			BatchRange.Index = Binding.GetIndex();
			BatchRange.Count = 1;
		}
	}
}

void FBindingCompiler::CompileCopies()
{
	const FBatchRange* CopyRange = BatchRangeMap.Find(EDataAccessType::Copy);
	if (!CopyRange)
	{
		return;
	}

	TConstArrayView<FSceneStateBinding> CopyBindings = MakeArrayView(Class->BindingCollection.Bindings).Slice(CopyRange->Index, CopyRange->Count);

	// Add 1 batch per group of bindings that all have the same target data handle
	for (int32 BindingIndex = 0; BindingIndex < CopyBindings.Num();)
	{
		const FSceneStateBinding& CopyBinding = CopyBindings[BindingIndex];

		const FSceneStateBindingDesc* TargetDesc = Class->BindingCollection.FindBindingDesc(CopyBinding.TargetDataHandle);
		if (!ensure(TargetDesc))
		{
			++BindingIndex;
			continue;
		}

		const FPropertyBindingIndex16 BatchBindings(Class->BindingCollection.GetNumCopyBatches());

		FPropertyBindingCopyInfoBatch& CopyBatch = Class->BindingCollection.AddCopyBatch();
		CopyBatch.TargetStruct = TInstancedStruct<FSceneStateBindingDesc>::Make(*TargetDesc);
		CopyBatch.BindingsBegin = FPropertyBindingIndex16(BindingIndex);

		// Get the last index that matches the current target data handle
		for (; BindingIndex < CopyBindings.Num() && CopyBindings[BindingIndex].TargetDataHandle == CopyBinding.TargetDataHandle; ++BindingIndex)
		{
		}

		// Binding end is one past the last binding.
		CopyBatch.BindingsEnd = FPropertyBindingIndex16(BindingIndex);

		// Get the compiled function range for this struct
		const FSceneStateRange FunctionRange = BindingFunctionCompiler.GetFunctionRange(TargetDesc->ID);
		if (FunctionRange.IsValid())
		{
			CopyBatch.PropertyFunctionsBegin = FPropertyBindingIndex16(FunctionRange.Index);
			CopyBatch.PropertyFunctionsEnd = FPropertyBindingIndex16(FunctionRange.Index + FunctionRange.Count);
		}

		OnBindingsBatchCompiled(BatchBindings, CopyBinding.TargetDataHandle);
	}
}

void FBindingCompiler::CompileReferences()
{
	const FBatchRange* ReferenceRange = BatchRangeMap.Find(EDataAccessType::Reference);
	if (!ReferenceRange)
	{
		return;
	}

	if (ReferenceRange->Count > FSceneStatePropertyReference::IndexCapacity)
	{
		const FText ErrorMessageFormat = FText::Format(LOCTEXT("MaxReferenceCountReached"
			, "Reference range {0} has more entries than the allowed number {1}")
			, FText::AsNumber(ReferenceRange->Count)
			, FText::AsNumber(FSceneStatePropertyReference::IndexCapacity));

		Context.MessageLog.Error(*ErrorMessageFormat.ToString());
		return;
	}

	TConstArrayView<FSceneStateBinding> ReferenceBindings = MakeArrayView(Class->BindingCollection.Bindings).Slice(ReferenceRange->Index, ReferenceRange->Count);

	Class->BindingCollection.References.Empty(ReferenceBindings.Num());

	TArray<FPropertyBindingPathIndirection> TargetIndirections;
	FString ErrorMessage;

	for (const FSceneStateBinding& ReferenceBinding : ReferenceBindings)
	{
		const FPropertyBindingDataView* TemplateDataView = TemplateDataViewMap.Find(ReferenceBinding.TargetDataHandle);
		if (!TemplateDataView)
		{
			const FText ErrorMessageFormat = FText::Format(LOCTEXT("FailedResolvingTargetDataView", "Error finding target data view for binding {0}")
				, FText::FromString(ReferenceBinding.ToString()));

			Context.MessageLog.Error(*ErrorMessageFormat.ToString());
			continue;
		}

		TargetIndirections.Reset();
		if (!ReferenceBinding.GetTargetPath().ResolveIndirectionsWithValue(*TemplateDataView, TargetIndirections, &ErrorMessage))
		{
			const FText ErrorMessageFormat = FText::Format(LOCTEXT("FailedResolvingReferenceIndirection"
				, "Error resolving path in {0} ({1}): {2}")
				, FText::FromString(GetNameSafe(TemplateDataView->GetStruct()))
				, FText::FromString(ReferenceBinding.ToString())
				, FText::FromString(ErrorMessage));

			Context.MessageLog.Error(*ErrorMessageFormat.ToString());
			continue;
		}

		FSceneStatePropertyReference* PropertyReference = static_cast<FSceneStatePropertyReference*>(const_cast<void*>(TargetIndirections.Last().GetPropertyAddress()));
		check(PropertyReference);
		PropertyReference->ReferenceIndex = Class->BindingCollection.References.AddDefaulted();

		FSceneStateBindingReference& Reference =  Class->BindingCollection.References[PropertyReference->ReferenceIndex];
		Reference.SourcePropertyPath = ReferenceBinding.GetSourcePath();
		Reference.SourceDataHandle = ReferenceBinding.SourceDataHandle;
	}
}

void FBindingCompiler::OnBindingsBatchCompiled(FPropertyBindingIndex16 InBindingsBatch, const FSceneStateBindingDataHandle& InTargetDataHandle)
{
	// External Data Types as Targets are not supported by design.
	check(!InTargetDataHandle.IsExternalDataType());

	const ESceneStateDataType DataType = static_cast<ESceneStateDataType>(InTargetDataHandle.GetDataType());
	const uint16 DataIndex = InTargetDataHandle.GetDataIndex();

	if (DataType == ESceneStateDataType::Task)
	{
		FSceneStateTask& Task = Class->Tasks[DataIndex].Get<FSceneStateTask>();
		Task.BindingsBatch = InBindingsBatch;
	}
	else if (DataType == ESceneStateDataType::TaskExtension)
	{
		FSceneStateTask& Task = Class->Tasks[DataIndex].Get<FSceneStateTask>();

		FSceneStateTaskBindingExtension* BindingExtension = const_cast<FSceneStateTaskBindingExtension*>(Task.GetBindingExtension());
		check(BindingExtension);
		BindingExtension->SetBindingBatch(InTargetDataHandle.GetDataSubIndex(), InBindingsBatch.Get());
	}
	else if (DataType == ESceneStateDataType::StateMachine)
	{
		FSceneStateMachine& StateMachine = Class->StateMachines[DataIndex];
		StateMachine.BindingsBatch = InBindingsBatch;
	}
	else if (DataType == ESceneStateDataType::Transition)
	{
		FSceneStateTransition& Transition = Class->Transitions[DataIndex];
		Transition.BindingsBatch = InBindingsBatch;
	}
	else if (DataType == ESceneStateDataType::Function)
	{
		FSceneStateFunction& Function = Class->Functions[DataIndex].Get<FSceneStateFunction>();
		Function.BindingsBatch = InBindingsBatch;
	}
	else
	{
		// No other Data Types are supported as Targets at the moment
		checkNoEntry();
	}
}

FSceneStateBindingDataHandle FBindingCompiler::GetDataHandleById(const FGuid& InStructId)
{
	if (Blueprint->GetRootId() == InStructId)
	{
		return FSceneStateBindingDataHandle(ESceneStateDataType::Root);
	}

	// Tasks
	for (int32 TaskIndex = 0; TaskIndex < Class->TaskMetadata.Num(); ++TaskIndex)
	{
		const FSceneStateTaskMetadata& TaskMetadata = Class->TaskMetadata[TaskIndex];
		if (TaskMetadata.TaskId == InStructId)
		{
			return FSceneStateBindingDataHandle(ESceneStateDataType::Task, TaskIndex);
		}
	}

	// State Machines
	for (const TPair<FGuid, uint16>& Pair : Class->StateMachineIdToIndex)
	{
		if (Pair.Key == InStructId)
		{
			return FSceneStateBindingDataHandle(ESceneStateDataType::StateMachine, Pair.Value);
		}
	}

	// Transitions
	for (const TPair<uint16, FInstancedPropertyBag>& Pair : Class->TransitionParameters)
	{
		const uint16 TransitionIndex = Pair.Key;

		const FSceneStateTransitionMetadata& TransitionMetadata = Class->TransitionMetadata[TransitionIndex];
		if (TransitionMetadata.ParametersId == InStructId)
		{
			return FSceneStateBindingDataHandle(ESceneStateDataType::Transition, TransitionIndex);
		}
	}

	// Event Handlers
	for (int32 EventHandlerIndex = 0; EventHandlerIndex < Class->EventHandlers.Num(); ++EventHandlerIndex)
	{
		const FSceneStateEventHandler& EventHandler = Class->EventHandlers[EventHandlerIndex];
		if (EventHandler.GetHandlerId() == InStructId)
		{
			return FSceneStateBindingDataHandle(ESceneStateDataType::EventHandler, EventHandlerIndex);
		}
	}

	// Task Custom Data 
	for (int32 TaskIndex = 0; TaskIndex < Class->Tasks.Num(); ++TaskIndex)
	{
		const FSceneStateTask& Task = Class->Tasks[TaskIndex].Get<const FSceneStateTask>();
		const FStructView TaskInstance = Class->TaskInstances[TaskIndex];

		FStructView DataView;
		uint16 DataIndex;

		const FSceneStateTaskBindingExtension* BindingExtension = Task.GetBindingExtension();
		if (BindingExtension && BindingExtension->FindDataById(TaskInstance, InStructId, DataView, DataIndex))
		{
			return FSceneStateBindingDataHandle(ESceneStateDataType::TaskExtension, TaskIndex, DataIndex);
		}
	}

	// Functions
	for (int32 FunctionIndex = 0; FunctionIndex < Class->Functions.Num(); ++FunctionIndex)
	{
		const FSceneStateFunctionMetadata& FunctionMetadata = Class->FunctionMetadata[FunctionIndex];
		if (FunctionMetadata.FunctionId == InStructId)
		{
			return FSceneStateBindingDataHandle(ESceneStateDataType::Function, FunctionIndex);
		}
	}

	return FSceneStateBindingDataHandle();
}

} // UE::SceneState::Editor

#undef LOCTEXT_NAMESPACE
