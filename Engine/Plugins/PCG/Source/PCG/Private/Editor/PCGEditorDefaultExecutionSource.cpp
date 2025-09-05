// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/PCGEditorDefaultExecutionSource.h"

#include "PCGSubgraph.h"
#include "Subsystems/IPCGBaseSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGEditorDefaultExecutionSource)

UPCGData* FPCGEditorDefaultExecutionState::GetSelfData() const
{
	return nullptr;
}

int32 FPCGEditorDefaultExecutionState::GetSeed() const
{
	check(Source);
	return Source->Seed;
}

FString FPCGEditorDefaultExecutionState::GetDebugName() const
{
	return TEXT("PCGEditorDefaultExecutionSource");
}

FTransform FPCGEditorDefaultExecutionState::GetTransform() const
{
	return FTransform::Identity;
}

UWorld* FPCGEditorDefaultExecutionState::GetWorld() const
{
	return nullptr;
}

bool FPCGEditorDefaultExecutionState::HasAuthority() const
{
	return false;
}

FBox FPCGEditorDefaultExecutionState::GetBounds() const
{
	return FBox(-FVector::One(), FVector::One());
}

UPCGGraph* FPCGEditorDefaultExecutionState::GetGraph() const
{
	check(Source);
	return Source->GetGraph();
}

UPCGGraphInstance* FPCGEditorDefaultExecutionState::GetGraphInstance() const
{
	check(Source);
	return Source->GetGraphInstance();
}

void FPCGEditorDefaultExecutionState::OnGraphExecutionAborted(bool bQuiet, bool bCleanupUnusedResources)
{
}

void FPCGEditorDefaultExecutionState::Cancel()
{
}

bool FPCGEditorDefaultExecutionState::IsGenerating() const
{
	check(Source);
	return Source->CurrentGenerationTask != InvalidPCGTaskId;
}

IPCGGraphExecutionSource* FPCGEditorDefaultExecutionState::GetOriginalSource() const
{
	// Partitioned generation not supported.
	return Source;
}

#if WITH_EDITOR
const PCGUtils::FExtraCapture& FPCGEditorDefaultExecutionState::GetExtraCapture() const
{
	check(Source);
	return Source->ExtraCapture;
}

PCGUtils::FExtraCapture& FPCGEditorDefaultExecutionState::GetExtraCapture()
{
	check(Source);
	return Source->ExtraCapture;
}

const FPCGGraphExecutionInspection& FPCGEditorDefaultExecutionState::GetInspection() const
{
	check(Source);
	return Source->Inspection;
}

FPCGGraphExecutionInspection& FPCGEditorDefaultExecutionState::GetInspection()
{
	check(Source);
	return Source->Inspection;
}
#endif // WITH_EDITOR

void UPCGEditorDefaultExecutionSource::SetGraphInterface(UPCGGraphInterface* InGraphInterface)
{
	if (InGraphInterface == GraphInterface)
	{
		return;
	}

#if WITH_EDITOR
	if (GraphInterface)
	{
		GraphInterface->OnGraphChangedDelegate.RemoveAll(this);
	}
#endif // WITH_EDITOR
	
	GraphInterface = InGraphInterface;

#if WITH_EDITOR
	if (GraphInterface)
	{
		GraphInterface->OnGraphChangedDelegate.AddUObject(this, &UPCGEditorDefaultExecutionSource::OnGraphChanged);
	}
#endif // WITH_EDITOR
}

UPCGGraphInstance* UPCGEditorDefaultExecutionSource::GetGraphInstance()
{
	return Cast<UPCGGraphInstance>(GraphInterface);
}

UPCGGraph* UPCGEditorDefaultExecutionSource::GetGraph()
{
	return GraphInterface ? GraphInterface->GetMutablePCGGraph() : nullptr;
}

