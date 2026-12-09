// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionPCGModifierExecutionSource.h"

#include "Components/ActorComponent.h"
#include "Containers/Ticker.h" // ExecuteOnGameThread
#include "Editor/IPCGEditorModule.h"
#include "GameFramework/Actor.h"
#include "Modifiers/MeshPartitionPCGVertexModifier.h"
#include "PCGContext.h"
#include "PCGGraph.h"
#include "PCGSubgraph.h" // FPCGInputForwardingElement
#include "Subsystems/IPCGBaseSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPartitionPCGModifierExecutionSource)

namespace UE::MeshPartition
{

int32 FPCGModifierExecutionState::GetSeed() const
{
	check(Source);
	return Source->Seed;
}

FString FPCGModifierExecutionState::GetDebugName() const
{
	check(Source);
	if (const UActorComponent* OwningComponent = Cast<UActorComponent>(Source->GetOuter()))
	{
		if (const AActor* Owner = OwningComponent->GetOwner())
		{
			return FString::Printf(TEXT("%s.%s"), *Owner->GetActorNameOrLabel(), *OwningComponent->GetName());
		}

		return OwningComponent->GetName();
	}

	return Source->GetName();
}

UPCGGraph* FPCGModifierExecutionState::GetGraph() const
{
	UPCGGraphInstance* GraphInstance = GetGraphInstance();
	return GraphInstance ? GraphInstance->GetMutablePCGGraph() : nullptr;
}

UPCGGraphInstance* FPCGModifierExecutionState::GetGraphInstance() const
{
	check(Source);
	UPCGVertexModifier* Modifier = Cast<UPCGVertexModifier>(Source->GetOuter());
	return Modifier ? Modifier->GetPCGGraphInstance() : nullptr;
}

void FPCGModifierExecutionState::Cancel()
{
	check(Source);
	if (!IsGenerating())
	{
		return;
	}

	if (IPCGBaseSubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->CancelGeneration(Source);
	}
}

void FPCGModifierExecutionState::OnGraphExecutionAborted(bool bQuiet, bool bCleanupUnusedResources)
{
	check(Source);
	Source->FinishAllExecutions(EPCGGenerationStatus::Aborted);
}

bool FPCGModifierExecutionState::IsGenerating() const
{
	check(Source);
	return Source->NumExecutions > 0;
}

bool FPCGModifierExecutionState::IsGenerated() const
{
	check(Source);
	return Source->bGenerated;
}

FPCGTaskId FPCGModifierExecutionState::Generate(const FGenerateParams& InGenerateParams)
{
	check(Source);
	// Executions need input data from the modifier, so let it rebuild, which will schedule new executions.
	Source->OnRegenerateRequested.ExecuteIfBound();
	return InvalidPCGTaskId;
}

#if WITH_EDITOR
bool FPCGModifierExecutionState::WasGeneratedThisSession() const
{
	check(Source);

#if PCG_PROFILING_ENABLED
	// The PCG editor enables inspection and requests a regeneration when a selected source reports it wasn't generated this
	//  session. The modifier generates on its own (e.g. on load) without inspection, so only report generated once an
	//  inspected execution completed, while inspection is still enabled.
	return Source->Inspection.IsInspecting() && Source->bLastCompletedExecutionInspected;
#else
	return IsGenerated();
#endif // PCG_PROFILING_ENABLED
}
#endif // WITH_EDITOR

IPCGGraphExecutionSource* FPCGModifierExecutionState::GetOriginalSource() const
{
	return Source;
}

#if PCG_PROFILING_ENABLED
const PCGUtils::FExtraCapture& FPCGModifierExecutionState::GetExtraCapture() const
{
	check(Source);
	return Source->ExtraCapture;
}

PCGUtils::FExtraCapture& FPCGModifierExecutionState::GetExtraCapture()
{
	check(Source);
	return Source->ExtraCapture;
}

const FPCGGraphExecutionInspection& FPCGModifierExecutionState::GetInspection() const
{
	check(Source);
	return Source->Inspection;
}

FPCGGraphExecutionInspection& FPCGModifierExecutionState::GetInspection()
{
	check(Source);
	return Source->Inspection;
}
#endif // PCG_PROFILING_ENABLED

UPCGModifierExecutionSource::UPCGModifierExecutionSource()
{
	State = MakeUnique<FPCGModifierExecutionState>(this);
}

void UPCGModifierExecutionSource::BeginDestroy()
{
	// Make sure nobody waits forever on executions that can no longer complete.
	FinishAllExecutions(EPCGGenerationStatus::Aborted, /*bNotifySubsystem=*/false);

	// Executed stacks, inspection data and node logs are tracked per source by the PCG editor.
	if (IPCGEditorModule* PCGEditorModule = IPCGEditorModule::Get())
	{
		PCGEditorModule->ClearExecutionMetadata(this);
	}

	Super::BeginDestroy();
}

void UPCGModifierExecutionSource::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UPCGModifierExecutionSource* This = CastChecked<UPCGModifierExecutionSource>(InThis);

	for (TPair<int32, FExecution>& ExecutionPair : This->Executions)
	{
		ExecutionPair.Value.InputData.AddReferences(Collector);
	}

#if PCG_PROFILING_ENABLED
	This->Inspection.AddReferencedObjects(Collector);
#endif // PCG_PROFILING_ENABLED

