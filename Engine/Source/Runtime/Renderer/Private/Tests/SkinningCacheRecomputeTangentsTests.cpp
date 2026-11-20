// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "RHIGPUReadback.h"
#include "RHIResourceUtils.h"
#include "Skinning/SkinningCacheAdjacencyRegistry.h"
#include "Skinning/SkinningCacheRecomputeTangents.h"
#include "SkinningCacheDefinitions.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRecomputeTangentsSectionTest,
	"System.Renderer.SkinningCache.RecomputeTangents.Sections",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRecomputeTangentsSectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache::RecomputeTangents;

	const FSection Flagged = { .NumTriangles = 4, .bIsFlagged = true };
	const FSection Unflagged = { .NumTriangles = 4, .bIsFlagged = false };
	const FSection Empty = { .NumTriangles = 0, .bIsFlagged = true };

	TestFalse(TEXT("Mode 0 recomputes no section"), IsSectionRecomputed(EMode::Off, Flagged));
	TestTrue(TEXT("Mode 1 recomputes unflagged sections"), IsSectionRecomputed(EMode::AllSections, Unflagged));
	TestTrue(TEXT("Mode 2 recomputes flagged sections"), IsSectionRecomputed(EMode::FlaggedSections, Flagged));
	TestFalse(TEXT("Mode 2 skips unflagged sections"), IsSectionRecomputed(EMode::FlaggedSections, Unflagged));
	TestFalse(TEXT("Sections without triangles never recompute"), IsSectionRecomputed(EMode::AllSections, Empty));
	return true;
}

namespace UE::SkinningCacheRecomputeTangentsTests
{
	constexpr uint32 NumPoleMeshVertices = 80;
	constexpr uint32 NumPoleTriangles = 70;
	constexpr uint32 NumStripVertices = 2500;

	TArray<uint32> MakeIndices()
	{
		TArray<uint32> Indices;
		for (uint32 Triangle = 0; Triangle < NumPoleTriangles; ++Triangle)
		{
			Indices.Append({ 0u, Triangle + 1, Triangle + 2 });
		}

		Indices.Append({ 76u, 76u, 77u });
		Indices.Append({ 78u, 200u, 79u });
		Indices.Append({ 74u, 75u, 74u });
		return Indices;
	}

	TArray<uint32> MakeStripIndices(uint32 NumVertices)
	{
		TArray<uint32> Indices;
		for (uint32 Triangle = 0; Triangle + 2 < NumVertices; ++Triangle)
		{
			Indices.Append({ Triangle, Triangle + 1, Triangle + 2 });
		}

		return Indices;
	}

	TArray<uint32> BuildAdjacency(TConstArrayView<uint32> Indices, uint32 NumVertices)
	{
		const uint32 NumTriangles = uint32(Indices.Num()) / 3;

		TArray<TArray<uint32>> Lists;
		Lists.SetNum(NumVertices);
		for (uint32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			const TConstArrayView<uint32> Corners = Indices.Slice(Triangle * 3, 3);
			const bool bIsInRange = (Corners[0] < NumVertices) && (Corners[1] < NumVertices) && (Corners[2] < NumVertices);
			if (!bIsInRange)
			{
				continue;
			}

			for (const uint32 Vertex : Corners)
			{
				Lists[Vertex].AddUnique(Triangle);
			}
		}

		TArray<uint32> Adjacency;
		Adjacency.SetNumZeroed(UE::HLSL::GetSkinningCacheNumAdjacencyWords(NumVertices, NumTriangles));

		uint32 Offset = 0;
		for (uint32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			Adjacency[Vertex] = Offset;
			for (uint32 Triangle : Lists[Vertex])
			{
				Adjacency[NumVertices + 1 + Offset] = Triangle;
				++Offset;
			}
		}

		Adjacency[NumVertices] = Offset;
		return Adjacency;
	}

