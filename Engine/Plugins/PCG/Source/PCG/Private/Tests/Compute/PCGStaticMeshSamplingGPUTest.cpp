// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGGetStaticMeshResourceData.h"

#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"

/** GPU tests for the static mesh data interface (PCGStaticMeshDataInterface). */

namespace PCGStaticMeshSamplingGPUTest
{
	const TCHAR* CubeMeshPath = TEXT("/Engine/BasicShapes/Cube.Cube");

	UStaticMesh* LoadCubeMesh()
	{
		return LoadObject<UStaticMesh>(nullptr, CubeMeshPath);
	}

	const FStaticMeshLODResources* GetLOD0(const UStaticMesh* Mesh)
	{
		const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
		return (RenderData && !RenderData->LODResources.IsEmpty()) ? &RenderData->LODResources[0] : nullptr;
	}

	// Add GetStaticMeshResourceData(Cube) -> CustomHLSL PointGenerator (Mesh pin, NumElements, KernelSource) -> Gather.
	// Returns the Gather node to collect output from.
	UPCGNode* BuildMeshSamplerGraph(UPCGGraph* Graph, int32 NumElements, const TCHAR* KernelSource)
	{
		UPCGGetStaticMeshResourceDataSettings* MeshDataSettings = nullptr;
		UPCGNode* MeshDataNode = Graph->AddNodeOfType<UPCGGetStaticMeshResourceDataSettings>(MeshDataSettings);
		MeshDataSettings->StaticMeshes.Add(TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(CubeMeshPath)));

		UPCGCustomHLSLSettings* HLSLSettings = nullptr;
		UPCGNode* HLSLNode = Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
		// SetKernelType empties InputPins for generators; re-add the mesh resource input pin the kernel samples.
		HLSLSettings->SetKernelType(EPCGKernelType::PointGenerator);
		HLSLSettings->NumElements = NumElements;
		HLSLSettings->InputPins.Add(FPCGPinProperties(TEXT("Mesh"), FPCGDataTypeIdentifier{ EPCGDataType::StaticMeshResource }));
		HLSLSettings->SetSourceText(KernelSource);

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

		Graph->AddEdge(MeshDataNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, TEXT("Mesh"));
		Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

		return GatherNode;
	}
}

