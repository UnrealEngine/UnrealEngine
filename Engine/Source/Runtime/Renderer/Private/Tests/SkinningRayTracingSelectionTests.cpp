// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCachePlanDemand.h"

namespace UE::SkinningRayTracingSelectionTests
{
	using namespace UE::SkinningCache;

	static FPrimitive* GetTestPrimitive(int32 Index)
	{
		static FPrimitive TestPrimitives[3];
		return &TestPrimitives[Index];
	}

	static int32 GetTestPrimitiveIndex(const FPrimitive* Primitive)
	{
		return int32(Primitive - GetTestPrimitive(0));
	}

	static void AddCandidates(TArray<Budget::FRayTracingBuildCandidate>& Candidates, int32 PrimitiveIndex, std::initializer_list<uint32> UnbuiltSlots, uint32 NumTrianglesPerSlot, float Priority)
	{
		for (uint32 Slot : UnbuiltSlots)
		{
			Candidates.Add(
			{
				  .Ref = { .Primitive = GetTestPrimitive(PrimitiveIndex), .Slot = Slot }
				, .Priority = Priority
				, .NumTriangles = NumTrianglesPerSlot
			});
		}
	}

	/** "E:S" per slot, e.g. "0:3 2:1". */
	static FString Describe(TConstArrayView<FSlotRef> Slots)
	{
		TArray<FString> Items;
		for (const FSlotRef& Ref : Slots)
		{
			Items.Add(FString::Printf(TEXT("%d:%u"), GetTestPrimitiveIndex(Ref.Primitive), Ref.Slot));
		}
		return FString::Join(Items, TEXT(" "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingInitialBuildsTest,
	"System.Renderer.SkinningCache.InitialBuilds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingInitialBuildsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingSelectionTests;

	// Table 0 has three unbuilt slots, table 2 one. Equal priorities: table and slot order.
	const float EqualPriority = 1.0f;
	TArray<UE::SkinningCache::Budget::FRayTracingBuildCandidate> Entries;
	AddCandidates(Entries, 0, { 0, 1, 3 }, 100, EqualPriority);
	AddCandidates(Entries, 2, { 5 }, 100, EqualPriority);
	TArray<FSlotRef> Builds;

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 0, Builds);
	TestEqual(TEXT("Unlimited: every unbuilt active slot"), Describe(Builds), FString(TEXT("0:0 0:1 0:3 2:5")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 250, Builds);
	TestEqual(TEXT("Cap: whole slots within the cap"), Describe(Builds), FString(TEXT("0:0 0:1")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 10, Builds);
	TestEqual(TEXT("Cap smaller than one slot still builds one slot"), Describe(Builds), FString(TEXT("0:0")));

	// Every kind of build (spawn, LOD change, activation) shares one order: the highest priority first.
	TArray<UE::SkinningCache::Budget::FRayTracingBuildCandidate> Mixed;
	AddCandidates(Mixed, 0, { 0 }, 100, 1.0f);
	AddCandidates(Mixed, 1, { 0, 1 }, 100, 4.0f);
	AddCandidates(Mixed, 2, { 0 }, 100, 2.0f);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Mixed, 300, Builds);
	TestEqual(TEXT("Highest priority first within the cap"), Describe(Builds), FString(TEXT("1:0 1:1 2:0")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Mixed, 10, Builds);
	TestEqual(TEXT("Over the cap: only the highest priority slot"), Describe(Builds), FString(TEXT("1:0")));

	// Required slots build regardless of the cap, before higher priorities.
	TArray<UE::SkinningCache::Budget::FRayTracingBuildCandidate> WithRequired;
	AddCandidates(WithRequired, 0, { 0 }, 100, 4.0f);
	AddCandidates(WithRequired, 1, { 0, 1 }, 100, 1.0f);
	WithRequired[1].bIsRequired = true;
	WithRequired[2].bIsRequired = true;
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(WithRequired, 10, Builds);
	TestEqual(TEXT("Required slots over the cap"), Describe(Builds), FString(TEXT("1:0 1:1")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(WithRequired, 300, Builds);
	TestEqual(TEXT("Required slots first, then the highest priority within the cap"), Describe(Builds), FString(TEXT("1:0 1:1 0:0")));

	TArray<UE::SkinningCache::Budget::FRayTracingBuildCandidate> WithRebuild;
	AddCandidates(WithRebuild, 0, { 0 }, 100, 1.0f);
	AddCandidates(WithRebuild, 1, { 0 }, 100, 4.0f);
	WithRebuild[0].bIsRequired = true;
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(WithRebuild, 1, Builds);
	TestEqual(TEXT("A required rebuild builds over the cap, before a higher priority"), Describe(Builds), FString(TEXT("0:0")));

	// Recomputing without building (a scene update without a render) gives the same selection.
	TArray<FSlotRef> First;
	TArray<FSlotRef> Second;
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 150, First);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 150, Second);
	TestEqual(TEXT("Idempotent"), Describe(Second), Describe(First));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds({}, 0, Builds);
	TestTrue(TEXT("Nothing unbuilt: nothing selected"), Builds.IsEmpty());

	TArray<UE::SkinningCache::Budget::FRayTracingBuildCandidate> NoTriangles;
	AddCandidates(NoTriangles, 0, { 0, 1 }, 0, EqualPriority);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(NoTriangles, 1, Builds);
	TestEqual(TEXT("Slots without triangles count as one"), Describe(Builds), FString(TEXT("0:0")));

	return true;
}

#if RHI_RAYTRACING
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingCandidateSlotTest,
	"System.Renderer.SkinningCache.RayTracingCandidateSlot",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingCandidateSlotTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	// Active slot provider x instances.
	for (uint32 Cell = 0; Cell < 4; ++Cell)
	{
		const bool bHasProvider = (Cell & 1) != 0;
		const bool bHasInstances = (Cell & 2) != 0;

		FPrimitive Primitive;
		Primitive.MaxLOD = 2;
		Primitive.bHasActiveSlotProvider = bHasProvider;

		const int32 FinestLOD = bHasInstances ? 1 : MAX_int8;
		const bool bExpected = bHasInstances || !bHasProvider;
		TestEqual(*FString::Printf(TEXT("Provider %d, instances %d"), bHasProvider, bHasInstances), UE::SkinningCache::RayTracing::IsCandidateSlot(Primitive, FinestLOD), bExpected);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingTraceableTest,
	"System.Renderer.SkinningCache.RayTraceable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingTraceableTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	FRayTracingSlot Slot;
	TestFalse(TEXT("No geometry: static reference pose"), Slot.IsRayTraceable());

	Slot.Geometry = MakeUnique<FSkinnedRayTracingGeometry>();
	Slot.State = EBLASState::Built;
	TestTrue(TEXT("Built: traced"), Slot.IsRayTraceable());

	Slot.State = EBLASState::Pending;
	TestTrue(TEXT("Pending (built this frame): traced"), Slot.IsRayTraceable());

	Slot.State = EBLASState::Unbuilt;
	TestFalse(TEXT("Unbuilt (over the build budget): static reference pose"), Slot.IsRayTraceable());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingBLASActionTest,
	"System.Renderer.SkinningCache.BLASAction",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingBLASActionTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	constexpr uint32 NumPoseBytes = 256;
	constexpr uint32 BuiltOffset = 1024;
	constexpr uint32 MovedOffset = 4096;
	constexpr int32 BuiltLOD = 0;
	constexpr int32 OtherLOD = 1;

	// Ray traced x allocated entry x geometry x other LOD x moved block x lost build.
	for (uint32 Cell = 0; Cell < 64; ++Cell)
	{
		const bool bIsRayTraceSlot = (Cell & 1) != 0;
		const bool bIsAllocated = (Cell & 2) != 0;
		const bool bHasGeometry = (Cell & 4) != 0;
		const bool bIsOtherLOD = (Cell & 8) != 0;
		const bool bHasMoved = (Cell & 16) != 0;
		const bool bHasLostBuild = (Cell & 32) != 0;

		// Only a geometry can lose its build.
		if (bHasLostBuild && !bHasGeometry)
		{
			continue;
		}

		FSlotEntries::FEntry Entry;
		if (bIsAllocated)
		{
			Entry.Block = FBlock{ .Offset = bHasMoved ? MovedOffset : BuiltOffset, .Size = NumPoseBytes };
			Entry.NumPoseHalves = Layout::NumRayTracingPoseHalves;
		}

		FRayTracingSlot Slot;
		if (bHasGeometry)
		{
			Slot.Geometry = MakeUnique<FSkinnedRayTracingGeometry>();
			Slot.EntryOffset = BuiltOffset;
			Slot.VertexOffset = BuiltOffset;
			Slot.LODIndex = int8(BuiltLOD);
			Slot.State = EBLASState::Built;
		}

		const bool bIsRayTraced = bIsRayTraceSlot && bIsAllocated;
		EBLASAction Expected = EBLASAction::Keep;
		if (!bIsRayTraced)
		{
			Expected = bHasGeometry ? EBLASAction::Release : EBLASAction::Keep;
		}
		else if (!bHasGeometry)
		{
			Expected = EBLASAction::Create;
		}
		else if (bHasLostBuild || bIsOtherLOD)
		{
			Expected = EBLASAction::Recreate;
		}
		else if (bHasMoved)
		{
			Expected = EBLASAction::Rebuild;
		}

		const int32 RayTracedLOD = bIsOtherLOD ? OtherLOD : BuiltLOD;
		const FSlotEntries::FEntry* RayTracedEntry = bIsRayTraceSlot ? &Entry : nullptr;
		TestEqual(FString::Printf(TEXT("Cell (ray trace slot %d, allocated %d, geometry %d, other LOD %d, moved %d, lost build %d)"), bIsRayTraceSlot, bIsAllocated, bHasGeometry, bIsOtherLOD, bHasMoved, bHasLostBuild),
			int32(SelectBLASAction(Slot, RayTracedLOD, RayTracedEntry, bHasLostBuild)), int32(Expected));
	}

	// A two-half entry whose current pose half flipped since the BLAS last read it stays in its block: the BLAS refits, no rebuild.
	FSlotEntries::FEntry Flipped;
	Flipped.Block = FBlock{ .Offset = BuiltOffset, .Size = 2 * NumPoseBytes };
	Flipped.NumPoseHalves = Layout::NumRasterPoseHalves;
	Flipped.CurrentPoseHalf = 0;

	FRayTracingSlot ReadSecondHalf;
	ReadSecondHalf.Geometry = MakeUnique<FSkinnedRayTracingGeometry>();
	ReadSecondHalf.EntryOffset = BuiltOffset;
	ReadSecondHalf.VertexOffset = BuiltOffset + NumPoseBytes;
	ReadSecondHalf.LODIndex = int8(BuiltLOD);
	ReadSecondHalf.State = EBLASState::Built;
	ReadSecondHalf.LastBuildVertexOffset = BuiltOffset;

	const bool bHasLostBuild = false;
	TestEqual(TEXT("A flipped current pose half keeps the BLAS"), int32(SelectBLASAction(ReadSecondHalf, BuiltLOD, &Flipped, bHasLostBuild)), int32(EBLASAction::Keep));

	FRayTracingSlot NeverBuiltSlot;
	TestFalse(TEXT("A new slot has no build"), NeverBuiltSlot.HasBuild());
	TestTrue(TEXT("A cancelled or demoted build of a built slot is required"), IsInitialBuildRequired(EBLASAction::Keep, ReadSecondHalf));
	TestFalse(TEXT("A slot never built is capped"), IsInitialBuildRequired(EBLASAction::Keep, NeverBuiltSlot));
	TestFalse(TEXT("A recreate at another LOD is capped"), IsInitialBuildRequired(EBLASAction::Recreate, ReadSecondHalf));
	TestTrue(TEXT("A rebuild of a built slot is required"), IsInitialBuildRequired(EBLASAction::Rebuild, ReadSecondHalf));
	TestFalse(TEXT("A rebuild of a slot never built is capped"), IsInitialBuildRequired(EBLASAction::Rebuild, NeverBuiltSlot));
	TestFalse(TEXT("A created geometry is capped"), IsInitialBuildRequired(EBLASAction::Create, NeverBuiltSlot));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingRequiredBuildsTest,
	"System.Renderer.SkinningCache.RayTracingRequiredBuilds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingRequiredBuildsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::RayTracing;

	static constexpr uint32 NumPoseBytes = 256;
	static constexpr uint32 EntryOffset = 1024;
	static constexpr uint32 MovedEntryOffset = 2048;

	struct FSlotInputs
	{
		bool bHasGeometry = false;
		bool bIsUnbuilt = false;
		bool bHasMoved = false;
		bool bRequiresRebuild = false;
		bool bWasRayTraced = false;
		bool bWasBuilt = false;
	};

	struct FSelection
	{
		int32 NumBuildCandidates = 0;
		int32 NumRequiredCandidates = 0;
		bool bIsInitialBuild = false;
		bool bIsCompetitorInitialBuild = false;
	};

	// One single mesh slot over a skinned current-pose entry, through UpdateSlots and the initial build cap against a higher priority
	// slot of another primitive.
	const auto Select = [](const FSlotInputs& Inputs)
	{
		FLODs LODs;
		TUniquePtr<FPrimitiveLOD> NewLOD = MakeUnique<FPrimitiveLOD>(NumPoseBytes);
		NewLOD->LODIndex = 0;
		NewLOD->PrimitiveHandle = 0;
		NewLOD->RayTracing = MakeUnique<FLODRayTracingSetup>();
		NewLOD->RayTracing->NumTrianglesPerSlot = 1;

		TSharedRef<FStorage> Storage = MakeShared<FStorage>(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 1 << 20);
		FReleaseList Releases;
		NewLOD->Entries.SetNumSlots(1, *Storage, Releases);

		FSlotEntries::FEntry& Entry = NewLOD->Entries[0];
		Entry.Block = FBlock{ .Offset = EntryOffset, .Size = NumPoseBytes };
		Entry.NumPoseHalves = Layout::NumRayTracingPoseHalves;
		Entry.bHasPose = true;
		Entry.bWasSkinnedLastPlan = true;

		const int32 LODHandle = LODs.Add(MoveTemp(NewLOD));
		FPrimitiveLOD& LOD = *LODs[LODHandle];
		LOD.Handle = LODHandle;

		FPrimitive Primitive;
		Primitive.Handle = 0;
		Primitive.PrimitiveIndex = 0;
		Primitive.NumSlots = 1;
		Primitive.MeshKind = EMeshKind::Single;
		Primitive.Use = EUse::RayTracing;
		Primitive.LODHandles = { LODHandle };

		FPrimitive Competitor;
		Competitor.PrimitiveIndex = 1;

		FGeometryUpdates Updates(Storage);
		Updates.ResizePrimitive(Primitive, 1);
		Updates.ResizePrimitive(Competitor, 1);

		FRayTracingSlot& Slot = Primitive.RayTracing.Slots[0];
		if (Inputs.bHasGeometry)
		{
			Slot.Geometry = MakeUnique<FSkinnedRayTracingGeometry>();
			Slot.LODIndex = 0;
			Slot.EntryOffset = Inputs.bHasMoved ? MovedEntryOffset : EntryOffset;
			Slot.VertexOffset = Slot.EntryOffset;
			Slot.State = Inputs.bIsUnbuilt ? EBLASState::Unbuilt : EBLASState::Built;
			Slot.LastBuildVertexOffset = (Inputs.bWasBuilt || !Inputs.bIsUnbuilt) ? EntryOffset : FRayTracingSlot::NeverBuilt;
		}

		if (Inputs.bWasRayTraced)
		{
			Primitive.RayTracing.RayTracedSlots[0].Geometry = Slot.Geometry.Get();
		}

		FPlanDemand Demand(1, LODHandle + 1, 1);
		const FRayTracingSlotDemand SlotDemand = Demand.AddRayTracingSlots(Primitive);
		SlotDemand.AdmittedLODs[0] = 0;
		FLODDemand& LODDemand = Demand.FindOrAddLOD(LOD);
		LODDemand.RayTraceSlots[0] = true;
		LODDemand.bRequiresBLASRebuild = Inputs.bRequiresRebuild;

		FSelection Selection;
		TArray<Budget::FRayTracingBuildCandidate, SceneRenderingAllocator> BuildCandidates;
		TArray<FSlotRef, SceneRenderingAllocator> UnbuiltSlots;
		Updates.UpdateSlots(Primitive, LODs, Demand, BuildCandidates, UnbuiltSlots);
		Selection.NumBuildCandidates = BuildCandidates.Num();
		for (const Budget::FRayTracingBuildCandidate& Candidate : BuildCandidates)
		{
			Selection.NumRequiredCandidates += Candidate.bIsRequired ? 1 : 0;
		}

		BuildCandidates.Add({ .Ref = { .Primitive = &Competitor, .Slot = 0 }, .Priority = 1.0f, .NumTriangles = 1 });

		const bool bCompactsStorage = false;
		Updates.SelectInitialBuilds(BuildCandidates, bCompactsStorage);
		Selection.bIsInitialBuild = (Slot.State == EBLASState::Pending);
		Selection.bIsCompetitorInitialBuild = (Competitor.RayTracing.Slots[0].State == EBLASState::Pending);

		Entry = FSlotEntries::FEntry();
		Updates.ReleaseGeometries(Primitive);
		Updates.Reclaim();
		return Selection;
	};

	IConsoleVariable* InitialBuildCap = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Skinning.Cache.RayTracing.MaxInitialBuildTrianglesPerFrame"));
	if (!TestNotNull(TEXT("r.Skinning.Cache.RayTracing.MaxInitialBuildTrianglesPerFrame exists"), InitialBuildCap))
	{
		return false;
	}

	const int32 OriginalCap = InitialBuildCap->GetInt();
	const EConsoleVariableFlags OriginalSetBy = EConsoleVariableFlags(InitialBuildCap->GetFlags() & ECVF_SetByMask);
	InitialBuildCap->Set(1, OriginalSetBy);

	FSelection Created;
	FSelection Waiting;
	FSelection CancelledFirstBuild;
	FSelection Cancelled;
	FSelection Demoted;
	FSelection Moved;

	ENQUEUE_RENDER_COMMAND(SkinningRayTracingRequiredBuildsTest)([&](FRHICommandListImmediate& RHICmdList)
	{
		Created = Select({});
		Waiting = Select({ .bHasGeometry = true, .bIsUnbuilt = true });
		CancelledFirstBuild = Select({ .bHasGeometry = true, .bIsUnbuilt = true, .bWasRayTraced = true });
		Cancelled = Select({ .bHasGeometry = true, .bIsUnbuilt = true, .bWasRayTraced = true, .bWasBuilt = true });
		Demoted = Select({ .bHasGeometry = true, .bRequiresRebuild = true, .bWasRayTraced = true });
		Moved = Select({ .bHasGeometry = true, .bHasMoved = true, .bWasRayTraced = true });
	});
	FlushRenderingCommands();
	InitialBuildCap->Set(OriginalCap, OriginalSetBy);

	// Geometries never built wait behind higher priorities, even when the last plan published their pending build.
	TestEqual(TEXT("Created: a build candidate"), Created.NumBuildCandidates, 1);
	TestEqual(TEXT("Created: capped"), Created.NumRequiredCandidates, 0);
	TestFalse(TEXT("Created: not built within the cap"), Created.bIsInitialBuild);
	TestTrue(TEXT("Created: the higher priority slot builds"), Created.bIsCompetitorInitialBuild);

	TestEqual(TEXT("Waiting: a build candidate"), Waiting.NumBuildCandidates, 1);
	TestEqual(TEXT("Waiting: capped"), Waiting.NumRequiredCandidates, 0);
	TestFalse(TEXT("Waiting: not built within the cap"), Waiting.bIsInitialBuild);
	TestTrue(TEXT("Waiting: the higher priority slot builds"), Waiting.bIsCompetitorInitialBuild);

	TestEqual(TEXT("Cancelled first build: capped"), CancelledFirstBuild.NumRequiredCandidates, 0);
	TestFalse(TEXT("Cancelled first build: not built within the cap"), CancelledFirstBuild.bIsInitialBuild);
	TestTrue(TEXT("Cancelled first build: the higher priority slot builds"), CancelledFirstBuild.bIsCompetitorInitialBuild);

	// Built slots rebuild this frame over the cap, before the higher priority slot.
	TestEqual(TEXT("Cancelled: a required build candidate"), Cancelled.NumRequiredCandidates, 1);
	TestTrue(TEXT("Cancelled: built over the cap"), Cancelled.bIsInitialBuild);
	TestFalse(TEXT("Cancelled: the higher priority slot waits"), Cancelled.bIsCompetitorInitialBuild);

	TestEqual(TEXT("Demoted for a deformation rebuild: a required build candidate"), Demoted.NumRequiredCandidates, 1);
	TestTrue(TEXT("Demoted for a deformation rebuild: built over the cap"), Demoted.bIsInitialBuild);
	TestFalse(TEXT("Demoted for a deformation rebuild: the higher priority slot waits"), Demoted.bIsCompetitorInitialBuild);

	TestEqual(TEXT("Moved: a required build candidate"), Moved.NumRequiredCandidates, 1);
	TestTrue(TEXT("Moved: built over the cap"), Moved.bIsInitialBuild);
	TestFalse(TEXT("Moved: the higher priority slot waits"), Moved.bIsCompetitorInitialBuild);
	return true;
}
#endif

#endif // WITH_DEV_AUTOMATION_TESTS
