// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "RHI.h"
#include "RHIResourceUtils.h"
#include "RenderUtils.h"
#include "Misc/AutomationTest.h"
#include "Math/DoubleFloat.h"

#if WITH_DEV_AUTOMATION_TESTS || WITH_EDITOR

class FRayTracingTestbedBase : public FAutomationTestBase
{
public:
	FRayTracingTestbedBase(const FString& InName, const bool bInComplexTask)
		: FAutomationTestBase(InName, bInComplexTask)
	{
	}

	virtual bool CanRunInEnvironment(const FString& TestParams, FString* OutReason, bool* OutWarn) const override
	{
		if (!GRHISupportsRayTracing || !CanUseRayTracingShaders(GMaxRHIShaderPlatform))
		{
			if (OutReason)
			{
				*OutReason = TEXT("RHI does not support Ray Tracing and/or Ray Tracing Shaders.");
			}

			if (OutWarn)
			{
				*OutWarn = false;
			}

			return false;
		}

		return true;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FRayTracingTestbed, FRayTracingTestbedBase, "System.Renderer.RayTracing.BasicRayTracing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::HighPriority | EAutomationTestFlags::EngineFilter)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FRayTracingCopyAccelerationStructureCloneTest, FRayTracingTestbedBase, "System.Renderer.RayTracing.CopyAccelerationStructure.Clone", EAutomationTestFlags::EditorContext | EAutomationTestFlags::HighPriority | EAutomationTestFlags::EngineFilter)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FRayTracingCopyAccelerationStructureCloneAndUpdateTest, FRayTracingTestbedBase, "System.Renderer.RayTracing.CopyAccelerationStructure.CloneAndUpdate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::HighPriority | EAutomationTestFlags::EngineFilter)

#if RHI_RAYTRACING

#include "RayTracingGeometryInstance.h"
#include "RayTracing/RayTracingBasicShaders.h"
#include "RayTracingInstanceBufferUtil.h"
#include "RayTracingDefinitions.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RayTracingPayloadType.h"
#include "GlobalShader.h"
#include "Containers/DynamicRHIResourceArray.h"
#include "Containers/StaticArray.h"
#include "RenderUtils.h"
#include "RHIUtilities.h"
#include "RayTracingGeometry.h"

BEGIN_SHADER_PARAMETER_STRUCT(FRayTracingTestbedBuildTLASPassParams, )
	RDG_BUFFER_ACCESS(InstanceBuffer, ERHIAccess::SRVCompute)
	RDG_BUFFER_ACCESS(HitGroupContributionsBuffer, ERHIAccess::SRVCompute)
END_SHADER_PARAMETER_STRUCT()

namespace UE::RayTracingTestbed
{
	static constexpr uint32 NumRays = 4;

	// Number of quads per side of the grid geometries.
	static constexpr uint32 GridQuadsPerSide = 32;

	struct FResources
	{
		FBufferRHIRef TriangleVertexBuffer;
		FBufferRHIRef TriangleIndexBuffer;

		FBufferRHIRef GridVertexBuffer;
		FBufferRHIRef ShiftedGridVertexBuffer;
		FBufferRHIRef GridIndexBuffer;
		uint32 NumGridVertices = 0;
		uint32 NumGridTriangles = 0;

		FBufferRHIRef RayBuffer;
		FShaderResourceViewRHIRef RayBufferView;
	};

	enum class EGeometryShape
	{
		// Single triangle (1,-1,0) (1,1,0) (-1,-1,0)
		Triangle,

		// Grid of GridQuadsPerSide x GridQuadsPerSide quads covering x in [0, 1], y in [-1, 1], z = 0
		Grid,

		// Grid with the same topology shifted to cover x in [-1, 0], so the expected hits and misses are swapped on the ray x coordinate
		ShiftedGrid,
	};

	static FResources CreateResources(FRHICommandListImmediate& RHICmdList)
	{
		FResources Resources;

		{
			const FVector3f PositionData[] =
			{
				FVector3f( 1, -1, 0),
				FVector3f( 1,  1, 0),
				FVector3f(-1, -1, 0),
			};

			Resources.TriangleVertexBuffer = UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("RayTracingTestbedVB"), EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource, MakeConstArrayView(PositionData));
		}