/**
 * GPU test: per-vertex sampling. CustomHLSL PointGenerator emits one point per vertex, setting each point's
 * position from Mesh_GetVertex.
 *
 *   GetStaticMeshResourceData(Cube) -> CustomHLSL PointGenerator (Mesh_GetVertex -> Out_SetPosition) -> Gather
 *
 * Asserts each point position equals the LOD0 PositionVertexBuffer entry for that vertex index.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSamplingPerVertexTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSampling.PerVertex",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSamplingPerVertexTest::RunTest(const FString& Parameters)
{
	UStaticMesh* CubeMesh = PCGStaticMeshSamplingGPUTest::LoadCubeMesh();
	if (!TestNotNull(TEXT("Cube mesh loaded"), CubeMesh))
	{
		return false;
	}

	const FStaticMeshLODResources* LOD = PCGStaticMeshSamplingGPUTest::GetLOD0(CubeMesh);
	if (!TestNotNull(TEXT("Cube LOD0 render data available"), LOD))
	{
		return false;
	}

	const FPositionVertexBuffer& PositionBuffer = LOD->VertexBuffers.PositionVertexBuffer;
	const int32 NumVertices = static_cast<int32>(PositionBuffer.GetNumVertices());
	if (!TestTrue(TEXT("Cube has vertices"), NumVertices > 0))
	{
		return false;
	}

	// Keep the runner alive through all readback comparisons (its dtor GCs the readback data).
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* GatherNode = PCGStaticMeshSamplingGPUTest::BuildMeshSamplerGraph(
		Runner.Graph,
		NumVertices,
		TEXT("float3 Position = (float3)0;\n")
		TEXT("float3 Normal = (float3)0;\n")
		TEXT("float3 Tangent = (float3)0;\n")
		TEXT("float3 Bitangent = (float3)0;\n")
		TEXT("Mesh_GetVertex(0, ElementIndex, Position, Normal, Tangent, Bitangent);\n")
		TEXT("Out_SetPosition(Out_DataIndex, ElementIndex, Position);\n"));

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}

		if (!TestEqual(TEXT("Output point count matches vertex count"), OutPoints->GetNumPoints(), NumVertices))
		{
			return false;
		}

		bool bTestPassed = true;
		const FConstPCGPointValueRanges Ranges(OutPoints);
		for (int32 i = 0; i < NumVertices; ++i)
		{
			const FVector3f ExpectedPos = PositionBuffer.VertexPosition(i);
			const FVector ActualPos = Ranges.TransformRange[i].GetLocation();
			bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Vertex[%d] position X"), i), ActualPos.X, (double)ExpectedPos.X, 0.1);
			bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Vertex[%d] position Y"), i), ActualPos.Y, (double)ExpectedPos.Y, 0.1);
			bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Vertex[%d] position Z"), i), ActualPos.Z, (double)ExpectedPos.Z, 0.1);
		}

		return bTestPassed;
	});
}

/**
 * GPU test: per-triangle sampling. CustomHLSL PointGenerator emits one point per triangle, setting each
 * point's position to the triangle centroid sampled via Mesh_SampleTriangle at barycentric (1/3,1/3,1/3).
 *
 *   GetStaticMeshResourceData(Cube) -> CustomHLSL PointGenerator (Mesh_SampleTriangle -> Out_SetPosition) -> Gather
 *
 * Asserts each point position equals the average of the triangle's three indexed vertex positions
 * (index buffer + position buffer read CPU-side), matching the data interface's barycentric blend.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSamplingPerTriangleTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSampling.PerTriangle",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSamplingPerTriangleTest::RunTest(const FString& Parameters)
{
	UStaticMesh* CubeMesh = PCGStaticMeshSamplingGPUTest::LoadCubeMesh();
	if (!TestNotNull(TEXT("Cube mesh loaded"), CubeMesh))
	{
		return false;
	}

	const FStaticMeshLODResources* LOD = PCGStaticMeshSamplingGPUTest::GetLOD0(CubeMesh);
	if (!TestNotNull(TEXT("Cube LOD0 render data available"), LOD))
	{
		return false;
	}

	const FPositionVertexBuffer& PositionBuffer = LOD->VertexBuffers.PositionVertexBuffer;

	TArray<uint32> Indices;
	LOD->IndexBuffer.GetCopy(Indices);
	const int32 NumTriangles = Indices.Num() / 3;
	if (!TestTrue(TEXT("Cube has triangles"), NumTriangles > 0))
	{
		return false;
	}

	// Keep the runner alive through all readback comparisons (its dtor GCs the readback data).
	FPCGGPUGraphTestRunner Runner;

	UPCGNode* GatherNode = PCGStaticMeshSamplingGPUTest::BuildMeshSamplerGraph(
		Runner.Graph,
		NumTriangles,
		TEXT("float3 BaryCoord = (float3)(1.0/3.0);\n")
		TEXT("float3 Position = (float3)0;\n")
		TEXT("float3 Normal = (float3)0;\n")
		TEXT("float3 Tangent = (float3)0;\n")
		TEXT("float3 Bitangent = (float3)0;\n")
		TEXT("Mesh_SampleTriangle(0, ElementIndex, BaryCoord, Position, Normal, Tangent, Bitangent);\n")
		TEXT("Out_SetPosition(Out_DataIndex, ElementIndex, Position);\n"));

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}

		if (!TestEqual(TEXT("Output point count matches triangle count"), OutPoints->GetNumPoints(), NumTriangles))
		{
			return false;
		}

		bool bTestPassed = true;
		const FConstPCGPointValueRanges Ranges(OutPoints);
		for (int32 Tri = 0; Tri < NumTriangles; ++Tri)
		{
			const FVector3f V0 = PositionBuffer.VertexPosition(Indices[Tri * 3 + 0]);
			const FVector3f V1 = PositionBuffer.VertexPosition(Indices[Tri * 3 + 1]);
			const FVector3f V2 = PositionBuffer.VertexPosition(Indices[Tri * 3 + 2]);
			const FVector3f ExpectedPos = (V0 + V1 + V2) / 3.0f;

			const FVector ActualPos = Ranges.TransformRange[Tri].GetLocation();
			bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Triangle[%d] position X"), Tri), ActualPos.X, (double)ExpectedPos.X, 0.1);
			bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Triangle[%d] position Y"), Tri), ActualPos.Y, (double)ExpectedPos.Y, 0.1);
			bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Triangle[%d] position Z"), Tri), ActualPos.Z, (double)ExpectedPos.Z, 0.1);
		}

		return bTestPassed;
	});
}

/**
 * GPU test: mesh bounds extents. CustomHLSL PointGenerator reads Mesh_GetMeshBoundsExtents and writes the
 * point's BoundsMin/BoundsMax to the negative/positive extents.
 *
 *   GetStaticMeshResourceData(Cube) -> CustomHLSL PointGenerator (Mesh_GetMeshBoundsExtents -> Out_SetBoundsMin/Max) -> Gather
 *
 * Asserts the point bounds equal the mesh's RenderData box extents, matching the value the data interface
 * uploads from FStaticMeshRenderData::Bounds.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStaticMeshSamplingMeshBoundsExtentsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StaticMeshSampling.MeshBoundsExtents",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStaticMeshSamplingMeshBoundsExtentsTest::RunTest(const FString& Parameters)
{
	UStaticMesh* CubeMesh = PCGStaticMeshSamplingGPUTest::LoadCubeMesh();
	if (!TestNotNull(TEXT("Cube mesh loaded"), CubeMesh))
	{
		return false;
	}

	const FStaticMeshRenderData* RenderData = CubeMesh->GetRenderData();
	if (!TestNotNull(TEXT("Cube render data available"), RenderData))
	{
		return false;
	}

	const FVector ExpectedExtents = RenderData->Bounds.BoxExtent;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* GatherNode = PCGStaticMeshSamplingGPUTest::BuildMeshSamplerGraph(
		Runner.Graph,
		/*NumElements=*/1,
		TEXT("float3 Extents = Mesh_GetMeshBoundsExtents(0);\n")
		TEXT("Out_SetBoundsMin(Out_DataIndex, ElementIndex, -Extents);\n")
		TEXT("Out_SetBoundsMax(Out_DataIndex, ElementIndex, Extents);\n"));

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}

		if (!TestEqual(TEXT("Output point count"), OutPoints->GetNumPoints(), 1))
		{
			return false;
		}

		bool bTestPassed = true;
		const FConstPCGPointValueRanges Ranges(OutPoints);
		const FPCGPoint Point = Ranges.GetPoint(0);

		bTestPassed &= TestNearlyEqual(TEXT("BoundsMin X is -extent"), Point.BoundsMin.X, -ExpectedExtents.X, 0.1);
		bTestPassed &= TestNearlyEqual(TEXT("BoundsMin Y is -extent"), Point.BoundsMin.Y, -ExpectedExtents.Y, 0.1);
		bTestPassed &= TestNearlyEqual(TEXT("BoundsMin Z is -extent"), Point.BoundsMin.Z, -ExpectedExtents.Z, 0.1);
		bTestPassed &= TestNearlyEqual(TEXT("BoundsMax X is +extent"), Point.BoundsMax.X, ExpectedExtents.X, 0.1);
		bTestPassed &= TestNearlyEqual(TEXT("BoundsMax Y is +extent"), Point.BoundsMax.Y, ExpectedExtents.Y, 0.1);
		bTestPassed &= TestNearlyEqual(TEXT("BoundsMax Z is +extent"), Point.BoundsMax.Z, ExpectedExtents.Z, 0.1);

		return bTestPassed;
	});
}

#endif // WITH_EDITOR
