// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Skinning/SkinningCache.h"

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

	const bool bHasLostBuild = false;
	TestEqual(TEXT("A flipped current pose half keeps the BLAS"), int32(SelectBLASAction(ReadSecondHalf, BuiltLOD, &Flipped, bHasLostBuild)), int32(EBLASAction::Keep));
	return true;
}
#endif

#endif // WITH_DEV_AUTOMATION_TESTS