		{
			const uint16 IndexData[] =
			{
				0, 1, 2
			};

			Resources.TriangleIndexBuffer = UE::RHIResourceUtils::CreateIndexBufferFromArray(RHICmdList, TEXT("RayTracingTestbedIB"), EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource, MakeConstArrayView(IndexData));
		}

		{
			const uint32 NumVerticesPerSide = GridQuadsPerSide + 1;

			TArray<FVector3f> GridPositions;
			GridPositions.Reserve(NumVerticesPerSide * NumVerticesPerSide);

			for (uint32 Y = 0; Y < NumVerticesPerSide; ++Y)
			{
				for (uint32 X = 0; X < NumVerticesPerSide; ++X)
				{
					const float PositionX = float(X) / float(GridQuadsPerSide);
					const float PositionY = -1.0f + 2.0f * float(Y) / float(GridQuadsPerSide);
					GridPositions.Add(FVector3f(PositionX, PositionY, 0.0f));
				}
			}

			TArray<FVector3f> ShiftedGridPositions;
			ShiftedGridPositions.Reserve(GridPositions.Num());

			for (const FVector3f& Position : GridPositions)
			{
				ShiftedGridPositions.Add(Position - FVector3f(1.0f, 0.0f, 0.0f));
			}

			TArray<uint16> GridIndices;
			GridIndices.Reserve(GridQuadsPerSide * GridQuadsPerSide * 6);

			for (uint32 Y = 0; Y < GridQuadsPerSide; ++Y)
			{
				for (uint32 X = 0; X < GridQuadsPerSide; ++X)
				{
					const uint16 Corner00 = uint16(Y * NumVerticesPerSide + X);
					const uint16 Corner10 = uint16(Corner00 + 1);
					const uint16 Corner01 = uint16(Corner00 + NumVerticesPerSide);
					const uint16 Corner11 = uint16(Corner01 + 1);

					GridIndices.Append({ Corner00, Corner10, Corner11 });
					GridIndices.Append({ Corner00, Corner11, Corner01 });
				}
			}

			Resources.NumGridVertices = GridPositions.Num();
			Resources.NumGridTriangles = GridIndices.Num() / 3;

			Resources.GridVertexBuffer = UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("RayTracingTestbedGridVB"), EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource, MakeConstArrayView(GridPositions));
			Resources.ShiftedGridVertexBuffer = UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("RayTracingTestbedShiftedGridVB"), EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource, MakeConstArrayView(ShiftedGridPositions));
			Resources.GridIndexBuffer = UE::RHIResourceUtils::CreateIndexBufferFromArray(RHICmdList, TEXT("RayTracingTestbedGridIB"), EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource, MakeConstArrayView(GridIndices));
		}

		{
			// Expected results are the same for the triangle and the grid: the grid covers the triangle's hit points but not the miss point of ray 3.
			// The shifted grid only covers the point of ray 3 (see GetExpectedRayHits).
			const FBasicRayTracingRay RayData[] =
			{
				FBasicRayTracingRay{ { 0.75f, 0.0f, -1.0f}, 0xFFFFFFFF, {0.0f, 0.0f,  1.0f}, 100000.0f }, // expected to hit
				FBasicRayTracingRay{ { 0.75f, 0.0f, -1.0f}, 0xFFFFFFFF, {0.0f, 0.0f,  1.0f},      0.5f }, // expected to miss (short ray)
				FBasicRayTracingRay{ { 0.75f, 0.0f,  1.0f}, 0xFFFFFFFF, {0.0f, 0.0f, -1.0f}, 100000.0f }, // expected to hit  (should hit back face)
				FBasicRayTracingRay{ {-0.75f, 0.0f, -1.0f}, 0xFFFFFFFF, {0.0f, 0.0f,  1.0f}, 100000.0f }, // expected to miss (doesn't intersect)
			};

			Resources.RayBuffer = UE::RHIResourceUtils::CreateBufferFromArray(
				RHICmdList,
				TEXT("RayBuffer"),
				BUF_Static | BUF_ShaderResource | BUF_StructuredBuffer,
				ERHIAccess::SRVMask,
				MakeConstArrayView(RayData)
			);

			Resources.RayBufferView = RHICmdList.CreateShaderResourceView(Resources.RayBuffer,
				FRHIViewDesc::CreateBufferSRV()
				.SetType(FRHIViewDesc::EBufferType::Structured)
				.SetStride(sizeof(FBasicRayTracingRay))
				.SetNumElements(NumRays)
			);
		}

		return Resources;
	}

	static FRayTracingGeometryInitializer CreateGeometryInitializer(const FResources& Resources, EGeometryShape Shape, bool bAllowUpdate = false)
	{
		const bool bGrid = Shape != EGeometryShape::Triangle;

		FRayTracingGeometryInitializer GeometryInitializer;
		GeometryInitializer.DebugName = Shape == EGeometryShape::Grid ? FName("DebugGrid") : Shape == EGeometryShape::ShiftedGrid ? FName("DebugShiftedGrid") : FName("DebugTriangle");
		GeometryInitializer.IndexBuffer = bGrid ? Resources.GridIndexBuffer : Resources.TriangleIndexBuffer;
		GeometryInitializer.IndexBufferStride = sizeof(uint16);
		GeometryInitializer.GeometryType = RTGT_Triangles;
		GeometryInitializer.bFastBuild = false;
		GeometryInitializer.bAllowUpdate = bAllowUpdate;

		FRayTracingGeometrySegment Segment;
		Segment.VertexBuffer = Shape == EGeometryShape::Grid ? Resources.GridVertexBuffer : Shape == EGeometryShape::ShiftedGrid ? Resources.ShiftedGridVertexBuffer : Resources.TriangleVertexBuffer;
		Segment.NumPrimitives = bGrid ? Resources.NumGridTriangles : 1;
		Segment.MaxVertices = bGrid ? Resources.NumGridVertices : 3;
		GeometryInitializer.Segments.Add(Segment);
		GeometryInitializer.TotalPrimitiveCount = Segment.NumPrimitives;

		return GeometryInitializer;
	}

	static void BuildGeometry(FRHICommandListImmediate& RHICmdList, FRHIRayTracingGeometry* Geometry, EAccelerationStructureBuildMode BuildMode)
	{
		FRayTracingGeometryBuildParams GeometryBuildParams;
		GeometryBuildParams.Geometry = Geometry;
		GeometryBuildParams.BuildMode = BuildMode;

		const FRayTracingAccelerationStructureSize SizeInfo = Geometry->GetSizeInfo();
		const uint64 GeometryScratchSize = BuildMode == EAccelerationStructureBuildMode::Update ? SizeInfo.UpdateScratchSize : SizeInfo.BuildScratchSize;
		::RayTracing::BuildAccelerationStructures(RHICmdList, MakeConstArrayView(&GeometryBuildParams, 1), MakeConstArrayView(&GeometryScratchSize, 1));

		// #yuriy_todo: explicit transitions and state validation for BLAS
		// RHICmdList.Transition(FRHITransitionInfo(Geometry, ERHIAccess::BVHWrite, ERHIAccess::BVHRead));
	}

	static FRayTracingGeometryRHIRef CreateAndBuildGeometry(FRHICommandListImmediate& RHICmdList, const FResources& Resources, EGeometryShape Shape, bool bAllowUpdate = false)
	{
		FRayTracingGeometryRHIRef Geometry = RHICmdList.CreateRayTracingGeometry(CreateGeometryInitializer(Resources, Shape, bAllowUpdate));

		BuildGeometry(RHICmdList, Geometry, EAccelerationStructureBuildMode::Build);

		return Geometry;
	}

	using FExpectedRayHits = TStaticArray<bool, NumRays>;

	static FExpectedRayHits GetExpectedRayHits(EGeometryShape Shape)
	{
		FExpectedRayHits bExpectedHits;

		const bool bShifted = Shape == EGeometryShape::ShiftedGrid;
		bExpectedHits[0] = !bShifted;
		bExpectedHits[1] = false;
		bExpectedHits[2] = !bShifted;
		bExpectedHits[3] = bShifted;

		return bExpectedHits;
	}

	// Builds a TLAS with a single instance of Geometry, traces the test rays and validates the results.
	// Shape selects the expected hits, it doesn't need to be the shape Geometry was created with (eg: after an update with different vertices).
	// Primitive index and barycentrics are only meaningful for the single triangle shape.
	static bool TraceAndValidate(FRHICommandListImmediate& RHICmdList, const FResources& Resources, FRHIRayTracingGeometry* Geometry, EGeometryShape Shape, TArray<FString>& OutErrors)
	{
		FBufferRHIRef OcclusionResultBuffer;
		FUnorderedAccessViewRHIRef OcclusionResultBufferView;

		{
			const FRHIBufferCreateDesc CreateDesc =
				FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("OcclusionResultBuffer"), NumRays)
				.AddUsage(EBufferUsageFlags::Static | EBufferUsageFlags::UnorderedAccess)
				.SetInitialState(ERHIAccess::UAVMask);

			OcclusionResultBuffer = RHICmdList.CreateBuffer(CreateDesc);
			OcclusionResultBufferView = RHICmdList.CreateUnorderedAccessView(OcclusionResultBuffer,
				FRHIViewDesc::CreateBufferUAV()
				.SetType(FRHIViewDesc::EBufferType::Structured)
				.SetStride(sizeof(uint32))
				.SetNumElements(NumRays)
			);
		}

		FBufferRHIRef IntersectionResultBuffer;
		FUnorderedAccessViewRHIRef IntersectionResultBufferView;

		{
			const FRHIBufferCreateDesc CreateDesc =
				FRHIBufferCreateDesc::CreateStructured<FBasicRayTracingIntersectionResult>(TEXT("IntersectionResultBuffer"), NumRays)
				.AddUsage(EBufferUsageFlags::Static | EBufferUsageFlags::UnorderedAccess)
				.SetInitialState(ERHIAccess::UAVMask);

			IntersectionResultBuffer = RHICmdList.CreateBuffer(CreateDesc);
			IntersectionResultBufferView = RHICmdList.CreateUnorderedAccessView(IntersectionResultBuffer,
				FRHIViewDesc::CreateBufferUAV()
				.SetType(FRHIViewDesc::EBufferType::Structured)
				.SetStride(sizeof(FBasicRayTracingIntersectionResult))
				.SetNumElements(NumRays)
			);
		}

		static constexpr uint32 NumTransforms = 1;
		static constexpr uint32 NumInstances = 1;

		FRayTracingGeometryInstance Instances[NumInstances] = {};
		Instances[0].GeometryRHI = Geometry;
		Instances[0].NumTransforms = NumTransforms;
		Instances[0].Transforms = MakeArrayView(&FMatrix::Identity, 1);
		Instances[0].InstanceContributionToHitGroupIndex = 0;

		FRayTracingInstanceBufferBuilder RayTracingInstanceBufferBuilder;
		RayTracingInstanceBufferBuilder.Init(Instances, FVector::ZeroVector);

		FRayTracingSceneRHIRef RayTracingSceneRHI;
		{
			FRayTracingSceneInitializer Initializer;
			Initializer.DebugName = FName("FRayTracingScene");
			Initializer.MaxNumInstances = RayTracingInstanceBufferBuilder.GetMaxNumInstances();
			Initializer.BuildFlags = ERayTracingAccelerationStructureFlags::FastTrace;

			RayTracingSceneRHI = RHICreateRayTracingScene(MoveTemp(Initializer));
		}

		const FRayTracingSceneInitializer& SceneInitializer = RayTracingSceneRHI->GetInitializer();

		FRayTracingAccelerationStructureSize SceneSizeInfo = RHICalcRayTracingSceneSize(SceneInitializer);

		const FRHIBufferCreateDesc SceneBufferCreateDesc =
			FRHIBufferCreateDesc::Create(TEXT("RayTracingTestBedSceneBuffer"), uint32(SceneSizeInfo.ResultSize), 0, EBufferUsageFlags::AccelerationStructure)
			.SetInitialState(ERHIAccess::BVHWrite);
		FBufferRHIRef SceneBuffer = RHICmdList.CreateBuffer(SceneBufferCreateDesc);

		const FRHIBufferCreateDesc ScratchBufferCreateDesc =
			FRHIBufferCreateDesc::Create(TEXT("RayTracingTestBedScratchBuffer"), uint32(SceneSizeInfo.BuildScratchSize), GRHIRayTracingScratchBufferAlignment, EBufferUsageFlags::UnorderedAccess)
			.SetInitialState(ERHIAccess::UAVCompute);
		FBufferRHIRef ScratchBuffer = RHICmdList.CreateBuffer(ScratchBufferCreateDesc);

		{
			FRDGBuilder GraphBuilder(RHICmdList);

			FRDGBufferRef InstanceBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(GRHIGlobals.RayTracing.InstanceDescriptorSize, SceneInitializer.MaxNumInstances), TEXT("RayTracingTestBedInstanceBuffer"));

			FRDGBufferRef HitGroupContributionsBuffer = nullptr;

			if (GRHIGlobals.RayTracing.RequiresSeparateHitGroupContributionsBuffer)
			{
				HitGroupContributionsBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, SceneInitializer.MaxNumInstances), TEXT("RayTracingTestBedHitGroupBuffer"));
			}

			RayTracingInstanceBufferBuilder.FillRayTracingInstanceUploadBuffer(GraphBuilder);
			RayTracingInstanceBufferBuilder.FillAccelerationStructureAddressesBuffer(GraphBuilder);

			FRayTracingInstanceBufferBuildParams InstanceBufferBuildParams;
			InstanceBufferBuildParams.InstancesUAV = GraphBuilder.CreateUAV(InstanceBuffer);
			InstanceBufferBuildParams.HitGroupContributionsUAV = HitGroupContributionsBuffer ? GraphBuilder.CreateUAV(HitGroupContributionsBuffer) : nullptr;
			InstanceBufferBuildParams.MaxNumInstances = SceneInitializer.MaxNumInstances;

			RayTracingInstanceBufferBuilder.BuildRayTracingInstanceBuffer(GraphBuilder, InstanceBufferBuildParams);

			FRayTracingTestbedBuildTLASPassParams* BuildTLASPassParams = GraphBuilder.AllocParameters<FRayTracingTestbedBuildTLASPassParams>();
			BuildTLASPassParams->InstanceBuffer = InstanceBuffer;
			BuildTLASPassParams->HitGroupContributionsBuffer = HitGroupContributionsBuffer;

			GraphBuilder.AddPass(
				RDG_EVENT_NAME("RayTracingTestbed::BuildScene"),
				BuildTLASPassParams,
				ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
				[
					RayTracingSceneRHI,
					SceneBuffer,
					ScratchBuffer,
					InstanceBuffer,
					HitGroupContributionsBuffer,
					bRequiresSeparateHitGroupContributionsBuffer = GRHIGlobals.RayTracing.RequiresSeparateHitGroupContributionsBuffer,
					&RayTracingInstanceBufferBuilder](FRHICommandList& RHICmdList)
				{
					FRayTracingSceneBuildParams BuildParams;
					BuildParams.Scene = RayTracingSceneRHI;
					BuildParams.ScratchBuffer = ScratchBuffer;
					BuildParams.ScratchBufferOffset = 0;
					BuildParams.InstanceBuffer = InstanceBuffer->GetRHI();
					BuildParams.InstanceBufferOffset = 0;

					if (bRequiresSeparateHitGroupContributionsBuffer)
					{
						BuildParams.HitGroupContributionsBuffer = HitGroupContributionsBuffer->GetRHI();
						BuildParams.HitGroupContributionsBufferOffset = 0;
					}

					BuildParams.ReferencedGeometries = RayTracingInstanceBufferBuilder.GetReferencedGeometries();
					BuildParams.NumInstances = RayTracingInstanceBufferBuilder.GetMaxNumInstances();

					RHICmdList.BindAccelerationStructureMemory(RayTracingSceneRHI, SceneBuffer, 0);
					RHICmdList.BuildAccelerationStructure(BuildParams);
				});

			GraphBuilder.Execute();
		}

		RHICmdList.Transition(FRHITransitionInfo(RayTracingSceneRHI.GetReference(), ERHIAccess::BVHWrite, ERHIAccess::BVHRead));

		FShaderResourceViewInitializer RayTracingSceneViewInitializer(SceneBuffer, RayTracingSceneRHI, 0);
		FShaderResourceViewRHIRef RayTracingSceneView = RHICmdList.CreateShaderResourceView(RayTracingSceneViewInitializer);

		DispatchBasicOcclusionRays(RHICmdList, RayTracingSceneView, Geometry, Resources.RayBufferView, OcclusionResultBufferView, NumRays);
		DispatchBasicIntersectionRays(RHICmdList, RayTracingSceneView, Geometry, Resources.RayBufferView, IntersectionResultBufferView, NumRays);

		RHICmdList.SubmitAndBlockUntilGPUIdle();

		const FString GeometryName = Geometry->GetInitializer().DebugName.ToString();
		const int32 NumErrorsBefore = OutErrors.Num();

		auto ExpectTrue = [&OutErrors, &GeometryName](bool bCondition, const TCHAR* Description)
		{
			if (!bCondition)
			{
				OutErrors.Add(FString::Printf(TEXT("%s: %s"), *GeometryName, Description));
			}
		};

		const FExpectedRayHits bExpectedHits = GetExpectedRayHits(Shape);

		// Read back and validate occlusion trace results
		{
			const uint32* MappedResults = (const uint32*)RHICmdList.LockBuffer(OcclusionResultBuffer, 0, sizeof(uint32) * NumRays, RLM_ReadOnly);
			check(MappedResults);

			for (uint32 RayIndex = 0; RayIndex < NumRays; ++RayIndex)
			{
				const bool bHit = MappedResults[RayIndex] != 0;
				ExpectTrue(bHit == bExpectedHits[RayIndex], *FString::Printf(TEXT("occlusion ray %u is expected to %s"), RayIndex, bExpectedHits[RayIndex] ? TEXT("hit") : TEXT("miss")));
			}

			RHICmdList.UnlockBuffer(OcclusionResultBuffer);
		}

		// Read back and validate intersection trace results
		{
			const FBasicRayTracingIntersectionResult* MappedResults = (const FBasicRayTracingIntersectionResult*)RHICmdList.LockBuffer(IntersectionResultBuffer, 0, sizeof(FBasicRayTracingIntersectionResult) * NumRays, RLM_ReadOnly);
			check(MappedResults);

			for (uint32 RayIndex = 0; RayIndex < NumRays; ++RayIndex)
			{
				const bool bHit = MappedResults[RayIndex].HitT >= 0;
				ExpectTrue(bHit == bExpectedHits[RayIndex], *FString::Printf(TEXT("intersection ray %u is expected to %s"), RayIndex, bExpectedHits[RayIndex] ? TEXT("hit") : TEXT("miss")));

				if (bHit && bExpectedHits[RayIndex])
				{
					ExpectTrue(MappedResults[RayIndex].InstanceIndex == 0, *FString::Printf(TEXT("intersection ray %u is expected to hit instance 0"), RayIndex));
				}
			}

			if (Shape == EGeometryShape::Triangle)
			{
				// expect hit primitive 0, barycentrics {0.5, 0.125}
				ExpectTrue(MappedResults[0].PrimitiveIndex == 0, TEXT("intersection ray 0 is expected to hit primitive 0"));
				ExpectTrue(FMath::IsNearlyEqual(MappedResults[0].Barycentrics[0], 0.5f) && FMath::IsNearlyEqual(MappedResults[0].Barycentrics[1], 0.125f),
					TEXT("intersection ray 0 is expected to hit at barycentrics {0.5, 0.125}"));
			}

			RHICmdList.UnlockBuffer(IntersectionResultBuffer);
		}

		return OutErrors.Num() == NumErrorsBefore;
	}

	static void CloneGeometry(FRHICommandListImmediate& RHICmdList, FRHIRayTracingGeometry* Dst, FRHIRayTracingGeometry* Src)
	{
		FRHIRayTracingAccelerationStructureCopyParams CopyParams;
		CopyParams.Dst = Dst;
		CopyParams.Src = Src;
		CopyParams.Mode = ERHIRayTracingAccelerationStructureCopyMode::Clone;
		RHICmdList.CopyAccelerationStructures(MakeConstArrayView(&CopyParams, 1));
	}

	static bool RunBasicRayTracing_RenderThread(TArray<FString>& OutErrors)
	{
		check(IsInRenderingThread());

		FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();

		const FResources Resources = CreateResources(RHICmdList);
		FRayTracingGeometryRHIRef Geometry = CreateAndBuildGeometry(RHICmdList, Resources, EGeometryShape::Triangle);

		return TraceAndValidate(RHICmdList, Resources, Geometry, EGeometryShape::Triangle, OutErrors);
	}

	static bool RunCopyAccelerationStructureClone_RenderThread(TArray<FString>& OutErrors)
	{
		check(IsInRenderingThread());

		FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();

		const FResources Resources = CreateResources(RHICmdList);
		FRayTracingGeometryRHIRef Source = CreateAndBuildGeometry(RHICmdList, Resources, EGeometryShape::Triangle);

		FRayTracingGeometryInitializer CloneInitializer = CreateGeometryInitializer(Resources, EGeometryShape::Triangle);
		CloneInitializer.DebugName = FName("DebugTriangleClone");
		FRayTracingGeometryRHIRef Clone = RHICmdList.CreateRayTracingGeometry(CloneInitializer);

		CloneGeometry(RHICmdList, Clone, Source);

		// Release the source so that tracing the clone can't succeed by reading its memory.
		Source.SafeRelease();
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThreadFlushResources);

		return TraceAndValidate(RHICmdList, Resources, Clone, EGeometryShape::Triangle, OutErrors);
	}

	// Clones a built grid into a geometry that has the shifted grid vertices, then updates the clone with them: the update must not affect the source.
	static bool RunCopyAccelerationStructureCloneAndUpdate_RenderThread(TArray<FString>& OutErrors)
	{
		check(IsInRenderingThread());

		FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();

		const FResources Resources = CreateResources(RHICmdList);

		constexpr bool bAllowUpdate = true;
		FRayTracingGeometryRHIRef Source = CreateAndBuildGeometry(RHICmdList, Resources, EGeometryShape::Grid, bAllowUpdate);
		FRayTracingGeometryRHIRef Clone = RHICmdList.CreateRayTracingGeometry(CreateGeometryInitializer(Resources, EGeometryShape::ShiftedGrid, bAllowUpdate));

		CloneGeometry(RHICmdList, Clone, Source);

		bool bPassed = true;

		// Before the update the clone still has the source vertices
		if (!TraceAndValidate(RHICmdList, Resources, Clone, EGeometryShape::Grid, OutErrors))
		{
			OutErrors.Add(TEXT("Tracing the clone failed before the update."));
			bPassed = false;
		}

		BuildGeometry(RHICmdList, Clone, EAccelerationStructureBuildMode::Update);

		if (!TraceAndValidate(RHICmdList, Resources, Clone, EGeometryShape::ShiftedGrid, OutErrors))
		{
			OutErrors.Add(TEXT("Tracing the clone failed after updating it with the shifted vertices."));
			bPassed = false;
		}

		if (!TraceAndValidate(RHICmdList, Resources, Source, EGeometryShape::Grid, OutErrors))
		{
			OutErrors.Add(TEXT("Tracing the source failed after updating the clone."));
			bPassed = false;
		}

		return bPassed;
	}

	// Runs TestFunction on the render thread and reports its errors and info messages on the calling thread.
	static bool RunOnRenderThread(FAutomationTestBase& Test, TFunction<bool(TArray<FString>& OutErrors, TArray<FString>& OutInfo)> TestFunction)
	{
		bool bTestPassed = false;
		TArray<FString> Errors;
		TArray<FString> Info;

		FlushRenderingCommands();

		ENQUEUE_RENDER_COMMAND(FRayTracingTestbed)(
			[&](FRHICommandListImmediate& RHICmdList)
			{
				bTestPassed = TestFunction(Errors, Info);
			});

		FlushRenderingCommands();

		for (const FString& Message : Info)
		{
			Test.AddInfo(Message);
		}

		for (const FString& Error : Errors)
		{
			Test.AddError(Error);
		}

		return bTestPassed && Errors.IsEmpty();
	}
} // namespace UE::RayTracingTestbed

