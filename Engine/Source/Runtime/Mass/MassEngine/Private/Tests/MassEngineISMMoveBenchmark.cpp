// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreGlobals.h"

#if !UE_BUILD_SHIPPING

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "MassEngineTypes.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Misc/CString.h"
#include "Misc/Guid.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

/**
 * Benchmark for the cost of moving auto-ISM instances through the Mass end-of-frame pass.
 *
 * mass.Test.ISMMoveBenchmark.Start [Count=100000] [Groups=4] [SignalStride=1] [Frames=0] [MeshPath] [Contiguous=0]
 *   creates Count ISM candidate entities spread over Groups ISM groups, then every frame writes the transform of
 *   every SignalStride-th entity and raises TransformChanged for it.
 *   SignalStride 0 moves one entity per group: the per-entity work drops to nothing while every group is still refreshed in full,
 *   which isolates the per-group cost (bounds, instance array copy, scene update) from the per-entity cost.
 *   Contiguous 1 moves the leading 1/SignalStride of each group instead, to separate the moved count from its scattering.
 *   Frames above 0 requests engine exit after that many moved frames.
 * mass.Test.ISMMoveBenchmark.Stop
 *   destroys the entities and stops the movement.
 */
namespace UE::MassEngine::ISMMoveBenchmark
{
static constexpr int32 DefaultEntityCount = 100000;
static constexpr int32 MaxEntityCount = 2000000;
static constexpr int32 DefaultGroupCount = 4;
static constexpr int32 MaxGroupCount = 1024;
static constexpr double GridSpacingCm = 200.0;
static constexpr double BobAmplitudeCm = 100.0;
static constexpr double BobRadPerSec = 2.0;
/** Frames left to settle before the first moved frame, so group creation is not part of the moved frames. */
static constexpr int32 NumWarmupFrames = 30;

static const TCHAR* DefaultMeshAssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");

struct FState
{
	TWeakObjectPtr<UWorld> World;
	/** Keeps the mesh alive for the run: the mesh fragment holds it weakly and the group's scene proxy desc by raw pointer. */
	TStrongObjectPtr<const UStaticMesh> Mesh;
	TArray<FMassEntityHandle> Entities;
	/** The entities moved and signalled every frame, with their rest positions. */
	TArray<FMassEntityHandle> MovedEntities;
	TArray<FVector> MovedRestPositions;
	FDelegateHandle TickHandle;
	double TimeSeconds = 0.0;
	int32 NumFramesToRun = 0;
	int32 NumFramesSeen = 0;
};

static FState GState;

static void Stop()
{
	if (GState.TickHandle.IsValid())
	{
		FWorldDelegates::OnWorldTickStart.Remove(GState.TickHandle);
	}

	if (UWorld* World = GState.World.Get())
	{
		if (UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>())
		{
			EntitySubsystem->GetMutableEntityManager().BatchDestroyEntities(GState.Entities);
		}
	}

	GState = FState();
}

static void OnWorldTickStart(UWorld* World, ELevelTick /*TickType*/, const float DeltaSeconds)
{
	if (World != GState.World.Get())
	{
		return;
	}

	++GState.NumFramesSeen;
	if (GState.NumFramesSeen <= NumWarmupFrames)
	{
		return;
	}

	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	UMassSignalSubsystem* SignalSubsystem = World->GetSubsystem<UMassSignalSubsystem>();
	if (EntitySubsystem == nullptr || SignalSubsystem == nullptr)
	{
		return;
	}

	GState.TimeSeconds += DeltaSeconds;
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassISMMoveBenchmark::WriteTransforms);
		const double Phase = GState.TimeSeconds * BobRadPerSec;
		for (int32 Index = 0; Index < GState.MovedEntities.Num(); ++Index)
		{
			FTransformFragment& TransformFragment = EntityManager.GetFragmentDataChecked<FTransformFragment>(GState.MovedEntities[Index]);
			FVector Location = GState.MovedRestPositions[Index];
			Location.Z += BobAmplitudeCm * FMath::Sin(Phase + static_cast<double>(Index) * 0.01);
			TransformFragment.GetMutableTransform().SetLocation(Location);
		}
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassISMMoveBenchmark::RaiseSignals);
		SignalSubsystem->SignalEntities(UE::Mass::Signals::TransformChanged, GState.MovedEntities);
	}

	if (GState.NumFramesToRun > 0 && GState.NumFramesSeen >= NumWarmupFrames + GState.NumFramesToRun)
	{
		UE_LOGF(LogMassEngine, Display, "ISMMoveBenchmark: %d moved frames done, requesting exit", GState.NumFramesToRun);
		RequestEngineExit(TEXT("ISMMoveBenchmark frame count reached"));
	}
}

