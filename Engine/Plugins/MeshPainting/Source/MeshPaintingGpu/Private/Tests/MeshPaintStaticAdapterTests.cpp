// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintStrokeUtils.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "Tests/MeshPaintGpuTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintStaticAdapterTriangleMaterialIndexTest, "Editor.MeshPainting.Gpu.StaticAdapter.TriangleMaterialIndex", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintStaticAdapterTriangleMaterialIndexTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	FStaticMeshRenderData const* RenderData = (Mesh != nullptr) ? Mesh->GetRenderData() : nullptr;
	if (RenderData == nullptr || RenderData->LODResources.Num() == 0 || RenderData->LODResources[0].Sections.Num() != 2)
	{
		AddError(TEXT("The two section mesh is not built"));
		return false;
	}
	Tests::FTestPaintScene Scene(Mesh, TConstArrayView<UMaterialInterface*>());
	if (!TestNotNull(TEXT("The scene"), Scene.Component))
	{
		return false;
	}

	UE::MeshPaintingCore::Private::FAdapterCache AdapterCache;
	const TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Scene.Component, 0);
	if (!TestTrue(TEXT("The static adapter is made"), Adapter.IsValid()))
	{
		return false;
	}

	FStaticMeshSection const& Section0 = RenderData->LODResources[0].Sections[0];
	FStaticMeshSection const& Section1 = RenderData->LODResources[0].Sections[1];
	const int32 FirstTriangle0 = (int32)Section0.FirstIndex / 3;
	const int32 FirstTriangle1 = (int32)Section1.FirstIndex / 3;
	TestEqual(TEXT("The first triangle of section 0 has its slot"), Adapter->GetTriangleMaterialIndex(FirstTriangle0), (int32)Section0.MaterialIndex);
	TestEqual(TEXT("The last triangle of section 0 has its slot"), Adapter->GetTriangleMaterialIndex(FirstTriangle0 + (int32)Section0.NumTriangles - 1), (int32)Section0.MaterialIndex);
	TestEqual(TEXT("The first triangle of section 1 has its slot"), Adapter->GetTriangleMaterialIndex(FirstTriangle1), (int32)Section1.MaterialIndex);
	TestNotEqual(TEXT("The two sections have their own slots"), (int32)Section0.MaterialIndex, (int32)Section1.MaterialIndex);

	const int32 NumTriangles = Adapter->GetMeshIndices().Num() / 3;
	TestEqual(TEXT("A negative triangle has no slot"), Adapter->GetTriangleMaterialIndex(-1), (int32)INDEX_NONE);
	TestEqual(TEXT("A triangle past the end has no slot"), Adapter->GetTriangleMaterialIndex(NumTriangles), (int32)INDEX_NONE);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
