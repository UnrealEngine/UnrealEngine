// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/SkeletalMesh.h"
#include "GPUSkinVertexFactory.h"
#include "Misc/AutomationTest.h"
#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderGPUSkin.h"

extern void InitGPUSkinVertexFactoryComponents(
	FGPUSkinDataType* VertexFactoryData,
	const FSkeletalMeshObjectGPUSkin::FVertexFactoryBuffers& VertexBuffers,
	FGPUBaseSkinVertexFactory* VertexFactory);

namespace UE::SkinnedMesh::PSOPrecacheTests
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSOPrecacheColorStreamBeforeBufferInitTest,
	"System.Engine.SkinnedMesh.PSOPrecache.ColorStreamBeforeBufferInit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSOPrecacheColorStreamBeforeBufferInitTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	FSkeletalMeshRenderData* RenderData = SkeletalMesh ? SkeletalMesh->GetResourceForRendering() : nullptr;
	if (!TestNotNull(TEXT("The test mesh has render data"), RenderData))
	{
		return false;
	}

	FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[0];
	TArray<FColor> Colors;
	Colors.Init(FColor::Red, LODData.GetNumVertices());

	// Stands for a component color override whose render thread initialization is still queued.
	FColorVertexBuffer OverrideColors;
	OverrideColors.InitFromColorArray(Colors);
	TestFalse(TEXT("The override colors aren't initialized"), OverrideColors.IsInitialized());

	FSkeletalMeshObjectGPUSkin::FVertexFactoryBuffers VertexBuffers;
	VertexBuffers.StaticVertexBuffers = &LODData.StaticVertexBuffers;
	VertexBuffers.SkinWeightVertexBuffer = &LODData.SkinWeightVertexBuffer;
	VertexBuffers.ColorVertexBuffer = &OverrideColors;
	VertexBuffers.NumVertices = LODData.GetNumVertices();

	FGPUSkinDataType PrecacheData;
	InitGPUSkinVertexFactoryComponents(&PrecacheData, VertexBuffers, nullptr);

	const uint32 ColorStride = PrecacheData.ColorComponent.Stride;
	TestTrue(TEXT("PSO precache declares the override color stream"), PrecacheData.ColorComponent.VertexBuffer == &OverrideColors);
	TestEqual(TEXT("The color stream has the override's stride"), ColorStride, OverrideColors.GetStride());
	TestTrue(TEXT("PSO precache doesn't read the uninitialized SRV"), PrecacheData.ColorComponentsSRV == nullptr);
	return true;
}

}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
