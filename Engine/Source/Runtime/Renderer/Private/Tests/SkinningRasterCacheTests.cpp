// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "SkeletalRenderPublic.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Skinning/SkinningCache.h"
#include "SkinningCacheDefinitions.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRasterSlotWriteTest,
	"System.Renderer.SkinningCache.Raster.SlotWrites",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRasterSlotWriteTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	FSlotEntries::FEntry Entry;
	Entry.Block = { .Offset = 64, .Size = 64 };

	// Applies a plan's decision the way Emit does.
	const auto Plan = [&Entry](const Layout::FSlotWriteInputs& Inputs)
	{
		const Layout::FSlotWriteDecision Decision = Layout::SelectSlotWrite(Entry, Inputs);
		Entry.CurrentPoseHalf = Decision.CurrentPoseHalf;
		Entry.bWasSkinnedLastPlan = Decision.bWasSkinnedLastPlan;
		Entry.bHasPose = true;
		return Decision;
	};

	const auto IsCurrentPoseHalfOne = [](const Layout::FSlotWriteDecision& Decision)
	{
		return (Decision.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF) != 0;
	};

	const Layout::FSlotWriteInputs Unchanged = { .bHasPreviousPositions = true, .bIsFirstPlanOfFrame = true };
	const Layout::FSlotWriteInputs UnchangedLaterPlan = { .bHasPreviousPositions = true };
	const Layout::FSlotWriteInputs Changed = { .bHasPreviousPositions = true, .bHasPoseChanged = true, .bIsFirstPlanOfFrame = true };
	const Layout::FSlotWriteInputs ChangedWithReset = { .bHasPreviousPositions = true, .bHasPoseChanged = true, .bIsFirstPlanOfFrame = true, .PoseUpdate = EPoseUpdate::ResetsHistory };
	const Layout::FSlotWriteInputs UnchangedWithReset = { .bHasPreviousPositions = true, .bIsFirstPlanOfFrame = true, .PoseUpdate = EPoseUpdate::ResetsHistory };
	const Layout::FSlotWriteInputs OnePose = { .bIsFirstPlanOfFrame = true };

	{
		const Layout::FSlotWriteDecision Decision = Plan(Unchanged);
		TestTrue(TEXT("New entry: skinned without a pose change"), Decision.Action == Layout::ESlotWriteAction::Skin);
		TestEqual(TEXT("New entry: the previous pose is skinned into the other half (no stored history)"), Decision.SlotWriteFlags & ~SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF, SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS);
		TestTrue(TEXT("New entry: the current pose goes to half 1"), Entry.CurrentPoseHalf == 1 && IsCurrentPoseHalfOne(Decision));
	}

	{
		const Layout::FSlotWriteDecision Decision = Plan(Changed);
		TestEqual(TEXT("Steady skin: no copy, no previous-pose skin"), Decision.SlotWriteFlags & ~SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF, 0u);
		TestTrue(TEXT("Steady skin: the current pose moves to the other half (the old one is the previous pose)"), Entry.CurrentPoseHalf == 0 && !IsCurrentPoseHalfOne(Decision));
		Plan(Changed);
		TestEqual(TEXT("Steady skins alternate halves"), uint32(Entry.CurrentPoseHalf), 1u);
	}

	{
		const Layout::FSlotWriteDecision Decision = Plan(UnchangedLaterPlan);
		TestTrue(TEXT("Later plan of the frame: the frame's skin stays, no hold"), Decision.Action == Layout::ESlotWriteAction::None);
		TestTrue(TEXT("Later plan of the frame: the entry still counts as skinned this frame"), Entry.bWasSkinnedLastPlan && Entry.CurrentPoseHalf == 1);
	}

	{
		const Layout::FSlotWriteInputs AnimatedLaterPlan = { .bHasPreviousPositions = true, .bIsAnimated = true };
		TestTrue(TEXT("Animated: a later plan of a skinned frame does not skin again"), Plan(AnimatedLaterPlan).Action == Layout::ESlotWriteAction::None);

		FSlotEntries::FEntry AnimatedEntry = Entry;
		AnimatedEntry.bWasSkinnedLastPlan = false;
		const Layout::FSlotWriteInputs AnimatedFirstPlan = { .bHasPreviousPositions = true, .bIsAnimated = true, .bIsFirstPlanOfFrame = true };
		TestTrue(TEXT("Animated: the frame's first plan skins without a pose change"), Layout::SelectSlotWrite(AnimatedEntry, AnimatedFirstPlan).Action == Layout::ESlotWriteAction::Skin);
		TestTrue(TEXT("Animated: a later plan skins an entry the frame has not skinned"), Layout::SelectSlotWrite(AnimatedEntry, AnimatedLaterPlan).Action == Layout::ESlotWriteAction::Skin);
		TestFalse(TEXT("Repeated skin: a later plan's first skin of an entry is not repeated"), Layout::SelectSlotWrite(AnimatedEntry, AnimatedLaterPlan).bIsRepeatedSkin);

		const Layout::FSlotWriteInputs ChangedLaterPlan = { .bHasPreviousPositions = true, .bHasPoseChanged = true };
		TestTrue(TEXT("Repeated skin: a later plan skinning an entry the frame skinned is repeated"), Layout::SelectSlotWrite(Entry, ChangedLaterPlan).bIsRepeatedSkin);

		const Layout::FSlotWriteInputs UpdatedLaterPlan = { .bHasPreviousPositions = true, .bHasPoseChanged = true, .PoseUpdate = EPoseUpdate::Changed };
		TestTrue(TEXT("Pose updated between renderers: a later plan skins the new pose"), Layout::SelectSlotWrite(Entry, UpdatedLaterPlan).Action == Layout::ESlotWriteAction::Skin);
		TestFalse(TEXT("Pose updated between renderers: not a repeated skin"), Layout::SelectSlotWrite(Entry, UpdatedLaterPlan).bIsRepeatedSkin);

		const Layout::FSlotWriteInputs AnimatedUpdatedLaterPlan = { .bHasPreviousPositions = true, .bIsAnimated = true, .PoseUpdate = EPoseUpdate::Changed };
		TestTrue(TEXT("Pose updated between renderers: an animated entry the frame skinned skins the new pose"), Layout::SelectSlotWrite(Entry, AnimatedUpdatedLaterPlan).Action == Layout::ESlotWriteAction::Skin);
		TestFalse(TEXT("Pose updated between renderers: an animated skin of the new pose is not repeated"), Layout::SelectSlotWrite(Entry, AnimatedUpdatedLaterPlan).bIsRepeatedSkin);
		TestFalse(TEXT("Repeated skin: the frame's first plan never repeats"), Layout::SelectSlotWrite(Entry, Changed).bIsRepeatedSkin);
	}

	{
		const Layout::FSlotWriteDecision Decision = Plan(Unchanged);
		TestTrue(TEXT("Held start: a write without a skin"), Decision.Action == Layout::ESlotWriteAction::Hold);
		TestEqual(TEXT("Held start: copies the current half over the other one (no motion while held)"), Decision.SlotWriteFlags & ~SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF, SKINNING_CACHE_SLOT_WRITE_HOLD);
		TestTrue(TEXT("Held start: the current half stays and is named in the record"), Entry.CurrentPoseHalf == 1 && IsCurrentPoseHalfOne(Decision));
	}

	{
		const Layout::FSlotWriteDecision Decision = Plan(Unchanged);
		TestTrue(TEXT("Still held: nothing to write"), Decision.Action == Layout::ESlotWriteAction::None);
		TestEqual(TEXT("Still held: the current half stays"), uint32(Entry.CurrentPoseHalf), 1u);
	}

	{
		const Layout::FSlotWriteDecision Decision = Plan(Changed);
		TestEqual(TEXT("Resume: an ordinary skin (the other half holds the held pose)"), Decision.SlotWriteFlags & ~SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF, 0u);
		TestEqual(TEXT("Resume: the current pose moves to the other half"), uint32(Entry.CurrentPoseHalf), 0u);
	}

	{
		const Layout::FSlotWriteDecision Decision = Plan(ChangedWithReset);
		TestEqual(TEXT("History reset (teleport): the previous pose is skinned from the previous bones"), Decision.SlotWriteFlags & ~SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF, SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS);
		TestEqual(TEXT("History reset: halves still alternate"), uint32(Entry.CurrentPoseHalf), 1u);
		TestEqual(TEXT("A history reset without a pose change only holds"), Plan(UnchangedWithReset).SlotWriteFlags & ~SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF, SKINNING_CACHE_SLOT_WRITE_HOLD);
	}

	// A two-pose entry's skin moves its current pose to the other half, except a later plan's skin of an entry the frame did not skin; nothing else moves it.
	{
		const EPoseUpdate PoseUpdates[] = { EPoseUpdate::None, EPoseUpdate::Changed, EPoseUpdate::ResetsHistory };
		int32 NumSkinsMisplacingHalf = 0;
		int32 NumWritesMovingHalf = 0;

		for (const EPoseUpdate PoseUpdate : PoseUpdates)
		{
			for (uint32 Case = 0; Case < 64; ++Case)
			{
				FSlotEntries::FEntry CaseEntry;
				CaseEntry.Block = { .Offset = 64, .Size = 64 };
				CaseEntry.bHasPose = (Case & 1) != 0;
				CaseEntry.bWasSkinnedLastPlan = (Case & 2) != 0;
				CaseEntry.CurrentPoseHalf = uint8((Case >> 2) & 1);

				const Layout::FSlotWriteInputs Inputs =
				{
					  .bHasPreviousPositions = true
					, .bHasPoseChanged = (Case & 8) != 0
					, .bIsAnimated = (Case & 16) != 0
					, .bIsFirstPlanOfFrame = (Case & 32) != 0
					, .PoseUpdate = PoseUpdate
				};

				const Layout::FSlotWriteDecision Decision = Layout::SelectSlotWrite(CaseEntry, Inputs);
				const bool bMovesHalf = (Decision.CurrentPoseHalf != CaseEntry.CurrentPoseHalf);
				const bool bSkins = (Decision.Action == Layout::ESlotWriteAction::Skin);
				const bool bIsHalfMoveRequired = Inputs.bIsFirstPlanOfFrame || CaseEntry.bWasSkinnedLastPlan;
				NumSkinsMisplacingHalf += (bSkins && (bMovesHalf != bIsHalfMoveRequired)) ? 1 : 0;
				NumWritesMovingHalf += (!bSkins && bMovesHalf) ? 1 : 0;
			}
		}

		TestEqual(TEXT("A two-pose entry's skin keeps the previous frame's pose in the other half"), NumSkinsMisplacingHalf, 0);
		TestEqual(TEXT("Only skins move the current pose"), NumWritesMovingHalf, 0);
	}

	{
		FSlotEntries::FEntry RayTracingEntry;
		RayTracingEntry.Block = { .Offset = 0, .Size = 32 };
		const Layout::FSlotWriteDecision New = Layout::SelectSlotWrite(RayTracingEntry, OnePose);
		TestTrue(TEXT("Ray tracing entry without a pose: skinned"), New.Action == Layout::ESlotWriteAction::Skin);
		TestEqual(TEXT("Ray tracing entries hold one pose: no flags, no half"), New.SlotWriteFlags | uint32(New.CurrentPoseHalf), 0u);

		RayTracingEntry.bHasPose = true;
		RayTracingEntry.bWasSkinnedLastPlan = true;
		TestTrue(TEXT("Ray tracing entry unchanged: no hold copy"), Layout::SelectSlotWrite(RayTracingEntry, OnePose).Action == Layout::ESlotWriteAction::None);
	}

	TestEqual(TEXT("Flags leave the slot readable"), (7u | SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS | SKINNING_CACHE_SLOT_WRITE_HOLD | SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF) & SKINNING_CACHE_SLOT_WRITE_SLOT_MASK, 7u);

	{
		const Layout::FSlotWrite Written =
		{
			  .Slot = 7
			, .Flags = SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS
			, .EntryOffset = 256
			, .PrimitiveIndex = 3
			, .MorphDeltaOffset = 600
			, .ClothSections = UE::HLSL::PackSkinningCacheClothSections(2, 1)
			, .PreviousMorphDeltaOffset = 1200
			, .BoneTransformOffset = 96
		};

		TArray<uint32, SceneRenderingAllocator> SlotWrites;
		Layout::AppendSlotWrite(SlotWrites, Layout::FSlotWrite{});
		Layout::AppendSlotWrite(SlotWrites, Written);
		const Layout::FSlotWrite Read = Layout::GetSlotWrite(SlotWrites, 1);

		TestEqual(TEXT("Slot writes hold SKINNING_CACHE_NUM_SLOT_WRITE_WORDS words"), Layout::GetNumSlotWrites(SlotWrites), 2u);
		TestTrue(TEXT("Slot write round trip"), Read.Slot == Written.Slot
			&& Read.Flags == Written.Flags
			&& Read.EntryOffset == Written.EntryOffset
			&& Read.PrimitiveIndex == Written.PrimitiveIndex
			&& Read.MorphDeltaOffset == Written.MorphDeltaOffset
			&& Read.ClothSections == Written.ClothSections
			&& Read.PreviousMorphDeltaOffset == Written.PreviousMorphDeltaOffset
			&& Read.BoneTransformOffset == Written.BoneTransformOffset);
		TestEqual(TEXT("Default slot write has no previous morph deltas"), Layout::GetSlotWrite(SlotWrites, 0).PreviousMorphDeltaOffset, SKINNING_CACHE_NO_MORPH_DELTAS);
		TestEqual(TEXT("Default slot write reads the scene bone transforms"), Layout::GetSlotWrite(SlotWrites, 0).BoneTransformOffset, SKINNING_CACHE_SCENE_BONE_TRANSFORMS);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningBoneLayoutTest,
	"System.Renderer.SkinningCache.Raster.BoneLayout",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningBoneLayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const auto SetSection = [](FSkelMeshRenderSection& Section, uint32 BaseVertexIndex, uint32 NumVertices, uint32 NumTriangles, bool bDisabled, TArray<FBoneIndexType> BoneMap)
	{
		Section.BaseVertexIndex = BaseVertexIndex;
		Section.NumVertices = NumVertices;
		Section.NumTriangles = NumTriangles;
		Section.bDisabled = bDisabled;
		Section.BoneMap = FSkelMeshBoneMap(MoveTemp(BoneMap));
	};

	const bool bDisabled = true;
	const bool bEnabled = false;
	TArray<FSkelMeshRenderSection> Sections;
	Sections.SetNum(4);
	SetSection(Sections[0], 0, 10, 4, bEnabled, { 3, 7 });
	SetSection(Sections[1], 10, 5, 2, bDisabled, { 1 });
	SetSection(Sections[2], 15, 6, 0, bEnabled, { 2 });
	SetSection(Sections[3], 21, 8, 3, bEnabled, { 7, 0, 5 });

	{
		const FBoneLayout Layout = MakeBoneLayout(Sections, {}, 29, MAX_uint32);
		TestEqual(TEXT("Disabled and empty sections get no span"), Layout.Spans.Num(), 2);
		TestEqual(TEXT("Bone map concatenates the drawn sections' maps"), Layout.BoneMap, TArray<FBoneIndexType>({ 3, 7, 7, 0, 5 }));

		if (Layout.Spans.Num() == 2)
		{
			TestEqual(TEXT("First span vertices"), Layout.Spans[0].FirstVertex, 0u);
			TestEqual(TEXT("First span vertex count"), Layout.Spans[0].NumVertices, 10u);
			TestEqual(TEXT("First span bone offset"), Layout.Spans[0].BoneOffset, 0u);
			TestEqual(TEXT("Second span vertices"), Layout.Spans[1].FirstVertex, 21u);
			TestEqual(TEXT("Second span vertex count"), Layout.Spans[1].NumVertices, 8u);
			TestEqual(TEXT("Second span bone offset skips disabled sections"), Layout.Spans[1].BoneOffset, 2u);
		}
	}

	{
		const TArray<FBoneIndexType> UnifiedBoneMap = { 0, 1, 2, 3 };
		const FBoneLayout Layout = MakeBoneLayout(Sections, UnifiedBoneMap, 29, MAX_uint32);
		TestEqual(TEXT("Unified bone map is one span"), Layout.Spans.Num(), 1);
		TestEqual(TEXT("Unified bone map is the layout"), Layout.BoneMap, UnifiedBoneMap);

		if (Layout.Spans.Num() == 1)
		{
			TestEqual(TEXT("Unified span covers the LOD"), Layout.Spans[0].NumVertices, 29u);
			TestEqual(TEXT("Unified span bone offset"), Layout.Spans[0].BoneOffset, 0u);
		}
	}

	{
		const uint32 MaxSpanVertices = 4;
		const FBoneLayout Layout = MakeBoneLayout(Sections, {}, 29, MaxSpanVertices);
		TestEqual(TEXT("Long sections split into spans of at most MaxSpanVertices"), Layout.Spans.Num(), 5);
		TestEqual(TEXT("Splitting leaves the bone map unchanged"), Layout.BoneMap, TArray<FBoneIndexType>({ 3, 7, 7, 0, 5 }));

		if (Layout.Spans.Num() == 5)
		{
			TestEqual(TEXT("Last chunk of a section is the remainder"), Layout.Spans[2].NumVertices, 2u);
			TestEqual(TEXT("Chunks continue the section's vertices"), Layout.Spans[2].FirstVertex, 8u);
			TestEqual(TEXT("Chunks keep their section's bone offset"), Layout.Spans[2].BoneOffset, 0u);
			TestEqual(TEXT("Next section starts a new chunk"), Layout.Spans[3].FirstVertex, 21u);
			TestEqual(TEXT("Next section's chunks use its bone offset"), Layout.Spans[4].BoneOffset, 2u);
			TestEqual(TEXT("Exact multiple leaves no empty chunk"), Layout.Spans[4].NumVertices, 4u);
			TestTrue(TEXT("Chunks before the last are full and contiguous"), Layout.Spans[0].FirstVertex == 0 && Layout.Spans[0].NumVertices == 4 && Layout.Spans[0].BoneOffset == 0
				&& Layout.Spans[1].FirstVertex == 4 && Layout.Spans[1].NumVertices == 4 && Layout.Spans[1].BoneOffset == 0
				&& Layout.Spans[3].NumVertices == 4 && Layout.Spans[3].BoneOffset == 2 && Layout.Spans[4].FirstVertex == 25);
		}
	}

	{
		const TArray<FBoneIndexType> UnifiedBoneMap = { 0, 1, 2, 3 };
		const uint32 MaxSpanVertices = 10;
		const FBoneLayout Layout = MakeBoneLayout(Sections, UnifiedBoneMap, 29, MaxSpanVertices);
		TestEqual(TEXT("Unified LOD splits into chunks"), Layout.Spans.Num(), 3);

		if (Layout.Spans.Num() == 3)
		{
			TestTrue(TEXT("Unified chunks before the last are full and contiguous"), Layout.Spans[0].FirstVertex == 0 && Layout.Spans[0].NumVertices == 10 && Layout.Spans[0].BoneOffset == 0
				&& Layout.Spans[1].FirstVertex == 10 && Layout.Spans[1].NumVertices == 10 && Layout.Spans[1].BoneOffset == 0);
			TestEqual(TEXT("Unified last chunk"), Layout.Spans[2].FirstVertex, 20u);
			TestEqual(TEXT("Unified last chunk vertex count"), Layout.Spans[2].NumVertices, 9u);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRasterBoneTransformSourceTest,
	"System.Renderer.SkinningCache.Raster.BoneTransformSource",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRasterBoneTransformSourceTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	for (const EBoneTransformStorageMode StorageMode : { EBoneTransformStorageMode::BoneMap, EBoneTransformStorageMode::Direct })
	{
		TestFalse(TEXT("Instanced entries read the scene transforms at any LOD"), IsBoneMapGatherRequired(EMeshKind::Instanced, StorageMode, 2, 0));
		TestTrue(TEXT("Single mesh entries at another LOD than the pose gather"), IsBoneMapGatherRequired(EMeshKind::Single, StorageMode, 2, 1));
	}

	TestFalse(TEXT("Single mesh entries at the pose LOD read bone map transforms"), IsBoneMapGatherRequired(EMeshKind::Single, EBoneTransformStorageMode::BoneMap, 1, 1));
	TestTrue(TEXT("Single mesh entries always gather from skeleton-order transforms"), IsBoneMapGatherRequired(EMeshKind::Single, EBoneTransformStorageMode::Direct, 1, 1));
	TestTrue(TEXT("Single mesh entries without a pose gather"), IsBoneMapGatherRequired(EMeshKind::Single, EBoneTransformStorageMode::BoneMap, 0, INDEX_NONE));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRasterInstanceStateTest,
	"System.Renderer.SkinningCache.Raster.InstanceState",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRasterInstanceStateTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	FSlotEntries::FEntry Entry;
	TestEqual(TEXT("No entry: the reference pose marker"), Layout::GetInstanceStateEntryBits(Entry), SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK);

	constexpr uint32 Alignment = SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES;
	Entry.Block = { .Offset = 3 * Alignment, .Size = Alignment };
	Entry.NumPoseHalves = Layout::NumRayTracingPoseHalves;
	TestEqual(TEXT("An entry without a previous pose (ray tracing only) is no raster entry"), Layout::GetInstanceStateEntryBits(Entry), SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK);

	Entry.Block.Size = 2 * Alignment;
	Entry.NumPoseHalves = Layout::NumRasterPoseHalves;
	TestEqual(TEXT("Offset in alignment units, half 0"), Layout::GetInstanceStateEntryBits(Entry), 3u);

	Entry.CurrentPoseHalf = 1;
	const uint32 Bits = Layout::GetInstanceStateEntryBits(Entry);
	TestEqual(TEXT("Half 1 sets the half bit and keeps the offset"), Bits & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK, 3u);
	TestTrue(TEXT("Half 1 sets the half bit"), (Bits & SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF) != 0);
	TestTrue(TEXT("An entry in half 1 is not mistaken for no entry"), (Bits & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK) != SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK);

	Entry.Block.Offset = (SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK - 1) * Alignment;
	TestEqual(TEXT("The last addressable unit (4 GB less one unit) stays distinct from no entry"), Layout::GetInstanceStateEntryBits(Entry) & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK, SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK - 1);
	TestEqual(TEXT("The offset bits address 4 GB"), (uint64(SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK) + 1) * Alignment, uint64(1) << 32);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningLODLookupTest,
	"System.Renderer.SkinningCache.LODLookup",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningLODLookupTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	// LOD 1 has no handle (creation pending).
	const TArray<int32> LODHandles = { 4, INDEX_NONE, 7, 9 };
	TestEqual(TEXT("An instance reads its LOD"), LODSelection::FindLODHandle(LODHandles, 2), 7);
	TestEqual(TEXT("A LOD without a handle has no entry (reference pose), not another LOD's"), LODSelection::FindLODHandle(LODHandles, 1), int32(INDEX_NONE));
	TestEqual(TEXT("A LOD past the handles has none"), LODSelection::FindLODHandle(LODHandles, 5), int32(INDEX_NONE));
	TestEqual(TEXT("A negative LOD has none"), LODSelection::FindLODHandle(LODHandles, -1), int32(INDEX_NONE));

	const int32 LastMaskLOD = 15;
	const int32 LODPastShiftWidth = 40;
	const FRasterState Raster;
	TestTrue(TEXT("The last mask LOD is a raster cache LOD"), Raster.IsRasterCacheLOD(LastMaskLOD));
	TestFalse(TEXT("A LOD past the shift width is no raster cache LOD"), Raster.IsRasterCacheLOD(LODPastShiftWidth));
	TestFalse(TEXT("A negative LOD is no raster cache LOD"), Raster.IsRasterCacheLOD(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningInstanceVisibilityTest,
	"System.Renderer.SkinningCache.Visibility.InstanceInViews",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningInstanceVisibilityTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	// Camera at the origin looking down +X, 90 degree field of view.
	const FMatrix ViewMatrix = FLookFromMatrix(FVector::ZeroVector, FVector(1, 0, 0), FVector(0, 0, 1));
	const FMatrix ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(45.0f), 1.0f, 1.0f, 10.0f);
	Views::FViewSnapshot View;
	View.ViewOrigin = FVector::ZeroVector;
	const bool bUseNearPlane = false;
	GetViewFrustumBounds(View.Frustum, ViewMatrix * ProjectionMatrix, bUseNearPlane);
	const TArray<Views::FViewSnapshot> ViewSnapshots = { View };
	Views::FViewSnapshot RayTracedView = View;
	RayTracedView.bIsRayTraced = true;
	const TArray<Views::FViewSnapshot> RayTracedViews = { RayTracedView };

	TestTrue(TEXT("In front: visible"), Views::IsInstanceInViews(FVector(10000, 0, 0), 100.0f, ViewSnapshots, 0.0f));
	TestFalse(TEXT("Behind: hidden"), Views::IsInstanceInViews(FVector(-3000, 0, 0), 100.0f, ViewSnapshots, 5000.0f));
	TestTrue(TEXT("Behind within the ray tracing radius of a ray traced view: visible (reflections)"), Views::IsInstanceInViews(FVector(-3000, 0, 0), 100.0f, RayTracedViews, 5000.0f));
	TestFalse(TEXT("Behind beyond the ray tracing radius: hidden"), Views::IsInstanceInViews(FVector(-10000, 0, 0), 100.0f, RayTracedViews, 5000.0f));
	TestTrue(TEXT("Sphere crossing the frustum side: visible"), Views::IsInstanceInViews(FVector(10000, 10500, 0), 1000.0f, ViewSnapshots, 0.0f));
	TestFalse(TEXT("Far to the side: hidden"), Views::IsInstanceInViews(FVector(10000, 13000, 0), 100.0f, ViewSnapshots, 0.0f));
	TestFalse(TEXT("No views: hidden (callers treat no views as visible)"), Views::IsInstanceInViews(FVector(10000, 0, 0), 100.0f, {}, 5000.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRasterAdmissionTest,
	"System.Renderer.SkinningCache.Raster.Admission",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRasterAdmissionTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const uint64 BudgetBytes = 1000;
	const uint64 FittingBytes = 1000;
	const uint64 OverBudgetBytes = 1001;

	const auto TestAdmission = [this, BudgetBytes](const TCHAR* What, bool bIsRequired, bool bIsEligible, uint64 RequestedBytes, Budget::ERasterAdmission Expected, uint64 ExpectedAdmittedBytes)
	{
		Budget::FRasterBudget RasterBudget(BudgetBytes);
		const Budget::ERasterAdmission Admission = RasterBudget.AdmitPrimitive(bIsRequired, bIsEligible, RequestedBytes);
		TestEqual(FString::Printf(TEXT("%s: admission"), What), int32(Admission), int32(Expected));
		TestEqual(FString::Printf(TEXT("%s: admitted bytes"), What), RasterBudget.GetAdmittedBytes(), ExpectedAdmittedBytes);
	};

	const bool bIsRequired = true;
	const bool bIsOptional = false;
	const bool bIsEligible = true;
	const bool bIsIneligible = false;

	TestAdmission(TEXT("Optional, eligible, fits exactly"), bIsOptional, bIsEligible, FittingBytes, Budget::ERasterAdmission::Cached, FittingBytes);
	TestAdmission(TEXT("Optional, eligible, over budget"), bIsOptional, bIsEligible, OverBudgetBytes, Budget::ERasterAdmission::Rejected, 0);
	TestAdmission(TEXT("Optional, ineligible, fits"), bIsOptional, bIsIneligible, FittingBytes, Budget::ERasterAdmission::Ineligible, 0);
	TestAdmission(TEXT("Optional, ineligible, over budget"), bIsOptional, bIsIneligible, OverBudgetBytes, Budget::ERasterAdmission::Ineligible, 0);
	TestAdmission(TEXT("Required, eligible, fits"), bIsRequired, bIsEligible, FittingBytes, Budget::ERasterAdmission::Cached, FittingBytes);
	TestAdmission(TEXT("Required, eligible, over budget: cached and charged"), bIsRequired, bIsEligible, OverBudgetBytes, Budget::ERasterAdmission::Cached, OverBudgetBytes);
	TestAdmission(TEXT("Required, ineligible, fits"), bIsRequired, bIsIneligible, FittingBytes, Budget::ERasterAdmission::Cached, FittingBytes);
	TestAdmission(TEXT("Required, ineligible, over budget"), bIsRequired, bIsIneligible, OverBudgetBytes, Budget::ERasterAdmission::Cached, OverBudgetBytes);

	// Each primitive gets what earlier ones left; rejections charge nothing.
	{
		Budget::FRasterBudget RasterBudget(BudgetBytes);
		TestEqual(TEXT("First fits"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 600)), int32(Budget::ERasterAdmission::Cached));
		TestEqual(TEXT("Second is over the rest"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 500)), int32(Budget::ERasterAdmission::Rejected));
		TestEqual(TEXT("Third fits the rest"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 400)), int32(Budget::ERasterAdmission::Cached));
		TestEqual(TEXT("Nothing left"), RasterBudget.GetAdmittedBytes(), BudgetBytes);
		TestEqual(TEXT("Nothing requested fits a full budget"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 0)), int32(Budget::ERasterAdmission::Cached));
	}

	// Required primitives over the rest are cached and exhaust the budget for later optional ones.
	{
		Budget::FRasterBudget RasterBudget(BudgetBytes);
		RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 400);
		TestEqual(TEXT("Required over the rest"), int32(RasterBudget.AdmitPrimitive(bIsRequired, bIsEligible, 900)), int32(Budget::ERasterAdmission::Cached));
		TestEqual(TEXT("Over budget"), RasterBudget.GetAdmittedBytes(), uint64(1300));
		TestEqual(TEXT("Optional after exhaustion"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 0)), int32(Budget::ERasterAdmission::Rejected));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRasterModeTest,
	"System.Renderer.SkinningCache.Raster.Mode",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRasterModeTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	struct FCase
	{
		const TCHAR* What = nullptr;
		Budget::ERasterAdmission Admission = Budget::ERasterAdmission::None;
		bool bIsRequired = false;
		bool bHasAllRasterEntries = false;
		ERasterMode Expected = ERasterMode::Inline;
	};

	const FCase Cases[] =
	{
		{ TEXT("Optional, none, complete"), Budget::ERasterAdmission::None, false, true, ERasterMode::Inline },
		{ TEXT("Optional, none, incomplete"), Budget::ERasterAdmission::None, false, false, ERasterMode::Inline },
		{ TEXT("Optional, ineligible, complete"), Budget::ERasterAdmission::Ineligible, false, true, ERasterMode::Inline },
		{ TEXT("Optional, ineligible, incomplete"), Budget::ERasterAdmission::Ineligible, false, false, ERasterMode::Inline },
		{ TEXT("Optional, rejected, complete"), Budget::ERasterAdmission::Rejected, false, true, ERasterMode::Inline },
		{ TEXT("Optional, rejected, incomplete"), Budget::ERasterAdmission::Rejected, false, false, ERasterMode::Inline },
		{ TEXT("Optional, cached, complete"), Budget::ERasterAdmission::Cached, false, true, ERasterMode::Cache },
		{ TEXT("Optional, cached, incomplete: inline until allocated"), Budget::ERasterAdmission::Cached, false, false, ERasterMode::Inline },
		{ TEXT("Required, none, complete"), Budget::ERasterAdmission::None, true, true, ERasterMode::Cache },
		{ TEXT("Required, none, incomplete"), Budget::ERasterAdmission::None, true, false, ERasterMode::Cache },
		{ TEXT("Required, cached, complete"), Budget::ERasterAdmission::Cached, true, true, ERasterMode::Cache },
		{ TEXT("Required, cached, incomplete"), Budget::ERasterAdmission::Cached, true, false, ERasterMode::Cache },
	};

	for (const FCase& Case : Cases)
	{
		const ERasterMode Mode = Budget::SelectRasterMode(Case.bIsRequired, Case.Admission, Case.bHasAllRasterEntries);
		TestEqual(Case.What, int32(Mode), int32(Case.Expected));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheHandOffTest,
	"System.Renderer.SkinningCache.HandOff",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheHandOffTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	int32 MeshObject = 0;
	int32 OtherMeshObject = 0;
	int32 RenderData = 0;
	int32 OtherRenderData = 0;
	const FHandOffKey Removed
	{
		  .MeshObject = &MeshObject
		, .RenderData = &RenderData
		, .NumSlots = 64
		, .Use = 3
		, .bIsRequired = false
		, .bHasActiveSlotProvider = true
	};

	TestTrue(TEXT("Recreated render state: replaces the mesh object, same component, mesh, slots and use"), CanHandOff(Removed, Removed));

	FHandOffKey Registered = Removed;
	Registered.MeshObject = &OtherMeshObject;
	TestFalse(TEXT("Replaces another mesh object"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.MeshObject = nullptr;
	TestFalse(TEXT("New render state (no replaced mesh object)"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.RenderData = &OtherRenderData;
	TestFalse(TEXT("Mesh swapped"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.NumSlots = 65;
	TestFalse(TEXT("Slot count changed"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.Use = 1;
	TestFalse(TEXT("Ray tracing use dropped"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.bIsRequired = true;
	TestFalse(TEXT("Cache now required"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.bHasActiveSlotProvider = false;
	TestFalse(TEXT("Provider no longer reports active slots"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.bHasWPO = true;
	TestFalse(TEXT("Now ray traced with world position offsets"), CanHandOff(Removed, Registered));

	FHandOffKey RemovedWithWPO = Removed;
	RemovedWithWPO.bHasWPO = true;
	TestTrue(TEXT("Recreated render state with world position offsets"), CanHandOff(RemovedWithWPO, RemovedWithWPO));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheHandOffKeepsHistoryTest,
	"System.Renderer.SkinningCache.HandOffKeepsHistory",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheHandOffKeepsHistoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	FStorage Storage(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 1 << 20);
	FReleaseList Releases;
	FSlotEntries Entries(64);
	Entries.SetNumSlots(1, Storage, Releases);
	Entries[0].Block = { .Offset = 64, .Size = 128 };
	Entries[0].NumPoseHalves = Layout::NumRasterPoseHalves;
	Entries[0].bHasPose = true;
	Entries[0].bWasSkinnedLastPlan = true;

	// A later plan of the frame the removed render state was skinned in.
	const Layout::FSlotWriteInputs AnimatedLaterPlan = { .bHasPreviousPositions = true, .bIsAnimated = true };
	TestTrue(TEXT("Without a pose update a later plan keeps the frame's skin"), Layout::SelectSlotWrite(Entries[0], AnimatedLaterPlan).Action != Layout::ESlotWriteAction::Skin);

	// The removed render state's skin of this frame is in the current half; the other half holds last frame's pose.
	const Layout::FSlotWriteInputs ReplacedLaterPlan = { .bHasPreviousPositions = true, .bIsAnimated = true, .PoseUpdate = EPoseUpdate::Replaced };
	const Layout::FSlotWriteInputs ReplacedHiddenLaterPlan = { .bHasPreviousPositions = true, .bHasPoseChanged = true, .PoseUpdate = EPoseUpdate::Replaced };
	for (const Layout::FSlotWriteInputs& Inputs : { ReplacedLaterPlan, ReplacedHiddenLaterPlan })
	{
		for (const uint8 CurrentPoseHalf : { uint8(0), uint8(1) })
		{
			Entries[0].CurrentPoseHalf = CurrentPoseHalf;
			const Layout::FSlotWriteDecision Decision = Layout::SelectSlotWrite(Entries[0], Inputs);
			TestTrue(TEXT("A replaced pose skins again"), Decision.Action == Layout::ESlotWriteAction::Skin);
			TestEqual(TEXT("A replaced pose overwrites the current half"), uint32(Decision.CurrentPoseHalf), uint32(CurrentPoseHalf));
			TestEqual(TEXT("A replaced pose keeps last frame's pose as the previous one"), Decision.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS, 0u);
			TestEqual(TEXT("The slot write names the current half"), (Decision.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF) != 0, CurrentPoseHalf != 0);
			TestFalse(TEXT("A replaced pose isn't a repeated skin"), Decision.bIsRepeatedSkin);
		}
	}

	// A new pose later in the frame keeps the frame's earlier skin as the previous pose.
	const Layout::FSlotWriteInputs ChangedLaterPlan = { .bHasPreviousPositions = true, .bHasPoseChanged = true, .PoseUpdate = EPoseUpdate::Changed };
	TestEqual(TEXT("A changed pose later in the frame moves the current pose to the other half"), uint32(Layout::SelectSlotWrite(Entries[0], ChangedLaterPlan).CurrentPoseHalf), uint32(Entries[0].CurrentPoseHalf ^ 1u));

	// A hand-off before the frame's first plan: the current half holds last frame's pose.
	const Layout::FSlotWriteInputs ReplacedFirstPlan = { .bHasPreviousPositions = true, .bIsAnimated = true, .bIsFirstPlanOfFrame = true, .PoseUpdate = EPoseUpdate::Replaced };
	const Layout::FSlotWriteDecision FirstPlanDecision = Layout::SelectSlotWrite(Entries[0], ReplacedFirstPlan);
	TestTrue(TEXT("The first plan after a hand-off skins"), FirstPlanDecision.Action == Layout::ESlotWriteAction::Skin);
	TestEqual(TEXT("The first plan after a hand-off moves last frame's pose to the previous half"), uint32(FirstPlanDecision.CurrentPoseHalf), uint32(Entries[0].CurrentPoseHalf ^ 1u));
	TestEqual(TEXT("The first plan after a hand-off keeps history"), FirstPlanDecision.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS, 0u);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheSingleMeshPoseUpdateTest,
	"System.Renderer.SkinningCache.SingleMeshPoseUpdate",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheSingleMeshPoseUpdateTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const TOptional<uint32> NeverSelected;
	const FSingleMeshPose Created;
	TestTrue(TEXT("First selection of a new pose without bone updates replaces the pose"), GetSingleMeshPoseUpdate(NeverSelected, Created) == EPoseUpdate::Replaced);

	const FSingleMeshPose UpdatedOnce{ .Revision = 1 };
	TestTrue(TEXT("First selection of a new pose after one bone update replaces the pose"), GetSingleMeshPoseUpdate(NeverSelected, UpdatedOnce) == EPoseUpdate::Replaced);

	const FSingleMeshPose ResetOnce{ .Revision = 1, .HistoryResetRevision = 1 };
	TestTrue(TEXT("First selection of a new pose after a bone update that resets history"), GetSingleMeshPoseUpdate(NeverSelected, ResetOnce) == EPoseUpdate::ResetsHistory);

	const FSingleMeshPose Updated{ .Revision = 7, .HistoryResetRevision = 3 };
	TestTrue(TEXT("First selection of a new pose after several bone updates resets history"), GetSingleMeshPoseUpdate(NeverSelected, Updated) == EPoseUpdate::ResetsHistory);
	TestTrue(TEXT("No bone update since the previous selection"), GetSingleMeshPoseUpdate(TOptional<uint32>(7), Updated) == EPoseUpdate::None);
	TestTrue(TEXT("One bone update"), GetSingleMeshPoseUpdate(TOptional<uint32>(6), Updated) == EPoseUpdate::Changed);
	TestTrue(TEXT("Two bone updates (one without a selection) reset history"), GetSingleMeshPoseUpdate(TOptional<uint32>(5), Updated) == EPoseUpdate::ResetsHistory);

	const FSingleMeshPose Reset{ .Revision = 7, .HistoryResetRevision = 7 };
	TestTrue(TEXT("One bone update that resets history"), GetSingleMeshPoseUpdate(TOptional<uint32>(6), Reset) == EPoseUpdate::ResetsHistory);

	const FSingleMeshPose Wrapped{ .Revision = 1, .HistoryResetRevision = 0 };
	TestTrue(TEXT("Revision wraps around"), GetSingleMeshPoseUpdate(TOptional<uint32>(MAX_uint32), Wrapped) == EPoseUpdate::ResetsHistory);
	TestTrue(TEXT("Revision wraps around, one update"), GetSingleMeshPoseUpdate(TOptional<uint32>(0), Wrapped) == EPoseUpdate::Changed);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheBoneUpdateKeyTest,
	"System.Renderer.SkinningCache.BoneUpdateKey",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheBoneUpdateKeyTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	struct FCase
	{
		const TCHAR* Name;
		uint32 BoneTransformFrame;
		bool bHasBoneTransforms;
		bool bCanDeformWithoutBones;
		bool bExpectsKey;
	};

	// Rendered in frame 10, bone transform revision 40. Bones computed in the render's frame can still be recomputed under the same
	// revision, so they are never keyed.
	const uint32 RenderFrame = 10;
	const FCase Cases[] =
	{
		{ TEXT("Final bones"),                         9,  true,  false, true  },
		{ TEXT("Bones of the render's frame"),         10, true,  false, false },
		{ TEXT("No bone transforms"),                  9,  false, false, false },
		{ TEXT("Final bones with cloth or morphs"),    9,  true,  true,  false },
	};

	for (const FCase& Case : Cases)
	{
		const TOptional<FPoseKey> PoseKey = GetPoseKey(40, 1, Case.BoneTransformFrame, RenderFrame, Case.bHasBoneTransforms, Case.bCanDeformWithoutBones);
		const TOptional<FPoseKey> ExpectedKey = Case.bExpectsKey ? TOptional<FPoseKey>(FPoseKey{ .BoneTransformRevision = 40, .LODIndex = 1 }) : TOptional<FPoseKey>();
		TestTrue(FString::Printf(TEXT("%s: key"), Case.Name), PoseKey == ExpectedKey);
	}

	// A paused mesh: bones sent in their frame, refreshed in the next render, then repeated; and cloth dropping out under one revision.
	{
		const auto MakePausedUpdate = [](uint32 UpdateRenderFrame, bool bUpdateCanDeformWithoutBones, int32 LODIndex = 0)
		{
			const uint32 BoneTransformRevision = 7;
			const uint32 BoneTransformFrame = 10;
			const bool bHasBoneTransforms = true;
			return FBoneUpdate{ .PoseKey = GetPoseKey(BoneTransformRevision, LODIndex, BoneTransformFrame, UpdateRenderFrame, bHasBoneTransforms, bUpdateCanDeformWithoutBones) };
		};

		const bool bCanDeformWithoutBones = false;
		const bool bClothCanDeformWithoutBones = true;

		FSingleMeshPose Paused;
		AdvanceSingleMeshPose(Paused, MakePausedUpdate(10, bCanDeformWithoutBones));
		AdvanceSingleMeshPose(Paused, MakePausedUpdate(10, bCanDeformWithoutBones));
		TestEqual(TEXT("Updates within the bones' frame each advance"), Paused.Revision, 2u);

		AdvanceSingleMeshPose(Paused, MakePausedUpdate(11, bCanDeformWithoutBones));
		TestEqual(TEXT("The bones' final refresh advances"), Paused.Revision, 3u);

		AdvanceSingleMeshPose(Paused, MakePausedUpdate(12, bCanDeformWithoutBones));
		TestEqual(TEXT("Repeated final bones keep the pose"), Paused.Revision, 3u);

		AdvanceSingleMeshPose(Paused, MakePausedUpdate(13, bClothCanDeformWithoutBones));
		TestEqual(TEXT("Cloth or morphs advance despite repeated bones"), Paused.Revision, 4u);

		AdvanceSingleMeshPose(Paused, MakePausedUpdate(14, bCanDeformWithoutBones));
		TestEqual(TEXT("The update after cloth or morphs drop out advances"), Paused.Revision, 5u);

		AdvanceSingleMeshPose(Paused, MakePausedUpdate(15, bCanDeformWithoutBones));
		TestEqual(TEXT("Then repeated final bones keep the pose"), Paused.Revision, 5u);

		AdvanceSingleMeshPose(Paused, MakePausedUpdate(16, bCanDeformWithoutBones, 1));
		TestEqual(TEXT("A LOD change advances despite repeated bones"), Paused.Revision, 6u);

		AdvanceSingleMeshPose(Paused, MakePausedUpdate(17, bCanDeformWithoutBones, 1));
		TestEqual(TEXT("Then repeated final bones at the new LOD keep the pose"), Paused.Revision, 6u);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheSingleMeshBoneUpdateTest,
	"System.Renderer.SkinningCache.SingleMeshBoneUpdate",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheSingleMeshBoneUpdateTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	struct FCase
	{
		const TCHAR* Name;
		TOptional<FPoseKey> PoseKey;
		TOptional<FPoseKey> UpdateKey;
		bool bResetsHistory;
		uint32 ExpectedRevision;
		uint32 ExpectedHistoryResetRevision;
	};

	// The pose starts at revision 5 (history reset at 2). An update without a key doesn't identify its vertices (bones not final yet,
	// no bones, or cloth and morph targets), and a pose without a key took such an update.
	const TOptional<FPoseKey> NoKey;
	const FPoseKey Key{ .BoneTransformRevision = 40, .LODIndex = 0 };
	const FPoseKey NewRevision{ .BoneTransformRevision = 41, .LODIndex = 0 };
	const FPoseKey NewLOD{ .BoneTransformRevision = 40, .LODIndex = 1 };
	const FCase Cases[] =
	{
		{ TEXT("Same key"),                      Key,   Key,         false, 5, 2 },
		{ TEXT("Same key with a history reset"), Key,   Key,         true,  6, 6 },
		{ TEXT("New revision"),                  Key,   NewRevision, false, 6, 2 },
		{ TEXT("New revision, reset"),           Key,   NewRevision, true,  6, 6 },
		{ TEXT("New LOD"),                       Key,   NewLOD,      false, 6, 2 },
		{ TEXT("Update without a key"),          Key,   NoKey,       false, 6, 2 },
		{ TEXT("Update without a key, reset"),   Key,   NoKey,       true,  6, 6 },
		{ TEXT("Pose without a key"),            NoKey, Key,         false, 6, 2 },
		{ TEXT("Pose without a key, reset"),     NoKey, Key,         true,  6, 6 },
		{ TEXT("Neither has a key"),             NoKey, NoKey, false, 6, 2 },
		{ TEXT("Neither has a key, reset"),      NoKey, NoKey, true,  6, 6 },
	};

	for (const FCase& Case : Cases)
	{
		FSingleMeshPose Pose{ .Revision = 5, .HistoryResetRevision = 2, .PoseKey = Case.PoseKey };
		AdvanceSingleMeshPose(Pose, { .PoseKey = Case.UpdateKey, .bResetsHistory = Case.bResetsHistory });

		TestEqual(FString::Printf(TEXT("%s: revision"), Case.Name), Pose.Revision, Case.ExpectedRevision);
		TestEqual(FString::Printf(TEXT("%s: history reset revision"), Case.Name), Pose.HistoryResetRevision, Case.ExpectedHistoryResetRevision);
		TestTrue(FString::Printf(TEXT("%s: pose takes the update's key"), Case.Name), Pose.PoseKey == Case.UpdateKey);
	}

	FSingleMeshPose Created;
	AdvanceSingleMeshPose(Created, { .PoseKey = FPoseKey{} });
	TestEqual(TEXT("The first update counts, whatever its key"), Created.Revision, 1u);

	// Bones sent before their key is known (early in their frame, or with cloth or morph targets), then keyed, then repeated by a
	// paused mesh.
	{
		FSingleMeshPose Paused;
		const FBoneUpdate UnkeyedUpdate;
		const FBoneUpdate KeyedUpdate{ .PoseKey = FPoseKey{ .BoneTransformRevision = 7 } };

		AdvanceSingleMeshPose(Paused, UnkeyedUpdate);
		AdvanceSingleMeshPose(Paused, KeyedUpdate);
		TestEqual(TEXT("A keyed update after an unkeyed one advances the pose"), Paused.Revision, 2u);

		AdvanceSingleMeshPose(Paused, KeyedUpdate);
		TestEqual(TEXT("A paused mesh repeating its key keeps the pose"), Paused.Revision, 2u);
	}

	// A paused mesh whose bones switch to another source with an equal key, sent as a history reset, then repeated.
	{
		FSingleMeshPose Switched;
		const FPoseKey PausedKey{ .BoneTransformRevision = 9 };
		const FBoneUpdate PausedBones{ .PoseKey = PausedKey };
		const FBoneUpdate SwitchedBones{ .PoseKey = PausedKey, .bResetsHistory = true };

		AdvanceSingleMeshPose(Switched, PausedBones);
		AdvanceSingleMeshPose(Switched, SwitchedBones);
		TestEqual(TEXT("A history reset advances the pose despite an equal key"), Switched.Revision, 2u);
		TestEqual(TEXT("A history reset restarts the history"), Switched.HistoryResetRevision, 2u);

		AdvanceSingleMeshPose(Switched, PausedBones);
		TestEqual(TEXT("Repeated final bones after the reset keep the pose"), Switched.Revision, 2u);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheSlotWriteGroupingTest,
	"System.Renderer.SkinningCache.SlotWriteGrouping",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheSlotWriteGroupingTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache::Dispatch;
	using UE::SkinningCache::EBoneTransformBuffer;

	constexpr int32 SourceA = 5;
	constexpr int32 SourceB = 2;
	constexpr uint32 SlotWriteWords = 3;

	// Three primitives: two read source A as raster (two poses), one reads source B; a fourth range reads A as ray tracing (one pose),
	// a fifth reads A as ray tracing with uploaded ray tracing transforms.
	TArray<uint32, SceneRenderingAllocator> SlotWrites = { 10, 0, 1,  11, 0, 1,  20, 0, 2,  30, 0, 3,  31, 0, 3,  40, 0, 4,  50, 0, 5 };
	const TArray<FSlotWriteRange> Ranges =
	{
		{ .SourceHandle = SourceA, .FirstSlotWrite = 0, .NumSlotWrites = 2, .EntryKind = EEntryKind::Raster },
		{ .SourceHandle = SourceB, .FirstSlotWrite = 2, .NumSlotWrites = 1, .EntryKind = EEntryKind::Raster },
		{ .SourceHandle = SourceA, .FirstSlotWrite = 3, .NumSlotWrites = 2, .EntryKind = EEntryKind::Raster },
		{ .SourceHandle = SourceA, .FirstSlotWrite = 5, .NumSlotWrites = 1, .EntryKind = EEntryKind::RayTracing },
		{ .SourceHandle = SourceA, .FirstSlotWrite = 6, .NumSlotWrites = 1, .EntryKind = EEntryKind::RayTracing, .BoneTransformBuffer = EBoneTransformBuffer::Gathered },
	};

	TArray<FSlotWriteRange, SceneRenderingAllocator> Groups;
	GroupSlotWriteRanges(Ranges, SlotWrites, SlotWriteWords, Groups);

	TestEqual(TEXT("One group per source, entry kind and bone transforms"), Groups.Num(), 4);
	TestTrue(TEXT("Source A raster group merges both primitives"), Groups.Num() == 4 && Groups[0].SourceHandle == SourceA && Groups[0].EntryKind == EEntryKind::Raster && Groups[0].FirstSlotWrite == 0 && Groups[0].NumSlotWrites == 4);
	TestTrue(TEXT("Source B keeps its own group"), Groups.Num() == 4 && Groups[1].SourceHandle == SourceB && Groups[1].FirstSlotWrite == 4 && Groups[1].NumSlotWrites == 1);
	TestTrue(TEXT("Ray tracing records of the same source keep their own group"), Groups.Num() == 4 && Groups[2].SourceHandle == SourceA && Groups[2].EntryKind == EEntryKind::RayTracing && Groups[2].BoneTransformBuffer == EBoneTransformBuffer::Scene && Groups[2].FirstSlotWrite == 5 && Groups[2].NumSlotWrites == 1);
	TestTrue(TEXT("Ray tracing records reading gathered transforms keep their own group"), Groups.Num() == 4 && Groups[3].SourceHandle == SourceA && Groups[3].EntryKind == EEntryKind::RayTracing && Groups[3].BoneTransformBuffer == EBoneTransformBuffer::Gathered && Groups[3].FirstSlotWrite == 6 && Groups[3].NumSlotWrites == 1);

	const TArray<uint32, SceneRenderingAllocator> ExpectedSlotWrites = { 10, 0, 1,  11, 0, 1,  30, 0, 3,  31, 0, 3,  20, 0, 2,  40, 0, 4,  50, 0, 5 };
	TestTrue(TEXT("SlotWrites move with their runs, each kept once"), SlotWrites == ExpectedSlotWrites);

	TArray<uint32, SceneRenderingAllocator> NoSlotWrites;
	TArray<FSlotWriteRange, SceneRenderingAllocator> NoGroups;
	GroupSlotWriteRanges({}, NoSlotWrites, SlotWriteWords, NoGroups);
	TestTrue(TEXT("No runs, no groups"), NoGroups.IsEmpty() && NoSlotWrites.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCachePoseLayoutTest,
	"System.Renderer.SkinningCache.PoseLayout",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCachePoseLayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::HLSL;

	constexpr uint32 NumVertices = 100;
	constexpr uint32 NumPoseVertices = 104;

	for (const bool bHasHighPrecisionTangents : { false, true })
	{
		const TCHAR* Format = bHasHighPrecisionTangents ? TEXT("16-bit tangents") : TEXT("8-bit tangents");
		const uint32 NumTangentBytes = bHasHighPrecisionTangents ? 16u : 8u;
		const uint32 NumPoseBytes = GetSkinningCacheNumPoseBytes(NumVertices, bHasHighPrecisionTangents);

		TestEqual(FString::Printf(TEXT("%s: pose bytes"), Format), NumPoseBytes, NumPoseVertices * (12u + NumTangentBytes));
		TestEqual(FString::Printf(TEXT("%s: poses keep entry alignment"), Format), NumPoseBytes % SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 0u);
		TestEqual(FString::Printf(TEXT("%s: tangents follow every position"), Format), GetSkinningCacheTangentsOffset(NumPoseBytes, bHasHighPrecisionTangents), NumPoseVertices * 12u);

		const uint32 Flags = PackSkinningCacheVertexFactoryFlags(NumPoseBytes, bHasHighPrecisionTangents);
		TestEqual(FString::Printf(TEXT("%s: flags carry the pose size"), Format), UnpackSkinningCacheNumPoseBytes(Flags), NumPoseBytes);
		TestEqual(FString::Printf(TEXT("%s: flags carry the tangent format"), Format), HasSkinningCacheHighPrecisionTangents(Flags), bHasHighPrecisionTangents);
		TestTrue(FString::Printf(TEXT("%s: flags keep the skinning cache bit and the local vertex factory bits clear"), Format), (Flags & 0x7u) == SKINNING_CACHE_VERTEX_FACTORY_FLAG);

		const uint32 EndOfTangents = GetSkinningCacheTangentsOffset(NumPoseBytes, bHasHighPrecisionTangents) + NumVertices * NumTangentBytes;
		const uint32 NumViewBytes = UE::SkinningCache::Layout::GetNumPoseViewVertices(NumPoseBytes) * 12u;
		TestTrue(FString::Printf(TEXT("%s: the ray tracing vertex view spans the tangents"), Format), NumViewBytes >= EndOfTangents && NumViewBytes < NumPoseBytes + 12u);
	}

	const uint32 MaxNumPoseBytes = SKINNING_CACHE_MAX_NUM_POSE_BYTES;
	const bool bHasHighPrecisionTangents = true;
	const uint32 MaxFlags = PackSkinningCacheVertexFactoryFlags(MaxNumPoseBytes, bHasHighPrecisionTangents);
	TestEqual(TEXT("The largest pose size does not reach the tangent format bit"), UnpackSkinningCacheNumPoseBytes(MaxFlags), MaxNumPoseBytes);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheLODSourcesTest,
	"System.Renderer.SkinningCache.LODSources",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheLODSourcesTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	int32 LODData = 0;
	int32 AssetWeights = 0;
	int32 OverrideWeights = 0;
	int32 AssetColors = 0;
	int32 OverrideColors = 0;

	const FLODSourceKey AssetKey
	{
		  .LODRenderData = reinterpret_cast<const FSkeletalMeshLODRenderData*>(&LODData)
		, .SkinWeights = reinterpret_cast<const FRHIBuffer*>(&AssetWeights)
		, .Colors = reinterpret_cast<const FRHIBuffer*>(&AssetColors)
	};

	FLODSourceKey OverrideKey = AssetKey;
	OverrideKey.SkinWeights = reinterpret_cast<const FRHIBuffer*>(&OverrideWeights);

	FLODSourceKey ColorOverrideKey = AssetKey;
	ColorOverrideKey.Colors = reinterpret_cast<const FRHIBuffer*>(&OverrideColors);

	FLODSources Sources;
	TestEqual(TEXT("Unknown key has no source"), Sources.AddReference(AssetKey), int32(INDEX_NONE));

	const int32 AssetHandle = Sources.Add(AssetKey, FLODSource(), FBoneLayout(), UE::SkinningCache::RecomputeTangents::FSource());
	TestEqual(TEXT("Same mesh and weights share the source"), Sources.AddReference(AssetKey), AssetHandle);
	TestEqual(TEXT("Other weights have their own source"), Sources.AddReference(OverrideKey), int32(INDEX_NONE));
	TestEqual(TEXT("Other vertex colors have their own source"), Sources.AddReference(ColorOverrideKey), int32(INDEX_NONE));

	const int32 OverrideHandle = Sources.Add(OverrideKey, FLODSource(), FBoneLayout(), UE::SkinningCache::RecomputeTangents::FSource());
	TestTrue(TEXT("Two keys, two sources"), Sources.Num() == 2 && OverrideHandle != AssetHandle && Sources.GetKey(OverrideHandle) == OverrideKey);

	Sources.Release(AssetHandle);
	TestEqual(TEXT("A referenced source stays"), Sources.AddReference(AssetKey), AssetHandle);

	Sources.Release(AssetHandle);
	Sources.Release(AssetHandle);
	TestEqual(TEXT("The last reference frees the source"), Sources.AddReference(AssetKey), int32(INDEX_NONE));
	TestEqual(TEXT("Other sources stay"), Sources.Num(), 1);

	const int32 ReaddedHandle = Sources.Add(AssetKey, FLODSource(), FBoneLayout(), UE::SkinningCache::RecomputeTangents::FSource());
	TestTrue(TEXT("A freed key can be added again"), Sources.GetKey(ReaddedHandle) == AssetKey && Sources.Num() == 2);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRecomputeColorsTest,
	"System.Renderer.SkinningCache.RecomputeColors",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRecomputeColorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const bool bAddRef = false;
	FSkeletalMeshLODRenderData LODData(bAddRef);
	FColorVertexBuffer OverrideColors;
	const FColorVertexBuffer& LODColors = LODData.StaticVertexBuffers.ColorVertexBuffer;

	LODData.RenderSections.SetNum(2);
	for (FSkelMeshRenderSection& Section : LODData.RenderSections)
	{
		Section.RecomputeTangentsVertexMaskChannel = ESkinVertexColorChannel::None;
		Section.bRecomputeTangent = false;
		Section.NumTriangles = 1;
	}

	const RecomputeTangents::EMode Flagged = RecomputeTangents::EMode::FlaggedSections;
	TestTrue(TEXT("The LOD's own colors are read as they are"), &RecomputeTangents::SelectColors(Flagged, LODData, LODColors) == &LODColors);
	TestTrue(TEXT("An override no section blends with reads the LOD's colors"), &RecomputeTangents::SelectColors(Flagged, LODData, OverrideColors) == &LODColors);

	LODData.RenderSections[1].RecomputeTangentsVertexMaskChannel = ESkinVertexColorChannel::Blue;
	TestTrue(TEXT("An override an unrecomputed section blends with reads the LOD's colors"), &RecomputeTangents::SelectColors(Flagged, LODData, OverrideColors) == &LODColors);
	TestTrue(TEXT("Recomputing every section reads the override"), &RecomputeTangents::SelectColors(RecomputeTangents::EMode::AllSections, LODData, OverrideColors) == &OverrideColors);

	LODData.RenderSections[1].bRecomputeTangent = true;
	TestTrue(TEXT("An override a recomputed section blends with is read"), &RecomputeTangents::SelectColors(Flagged, LODData, OverrideColors) == &OverrideColors);
	TestTrue(TEXT("Without recompute the LOD's colors are read"), &RecomputeTangents::SelectColors(RecomputeTangents::EMode::Off, LODData, OverrideColors) == &LODColors);

	const bool bIsRecomputeTangentsAvailable = false;
	const RecomputeTangents::EMode UnavailableMode = RecomputeTangents::SelectMode(RecomputeTangents::EMode::AllSections, bIsRecomputeTangentsAvailable);
	TestTrue(TEXT("A platform that can't recompute reads the LOD's colors"), &RecomputeTangents::SelectColors(UnavailableMode, LODData, OverrideColors) == &LODColors);

	LODData.RenderSections[1].bDisabled = true;
	TestTrue(TEXT("An override only a disabled section blends with reads the LOD's colors"), &RecomputeTangents::SelectColors(Flagged, LODData, OverrideColors) == &LODColors);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningPrimitiveDescTest,
	"System.Renderer.SkinningCache.PrimitiveDesc",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkinningPrimitiveDescTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	FPrimitiveDescInputs Single;
	Single.MeshKind = EMeshKind::Single;
	Single.RasterLODMask = 0x5;
	Single.Eligibility = ESkinningCacheEligibility::Raster | ESkinningCacheEligibility::RayTracing;
	Single.RasterMode = ERasterMode::Cache;

	FPrimitiveDescInputs Instanced;
	Instanced.MeshKind = EMeshKind::Instanced;
	Instanced.NumUniqueAnimations = 7;
	Instanced.Eligibility = ESkinningCacheEligibility::Raster | ESkinningCacheEligibility::RayTracing;
	Instanced.bIsRequired = true;
	Instanced.bHasActiveSlotProvider = true;

	{
		const FPrimitiveDesc Desc = MakePrimitiveDesc(Single);
		TestTrue(TEXT("Single: raster and ray tracing use"), Desc.Use == (EUse::Raster | EUse::RayTracing));
		TestEqual(TEXT("Single: one slot"), Desc.NumSlots, 1u);
		TestTrue(TEXT("Single: kind"), Desc.MeshKind == EMeshKind::Single);
		TestEqual(TEXT("Single: raster LOD mask"), Desc.RasterLODMask, uint16(0x5));
		TestTrue(TEXT("Single: raster mode"), Desc.RasterMode == ERasterMode::Cache);
	}

	{
		FPrimitiveDescInputs Inputs = Single;
		Inputs.Eligibility = ESkinningCacheEligibility::RayTracing;
		TestTrue(TEXT("Single ray tracing only"), MakePrimitiveDesc(Inputs).Use == EUse::RayTracing);

		Inputs.Eligibility = ESkinningCacheEligibility::None;
		const FPrimitiveDesc Desc = MakePrimitiveDesc(Inputs);
		TestTrue(TEXT("Single not eligible: no use"), Desc.Use == EUse::None);
		TestEqual(TEXT("Single not eligible: no slots"), Desc.NumSlots, 0u);
	}

	{
		FPrimitiveDescInputs Inputs = Single;
		Inputs.bUsesWorldPositionOffset = true;
		TestTrue(TEXT("Single ray traced, material with world position offset: world position offsets"), MakePrimitiveDesc(Inputs).bHasWPO);

		Inputs.Eligibility = ESkinningCacheEligibility::Raster;
		TestFalse(TEXT("Single not ray traced, material with world position offset: no world position offsets"), MakePrimitiveDesc(Inputs).bHasWPO);
		TestFalse(TEXT("Single ray traced, material without world position offset: no world position offsets"), MakePrimitiveDesc(Single).bHasWPO);
	}

	{
		const bool bHasWPO = true;
		const bool bHasNoWPO = false;
		TestTrue(TEXT("Vertex streams: single raster"), HasVertexStreams(EMeshKind::Single, EUse::Raster, bHasNoWPO));
		TestFalse(TEXT("Vertex streams: single ray traced without world position offsets"), HasVertexStreams(EMeshKind::Single, EUse::RayTracing, bHasNoWPO));
		TestTrue(TEXT("Vertex streams: single ray traced with world position offsets"), HasVertexStreams(EMeshKind::Single, EUse::RayTracing, bHasWPO));
		TestTrue(TEXT("Vertex streams: single raster and ray traced with world position offsets"), HasVertexStreams(EMeshKind::Single, EUse::Raster | EUse::RayTracing, bHasWPO));
		TestFalse(TEXT("Vertex streams: instanced"), HasVertexStreams(EMeshKind::Instanced, EUse::Raster | EUse::RayTracing, bHasNoWPO));
	}

	{
		const FPrimitiveDesc Desc = MakePrimitiveDesc(Instanced);
		TestTrue(TEXT("Instanced: raster and ray tracing use"), Desc.Use == (EUse::Raster | EUse::RayTracing));
		TestEqual(TEXT("Instanced: one slot per unique animation"), Desc.NumSlots, 7u);
		TestTrue(TEXT("Instanced: kind"), Desc.MeshKind == EMeshKind::Instanced);
		TestTrue(TEXT("Instanced: required"), Desc.bIsRequired);
		TestTrue(TEXT("Instanced: reports active slots"), Desc.bHasActiveSlotProvider);
	}

	{
		FPrimitiveDescInputs Inputs = Instanced;
		Inputs.bIsBatched = true;
		const FPrimitiveDesc Desc = MakePrimitiveDesc(Inputs);
		TestTrue(TEXT("Instanced batched: no use"), Desc.Use == EUse::None);
		TestEqual(TEXT("Instanced batched: no slots"), Desc.NumSlots, 0u);
		TestTrue(TEXT("Instanced batched: keeps required"), Desc.bIsRequired);
	}

	return true;
}

#if !UE_BUILD_SHIPPING && !NO_LOGGING

static void AddHistoryValidationPlan(
	FRDGBuilder& GraphBuilder,
	FSkinningCacheHistoryValidation& Validator,
	uint32 FrameNumber,
	uint32 EntryOffset,
	const FVector3f& Half0Position,
	const FVector3f& Half1Position,
	uint32 SlotWriteFlags)
{
	constexpr uint32 NumPoseBytes = 32;
	TArray<uint8> PoseBytes;
	PoseBytes.SetNumZeroed(EntryOffset + NumPoseBytes * 2);
	FMemory::Memcpy(PoseBytes.GetData() + EntryOffset, &Half0Position, sizeof(FVector3f));
	FMemory::Memcpy(PoseBytes.GetData() + EntryOffset + NumPoseBytes, &Half1Position, sizeof(FVector3f));

	const FSkinningCacheHistoryValidation::FSample Sample =
	{
		  .EntryOffset = EntryOffset
		, .FirstVertex = 0
		, .NumVertices = 1
		, .NumPoseBytes = NumPoseBytes
		, .SlotWriteFlags = SlotWriteFlags
	};

	FRDGBufferDesc StorageDesc = FRDGBufferDesc::CreateByteAddressDesc(PoseBytes.Num());
	StorageDesc.Usage |= EBufferUsageFlags::SourceCopy;
	FRDGBufferRef Storage = GraphBuilder.CreateBuffer(StorageDesc, TEXT("Skinning.HistoryValidationTestStorage"));
	GraphBuilder.QueueBufferUpload(Storage, PoseBytes.GetData(), PoseBytes.Num());
	Validator.Validate(GraphBuilder, Storage, MakeConstArrayView(&Sample, 1), FrameNumber);
}

static void QueueHistoryValidationPlan(
	FRHICommandListImmediate& RHICmdList,
	FSkinningCacheHistoryValidation& Validator,
	uint32 FrameNumber,
	uint32 EntryOffset,
	const FVector3f& Half0Position,
	const FVector3f& Half1Position,
	uint32 SlotWriteFlags)
{
	FRDGBuilder GraphBuilder(RHICmdList);
	AddHistoryValidationPlan(GraphBuilder, Validator, FrameNumber, EntryOffset, Half0Position, Half1Position, SlotWriteFlags);
	GraphBuilder.Execute();
}

static void DrainHistoryValidationReadbacks(FRHICommandListImmediate& RHICmdList, FSkinningCacheHistoryValidation& Validator, uint32 FrameNumber)
{
	RHICmdList.SubmitAndBlockUntilGPUIdle();

	{
		FRDGBuilder PollGraph(RHICmdList);
		PollGraph.Execute();
		RHICmdList.SubmitAndBlockUntilGPUIdle();
	}

	FRDGBuilder DrainGraph(RHICmdList);
	Validator.Validate(DrainGraph, nullptr, {}, FrameNumber);
	DrainGraph.Execute();
}

static void RunSkinningCacheHistoryValidationTest()
{
	ENQUEUE_RENDER_COMMAND(SkinningCacheHistoryValidationTest)([](FRHICommandListImmediate& RHICmdList)
	{
		FSkinningCacheHistoryValidation Validator;

		const FVector3f P0(1.0f, 0.0f, 0.0f);
		const FVector3f P1(2.0f, 0.0f, 0.0f);
		const FVector3f P1Replaced(2.5f, 0.0f, 0.0f);
		const FVector3f P2(3.0f, 0.0f, 0.0f);
		const FVector3f P3(4.0f, 0.0f, 0.0f);
		const FVector3f P4(5.0f, 0.0f, 0.0f);
		const FVector3f P5(6.0f, 0.0f, 0.0f);
		const FVector3f P6(7.0f, 0.0f, 0.0f);
		const FVector3f P7(8.0f, 0.0f, 0.0f);
		const FVector3f PWrong(99.0f, 0.0f, 0.0f);

		constexpr uint32 ValidOffset = 0;
		constexpr uint32 CrossFrameNonFlipOffset = 64;
		constexpr uint32 SameFrameRepeatOffset = 128;
		constexpr uint32 WrongPreviousOffset = 192;
		constexpr uint32 HoldMotionOffset = 256;

		// ValidOffset (0): Frame 100 -> Frame 101 plan 0 + plan 1 -> Frame 102 queued without intervening drains.
		// Exercises consecutive frames, same-frame non-flipping replacement, and next-frame continuity from P1Replaced.
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			AddHistoryValidationPlan(GraphBuilder, Validator, 100, ValidOffset, P0, P0, SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS);
			AddHistoryValidationPlan(GraphBuilder, Validator, 101, ValidOffset, P0, P1, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
			AddHistoryValidationPlan(GraphBuilder, Validator, 101, ValidOffset, P0, P1Replaced, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
			AddHistoryValidationPlan(GraphBuilder, Validator, 102, ValidOffset, P2, P1Replaced, 0);
			GraphBuilder.Execute();
		}

		DrainHistoryValidationReadbacks(RHICmdList, Validator, 102);

		// ValidOffset (0): moving entry skinned on the next frame with an unchanged pose is valid (catches ignoring FrameNumber).
		QueueHistoryValidationPlan(RHICmdList, Validator, 103, ValidOffset, P2, P2, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
		DrainHistoryValidationReadbacks(RHICmdList, Validator, 103);

		// ValidOffset (0): same-frame genuine new pose flips from half 0 to half 1, leaving P3 as previous.
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			AddHistoryValidationPlan(GraphBuilder, Validator, 104, ValidOffset, P3, P2, 0);
			AddHistoryValidationPlan(GraphBuilder, Validator, 104, ValidOffset, P3, P4, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
			GraphBuilder.Execute();
		}

		DrainHistoryValidationReadbacks(RHICmdList, Validator, 104);

		// CrossFrameNonFlipOffset (64): negative control — cross-frame non-flipping skin loses frame 105's pose.
		// An empty plan between frame 105 and frame 106 must not break adjacency (otherwise this expected error is missed).
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			AddHistoryValidationPlan(GraphBuilder, Validator, 105, CrossFrameNonFlipOffset, P3, P4, SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS | SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
			FRDGBufferDesc EmptyDesc = FRDGBufferDesc::CreateByteAddressDesc(64);
			FRDGBufferRef EmptyStorage = GraphBuilder.CreateBuffer(EmptyDesc, TEXT("Skinning.HistoryValidationTestEmpty"));
			Validator.Validate(GraphBuilder, EmptyStorage, {}, 105);
			AddHistoryValidationPlan(GraphBuilder, Validator, 106, CrossFrameNonFlipOffset, P3, P5, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
			GraphBuilder.Execute();
		}

		DrainHistoryValidationReadbacks(RHICmdList, Validator, 106);

		// SameFrameRepeatOffset (128): negative control — moving entry flipped again in the same frame without a new pose drops motion.
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			AddHistoryValidationPlan(GraphBuilder, Validator, 107, SameFrameRepeatOffset, P6, P5, SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS);
			AddHistoryValidationPlan(GraphBuilder, Validator, 107, SameFrameRepeatOffset, P6, P6, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
			GraphBuilder.Execute();
		}

		DrainHistoryValidationReadbacks(RHICmdList, Validator, 107);

		// WrongPreviousOffset (192): negative control — previous pose does not match the last frame's pose.
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			AddHistoryValidationPlan(GraphBuilder, Validator, 108, WrongPreviousOffset, P6, P6, SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS);
			AddHistoryValidationPlan(GraphBuilder, Validator, 109, WrongPreviousOffset, P7, PWrong, 0);
			GraphBuilder.Execute();
		}

		DrainHistoryValidationReadbacks(RHICmdList, Validator, 109);

		// HoldMotionOffset (256): negative control — held entry has differing poses.
		QueueHistoryValidationPlan(RHICmdList, Validator, 110, HoldMotionOffset, P7, P6, SKINNING_CACHE_SLOT_WRITE_HOLD | SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
		DrainHistoryValidationReadbacks(RHICmdList, Validator, 110);

		// ValidOffset (0): InvalidateHistory with a pending readback prevents false comparison after storage relocation.
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			AddHistoryValidationPlan(GraphBuilder, Validator, 111, ValidOffset, P0, P0, SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS);
			Validator.InvalidateHistory();
			AddHistoryValidationPlan(GraphBuilder, Validator, 112, ValidOffset, PWrong, P6, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
			GraphBuilder.Execute();
		}

		DrainHistoryValidationReadbacks(RHICmdList, Validator, 112);

		// ValidOffset (0): InvalidateHistory with no pending readbacks also clears retained offset history.
		Validator.InvalidateHistory();
		QueueHistoryValidationPlan(RHICmdList, Validator, 113, ValidOffset, P0, P7, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
		DrainHistoryValidationReadbacks(RHICmdList, Validator, 113);

		// Overflow pending readbacks (MaxPendingReadbacks = 4) within one unexecuted graph so none can complete early:
		// the 5th plan marks the 4th as followed by a history break, so the 6th resets continuity instead of false-positiving.
		{
			FRDGBuilder OverflowGraph(RHICmdList);
			for (uint32 Offset = 0; Offset < 5; ++Offset)
			{
				AddHistoryValidationPlan(OverflowGraph, Validator, 114 + Offset, ValidOffset, P7, P0, SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS);
			}

			OverflowGraph.Execute();
		}

		DrainHistoryValidationReadbacks(RHICmdList, Validator, 118);
		QueueHistoryValidationPlan(RHICmdList, Validator, 119, ValidOffset, PWrong, P6, SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF);
		DrainHistoryValidationReadbacks(RHICmdList, Validator, 119);

		Validator.Reset(RHICmdList);
	});

	FlushRenderingCommands();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheHistoryValidationTest,
	"System.Renderer.SkinningCache.HistoryValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FSkinningCacheHistoryValidationTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender() || GUsingNullRHI)
	{
		return true;
	}

	AddExpectedErrorPlain(TEXT("entry at 64 (current half 1) loses its previous pose"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("moving entry at 128 (current half 1) is skinned again this frame without a new pose"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("entry at 192 (current half 0) loses its previous pose"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("held entry at 256 has motion"), EAutomationExpectedErrorFlags::Contains, 1);

	RunSkinningCacheHistoryValidationTest();
	return true;
}

#endif // !UE_BUILD_SHIPPING && !NO_LOGGING

#endif // WITH_DEV_AUTOMATION_TESTS