	Super::AddReferencedObjects(This, Collector);
}

bool UPCGModifierExecutionSource::Execute(FPCGModifierExecutionParams&& InParams)
{
	check(IsInGameThread());

	const int32 ExecutionId = NextExecutionId++;
	FExecution& Execution = Executions.Add(ExecutionId);
	Execution.InputData = MoveTemp(InParams.InputData);
	Execution.OnOutput = MoveTemp(InParams.OnOutput);
	Execution.OnExecutionDone = MoveTemp(InParams.OnExecutionDone);
#if PCG_PROFILING_ENABLED
	Execution.bInspected = Inspection.IsInspecting();
#endif // PCG_PROFILING_ENABLED
	++NumExecutions;

	Seed = InParams.Seed;

	IPCGBaseSubsystem* Subsystem = State->GetSubsystem();
	UPCGGraph* Graph = State->GetGraph();
	if (!Subsystem || !Graph)
	{
		FinishExecution(ExecutionId, EPCGGenerationStatus::Aborted, nullptr, /*bNotifySubsystem=*/false);
		return false;
	}

	FPCGScheduleGraphParams GraphParams(
		Graph,
		/*InExecutionSource=*/ this,
		/*InPreGraphElement=*/ nullptr,
		/*InInputElement=*/ MakeShared<FPCGInputForwardingElement>(Execution.InputData),
		/*InExternalDependencies=*/ {},
		/*InFromStack=*/ nullptr,
		/*bInAllowHierarchicalGeneration=*/ false);

	const FPCGTaskId GraphTaskId = Subsystem->ScheduleGraph(GraphParams);
	if (GraphTaskId == InvalidPCGTaskId)
	{
		FinishExecution(ExecutionId, EPCGGenerationStatus::Aborted, nullptr);
		return false;
	}

	TWeakObjectPtr<UPCGModifierExecutionSource> WeakThis(this);

	// Takes the graph task as a data dependency so that the graph output is passed as this task's input.
	FPCGScheduleGenericParams GenericParams(
		[WeakThis, ExecutionId](FPCGContext* InContext) -> bool
		{
			if (UPCGModifierExecutionSource* This = WeakThis.Get())
			{
				This->FinishExecution(ExecutionId, EPCGGenerationStatus::Completed, &InContext->InputData);
			}

			return true;
		},
		[WeakThis, ExecutionId](FPCGContext*)
		{
			if (UPCGModifierExecutionSource* This = WeakThis.Get())
			{
				This->FinishExecution(ExecutionId, EPCGGenerationStatus::Aborted, nullptr);
			}
		},
		/*InExecutionSource=*/ this,
		/*InExecutionDependencies=*/ {},
		/*InDataDependencies=*/ { GraphTaskId },
		/*bSupportBasePointDataInput=*/ true);

	if (Subsystem->ScheduleGeneric(GenericParams) == InvalidPCGTaskId)
	{
		// Can't cancel a single graph task, so the graph will run to completion with nobody listening.
		FinishExecution(ExecutionId, EPCGGenerationStatus::Aborted, nullptr);
		return false;
	}

	return true;
}

void UPCGModifierExecutionSource::FinishExecution(int32 InExecutionId, EPCGGenerationStatus InStatus, const FPCGDataCollection* InOutput, bool bNotifySubsystem)
{
	if (!IsInGameThread())
	{
		// Output is only provided from the completion task, which runs on the game thread.
		check(!InOutput);
		ExecuteOnGameThread(UE_SOURCE_LOCATION, [WeakThis = TWeakObjectPtr<UPCGModifierExecutionSource>(this), InExecutionId, InStatus, bNotifySubsystem]
		{
			if (UPCGModifierExecutionSource* This = WeakThis.Get())
			{
				This->FinishExecution(InExecutionId, InStatus, nullptr, bNotifySubsystem);
			}
		});
		return;
	}

	FExecution Execution;
	if (!Executions.RemoveAndCopyValue(InExecutionId, Execution))
	{
		return;
	}

	--NumExecutions;

	if (InStatus == EPCGGenerationStatus::Completed)
	{
		bGenerated = true;

		bLastCompletedExecutionInspected = Execution.bInspected;

		if (Execution.OnOutput && ensure(InOutput))
		{
			Execution.OnOutput(*InOutput);
		}

		// Lets listeners such as the PCG editor refresh their debug/inspection display. Aborts are not reported: the PCG editor
		//  reacts to an aborted source by enabling inspection without regenerating, which would leave us inspecting without data.
		if (bNotifySubsystem)
		{
			if (IPCGBaseSubsystem* Subsystem = State->GetSubsystem())
			{
				Subsystem->OnPCGSourceGenerationDone(this, InStatus);
			}
		}
	}

	if (Execution.OnExecutionDone)
	{
		Execution.OnExecutionDone(InStatus);
	}
}

void UPCGModifierExecutionSource::FinishAllExecutions(EPCGGenerationStatus InStatus, bool bNotifySubsystem)
{
	TArray<int32> ExecutionIds;
	Executions.GetKeys(ExecutionIds);

	for (int32 ExecutionId : ExecutionIds)
	{
		FinishExecution(ExecutionId, InStatus, nullptr, bNotifySubsystem);
	}
}

}