static void Start(const TArray<FString>& Args, UWorld* World)
{
	Stop();

	if (World == nullptr)
	{
		return;
	}
	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (EntitySubsystem == nullptr || World->GetSubsystem<UMassSignalSubsystem>() == nullptr)
	{
		UE_LOGF(LogMassEngine, Error, "ISMMoveBenchmark: the world hosts no Mass entity or signal subsystem");
		return;
	}

	const int32 EntityCount = Args.IsValidIndex(0) ? FMath::Clamp(FCString::Atoi(*Args[0]), 1, MaxEntityCount) : DefaultEntityCount;
	const int32 GroupCount = Args.IsValidIndex(1) ? FMath::Clamp(FCString::Atoi(*Args[1]), 1, FMath::Min(MaxGroupCount, EntityCount)) : FMath::Min(DefaultGroupCount, EntityCount);
	const int32 SignalStride = Args.IsValidIndex(2) ? FMath::Max(FCString::Atoi(*Args[2]), 0) : 1;
	const int32 NumFramesToRun = Args.IsValidIndex(3) ? FMath::Max(FCString::Atoi(*Args[3]), 0) : 0;
	const TCHAR* MeshAssetPath = Args.IsValidIndex(4) ? *Args[4] : DefaultMeshAssetPath;
	const bool bContiguousMovedSet = Args.IsValidIndex(5) && FCString::Atoi(*Args[5]) != 0;

	const UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, MeshAssetPath);
	if (Mesh == nullptr)
	{
		UE_LOGF(LogMassEngine, Error, "ISMMoveBenchmark: could not load mesh '%ls'", MeshAssetPath);
		return;
	}

	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

	FMassElementBitSet Composition;
	Composition.Add<FTransformFragment>();
	Composition.Add<FMassRenderISMCandidateTag>();
	Composition.Add<FMassStaticMeshFragment>();
	Composition.Add<FMassVisualizationMeshFragment>();
	Composition.Add<FMassISMGroupingFragment>();
	const FMassArchetypeHandle Archetype = EntityManager.CreateArchetype(Composition);

	const FConstSharedStruct MeshValue = EntityManager.GetOrCreateConstSharedFragment(FMassStaticMeshFragment(Mesh));
	const FConstSharedStruct VisualizationValue = EntityManager.GetOrCreateConstSharedFragment(FMassVisualizationMeshFragment());

	const int32 GridSide = FMath::CeilToInt32(FMath::Sqrt(static_cast<double>(EntityCount)));
	GState.Entities.Reserve(EntityCount);

	int32 NumCreated = 0;
	for (int32 GroupIndex = 0; GroupIndex < GroupCount; ++GroupIndex)
	{
		// The remainder goes to the first groups, so the counts differ by one at most.
		const int32 NumInGroup = EntityCount / GroupCount + (GroupIndex < EntityCount % GroupCount ? 1 : 0);

		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(MeshValue);
		SharedValues.Add(VisualizationValue);
		SharedValues.Add(EntityManager.GetOrCreateConstSharedFragment(FMassISMGroupingFragment(FGuid::NewGuid())));
		SharedValues.Sort();

		// The contiguous layout moves the leading block of the group, as many entities as the scattered layout moves in this group.
		const int32 NumLeadingMovedInGroup = SignalStride > 0
			? FMath::DivideAndRoundUp(NumCreated + NumInGroup, SignalStride) - FMath::DivideAndRoundUp(NumCreated, SignalStride)
			: 0;

		TArray<FMassEntityHandle> GroupEntities;
		// The creation context is released at the end of the statement, which notifies the observers before the fragments are written.
		EntityManager.BatchCreateEntities(Archetype, SharedValues, NumInGroup, GroupEntities);

		for (int32 IndexInGroup = 0; IndexInGroup < GroupEntities.Num(); ++IndexInGroup)
		{
			const int32 GlobalIndex = NumCreated + IndexInGroup;
			const FVector RestPosition(
				static_cast<double>(GlobalIndex % GridSide) * GridSpacingCm,
				static_cast<double>(GlobalIndex / GridSide) * GridSpacingCm,
				0.0);
			EntityManager.GetFragmentDataChecked<FTransformFragment>(GroupEntities[IndexInGroup]).SetTransform(FTransform(RestPosition));

			bool bMoved = false;
			if (SignalStride == 0)
			{
				bMoved = IndexInGroup == 0;
			}
			else if (bContiguousMovedSet)
			{
				bMoved = IndexInGroup < NumLeadingMovedInGroup;
			}
			else
			{
				bMoved = GlobalIndex % SignalStride == 0;
			}
			if (bMoved)
			{
				GState.MovedEntities.Add(GroupEntities[IndexInGroup]);
				GState.MovedRestPositions.Add(RestPosition);
			}
		}

		NumCreated += GroupEntities.Num();
		GState.Entities.Append(MoveTemp(GroupEntities));
	}

	GState.World = World;
	GState.Mesh.Reset(Mesh);
	GState.NumFramesToRun = NumFramesToRun;
	GState.TickHandle = FWorldDelegates::OnWorldTickStart.AddStatic(&OnWorldTickStart);

	UE_LOGF(LogMassEngine, Display, "ISMMoveBenchmark: %d entities in %d groups, %d moved per frame (%ls), mesh '%ls', %d frames",
		GState.Entities.Num(), GroupCount, GState.MovedEntities.Num(), bContiguousMovedSet ? TEXT("contiguous") : TEXT("scattered"), MeshAssetPath, NumFramesToRun);
}

static FAutoConsoleCommandWithWorldAndArgs StartCommand(
	TEXT("mass.Test.ISMMoveBenchmark.Start"),
	TEXT("Moves auto-ISM instances every frame to measure the Mass end-of-frame pass.")
	TEXT(" Args: [Count=100000] [Groups=4] [SignalStride=1, 0 = one per group] [Frames=0, exit after] [MeshPath] [Contiguous=0, 1 = move the leading block of each group]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Start));

static FAutoConsoleCommandWithWorldAndArgs StopCommand(
	TEXT("mass.Test.ISMMoveBenchmark.Stop"),
	TEXT("Destroys the entities of mass.Test.ISMMoveBenchmark.Start and stops the movement."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& /*Args*/, UWorld* /*World*/)
		{
			Stop();
		}));
} // namespace UE::MassEngine::ISMMoveBenchmark

#endif // !UE_BUILD_SHIPPING
