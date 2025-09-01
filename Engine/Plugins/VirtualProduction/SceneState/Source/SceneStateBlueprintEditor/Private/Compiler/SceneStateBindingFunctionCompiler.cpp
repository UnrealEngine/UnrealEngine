// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateBindingFunctionCompiler.h"
#include "SceneStateBindingFunction.h"
#include "SceneStateGeneratedClass.h"
#include "Tasks/SceneStateTaskBindingExtension.h"

namespace UE::SceneState::Editor
{

void FBindingFunctionCompiler::Compile()
{
	FunctionRangeMap.Reset();

	CompileStateMachineFunctions();
	CompileTransitionFunctions();
	CompileTaskFunctions();
}

FSceneStateRange FBindingFunctionCompiler::GetFunctionRange(const FGuid& InTargetStructId) const
{
	return FunctionRangeMap.FindRef(InTargetStructId);
}

void FBindingFunctionCompiler::CompileFunctions(const FGuid& InTargetStructId)
{
	if (!InTargetStructId.IsValid())
	{
		return;
	}

	// If this happens, function bindings are circular.
	if (!ensure(!FunctionRangeMap.Contains(InTargetStructId)))
	{
		return;
	}
	FunctionRangeMap.Add(InTargetStructId);

	const FSceneStateBindingCollection& BindingCollection = Class->GetBindingCollection();

	TArray<FConstStructView> Functions;
	TArray<FConstStructView> FunctionInstances;
	TArray<FSceneStateFunctionMetadata> FunctionMetadata;

	BindingCollection.ForEachBinding(
		[This=this, &Functions, &FunctionInstances, &FunctionMetadata, &InTargetStructId](const FPropertyBindingBinding& InBinding)
		{
			// Skip bindings that don't have a valid source or don't match the target struct id
			if (!InBinding.GetSourcePath().GetStructID().IsValid() || InBinding.GetTargetPath().GetStructID() != InTargetStructId)
			{
				return;
			}

			if (const FSceneStateBindingFunction* BindingFunction = InBinding.GetPropertyFunctionNode().GetPtr<const FSceneStateBindingFunction>())
			{
				Functions.Add(BindingFunction->Function);
				FunctionInstances.Add(BindingFunction->FunctionInstance);

				FSceneStateFunctionMetadata& Metadata = FunctionMetadata.AddDefaulted_GetRef();
				Metadata.FunctionId = BindingFunction->FunctionId;

				// Compile the functions that target this binding function
				This->CompileFunctions(BindingFunction->FunctionId);
			}
		});

	check(Functions.Num() == FunctionInstances.Num() && Functions.Num() == FunctionMetadata.Num());

	if (Functions.IsEmpty())
	{
		FunctionRangeMap.Remove(InTargetStructId);
		return;
	}

	FSceneStateRange& FunctionRange = FunctionRangeMap[InTargetStructId];
	FunctionRange.Index = Class->Functions.Num();
	FunctionRange.Count = Functions.Num();

	Class->Functions.Append(Functions);
	Class->FunctionInstances.Append(FunctionInstances);
	Class->FunctionMetadata.Append(MoveTemp(FunctionMetadata));
}

void FBindingFunctionCompiler::CompileStateMachineFunctions()
{
	for (const TPair<FGuid, uint16>& Pair : Class->StateMachineIdToIndex)
	{
		CompileFunctions(Pair.Key);
	}
}

void FBindingFunctionCompiler::CompileTransitionFunctions()
{
	for (const TPair<uint16, FInstancedPropertyBag>& Pair : Class->TransitionParameters)
	{
		const FSceneStateTransitionMetadata& TransitionMetadata = Class->TransitionMetadata[Pair.Key];
		CompileFunctions(TransitionMetadata.ParametersId);
	}
}

void FBindingFunctionCompiler::CompileTaskFunctions()
{
	check(Class->Tasks.Num() == Class->GetTaskMetadata().Num());

	for (int32 TaskIndex = 0; TaskIndex < Class->Tasks.Num(); ++TaskIndex)
	{
		const FSceneStateTaskMetadata& TaskMetadata = Class->TaskMetadata[TaskIndex];
		CompileFunctions(TaskMetadata.TaskId);

		const FSceneStateTask& Task = Class->Tasks[TaskIndex].Get<const FSceneStateTask>();
		const FStructView TaskInstance = Class->TaskInstances[TaskIndex];

		if (const FSceneStateTaskBindingExtension* BindingExtension = Task.GetBindingExtension())
		{
			BindingExtension->VisitBindingDescs(TaskInstance,
				[This=this](const FTaskBindingDesc& InBindingDesc)
				{
					This->CompileFunctions(InBindingDesc.Id);
				});
		}
	}
}

} // UE::SceneState::Editor
