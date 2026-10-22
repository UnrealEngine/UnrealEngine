// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "InstanceLODOverrideDefinitions.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "SkinnedGeometryShaderParameters.h"
#include "Skinning/SkinnedGeometryReadback.h"
#include "SkinningCacheDefinitions.h"

namespace UE::SkinnedGeometryTests
{
	constexpr uint32 NumVertices = 4;
	constexpr uint32 NumReadFloatsPerVertex = UE::SkinnedGeometry::NumReadFloatsPerVertex;
	constexpr uint32 EntryOffset = 8;
	constexpr uint32 LODIndex = 2;
	constexpr uint32 NoEntry = SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;

	uint32 MakeState(uint32 StateLOD, uint32 Offset, bool bIsCurrentPoseHalfOne)
	{
		const uint32 HalfBit = bIsCurrentPoseHalfOne ? SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF : 0u;
		return (StateLOD << INSTANCE_LOD_OVERRIDE_LOD_SHIFT) | HalfBit | Offset;
	}

	uint32 PackTangent(int8 X, int8 Y, int8 Z, int8 W)
	{
		return uint32(uint8(X)) | (uint32(uint8(Y)) << 8) | (uint32(uint8(Z)) << 16) | (uint32(uint8(W)) << 24);
	}

	FVector3f GetPosition(uint32 Half, uint32 Vertex)
	{
		return FVector3f(float(Half * 100 + Vertex), float(Vertex) + 0.5f, -float(Half + 1));
	}

	struct FStates
	{
		TArray<uint32> Words;
		uint32 NumStateRanges = 0;
		uint32 FirstStateWord = 0;
	};

	// Primitive 0 is served at LOD 2 from pose half 1, primitive 1 has no entry, primitive 2 is at LOD 1, primitive 3 has no states.
	FStates MakeStates()
	{
		FStates States;
		States.NumStateRanges = 4;
		States.FirstStateWord = 2 * States.NumStateRanges;
		States.Words = { 0, 1, 1, 1, 2, 1, 0, 0 };

		const bool bIsCurrentPoseHalfOne = true;
		const bool bIsOtherPoseHalfOne = false;
		States.Words.Add(MakeState(LODIndex, EntryOffset, bIsCurrentPoseHalfOne));
		States.Words.Add(MakeState(LODIndex, NoEntry, bIsOtherPoseHalfOne));
		States.Words.Add(MakeState(1, EntryOffset, bIsOtherPoseHalfOne));
		return States;
	}

	TArray<uint32> MakeStorage(uint32 NumPoseBytes)
	{
		const bool bHasHighPrecisionTangents = false;
		const uint32 EntryAddress = EntryOffset * SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES;
		const uint32 TangentsOffset = UE::HLSL::GetSkinningCacheTangentsOffset(NumPoseBytes, bHasHighPrecisionTangents);

		TArray<uint32> Words;
		Words.SetNumZeroed((EntryAddress + 2 * NumPoseBytes) / sizeof(uint32));

		for (uint32 Half = 0; Half < 2; ++Half)
		{
			const uint32 PoseAddress = EntryAddress + Half * NumPoseBytes;
			for (uint32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				const FVector3f Position = GetPosition(Half, Vertex);
				FMemory::Memcpy(&Words[(PoseAddress + Vertex * SKINNING_CACHE_NUM_POSITION_BYTES) / sizeof(uint32)], &Position, sizeof(Position));

				const uint32 TangentWord = (PoseAddress + TangentsOffset + Vertex * SKINNING_CACHE_NUM_TANGENT_BYTES) / sizeof(uint32);
				Words[TangentWord] = PackTangent(127, 0, -127, 0);
				Words[TangentWord + 1] = PackTangent(0, 127, 0, 127);
			}
		}

		return Words;
	}

	TArray<float> ReadOnGPU(TFunction<FSkinnedGeometry(FRDGBuilder&)> MakeGeometry)
	{
		TArray<float> Result;
		ENQUEUE_RENDER_COMMAND(SkinnedGeometryTest)([&Result, &MakeGeometry](FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			const FSkinnedGeometry Geometry = MakeGeometry(GraphBuilder);

			const uint32 NumOutputBytes = NumVertices * NumReadFloatsPerVertex * sizeof(float);
			FRDGBufferRef Output = UE::SkinnedGeometry::AddReadPass(GraphBuilder, Geometry, NumVertices);

			FRHIGPUBufferReadback Readback(TEXT("SkinnedGeometryTests.Readback"));
			AddEnqueueCopyPass(GraphBuilder, &Readback, Output, NumOutputBytes);
			GraphBuilder.Execute();

			RHICmdList.SubmitAndBlockUntilGPUIdle();

			const float* Data = static_cast<const float*>(Readback.Lock(NumOutputBytes));
			Result.Append(Data, NumVertices * NumReadFloatsPerVertex);
			Readback.Unlock();
		});
		FlushRenderingCommands();

		return Result;
	}