// Dummy shader to test shader compilation and reflection.
class FTestRaygenShader : public FGlobalShader
{
	DECLARE_SHADER_TYPE(FTestRaygenShader, Global);

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
	}

public:

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileRayTracingShadersForProject(Parameters.Platform) && !IsMetalPlatform(Parameters.Platform);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::Minimal;
	}

	FTestRaygenShader() {}
	//virtual ~FTestRaygenShader() {}

	/** Initialization constructor. */
	FTestRaygenShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{
		TLAS.Bind(Initializer.ParameterMap, TEXT("TLAS"));
		Rays.Bind(Initializer.ParameterMap, TEXT("Rays"));
		Output.Bind(Initializer.ParameterMap, TEXT("Output"));
	}

	/*bool Serialize(FArchive& Ar)
	{
		bool bShaderHasOutdatedParameters = FGlobalShader::Serialize(Ar);
		Ar << TLAS;
		Ar << Rays;
		Ar << Output;
		return bShaderHasOutdatedParameters;
	}*/

	LAYOUT_FIELD(FShaderResourceParameter, TLAS)   // SRV RaytracingAccelerationStructure
	LAYOUT_FIELD(FShaderResourceParameter, Rays)   // SRV StructuredBuffer<FBasicRayData>
	LAYOUT_FIELD(FShaderResourceParameter, Output) // UAV RWStructuredBuffer<uint>
};