	template <typename IndexType>
	TArray<uint32> BuildAdjacencyOnGPU(TConstArrayView<uint32> Indices, uint32 NumVertices, EPixelFormat IndexFormat)
	{
		const uint32 NumTriangles = uint32(Indices.Num()) / 3;
		const uint32 NumWords = UE::HLSL::GetSkinningCacheNumAdjacencyWords(NumVertices, NumTriangles);

		TArray<IndexType> TypedIndices;
		for (uint32 Index : Indices)
		{
			TypedIndices.Add(IndexType(Index));
		}

		TArray<uint32> Result;
		ENQUEUE_RENDER_COMMAND(SkinningCacheRecomputeTangentsAdjacencyTest)([&Result, &TypedIndices, IndexFormat, NumVertices, NumTriangles, NumWords](FRHICommandListImmediate& RHICmdList)
		{
			FBufferRHIRef IndexBuffer = UE::RHIResourceUtils::CreateIndexBufferFromArray(
				RHICmdList,
				TEXT("SkinningCacheRecomputeTangentsTests.Indices"),
				EBufferUsageFlags::ShaderResource,
				MakeConstArrayView(TypedIndices));
			FShaderResourceViewRHIRef IndexView = RHICmdList.CreateShaderResourceView(
				IndexBuffer,
				FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(IndexFormat));
			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGBufferRef AdjacencyBuffer = UE::SkinningCache::RecomputeTangents::AddBuildAdjacencyPasses(GraphBuilder, IndexView, NumVertices, NumTriangles);

			FRHIGPUBufferReadback Readback(TEXT("SkinningCacheRecomputeTangentsTests.AdjacencyReadback"));
			AddEnqueueCopyPass(GraphBuilder, &Readback, AdjacencyBuffer, NumWords * sizeof(uint32));
			GraphBuilder.Execute();

			RHICmdList.SubmitAndBlockUntilGPUIdle();

			const uint32* Data = static_cast<const uint32*>(Readback.Lock(NumWords * sizeof(uint32)));
			Result.Append(Data, NumWords);
			Readback.Unlock();
		});
		FlushRenderingCommands();

		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRecomputeTangentsAdjacencyTest,
	"System.Renderer.SkinningCache.RecomputeTangents.Adjacency",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRecomputeTangentsAdjacencyTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheRecomputeTangentsTests;

	if (GUsingNullRHI || !UE::SkinningCache::IsRecomputeTangentsAvailable(GMaxRHIShaderPlatform))
	{
		AddInfo(TEXT("Needs an RHI that executes GPU work and a platform that recomputes skinning cache tangents."));
		return true;
	}

	const TArray<uint32> Indices = MakeIndices();
	const TArray<uint32> Expected = BuildAdjacency(Indices, NumPoleMeshVertices);

	TestEqual(TEXT("The pole vertex lists more than 64 triangles"), Expected[1] - Expected[0], NumPoleTriangles);
	TestEqual(TEXT("A degenerate triangle is listed once for its repeated vertex"), Expected[77] - Expected[76], 1u);
	TestEqual(TEXT("A vertex without triangles has an empty list"), Expected[73] - Expected[72], 0u);
	TestEqual(TEXT("A triangle with an out-of-range index is listed by none of its vertices"), Expected[80] - Expected[79], 0u);

	const TArray<uint32> Adjacency16 = BuildAdjacencyOnGPU<uint16>(Indices, NumPoleMeshVertices, PF_R16_UINT);
	const TArray<uint32> Adjacency32 = BuildAdjacencyOnGPU<uint32>(Indices, NumPoleMeshVertices, PF_R32_UINT);

	TestTrue(TEXT("16-bit indices build the CPU adjacency (offsets and sorted lists)"), Adjacency16 == Expected);
	TestTrue(TEXT("32-bit indices build the CPU adjacency (offsets and sorted lists)"), Adjacency32 == Expected);

	const TArray<uint32> StripIndices = MakeStripIndices(NumStripVertices);
	const TArray<uint32> StripAdjacency = BuildAdjacencyOnGPU<uint32>(StripIndices, NumStripVertices, PF_R32_UINT);
	TestTrue(TEXT("A vertex count above the scan group size and not a multiple of it builds the CPU adjacency"), StripAdjacency == BuildAdjacency(StripIndices, NumStripVertices));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRecomputeTangentsResidencyTest,
	"System.Renderer.SkinningCache.RecomputeTangents.Residency",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRecomputeTangentsResidencyTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache::RecomputeTangents;

	const FLODBits RecomputedLODs = 0b1011;
	const bool bHasPrimitives = true;
	const bool bHasNoPrimitives = false;

	const FLODBits Registered = GetNeededLODs(2, RecomputedLODs, bHasPrimitives);
	const FLODChanges Register = DiffLODs(0, Registered);
	TestEqual(TEXT("Register builds the resident recomputed LODs"), Register.Build, FLODBits(0b1000));
	TestEqual(TEXT("Register releases nothing"), Register.Release, FLODBits(0));

	const FLODBits StreamedIn = GetNeededLODs(0, RecomputedLODs, bHasPrimitives);
	const FLODChanges StreamIn = DiffLODs(Registered, StreamedIn);
	TestEqual(TEXT("Stream in builds only the new recomputed LODs"), StreamIn.Build, FLODBits(0b0011));
	TestEqual(TEXT("Stream in releases nothing"), StreamIn.Release, FLODBits(0));

	const FLODChanges StreamOut = DiffLODs(StreamedIn, GetNeededLODs(1, RecomputedLODs, bHasPrimitives));
	TestEqual(TEXT("Stream out builds nothing"), StreamOut.Build, FLODBits(0));
	TestEqual(TEXT("Stream out releases the streamed out LODs"), StreamOut.Release, FLODBits(0b0001));

	const FLODChanges Both = DiffLODs(0b0110, GetNeededLODs(1, 0b1010, bHasPrimitives));
	TestEqual(TEXT("A residency and config change builds the missing LODs"), Both.Build, FLODBits(0b1000));
	TestEqual(TEXT("A residency and config change releases the unneeded LODs"), Both.Release, FLODBits(0b0100));

	const FLODChanges ConfigOff = DiffLODs(StreamedIn, GetNeededLODs(0, 0, bHasPrimitives));
	TestEqual(TEXT("Mode 0 releases every adjacency"), ConfigOff.Release, StreamedIn);

	const FLODChanges LastRemoved = DiffLODs(StreamedIn, GetNeededLODs(0, RecomputedLODs, bHasNoPrimitives));
	TestEqual(TEXT("Removing the last primitive builds nothing"), LastRemoved.Build, FLODBits(0));
	TestEqual(TEXT("Removing the last primitive releases every adjacency"), LastRemoved.Release, StreamedIn);

	const FLODChanges Unchanged = DiffLODs(StreamedIn, StreamedIn);
	TestTrue(TEXT("An unchanged residency changes nothing"), Unchanged.Build == 0 && Unchanged.Release == 0);
	return true;
}

#endif