	FSkinnedGeometry MakeCacheGeometry(FRDGBuilder& GraphBuilder, uint32 PrimitiveId)
	{
		const bool bHasHighPrecisionTangents = false;
		const uint32 NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(NumVertices, bHasHighPrecisionTangents);
		FStates States = MakeStates();

		FSkinnedGeometry Geometry;
		Geometry.Vertices = GraphBuilder.CreateSRV(CreateByteAddressBuffer(GraphBuilder, TEXT("SkinnedGeometryTests.Vertices"), MakeStorage(NumPoseBytes)));
		Geometry.States = GraphBuilder.CreateSRV(CreateByteAddressBuffer(GraphBuilder, TEXT("SkinnedGeometryTests.States"), MoveTemp(States.Words)));
		Geometry.PrimitiveId = PrimitiveId;
		Geometry.VertexFactoryFlags = UE::HLSL::PackSkinningCacheVertexFactoryFlags(NumPoseBytes, bHasHighPrecisionTangents);
		Geometry.NumStateRanges = States.NumStateRanges;
		Geometry.FirstStateWord = States.FirstStateWord;
		Geometry.LODIndex = LODIndex;
		Geometry.Source = FSkinnedGeometry::ESource::SkinningCache;
		return Geometry;
	}

	FRDGBufferRef CreatePositionBuffer(FRDGBuilder& GraphBuilder, const TCHAR* Name, uint32 Half)
	{
		TArray<float> Positions;
		for (uint32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			const FVector3f Position = GetPosition(Half, Vertex);
			Positions.Append({ Position.X, Position.Y, Position.Z });
		}

		return CreateVertexBuffer(GraphBuilder, Name, FRDGBufferDesc::CreateBufferDesc(sizeof(float), Positions.Num()), Positions.GetData(), Positions.Num() * sizeof(float));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinnedGeometryReadTest,
	"System.Renderer.SkinnedGeometry.Read",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinnedGeometryReadTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinnedGeometryTests;

	if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
	{
		AddInfo(TEXT("Needs an SM5 RHI that executes GPU work."));
		return true;
	}

	const float SkinningCacheSource = float(FSkinnedGeometry::ESource::SkinningCache);
	const float MeshDeformerSource = float(FSkinnedGeometry::ESource::MeshDeformer);
	const float NoSource = float(FSkinnedGeometry::ESource::None);

	{
		const TArray<float> Served = ReadOnGPU([](FRDGBuilder& GraphBuilder)
		{
			return MakeCacheGeometry(GraphBuilder, 0);
		});

		bool bMatches = true;
		for (uint32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			const float* Out = &Served[Vertex * NumReadFloatsPerVertex];
			bMatches &= Out[0] == SkinningCacheSource;
			bMatches &= FVector3f(Out[1], Out[2], Out[3]) == GetPosition(1, Vertex);
			bMatches &= FVector3f(Out[4], Out[5], Out[6]) == GetPosition(0, Vertex);
			bMatches &= FVector3f(Out[7], Out[8], Out[9]) == FVector3f(1.0f, 0.0f, -1.0f);
			bMatches &= FVector4f(Out[10], Out[11], Out[12], Out[13]) == FVector4f(0.0f, 1.0f, 0.0f, 1.0f);
		}

		TestTrue(TEXT("A served entry reads the current half's positions and tangents and the other half's previous positions"), bMatches);
	}

	const auto HasNoSource = [NoSource](const TArray<float>& Output)
	{
		for (uint32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			if (Output[Vertex * NumReadFloatsPerVertex] != NoSource)
			{
				return false;
			}
		}

		return true;
	};

	const TCHAR* const UnservedCases[] =
	{
		TEXT("A state without an entry (budget overflow) has no geometry"),
		TEXT("A state at another LOD has no geometry"),
		TEXT("A primitive without states has no geometry"),
		TEXT("A primitive past the state ranges has no geometry"),
	};

	for (uint32 Case = 0; Case < UE_ARRAY_COUNT(UnservedCases); ++Case)
	{
		const uint32 PrimitiveId = Case + 1;
		const TArray<float> Unserved = ReadOnGPU([PrimitiveId](FRDGBuilder& GraphBuilder)
		{
			return MakeCacheGeometry(GraphBuilder, PrimitiveId);
		});

		TestTrue(UnservedCases[Case], HasNoSource(Unserved));
	}

	{
		const TArray<float> NoGeometry = ReadOnGPU([](FRDGBuilder& GraphBuilder)
		{
			return FSkinnedGeometry();
		});

		TestTrue(TEXT("Empty geometry reads as no geometry"), HasNoSource(NoGeometry));
	}

	{
		const TArray<float> Deformed = ReadOnGPU([](FRDGBuilder& GraphBuilder)
		{
			FSkinnedGeometry Geometry;
			Geometry.Positions = GraphBuilder.CreateSRV(CreatePositionBuffer(GraphBuilder, TEXT("SkinnedGeometryTests.Positions"), 1), PF_R32_FLOAT);
			Geometry.PreviousPositions = GraphBuilder.CreateSRV(CreatePositionBuffer(GraphBuilder, TEXT("SkinnedGeometryTests.PreviousPositions"), 0), PF_R32_FLOAT);
			Geometry.LODIndex = LODIndex;
			Geometry.Source = FSkinnedGeometry::ESource::MeshDeformer;
			return Geometry;
		});

		bool bMatches = true;
		for (uint32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			const float* Out = &Deformed[Vertex * NumReadFloatsPerVertex];
			bMatches &= Out[0] == MeshDeformerSource;
			bMatches &= FVector3f(Out[1], Out[2], Out[3]) == GetPosition(1, Vertex);
			bMatches &= FVector3f(Out[4], Out[5], Out[6]) == GetPosition(0, Vertex);
			bMatches &= FVector4f(Out[10], Out[11], Out[12], Out[13]) == FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
		}

		TestTrue(TEXT("Mesh deformer geometry reads its position buffers, and no tangents when it writes none"), bMatches);
	}

	return true;
}

#endif
