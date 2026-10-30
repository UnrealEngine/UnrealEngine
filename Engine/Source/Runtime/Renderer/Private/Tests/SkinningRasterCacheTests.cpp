// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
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
		Section.BoneMap = MoveTemp(BoneMap);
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
		const FBoneLayout Layout = MakeBoneLayout(Sections, {}, 29);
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
		const FBoneLayout Layout = MakeBoneLayout(Sections, UnifiedBoneMap, 29);
		TestEqual(TEXT("Unified bone map is one span"), Layout.Spans.Num(), 1);
		TestEqual(TEXT("Unified bone map is the layout"), Layout.BoneMap, UnifiedBoneMap);

		if (Layout.Spans.Num() == 1)
		{
			TestEqual(TEXT("Unified span covers the LOD"), Layout.Spans[0].NumVertices, 29u);
			TestEqual(TEXT("Unified span bone offset"), Layout.Spans[0].BoneOffset, 0u);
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

	Entry.Block = { .Offset = 3 * FStorage::Alignment, .Size = FStorage::Alignment };
	Entry.NumPoseHalves = Layout::NumRayTracingPoseHalves;
	TestEqual(TEXT("An entry without a previous pose (ray tracing only) is no raster entry"), Layout::GetInstanceStateEntryBits(Entry), SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK);

	Entry.Block.Size = 2 * FStorage::Alignment;
	Entry.NumPoseHalves = Layout::NumRasterPoseHalves;
	TestEqual(TEXT("Offset in alignment units, half 0"), Layout::GetInstanceStateEntryBits(Entry), 3u);

	Entry.CurrentPoseHalf = 1;
	const uint32 Bits = Layout::GetInstanceStateEntryBits(Entry);
	TestEqual(TEXT("Half 1 sets the half bit and keeps the offset"), Bits & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK, 3u);
	TestTrue(TEXT("Half 1 sets the half bit"), (Bits & SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF) != 0);
	TestTrue(TEXT("An entry in half 1 is not mistaken for no entry"), (Bits & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK) != SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK);

	Entry.Block.Offset = (SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK - 1) * FStorage::Alignment;
	TestEqual(TEXT("The last addressable unit (4 GB less one unit) stays distinct from no entry"), Layout::GetInstanceStateEntryBits(Entry) & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK, SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK - 1);
	TestEqual(TEXT("The offset bits address 4 GB"), (uint64(SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK) + 1) * FStorage::Alignment, uint64(1) << 32);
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
	GetViewFrustumBounds(View.Frustum, ViewMatrix * ProjectionMatrix, false);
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
	TestAdmission(TEXT("Required, eligible, over budget: trimmed, uncharged until its entries"), bIsRequired, bIsEligible, OverBudgetBytes, Budget::ERasterAdmission::Trimmed, 0);
	TestAdmission(TEXT("Required, ineligible, fits"), bIsRequired, bIsIneligible, FittingBytes, Budget::ERasterAdmission::Cached, FittingBytes);
	TestAdmission(TEXT("Required, ineligible, over budget"), bIsRequired, bIsIneligible, OverBudgetBytes, Budget::ERasterAdmission::Trimmed, 0);

	// Each primitive gets what earlier ones left; rejections charge nothing.
	{
		Budget::FRasterBudget RasterBudget(BudgetBytes);
		TestEqual(TEXT("First fits"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 600)), int32(Budget::ERasterAdmission::Cached));
		TestEqual(TEXT("Second is over the rest"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 500)), int32(Budget::ERasterAdmission::Rejected));
		TestEqual(TEXT("Third fits the rest"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 400)), int32(Budget::ERasterAdmission::Cached));
		TestEqual(TEXT("Nothing left"), RasterBudget.GetAdmittedBytes(), BudgetBytes);
		TestEqual(TEXT("Nothing requested fits a full budget"), int32(RasterBudget.AdmitPrimitive(bIsOptional, bIsEligible, 0)), int32(Budget::ERasterAdmission::Cached));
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
		{ TEXT("Optional, trimmed, complete"), Budget::ERasterAdmission::Trimmed, false, true, ERasterMode::Inline },
		{ TEXT("Optional, trimmed, incomplete"), Budget::ERasterAdmission::Trimmed, false, false, ERasterMode::Inline },
		{ TEXT("Required, none, complete"), Budget::ERasterAdmission::None, true, true, ERasterMode::Cache },
		{ TEXT("Required, none, incomplete"), Budget::ERasterAdmission::None, true, false, ERasterMode::Cache },
		{ TEXT("Required, cached, complete"), Budget::ERasterAdmission::Cached, true, true, ERasterMode::Cache },
		{ TEXT("Required, cached, incomplete"), Budget::ERasterAdmission::Cached, true, false, ERasterMode::Cache },
		{ TEXT("Required, trimmed, complete"), Budget::ERasterAdmission::Trimmed, true, true, ERasterMode::Cache },
		{ TEXT("Required, trimmed, incomplete"), Budget::ERasterAdmission::Trimmed, true, false, ERasterMode::Cache },
	};

	for (const FCase& Case : Cases)
	{
		const ERasterMode Mode = Budget::SelectRasterMode(Case.bIsRequired, Case.Admission, Case.bHasAllRasterEntries);
		TestEqual(Case.What, int32(Mode), int32(Case.Expected));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRasterEntrySelectionTest,
	"System.Renderer.SkinningCache.Raster.EntrySelection",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRasterEntrySelectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const auto MakeCandidates = []()
	{
		return TArray<Budget::FRasterEntryCandidate>
		{
			{ .Priority = 0.1f, .Size = 100, .Slot = 0, .LODIndex = 2 },
			{ .Priority = 0.9f, .Size = 400, .Slot = 1, .LODIndex = 0 },
			{ .Priority = 0.5f, .Size = 200, .Slot = 2, .LODIndex = 1 },
			{ .Priority = 0.5f, .Size = 200, .Slot = 3, .LODIndex = 1 }
		};
	};

	const auto AdmitEntries = [](uint64 BudgetBytes, TArray<Budget::FRasterEntryCandidate>& Candidates, uint64& OutAdmittedBytes)
	{
		Budget::FRasterBudget RasterBudget(BudgetBytes);
		const int32 NumAdmitted = RasterBudget.AdmitRasterEntries(Candidates);
		OutAdmittedBytes = RasterBudget.GetAdmittedBytes();
		return NumAdmitted;
	};

	uint64 AdmittedBytes = 0;
	{
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("Everything fits"), AdmitEntries(900, Candidates, AdmittedBytes), 4);
		TestEqual(TEXT("Everything charged"), AdmittedBytes, uint64(900));
		TestEqual(TEXT("Largest on screen first"), Candidates[0].Slot, 1u);
		TestEqual(TEXT("Equal priorities keep their order"), Candidates[1].Slot, 2u);
		TestEqual(TEXT("Smallest on screen last"), Candidates[3].Slot, 0u);
	}
	{
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("Budget for the two largest"), AdmitEntries(600, Candidates, AdmittedBytes), 2);
		TestEqual(TEXT("Only admitted entries charged"), AdmittedBytes, uint64(600));
	}
	{
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("A smaller later entry does not jump the queue"), AdmitEntries(750, Candidates, AdmittedBytes), 2);
	}
	{
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("No budget"), AdmitEntries(0, Candidates, AdmittedBytes), 0);
		TArray<Budget::FRasterEntryCandidate> Empty;
		TestEqual(TEXT("No candidates"), AdmitEntries(100, Empty, AdmittedBytes), 0);
	}

	// A trimmed primitive's entries share the budget earlier primitives left.
	{
		Budget::FRasterBudget RasterBudget(1000);
		const bool bIsRequired = true;
		const bool bIsEligible = true;
		RasterBudget.AdmitPrimitive(bIsRequired, bIsEligible, 400);
		TestEqual(TEXT("Trimmed when over the rest"), int32(RasterBudget.AdmitPrimitive(bIsRequired, bIsEligible, 900)), int32(Budget::ERasterAdmission::Trimmed));
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("Entries fill the rest"), RasterBudget.AdmitRasterEntries(Candidates), 2);
		TestEqual(TEXT("Rest used"), RasterBudget.GetAdmittedBytes(), uint64(1000));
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
	TestTrue(TEXT("First selection without bone updates resets history"), GetSingleMeshPoseUpdate(NeverSelected, Created) == EPoseUpdate::ResetsHistory);

	const FSingleMeshPose Updated{ .Revision = 7, .HistoryResetRevision = 3 };
	TestTrue(TEXT("First selection after bone updates resets history"), GetSingleMeshPoseUpdate(NeverSelected, Updated) == EPoseUpdate::ResetsHistory);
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

	const FLODSourceKey AssetKey
	{
		  .LODRenderData = reinterpret_cast<const FSkeletalMeshLODRenderData*>(&LODData)
		, .SkinWeights = reinterpret_cast<const FRHIBuffer*>(&AssetWeights)
	};

	FLODSourceKey OverrideKey = AssetKey;
	OverrideKey.SkinWeights = reinterpret_cast<const FRHIBuffer*>(&OverrideWeights);

	FLODSources Sources;
	TestEqual(TEXT("Unknown key has no source"), Sources.AddReference(AssetKey), int32(INDEX_NONE));

	const int32 AssetHandle = Sources.Add(AssetKey, FLODSource(), FBoneLayout(), UE::SkinningCache::RecomputeTangents::FSource());
	TestEqual(TEXT("Same mesh and weights share the source"), Sources.AddReference(AssetKey), AssetHandle);
	TestEqual(TEXT("Other weights have their own source"), Sources.AddReference(OverrideKey), int32(INDEX_NONE));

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

#endif // WITH_DEV_AUTOMATION_TESTS
