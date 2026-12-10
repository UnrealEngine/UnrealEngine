// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "Skinning/SkinningDynamicMeshBounds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningDynamicMeshBoundsSlotsTest,
	"System.Renderer.SkinningDynamicMeshBounds.Slots",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningDynamicMeshBoundsSlotsTest::RunTest(const FString& Parameters)
{
	using UE::SkinningDynamicMeshBounds::FRange;

	FSkinningDynamicMeshBounds Bounds;

	const FRange Unset;
	TestFalse(TEXT("A default range is unset"), Unset.IsSet());
	TestEqual(TEXT("An unset range has no slot"), Unset.GetSlot(0), SKINNING_NO_DYNAMIC_MESH_BOUNDS);
	TestEqual(TEXT("An unset range has no mesh bounds index"), Unset.GetMeshBoundsIndex(), int32(INDEX_NONE));

	FRange First = Bounds.Allocate(3);
	const FRange Second = Bounds.Allocate(2);
	Bounds.Clear(1u);
	TestEqual(TEXT("Ranges are packed"), Second.FirstSlot, First.FirstSlot + 3);
	TestEqual(TEXT("New slots are cleared once"), Bounds.TakePendingClears(), TArray<uint32>{ 0u, 1u, 2u, 3u, 4u });
	TestTrue(TEXT("Taking the clears empties the queue"), Bounds.TakePendingClears().IsEmpty());
	TestEqual(TEXT("The slot count covers all ranges"), Bounds.GetNumSlots(), 5u);
	TestEqual(TEXT("A LOD maps to its slot"), Second.GetSlot(1), 4u);
	TestEqual(TEXT("The mesh bounds index flags the first slot"), uint32(Second.GetMeshBoundsIndex()), SKINNING_DYNAMIC_MESH_BOUNDS_INDEX_FLAG | 3u);

	Bounds.Free(First);
	TestFalse(TEXT("A freed range is unset"), First.IsSet());

	const FRange Reused = Bounds.Allocate(2);
	Bounds.Clear(4u);
	TestEqual(TEXT("Freed slots are reused"), Reused.FirstSlot, 0);
	TestEqual(TEXT("Reused and cleared slots are cleared"), Bounds.TakePendingClears(), TArray<uint32>{ 0u, 1u, 4u });
	TestEqual(TEXT("Reuse keeps the slot count"), Bounds.GetNumSlots(), 5u);

	FRange Removed = Bounds.Allocate(1);
	Bounds.Free(Removed);
	TestTrue(TEXT("Freed slots aren't cleared"), Bounds.TakePendingClears().IsEmpty());

	return true;
}

#if !UE_BUILD_SHIPPING
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningDynamicMeshBoundsReadbackTest,
	"System.Renderer.SkinningDynamicMeshBounds.Readback",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningDynamicMeshBoundsReadbackTest::RunTest(const FString& Parameters)
{
	using UE::SkinningDynamicMeshBounds::FRange;

	if (GUsingNullRHI || !FSkinningDynamicMeshBounds::IsSupported() || !UE::SkinningCache::IsEnabled(GMaxRHIShaderPlatform))
	{
		AddInfo(TEXT("Needs an RHI that executes GPU work, the skinning cache and a platform with skinning dynamic mesh bounds."));
		return true;
	}

	// Under RHI validation, a readback from a buffer created without SourceCopy reports an error.
	bool bHasReadback = false;
	TOptional<FBox3f> ReadBounds;

	ENQUEUE_RENDER_COMMAND(SkinningDynamicMeshBoundsReadbackTest)([&bHasReadback, &ReadBounds](FRHICommandListImmediate& RHICmdList)
	{
		FSkinningDynamicMeshBounds Bounds;
		const FRange Range = Bounds.Allocate(1);

		FRDGBuilder GraphBuilder(RHICmdList);
		(void)Bounds.Update(GraphBuilder, ERDGPassFlags::Compute, UE::Tasks::FTask());
		TUniquePtr<FSkinningDynamicMeshBounds::FReadback> Readback = Bounds.ReadBack(GraphBuilder, Range.GetSlot(0));
		GraphBuilder.Execute();

		RHICmdList.SubmitAndBlockUntilGPUIdle();

		bHasReadback = Readback.IsValid() && Readback->IsReady();
		if (bHasReadback)
		{
			ReadBounds = Readback->GetBounds();
		}
	});
	FlushRenderingCommands();

	TestTrue(TEXT("A slot of an updated buffer reads back"), bHasReadback);
	TestFalse(TEXT("A new slot reads back cleared, without bounds"), ReadBounds.IsSet());
	return true;
}
#endif

#endif