IMPLEMENT_RT_PAYLOAD_TYPE(ERayTracingPayloadType::Minimal, 4);
IMPLEMENT_GLOBAL_SHADER(FTestRaygenShader, "/Engine/Private/RayTracing/RayTracingTest.usf", "TestMainRGS", SF_RayGen);

// HINT: Execute this test via console command in editor: Automation RunTest System.Renderer.RayTracing.BasicRayTracing
bool FRayTracingTestbed::RunTest(const FString& Parameters)
{
	// The ray tracing testbed currently requires full ray tracing pipeline support.
	if (!GRHISupportsRayTracing || !CanUseRayTracingShaders(GMaxRHIShaderPlatform))
	{
		// Return true so the test passes in DX11, until the testing framework allows to skip tests depending on defined preconditions
		return true;
	}

	return UE::RayTracingTestbed::RunOnRenderThread(*this, [](TArray<FString>& OutErrors, TArray<FString>& OutInfo)
		{
			return UE::RayTracingTestbed::RunBasicRayTracing_RenderThread(OutErrors);
		});
}

// HINT: Automation RunTest System.Renderer.RayTracing.CopyAccelerationStructure
bool FRayTracingCopyAccelerationStructureCloneTest::RunTest(const FString& Parameters)
{
	return UE::RayTracingTestbed::RunOnRenderThread(*this, [](TArray<FString>& OutErrors, TArray<FString>& OutInfo)
		{
			return UE::RayTracingTestbed::RunCopyAccelerationStructureClone_RenderThread(OutErrors);
		});
}

bool FRayTracingCopyAccelerationStructureCloneAndUpdateTest::RunTest(const FString& Parameters)
{
	return UE::RayTracingTestbed::RunOnRenderThread(*this, [](TArray<FString>& OutErrors, TArray<FString>& OutInfo)
		{
			return UE::RayTracingTestbed::RunCopyAccelerationStructureCloneAndUpdate_RenderThread(OutErrors);
		});
}


#else // RHI_RAYTRACING

bool FRayTracingTestbed::RunTest(const FString& Parameters)
{
	// Nothing to do when ray tracing is disabled
	return true;
}

bool FRayTracingCopyAccelerationStructureCloneTest::RunTest(const FString& Parameters)
{
	return true;
}

bool FRayTracingCopyAccelerationStructureCloneAndUpdateTest::RunTest(const FString& Parameters)
{
	return true;
}

#endif // RHI_RAYTRACING

#endif //WITH_DEV_AUTOMATION_TESTS
