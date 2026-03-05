// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionEditorWorldSubsystem.h"
#include "EngineUtils.h"
#include "MeshPartition.h"
#include "MeshPartitionEditorComponent.h"

namespace UE::MeshPartition
{
TStatId UMeshPartitionEditorWorldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMeshPartitionEditorWorldSubsystem, STATGROUP_Tickables);
}

void UMeshPartitionEditorWorldSubsystem::Tick(float InDeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMeshPartitionEditorWorldSubsystem::Tick);
	Super::Tick(InDeltaTime);
	
	for (AMeshPartition* MeshPartition : TActorRange<AMeshPartition>(GetWorld()))
	{
		if (UMeshPartitionEditorComponent* EditorComponent = Cast<UMeshPartitionEditorComponent>(MeshPartition->GetMeshPartitionComponent()))
		{
			EditorComponent->Update();
		}
	}
}
} // namespace UE::MeshPartition