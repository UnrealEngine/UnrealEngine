// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassDebuggerSubsystem.h"
#include "EngineUtils.h"
#include "Mass/Debugger.h"
#include "MassDebugVisualizationComponent.h"
#include "MassDebugVisualizer.h"
#include "Mass/EntityManager.h"
#include "MassSimulationSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassDebuggerSubsystem)

// Register the FMassSystem wrapper so Mass processor subsystem requirements resolve to it.
UE_DEFINE_MASS_SUBSYSTEM_WRAPPER(UMassDebuggerSubsystem, FMassSystem_MassDebuggerSubsystem);

#if WITH_MASSGAMEPLAY_DEBUG
void UMassDebuggerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Collection.InitializeDependency(UMassSimulationSubsystem::StaticClass());
	Super::Initialize(Collection);

	OnEntitySelectedHandle = FMassDebugger::OnEntitySelectedDelegate.AddUObject(this, &UMassDebuggerSubsystem::OnEntitySelected);

	OverrideSubsystemTraits<UMassDebuggerSubsystem>(Collection);
}

void UMassDebuggerSubsystem::Deinitialize()
{
	FMassDebugger::OnEntitySelectedDelegate.Remove(OnEntitySelectedHandle);
	ClearDebugVisualizer();
	Super::Deinitialize();
}

void UMassDebuggerSubsystem::OnEntitySelected(const FMassEntityManager& EntityManager, const FMassEntityHandle EntityHandle)
{
	if (EntityManager.GetWorld() == GetWorld())
	{
		SetSelectedEntity(EntityHandle);
	}
}

void UMassDebuggerSubsystem::ForEachShape(EMassEntityDebugShape Shape, const TFunctionRef<void(const FShapeDesc&)> Function) const
{
	UE_MT_SCOPED_READ_ACCESS(MTDetector);

	for (const FShapeDesc& Desc : Shapes[static_cast<uint8>(Shape)])
	{
		Function(Desc);
	}
}

void UMassDebuggerSubsystem::ResetDebugShapes()
{
	UE_MT_SCOPED_WRITE_ACCESS(MTDetector);

	// get ready to receive new debug info
	for (TArray<FShapeDesc>& Array : Shapes)
	{
		Array.Reset();
	}
}

void UMassDebuggerSubsystem::SetSelectedEntity(const FMassEntityHandle InSelectedEntity)
{
	UE_MT_SCOPED_WRITE_ACCESS(MTDetector);

	SelectedEntity = InSelectedEntity;
	SelectedEntityDetails.Empty();
}

void UMassDebuggerSubsystem::AppendSelectedEntityInfo(const FString& Info)
{
	UE_MT_SCOPED_WRITE_ACCESS(MTDetector);

	if (UpdateFrameNumber != GFrameNumber)
	{
		SelectedEntityDetails.Empty();
		UpdateFrameNumber = GFrameNumber;
	}

	SelectedEntityDetails += Info;
}

#if WITH_EDITORONLY_DATA
void UMassDebuggerSubsystem::SetDebugVisualizer(TNotNull<AMassDebugVisualizer*> InDebugVisualizer)
{
	DebugVisualizer = InDebugVisualizer;
	VisualizationComponent = &InDebugVisualizer->GetDebugVisComponent();
}
#endif // WITH_EDITORONLY_DATA

UMassDebugVisualizationComponent* UMassDebuggerSubsystem::GetVisualizationComponent()
{
#if WITH_EDITORONLY_DATA
	// The visualizer actor can get destroyed from under us by editor level operations; drop the stale cache.
	if (DebugVisualizer && !IsValid(DebugVisualizer))
	{
		ClearDebugVisualizer();
	}

	if (VisualizationComponent == nullptr)
	{
		if (!ensureMsgf(DebugVisualizer == nullptr, TEXT("If we do have a DebugVisualizer but don't have VisualizationComponent then something's wrong")))
		{
			SetDebugVisualizer(DebugVisualizer);
		}
		else
		{
			UWorld* World = GetWorld();
			if (World != nullptr
				&& !World->bIsTearingDown)
			{
				// Sets VisualizationComponent as a side effect via SetDebugVisualizer.
				GetOrSpawnDebugVisualizer(*World);
			}
		}
	}
	ensureMsgf(VisualizationComponent, TEXT("In editor builds we always expect to have a visualizer component available"));
#endif // WITH_EDITORONLY_DATA
	return VisualizationComponent;
}

#if WITH_EDITORONLY_DATA
AMassDebugVisualizer& UMassDebuggerSubsystem::GetOrSpawnDebugVisualizer(UWorld& InWorld)
{
	// The visualizer actor can get destroyed from under us by editor level operations; drop the stale cache.
	if (DebugVisualizer && !IsValid(DebugVisualizer))
	{
		ClearDebugVisualizer();
	}

	if (DebugVisualizer)
	{
		return *DebugVisualizer;
	}

	// see if there is one already and we've missed it somehow
	for (TActorIterator<AMassDebugVisualizer> It(&InWorld); It; ++It)
	{
		if (It->GetLevel() == InWorld.PersistentLevel)
		{
			SetDebugVisualizer(*It);
			return *DebugVisualizer;
		}
	}

	FActorSpawnParameters SpawnInfo;
	SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// The helper actor is created on demand and only once per world so we can allow it to spawn during construction script.
	SpawnInfo.bAllowDuringConstructionScript = true;
	// The current level can be a streamed-in level owned by a different world (e.g. a level instance being edited).
	// Spawn into the persistent level instead: caching an actor from such a level would keep the foreign world alive after discard.
	SpawnInfo.OverrideLevel = InWorld.PersistentLevel;
	AMassDebugVisualizer* SpawnedVisualizer = InWorld.SpawnActor<AMassDebugVisualizer>(SpawnInfo);
	check(SpawnedVisualizer);
	SetDebugVisualizer(SpawnedVisualizer);

	return *DebugVisualizer;
}
#endif // WITH_EDITORONLY_DATA
#endif //WITH_MASSGAMEPLAY_DEBUG
