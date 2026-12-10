// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGGraph.h"
#include "Data/PCGRenderTargetData.h"
#include "Elements/PCGBakeStaticMeshAttributes.h"

#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"

namespace PCGBakeStaticMeshAttributesTestHelpers
{
	static const TCHAR* CubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	static const TCHAR* CylinderPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");

	// Half-float storage plus renormalization in padded texels leaves a small error on unit vectors.
	constexpr float UnitLengthTolerance = 0.01f;

	UPCGNode* AddBakeNode(UPCGGraph* Graph, const TCHAR* MeshPath, EPCGMeshAttribute Attribute, int32 Padding = 1)
	{
		UPCGBakeStaticMeshAttributesSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<UPCGBakeStaticMeshAttributesSettings>(Settings);
		Settings->StaticMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(MeshPath));
		Settings->bSynchronousLoad = true;
		Settings->BakeParams.Resolution = FIntPoint(128, 128);
		Settings->BakeParams.Format = RTF_RGBA16f;
		Settings->BakeParams.Attribute = Attribute;
		Settings->BakeParams.Padding = Padding;
		return Node;
	}

	bool ReadTexels(FAutomationTestBase* Test, const FPCGDataCollection& Collection, TArray<FLinearColor>& OutTexels)
	{
		if (!Test->TestEqual(TEXT("Bake node produced one output"), Collection.TaggedData.Num(), 1))
		{
			return false;
		}

		const UPCGRenderTargetData* RTData = Cast<UPCGRenderTargetData>(Collection.TaggedData[0].Data);
		UTextureRenderTarget2D* RenderTarget = RTData ? Cast<UTextureRenderTarget2D>(RTData->RenderTarget) : nullptr;
		FTextureRenderTargetResource* Resource = RenderTarget ? RenderTarget->GameThread_GetRenderTargetResource() : nullptr;
		if (!Test->TestNotNull(TEXT("Bake output is a render target"), Resource))
		{
			return false;
		}

		TArray<FFloat16Color> HalfTexels;
		if (!Test->TestTrue(TEXT("Render target readback succeeded"), Resource->ReadFloat16Pixels(HalfTexels)))
		{
			return false;
		}

		OutTexels.Reset(HalfTexels.Num());
		for (const FFloat16Color& Half : HalfTexels)
		{
			OutTexels.Emplace(Half.R.GetFloat(), Half.G.GetFloat(), Half.B.GetFloat(), Half.A.GetFloat());
		}

		return true;
	}

	bool IsCovered(const FLinearColor& Texel)
	{
		return Texel.A == 1.0f;
	}

	FVector3f ToVector(const FLinearColor& Texel)
	{
		return FVector3f(Texel.R, Texel.G, Texel.B);
	}

	/** Bakes vertex and geometric normals for one mesh and hands back covered texel pairs. */
	bool BakeNormals(FAutomationTestBase* Test, const TCHAR* MeshPath, TArray<TPair<FVector3f, FVector3f>>& OutVertexAndGeometricNormals)
	{
		FPCGGPUGraphTestRunner Runner;
		UPCGNode* VertexNormalNode = AddBakeNode(Runner.Graph, MeshPath, EPCGMeshAttribute::VertexNormal);
		UPCGNode* GeometricNormalNode = AddBakeNode(Runner.Graph, MeshPath, EPCGMeshAttribute::GeometricNormal);

		TArray<FPCGDataCollection> OutNodeData;
		if (!Runner.Execute({ .Test = Test, .CollectOutputDataForNodes = { VertexNormalNode, GeometricNormalNode } }, OutNodeData))
		{
			return false;
		}

		TArray<FLinearColor> VertexNormalTexels;
		TArray<FLinearColor> GeometricNormalTexels;
		if (!ReadTexels(Test, OutNodeData[0], VertexNormalTexels) || !ReadTexels(Test, OutNodeData[1], GeometricNormalTexels))
		{
			return false;
		}

		if (!Test->TestEqual(TEXT("Both bakes have the same texel count"), VertexNormalTexels.Num(), GeometricNormalTexels.Num()))
		{
			return false;
		}

		OutVertexAndGeometricNormals.Reset();
		for (int32 Index = 0; Index < VertexNormalTexels.Num(); ++Index)
		{
			// Rasterization and padding depend only on mesh UVs, so coverage must match between attributes.
			if (IsCovered(VertexNormalTexels[Index]) != IsCovered(GeometricNormalTexels[Index]))
			{
				Test->AddError(FString::Printf(TEXT("Coverage mismatch between vertex and geometric normal bakes at texel %d"), Index));
				return false;
			}

			if (IsCovered(VertexNormalTexels[Index]))
			{
				OutVertexAndGeometricNormals.Emplace(ToVector(VertexNormalTexels[Index]), ToVector(GeometricNormalTexels[Index]));
			}
		}

		return Test->TestTrue(TEXT("Bake covered at least one texel"), !OutVertexAndGeometricNormals.IsEmpty());
	}

	bool TestAllUnitLength(FAutomationTestBase* Test, const TArray<TPair<FVector3f, FVector3f>>& Normals)
	{
		for (const TPair<FVector3f, FVector3f>& Pair : Normals)
		{
			if (!FMath::IsNearlyEqual(Pair.Key.Size(), 1.0f, UnitLengthTolerance) || !FMath::IsNearlyEqual(Pair.Value.Size(), 1.0f, UnitLengthTolerance))
			{
				Test->AddError(FString::Printf(TEXT("Non-unit normal: vertex %s (|%f|), geometric %s (|%f|)"), *Pair.Key.ToString(), Pair.Key.Size(), *Pair.Value.ToString(), Pair.Value.Size()));
				return false;
			}
		}

		return true;
	}
}