#if WITH_EDITOR
void UPCGEditorDefaultExecutionSource::OnGraphChanged(UPCGGraphInterface* InGraphInterface, EPCGChangeType ChangeType)
{
	if (InGraphInterface != GraphInterface)
	{
		return;
	}

	if (ChangeType == EPCGChangeType::Cosmetic ||
		ChangeType == EPCGChangeType::GraphCustomization ||
		ChangeType == EPCGChangeType::None)
	{
		// If it is a cosmetic change (or no change), nothing to do
		return;
	}

	if (!InGraphInterface || !InGraphInterface->GetGraph())
	{
		return;
	}

	Generate();
}
#endif // WITH_EDITOR

void UPCGEditorDefaultExecutionSource::Generate()
{
	if (CurrentGenerationTask != InvalidPCGTaskId)
	{
		return;
	}

	if (IPCGBaseSubsystem* Subsystem = State.GetSubsystem())
	{
		FPCGScheduleGraphParams GraphParams{
			/*InGraph=*/ GetGraph(),
			/*InExecutionSource=*/ this,
			/*InPreGraphElement=*/ MakeShared<FPCGInputForwardingElement>(FPCGDataCollection{}),
			/*InInputElement=*/ MakeShared<FPCGInputForwardingElement>(FPCGDataCollection{}),
			/*InExternalDependencies*/ {},
			/*InFromStack*/ nullptr,
			/*bInAllowHierarchicalGeneration*/ false};
		
		const FPCGTaskId GenerationTaskId = Subsystem->ScheduleGraph(GraphParams);
		if (GenerationTaskId != InvalidPCGTaskId)
		{
			FPCGScheduleGenericParams Params{
				/*InOperation=*/ [this, WeakSubsystem = TWeakInterfacePtr(Subsystem)](FPCGContext*) -> bool
				{
					CurrentGenerationTask = InvalidPCGTaskId;
					if (WeakSubsystem.IsValid())
					{
#if WITH_EDITOR
						WeakSubsystem->OnPCGSourceGenerationDone(this, EPCGGenerationStatus::Completed);
#endif // WITH_EDITOR
					}
					
					return true;
				},
				/*InAbortOperation=*/ [this, WeakSubsystem = TWeakInterfacePtr(Subsystem)](FPCGContext*) -> bool
				{
					CurrentGenerationTask = InvalidPCGTaskId;
					if (WeakSubsystem.IsValid())
					{
#if WITH_EDITOR
						WeakSubsystem->OnPCGSourceGenerationDone(this, EPCGGenerationStatus::Aborted);
#endif // WITH_EDITOR
					}
					
					return true;
				},
				/*InExecutionSource=*/this,
				/*InExecutionDependencies=*/{GenerationTaskId}
			};
			
			CurrentGenerationTask = Subsystem->ScheduleGeneric(Params);
		}
	}
}

void UPCGEditorDefaultExecutionSource::Sunset()
{
#if WITH_EDITOR
	if (IsValid(GraphInterface))
	{
		check(GraphInterface);
		GraphInterface->OnGraphChangedDelegate.RemoveAll(this);
	}
#endif // WITH_EDITOR
}

UPCGEditorDefaultExecutionSource::UPCGEditorDefaultExecutionSource()
	: State(this)
{
}

UPCGEditorDefaultExecutionSource::~UPCGEditorDefaultExecutionSource()
{
	Sunset();
}

void UPCGEditorDefaultExecutionSource::Initialize(const FPCGEditorDefaultExecutionSourceParams& InParams)
{
	SetGraphInterface(InParams.GraphInterface);
	SetSeed(InParams.Seed);
}

void UPCGEditorDefaultExecutionSource::SetSeed(int32 InSeed)
{
	Seed = InSeed;
}

void UPCGEditorDefaultExecutionSource::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UPCGEditorDefaultExecutionSource* This = CastChecked<UPCGEditorDefaultExecutionSource>(InThis);
	
#if WITH_EDITOR
	This->Inspection.AddReferencedObjects(Collector);
#endif // WITH_EDITOR

	Super::AddReferencedObjects(This, Collector);
}
