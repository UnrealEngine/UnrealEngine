// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/ParallelFor.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "RenderUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshRenderDataStaticRayTracingRefsThreadSafeTest,
	"System.Engine.SkinnedMesh.RenderData.StaticRayTracingRefsThreadSafe",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshRenderDataStaticRayTracingRefsThreadSafeTest::RunTest(const FString& Parameters)
{
#if RHI_RAYTRACING
	USkeletalMesh* SkeletalMesh = IsRayTracingEnabled() ? LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube")) : nullptr;
	FSkeletalMeshRenderData* RenderData = SkeletalMesh ? SkeletalMesh->GetResourceForRendering() : nullptr;
	if (!RenderData || RenderData->LODRenderData.IsEmpty())
	{
		AddInfo(TEXT("Skipped: needs ray tracing and the engine skeletal cube's render data."));
		return true;
	}

	// Render states of components sharing a mesh are created and destroyed in parallel. The held reference keeps the parallel ones from releasing the geometry.
	const int32 LODIndex = 0;
	FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
	RenderData->InitStaticRayTracingGeometry(LODIndex);
	FlushRenderingCommands();

	// Other reference pose users of the shared engine mesh hold references too.
	const int32 BaselineRefs = LODData.NumReferencingStaticSkeletalMeshObjects_RenderThread;
	TestTrue(TEXT("The held reference counts"), BaselineRefs >= 1);

	const int32 NumTasks = 8;
	const int32 NumIterations = 2000;
	ParallelFor(NumTasks, [RenderData, LODIndex, NumIterations](int32)
	{
		for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			RenderData->InitStaticRayTracingGeometry(LODIndex);
			RenderData->ReleaseStaticRayTracingGeometry(LODIndex);
		}
	});

	FlushRenderingCommands();
	TestEqual(TEXT("Parallel references lose no update"), LODData.NumReferencingStaticSkeletalMeshObjects_RenderThread, BaselineRefs);
	TestTrue(TEXT("The held reference keeps the geometry initialized"), LODData.StaticRayTracingGeometry.IsInitialized());

	RenderData->ReleaseStaticRayTracingGeometry(LODIndex);
	FlushRenderingCommands();
#else
	AddInfo(TEXT("Skipped: needs ray tracing."));
#endif

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshRenderDataStaticRayTracingRefsReorderedListsTest,
	"System.Engine.SkinnedMesh.RenderData.StaticRayTracingRefsReorderedLists",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshRenderDataStaticRayTracingRefsReorderedListsTest::RunTest(const FString& Parameters)
{
#if RHI_RAYTRACING
	USkeletalMesh* SkeletalMesh = IsRayTracingEnabled() ? LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube")) : nullptr;
	FSkeletalMeshRenderData* RenderData = SkeletalMesh ? SkeletalMesh->GetResourceForRendering() : nullptr;
	if (!RenderData || RenderData->LODRenderData.IsEmpty())
	{
		AddInfo(TEXT("Skipped: needs ray tracing and the engine skeletal cube's render data."));
		return true;
	}

	const int32 LODIndex = 0;
	FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
	RenderData->InitStaticRayTracingGeometry(LODIndex);
	FlushRenderingCommands();
	ON_SCOPE_EXIT
	{
		RenderData->ReleaseStaticRayTracingGeometry(LODIndex);
		FlushRenderingCommands();
	};

	if (LODData.NumReferencingStaticSkeletalMeshObjects_RenderThread != 1)
	{
		AddInfo(TEXT("Skipped: other users of the engine skeletal cube hold static ray tracing references, so the count can't cross zero."));
		return true;
	}

	// Parallel end of frame updates record into one list per task, and the lists are submitted in task order, not reference order.
	FRenderCommandList* InitCommandList = FRenderCommandList::Create();
	FRenderCommandList* ReleaseCommandList = FRenderCommandList::Create();
	{
		FRenderCommandList::FRecordScope RecordScope(ReleaseCommandList, FRenderCommandList::EStopRecordingAction::Close);
		RenderData->ReleaseStaticRayTracingGeometry(LODIndex);
	}
	{
		FRenderCommandList::FRecordScope RecordScope(InitCommandList, FRenderCommandList::EStopRecordingAction::Close);
		RenderData->InitStaticRayTracingGeometry(LODIndex);
	}

	FRenderCommandDispatcher::Submit(InitCommandList);
	FRenderCommandDispatcher::Submit(ReleaseCommandList);
	FlushRenderingCommands();

	TestTrue(TEXT("The geometry referenced again stays initialized when its release runs last"), LODData.StaticRayTracingGeometry.IsInitialized());
	// The count only changes in render commands captured by reference, which static analysis can't follow past the guard above.
	TestEqual(TEXT("Streaming still sees the geometry as referenced"), LODData.NumReferencingStaticSkeletalMeshObjects_RenderThread, 1); //-V547
#else
	AddInfo(TEXT("Skipped: needs ray tracing."));
#endif

	return true;
}

#endif