/**
 * Cube faces are flat with hard edges, so vertex and geometric normals must agree at every covered texel, including padding.
 * A sign error in the geometric normal (e.g. from UV orientation) shows up here as an anti-parallel pair.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGBakeStaticMeshAttributes_CubeNormalsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.BakeStaticMeshAttributes.CubeNormals",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGBakeStaticMeshAttributes_CubeNormalsTest::RunTest(const FString& Parameters)
{
	using namespace PCGBakeStaticMeshAttributesTestHelpers;

	TArray<TPair<FVector3f, FVector3f>> Normals;
	if (!BakeNormals(this, CubePath, Normals) || !TestAllUnitLength(this, Normals))
	{
		return false;
	}

	for (const TPair<FVector3f, FVector3f>& Pair : Normals)
	{
		if (FVector3f::DotProduct(Pair.Key, Pair.Value) < 0.999f)
		{
			AddError(FString::Printf(TEXT("Cube vertex normal %s and geometric normal %s disagree"), *Pair.Key.ToString(), *Pair.Value.ToString()));
			return false;
		}
	}

	return true;
}

/**
 * Cylinder sides use smoothed vertex normals over faceted geometry, so the two attributes must differ somewhere,
 * while the hemisphere orientation keeps them on the same side everywhere.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGBakeStaticMeshAttributes_CylinderNormalsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.BakeStaticMeshAttributes.CylinderNormals",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGBakeStaticMeshAttributes_CylinderNormalsTest::RunTest(const FString& Parameters)
{
	using namespace PCGBakeStaticMeshAttributesTestHelpers;

	TArray<TPair<FVector3f, FVector3f>> Normals;
	if (!BakeNormals(this, CylinderPath, Normals) || !TestAllUnitLength(this, Normals))
	{
		return false;
	}

	int32 NumDiffering = 0;
	for (const TPair<FVector3f, FVector3f>& Pair : Normals)
	{
		const float Dot = FVector3f::DotProduct(Pair.Key, Pair.Value);
		if (Dot <= 0.0f)
		{
			AddError(FString::Printf(TEXT("Cylinder geometric normal %s is not in the vertex normal %s hemisphere"), *Pair.Value.ToString(), *Pair.Key.ToString()));
			return false;
		}

		if (Dot < 0.999f)
		{
			++NumDiffering;
		}
	}

	return TestTrue(TEXT("Smooth cylinder sides produce texels where vertex and geometric normals differ"), NumDiffering > 0);
}

/** Binding the tangent stream must not break the existing position bake. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGBakeStaticMeshAttributes_LocalPositionTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.BakeStaticMeshAttributes.LocalPosition",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGBakeStaticMeshAttributes_LocalPositionTest::RunTest(const FString& Parameters)
{
	using namespace PCGBakeStaticMeshAttributesTestHelpers;

	FPCGGPUGraphTestRunner Runner;
	UPCGNode* BakeNode = AddBakeNode(Runner.Graph, CubePath, EPCGMeshAttribute::LocalPosition, /*Padding=*/0);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { BakeNode } }, OutNodeData))
	{
		return false;
	}

	TArray<FLinearColor> Texels;
	if (!ReadTexels(this, OutNodeData[0], Texels))
	{
		return false;
	}

	// Engine cube spans [-50, 50] on each axis and every face lies on the boundary, so each covered texel has one component at +-50.
	int32 NumCovered = 0;
	for (const FLinearColor& Texel : Texels)
	{
		if (!IsCovered(Texel))
		{
			continue;
		}

		++NumCovered;
		const FVector3f Position = ToVector(Texel);
		if (!FMath::IsNearlyEqual(Position.GetAbsMax(), 50.0f, 0.5f))
		{
			AddError(FString::Printf(TEXT("Cube local position %s is not on the cube surface"), *Position.ToString()));
			return false;
		}
	}

	return TestTrue(TEXT("Bake covered at least one texel"), NumCovered > 0);
}

#endif // WITH_EDITOR
