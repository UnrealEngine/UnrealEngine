// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/MorphTarget.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StaticArray.h"
#include "HAL/UnrealMemory.h"
#include "Math/Matrix.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "Misc/AutomationTest.h"
#include "Rendering/MorphTargetVertexCodec.h"
#include "Rendering/MorphTargetVertexInfoBuffers.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/LargeMemoryReader.h"
#include "Serialization/LargeMemoryWriter.h"
#include "SkeletalRenderGPUSkin.h"
#include "SkinnedMeshCPUSkinning.h"

#if WITH_EDITOR
#include "Animation/Skeleton.h"
#include "BoneWeights.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MeshDescription.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "ScopedTransactionProvider.h"
#include "SkeletalMeshAttributes.h"
#include "SkinnedAssetCompiler.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#endif

extern int32 GSkinCacheRecomputeTangents;

namespace UE::MorphTarget::Tests
{
	/** Decodes a single morph target's deltas directly from a GPU-packed FMorphTargetVertexInfoBuffers payload. */
	static void DecodeFromGpuMorphBuffer(
		const FMorphTargetVertexInfoBuffers& Buffers,
		uint32 MorphIndex,
		TArray<FMorphTargetDelta>& OutDeltas)
	{
		using namespace UE::MorphTargetVertexCodec;

		OutDeltas.Reset();
		const uint32 NumBatches = Buffers.GetNumBatches(MorphIndex);
		if (NumBatches == 0)
		{
			return;
		}

		const uint32 BatchStartOffset = Buffers.GetBatchStartOffset(MorphIndex);
		const uint32* MorphData = Buffers.GetData();
		const uint64 MorphDataNumDwords = Buffers.GetMorphDataSizeInBytes() / sizeof(uint32);
		const float PositionPrecision = Buffers.GetPositionPrecision();
		const float TangentZPrecision = Buffers.GetTangentZPrecision();

		TArray<FQuantizedDelta, TInlineAllocator<BatchSize>> QuantizedBatch;
		for (uint32 LocalBatchIndex = 0; LocalBatchIndex < NumBatches; ++LocalBatchIndex)
		{
			const uint32 GlobalBatchIndex = BatchStartOffset + LocalBatchIndex;
			const uint32 HeaderDwordOffset = GlobalBatchIndex * NumBatchHeaderDwords;
			check(HeaderDwordOffset + NumBatchHeaderDwords <= MorphDataNumDwords);

			FDeltaBatchHeader BatchHeader;
			ReadHeader(BatchHeader, TConstArrayView<uint32>(MorphData + HeaderDwordOffset, NumBatchHeaderDwords));

			check((BatchHeader.DataOffset % sizeof(uint32)) == 0);
			const uint32 PayloadDwordOffset = BatchHeader.DataOffset / sizeof(uint32);
			const uint32 PayloadNumDwords = CalculateBatchDwords(BatchHeader);
			check(PayloadDwordOffset + PayloadNumDwords <= MorphDataNumDwords);

			QuantizedBatch.SetNumUninitialized(static_cast<int32>(BatchHeader.NumElements), EAllowShrinking::No);
			ReadQuantizedDeltas(
				QuantizedBatch,
				BatchHeader,
				TConstArrayView<uint32>(MorphData + PayloadDwordOffset, PayloadNumDwords));

			for (uint32 ElementIndex = 0; ElementIndex < BatchHeader.NumElements; ++ElementIndex)
			{
				FMorphTargetDelta& Decoded = OutDeltas.AddDefaulted_GetRef();
				DequantizeDelta(Decoded, BatchHeader.bTangents, QuantizedBatch[ElementIndex], PositionPrecision, TangentZPrecision);
			}
		}
	}

#if WITH_EDITOR
	/** Creates a deterministic 2-LOD, 2-section transient USkeletalMesh with authored morph target attributes. */
	static USkeletalMesh* MakeTwoLodMorphedMesh()
	{
		const FName RootBoneName("Root");
		USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
		{
			FReferenceSkeletonModifier Modifier(Skeleton);
			Modifier.Add(FMeshBoneInfo(RootBoneName, RootBoneName.ToString(), INDEX_NONE), FTransform::Identity);
		}

		FReferenceSkeleton RefSkeleton;
		{
			FReferenceSkeletonModifier Modifier(RefSkeleton, Skeleton);
			Modifier.Add(FMeshBoneInfo(RootBoneName, RootBoneName.ToString(), INDEX_NONE), FTransform::Identity);
		}

		const FName SlotNames[2] = { FName("Section0"), FName("Section1") };
		TArray<FSkeletalMaterial> Materials;
		Materials.Emplace(nullptr, SlotNames[0], SlotNames[0]);
		Materials.Emplace(nullptr, SlotNames[1], SlotNames[1]);

		USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		Mesh->PreEditChange(nullptr);
		Mesh->SetSkeleton(Skeleton);
		Mesh->SetRefSkeleton(RefSkeleton);
		Mesh->CalculateInvRefMatrices();
		Mesh->SetMaterials(MoveTemp(Materials));

		const FName SmileMorphName("Smile");
		const FName BlinkMorphName("Blink");

		for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
		{
			FMeshDescription MeshDescription;
			FSkeletalMeshAttributes Attributes(MeshDescription);
			Attributes.Register();

			const FBoneID BoneID = Attributes.CreateBone();
			Attributes.GetBoneNames().Set(BoneID, RootBoneName);
			Attributes.GetBoneParentIndices().Set(BoneID, INDEX_NONE);
			Attributes.GetBonePoses().Set(BoneID, FTransform::Identity);

			Attributes.RegisterMorphTargetAttribute(SmileMorphName, true);
			if (LODIndex == 0)
			{
				Attributes.RegisterMorphTargetAttribute(BlinkMorphName, false);
			}

			TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
			TVertexAttributesRef<FVector3f> SmilePositionDelta = Attributes.GetVertexMorphPositionDelta(SmileMorphName);
			TVertexInstanceAttributesRef<FVector3f> SmileNormalDelta = Attributes.GetVertexInstanceMorphNormalDelta(SmileMorphName);
			TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
			TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
			TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
			TVertexInstanceAttributesRef<float> BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();

			const FVector2f Corners[] =
			{
				FVector2f(0.0f, 0.0f),
				FVector2f(1.0f, 0.0f),
				FVector2f(0.0f, 1.0f),
				FVector2f(1.0f, 1.0f),
			};

			for (int32 SectionIndex = 0; SectionIndex < 2; ++SectionIndex)
			{
				const FPolygonGroupID PolygonGroupID = MeshDescription.CreatePolygonGroup();
				Attributes.GetPolygonGroupMaterialSlotNames().Set(PolygonGroupID, SlotNames[SectionIndex]);

				TArray<FVertexInstanceID, TFixedAllocator<4>> Instances;
				for (int32 CornerIndex = 0; CornerIndex < 4; ++CornerIndex)
				{
					const FVertexID VertexID = MeshDescription.CreateVertex();
					Positions[VertexID] = FVector3f(CornerIndex * 5.0f + SectionIndex * 25.0f, Corners[CornerIndex].Y * 10.0f, 0.0f);

					const FVertexInstanceID InstanceID = MeshDescription.CreateVertexInstance(VertexID);
					UVs.Set(InstanceID, 0, Corners[CornerIndex]);
					Normals[InstanceID] = FVector3f(0.0f, 0.0f, 1.0f);
					Tangents[InstanceID] = FVector3f(1.0f, 0.0f, 0.0f);
					BinormalSigns[InstanceID] = 1.0f;

					if (SectionIndex == 0)
					{
						SmilePositionDelta[VertexID] = FVector3f(1.5f + LODIndex * 0.25f, -2.0f, 3.0f);
						SmileNormalDelta[InstanceID] = FVector3f(0.0f, 0.25f, 0.0f);
					}
					else if (LODIndex == 0 && CornerIndex < 2)
					{
						Attributes.GetVertexMorphPositionDelta(BlinkMorphName)[VertexID] = FVector3f(0.0f, 0.0f, -4.0f);
					}

					Instances.Add(InstanceID);
				}

				MeshDescription.CreateTriangle(PolygonGroupID, { Instances[0], Instances[3], Instances[1] });
				MeshDescription.CreateTriangle(PolygonGroupID, { Instances[0], Instances[2], Instances[3] });
			}

			FSkinWeightsVertexAttributesRef SkinWeights = Attributes.GetVertexSkinWeights();
			const UE::AnimationCore::FBoneWeight RootWeight(0, 1.0f);
			for (const FVertexID VertexID : MeshDescription.Vertices().GetElementIDs())
			{
				SkinWeights.Set(VertexID, TConstArrayView<UE::AnimationCore::FBoneWeight>(&RootWeight, 1));
			}

			FSkeletalMeshLODInfo NewLODInfo;
			NewLODInfo.BuildSettings.bRecomputeNormals = false;
			NewLODInfo.BuildSettings.bRecomputeTangents = false;
			NewLODInfo.ReductionSettings.NumOfTrianglesPercentage = 1.0f;
			NewLODInfo.ReductionSettings.NumOfVertPercentage = 1.0f;
			NewLODInfo.ReductionSettings.MaxDeviationPercentage = 0.0f;
			NewLODInfo.ReductionSettings.BaseLOD = LODIndex;
			Mesh->AddLODInfo(NewLODInfo);
			Mesh->GetImportedModel()->LODModels.Add(new FSkeletalMeshLODModel());
			Mesh->CreateMeshDescription(LODIndex, MoveTemp(MeshDescription));
			Mesh->CommitMeshDescription(LODIndex);
		}

		Mesh->PostEditChange();
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
		return Mesh;
	}
#endif
}

/**
 * Verifies that encoding morph deltas in the CPU container (FDeltaBatchHeader + PackedDeltaData)
 * and the GPU container (FMorphTargetVertexInfoBuffers) decodes back to bit-identical deltas, and that seeking
 * via BatchHeader.DataOffset handles non-32-bit-aligned interior batches cleanly.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMorphTargetCodecGpuCpuRoundTripTest,
	"System.Engine.SkinnedMesh.MorphTarget.CodecGpuCpuRoundTrip",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMorphTargetCodecGpuCpuRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::MorphTargetVertexCodec;
	using namespace UE::MorphTarget::Tests;

	// Ensure per-section bRecomputeTangent controls tangent stripping even if r.SkinCache.RecomputeTangents=1 was set globally.
	const TGuardValue<int32> RecomputeTangentsGuard(GSkinCacheRecomputeTangents, 2);

	constexpr int32 NumVertices = 256;
	constexpr float ErrorTolerance = 20.0f;
	const float PositionPrecision = ComputePositionPrecision(ErrorTolerance);
	const float TangentPrecision = ComputeTangentPrecision();

	TArray<FSkelMeshRenderSection> RenderSections;
	{
		FSkelMeshRenderSection& FirstSection = RenderSections.AddDefaulted_GetRef();
		FirstSection.BaseVertexIndex = 0;
		FirstSection.NumVertices = 128;
		FirstSection.bRecomputeTangent = false;

		FSkelMeshRenderSection& SecondSection = RenderSections.AddDefaulted_GetRef();
		SecondSection.BaseVertexIndex = 128;
		SecondSection.NumVertices = 128;
		SecondSection.bRecomputeTangent = false;
	}

	FMorphTargetLODModel DenseMorph;
	for (int32 Index = 0; Index < 150; ++Index)
	{
		FMorphTargetDelta& Delta = DenseMorph.Vertices.AddDefaulted_GetRef();
		Delta.SourceIdx = static_cast<uint32>(Index + (Index / 17) * 2);
		Delta.PositionDelta = FVector3f(
			FMath::Sin(Index * 0.17f) * 12.5f,
			FMath::Cos(Index * 0.31f) * -8.25f,
			(Index % 5 - 2) * 3.125f);
		Delta.TangentZDelta = FVector3f(0.15f, -0.25f, 0.05f * (Index % 3));
	}
	DenseMorph.NumVertices = DenseMorph.Vertices.Num();
	DenseMorph.NumBaseMeshVerts = NumVertices;

	FMorphTargetLODModel EmptyMorph;

	FMorphTargetLODModel SparseNegativeMorph;
	for (int32 Index = 0; Index < 19; ++Index)
	{
		FMorphTargetDelta& Delta = SparseNegativeMorph.Vertices.AddDefaulted_GetRef();
		Delta.SourceIdx = static_cast<uint32>(128 + Index * 3);
		Delta.PositionDelta = FVector3f(-5.0f * (Index + 1), 2.5f * Index, -0.75f);
		Delta.TangentZDelta = FVector3f(-0.4f, 0.3f, -0.1f);
	}
	SparseNegativeMorph.NumVertices = SparseNegativeMorph.Vertices.Num();
	SparseNegativeMorph.NumBaseMeshVerts = NumVertices;

	const FMorphTargetLODModel* MorphPtrs[3] = { &DenseMorph, &EmptyMorph, &SparseNegativeMorph };

	FMorphTargetVertexInfoBuffers GpuBuffers;
	GpuBuffers.SetEmptyMorphCPUDataOnInitRHI(false);
	GpuBuffers.InitMorphResourcesStreaming(SP_PCD3D_SM5, RenderSections, MorphPtrs, NumVertices, ErrorTolerance);

	TestTrue(TEXT("GPU morph buffer CPU data is valid"), GpuBuffers.IsMorphCPUDataValid());
	TestEqual(TEXT("GPU morph buffer tracks 3 morph slots"), GpuBuffers.GetNumMorphs(), 3u);
	TestEqual(TEXT("Empty morph slot has 0 batches"), GpuBuffers.GetNumBatches(1), 0u);

	for (int32 MorphIndex = 0; MorphIndex < 3; ++MorphIndex)
	{
		TArray<FDeltaBatchHeader> CpuHeaders;
		TArray<uint32> CpuBitstream;
		Encode(MorphPtrs[MorphIndex]->Vertices, nullptr, PositionPrecision, TangentPrecision, CpuHeaders, CpuBitstream);

		TArray<FMorphTargetDelta> CpuDecoded;
		if (!CpuHeaders.IsEmpty() && !CpuBitstream.IsEmpty())
		{
			uint64 Token = 0;
			FMorphTargetDelta IteratedDelta;
			while (IterativeDecode(Token, CpuHeaders, CpuBitstream, PositionPrecision, TangentPrecision, IteratedDelta))
			{
				CpuDecoded.Add(IteratedDelta);
			}
		}

		TArray<FMorphTargetDelta> GpuDecoded;
		DecodeFromGpuMorphBuffer(GpuBuffers, static_cast<uint32>(MorphIndex), GpuDecoded);

		if (!TestEqual(TEXT("Decoded delta count matches source morph vertex count"), GpuDecoded.Num(), MorphPtrs[MorphIndex]->Vertices.Num()) ||
			!TestEqual(TEXT("Decoded delta count matches between GPU and CPU containers"), GpuDecoded.Num(), CpuDecoded.Num()))
		{
			return false;
		}

		bool bAllDeltasMatch = true;
		for (int32 DeltaIndex = 0; DeltaIndex < CpuDecoded.Num(); ++DeltaIndex)
		{
			if (GpuDecoded[DeltaIndex].SourceIdx != CpuDecoded[DeltaIndex].SourceIdx ||
				GpuDecoded[DeltaIndex].PositionDelta != CpuDecoded[DeltaIndex].PositionDelta ||
				GpuDecoded[DeltaIndex].TangentZDelta != CpuDecoded[DeltaIndex].TangentZDelta)
			{
				bAllDeltasMatch = false;
				break;
			}
		}
		TestTrue(TEXT("All decoded deltas match bit-for-bit between GPU and CPU containers"), bAllDeltasMatch);
	}

	// Encode calls BitWriter.Flush() after every batch, padding short (< 64 element) batches to 32-bit dwords.
	{
		TArray<FMorphTargetDelta> FirstShortBatch;
		for (uint32 Index = 0; Index < 5; ++Index)
		{
			FirstShortBatch.Add({ FVector3f(1.0f + Index, -2.0f, 0.5f), FVector3f(0.1f, 0.0f, 0.0f), Index * 2 });
		}
		TArray<FMorphTargetDelta> SecondShortBatch;
		for (uint32 Index = 0; Index < 7; ++Index)
		{
			SecondShortBatch.Add({ FVector3f(-3.0f, 4.0f + Index, -1.5f), FVector3f(0.0f, -0.2f, 0.1f), 50 + Index * 3 });
		}

		TArray<FDeltaBatchHeader> Headers;
		TArray<uint32> PackedPayload;
		Encode(FirstShortBatch, nullptr, PositionPrecision, TangentPrecision, Headers, PackedPayload);
		Encode(SecondShortBatch, nullptr, PositionPrecision, TangentPrecision, Headers, PackedPayload);
		if (!TestEqual(TEXT("Two short batches produced"), Headers.Num(), 2))
		{
			return false;
		}

		const uint32 HeaderBytes = Headers.Num() * NumBatchHeaderDwords * sizeof(uint32);
		TArray<uint32> GpuStream;
		for (FDeltaBatchHeader Header : Headers)
		{
			Header.DataOffset += HeaderBytes;
			TStaticArray<uint32, NumBatchHeaderDwords> HeaderDwords;
			WriteHeader(Header, HeaderDwords);
			GpuStream.Append(HeaderDwords);
		}
		GpuStream.Append(PackedPayload);
		GpuStream.Append({ 0u, 0u, 0u });

		FDeltaBatchHeader SecondHeader;
		ReadHeader(SecondHeader, TConstArrayView<uint32>(GpuStream.GetData() + NumBatchHeaderDwords, NumBatchHeaderDwords));
		if (!TestEqual(TEXT("Second short batch element count preserved"), static_cast<int32>(SecondHeader.NumElements), SecondShortBatch.Num()))
		{
			return false;
		}

		TArray<FQuantizedDelta> SecondQuantized;
		SecondQuantized.SetNumUninitialized(SecondHeader.NumElements);
		ReadQuantizedDeltas(
			SecondQuantized,
			SecondHeader,
			TConstArrayView<uint32>(GpuStream.GetData() + SecondHeader.DataOffset / sizeof(uint32), CalculateBatchDwords(SecondHeader)));

		for (int32 ElementIndex = 0; ElementIndex < SecondShortBatch.Num(); ++ElementIndex)
		{
			FMorphTargetDelta Decoded;
			DequantizeDelta(Decoded, SecondHeader.bTangents, SecondQuantized[ElementIndex], PositionPrecision, TangentPrecision);
			TestEqual(TEXT("Short batch SourceIdx preserved across dword padding"), Decoded.SourceIdx, SecondShortBatch[ElementIndex].SourceIdx);
			TestTrue(TEXT("Short batch PositionDelta within precision"), Decoded.PositionDelta.Equals(SecondShortBatch[ElementIndex].PositionDelta, PositionPrecision * 1.01f));
		}
	}

	return true;
}

/**
 * Verifies that negative morph weights swap Min/Max contributions in CalculateMorphDeltaBoundsIncludingExternalMorphs
 * so overlapping positive and negative morph displacements do not overflow int24 accumulation.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMorphTargetNegativeWeightBoundsTest,
	"System.Engine.SkinnedMesh.MorphTarget.NegativeWeightBounds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMorphTargetNegativeWeightBoundsTest::RunTest(const FString& Parameters)
{
	TArray<FSkelMeshRenderSection> Sections;
	FSkelMeshRenderSection& Section = Sections.AddDefaulted_GetRef();
	Section.BaseVertexIndex = 0;
	Section.NumVertices = 4;
	Section.bRecomputeTangent = false;

	// With weights [+2.0, -2.0], vertex 0 accumulates +2*10 + (-2)*(-10) = +40.
	FMorphTargetLODModel PositiveMorph;
	PositiveMorph.Vertices.Add({ FVector3f(10.0f, 0.0f, 0.0f), FVector3f::ZeroVector, 0u });
	PositiveMorph.Vertices.Add({ FVector3f(0.0f, 2.0f, 0.0f), FVector3f::ZeroVector, 1u });

	FMorphTargetLODModel NegativeMorph;
	NegativeMorph.Vertices.Add({ FVector3f(-10.0f, 0.0f, 0.0f), FVector3f::ZeroVector, 0u });
	NegativeMorph.Vertices.Add({ FVector3f(0.0f, -2.0f, 0.0f), FVector3f::ZeroVector, 1u });

	const FMorphTargetLODModel* MorphPtrs[2] = { &PositiveMorph, &NegativeMorph };
	FMorphTargetVertexInfoBuffers Buffers;
	Buffers.SetEmptyMorphCPUDataOnInitRHI(false);
	Buffers.InitMorphResourcesStreaming(SP_PCD3D_SM5, Sections, MorphPtrs, 4, 20.0f);

	const float Weights[] = { 2.0f, -2.0f };
	const FExternalMorphSets NoExternalSets;
	const TMap<int32, FExternalMorphSetWeights> NoExternalWeights;
	FVector4 MorphScale;
	FVector4 InvMorphScale;
	FSkeletalMeshObjectGPUSkin::CalculateMorphDeltaBoundsIncludingExternalMorphs(
		Weights,
		Buffers,
		NoExternalSets,
		NoExternalWeights,
		MorphScale,
		InvMorphScale);

	constexpr double ScaleToInt24 = 16777216.0;
	const double EffectiveMaxScaleX = InvMorphScale.X * ScaleToInt24;
	TestTrue(TEXT("Effective MaxScale.X covers combined +40 displacement with negative weight"), EffectiveMaxScaleX >= 39.99);

	return true;
}

#if WITH_EDITOR
/**
 * Verifies DDC morph block byte-round-trip, CPU SkinVertices evaluation with positive and negative
 * morph weights, and multi-LOD RenameMorphTarget/RemoveMorphTargets with Undo on a built USkeletalMesh.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMorphTargetDdcAndCpuSkinningCharacterizationTest,
	"System.Engine.SkinnedMesh.MorphTarget.DdcAndCpuSkinningCharacterization",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMorphTargetDdcAndCpuSkinningCharacterizationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MorphTarget::Tests;

	USkeletalMesh* Mesh = MakeTwoLodMorphedMesh();
	TestEqual(TEXT("Mesh built with 2 morph targets"), Mesh->GetMorphTargets().Num(), 2);

	int32 SmileIndex = INDEX_NONE;
	int32 BlinkIndex = INDEX_NONE;
	UMorphTarget* SmileMorph = Mesh->FindMorphTargetAndIndex(FName("Smile"), SmileIndex);
	UMorphTarget* BlinkMorph = Mesh->FindMorphTargetAndIndex(FName("Blink"), BlinkIndex);
	if (!TestNotNull(TEXT("Smile morph found"), SmileMorph) || !TestNotNull(TEXT("Blink morph found"), BlinkMorph))
	{
		return false;
	}

	TestTrue(TEXT("Smile has data on LOD 0 and LOD 1"), SmileMorph->HasDataForLOD(0) && SmileMorph->HasDataForLOD(1));
	TestTrue(TEXT("Blink has data on LOD 0 only"), BlinkMorph->HasDataForLOD(0) && !BlinkMorph->HasDataForLOD(1));

	TArray<uint8> OriginalDdcMorphBlock;
	{
		FLargeMemoryWriter Writer(0, true);
		int32 NumMorphs = Mesh->GetMorphTargets().Num();
		Writer << NumMorphs;
		for (UMorphTarget* Morph : Mesh->GetMorphTargets())
		{
			Morph->SerializeMemoryArchive(Writer);
		}
		OriginalDdcMorphBlock.Append(Writer.GetData(), Writer.TotalSize());
	}

	FFinishBuildMorphTargetData FinishData;
	{
		FLargeMemoryReader Reader(OriginalDdcMorphBlock.GetData(), OriginalDdcMorphBlock.Num(), ELargeMemoryReaderFlags::Persistent);
		FinishData.LoadFromMemoryArchive(Reader);
		FinishData.ApplyEditorData(Mesh, false);
	}

	TArray<uint8> ReSerializedDdcMorphBlock;
	{
		FLargeMemoryWriter Writer(0, true);
		int32 NumMorphs = Mesh->GetMorphTargets().Num();
		Writer << NumMorphs;
		for (UMorphTarget* Morph : Mesh->GetMorphTargets())
		{
			Morph->SerializeMemoryArchive(Writer);
		}
		ReSerializedDdcMorphBlock.Append(Writer.GetData(), Writer.TotalSize());
	}

	if (!TestEqual(TEXT("DDC morph block byte length preserved"), ReSerializedDdcMorphBlock.Num(), OriginalDdcMorphBlock.Num()))
	{
		return false;
	}
	TestTrue(
		TEXT("DDC morph block is byte-for-byte identical after LoadFromMemoryArchive and ApplyEditorData"),
		FMemory::Memcmp(OriginalDdcMorphBlock.GetData(), ReSerializedDdcMorphBlock.GetData(), OriginalDdcMorphBlock.Num()) == 0);

	SmileMorph = Mesh->FindMorphTargetAndIndex(FName("Smile"), SmileIndex);
	BlinkMorph = Mesh->FindMorphTargetAndIndex(FName("Blink"), BlinkIndex);
	if (!TestNotNull(TEXT("Smile morph found after ApplyEditorData"), SmileMorph) ||
		!TestNotNull(TEXT("Blink morph found after ApplyEditorData"), BlinkMorph))
	{
		return false;
	}
	const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
	if (!TestNotNull(TEXT("Mesh has render data"), RenderData) || !TestEqual(TEXT("Render data has 2 LODs"), RenderData->LODRenderData.Num(), 2))
	{
		return false;
	}

	const FMatrix44f RefToLocal[] = { FMatrix44f::Identity };
	FMorphTargetWeightMap ActiveMorphs;
	ActiveMorphs.Add(SmileMorph, SmileIndex);
	ActiveMorphs.Add(BlinkMorph, BlinkIndex);

	TArray<float> MorphWeights;
	MorphWeights.SetNumZeroed(2);
	MorphWeights[SmileIndex] = 1.0f;
	MorphWeights[BlinkIndex] = -0.5f;

	TArray<FFinalSkinVertex> BaselineVertices;
	{
		const FMorphTargetWeightMap EmptyMorphs;
		const UE::SkinnedMesh::FCPUSkinningInputs BaselineInputs
		{
			.RenderData = *RenderData,
			.LODIndex = 0,
			.Weights = RenderData->LODRenderData[0].SkinWeightVertexBuffer,
			.ReferenceToLocal = RefToLocal,
			.ActiveMorphTargets = EmptyMorphs,
		};
		UE::SkinnedMesh::SkinVertices(BaselineInputs, BaselineVertices);
	}

	TArray<FFinalSkinVertex> MorphedVertices;
	{
		const UE::SkinnedMesh::FCPUSkinningInputs MorphedInputs
		{
			.RenderData = *RenderData,
			.LODIndex = 0,
			.Weights = RenderData->LODRenderData[0].SkinWeightVertexBuffer,
			.ReferenceToLocal = RefToLocal,
			.ActiveMorphTargets = ActiveMorphs,
			.MorphTargetWeights = MorphWeights,
		};
		UE::SkinnedMesh::SkinVertices(MorphedInputs, MorphedVertices);
	}

	if (!TestEqual(TEXT("Baseline skinned vertex count matches LOD 0"), BaselineVertices.Num(), 8) ||
		!TestEqual(TEXT("Morphed skinned vertex count matches LOD 0"), MorphedVertices.Num(), 8))
	{
		return false;
	}
	{
		const FVector3f Section0Delta = MorphedVertices[0].Position - BaselineVertices[0].Position;
		TestTrue(TEXT("Section 0 vertex deformed by Smile morph"), Section0Delta.Equals(FVector3f(1.5f, -2.0f, 3.0f), 1.0e-3f));

		bool bFoundNegativeBlinkDisplacement = false;
		for (int32 VertexIndex = 4; VertexIndex < MorphedVertices.Num(); ++VertexIndex)
		{
			const FVector3f Section1Delta = MorphedVertices[VertexIndex].Position - BaselineVertices[VertexIndex].Position;
			if (Section1Delta.Equals(FVector3f(0.0f, 0.0f, 2.0f), 1.0e-3f))
			{
				bFoundNegativeBlinkDisplacement = true;
				break;
			}
		}
		TestTrue(TEXT("Section 1 vertex deformed by negative-weighted Blink morph"), bFoundNegativeBlinkDisplacement);
	}

	TestTrue(TEXT("RenameMorphTarget succeeds across LODs"), Mesh->RenameMorphTarget(FName("Smile"), FName("Grin")));
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	TestNull(TEXT("Old Smile name no longer found"), Mesh->FindMorphTarget(FName("Smile")));
	UMorphTarget* GrinMorph = Mesh->FindMorphTarget(FName("Grin"));
	TestNotNull(TEXT("Renamed Grin morph found"), GrinMorph);
	if (GrinMorph != nullptr)
	{
		TestTrue(TEXT("Renamed Grin morph preserved LOD 0 deltas"), GrinMorph->HasDataForLOD(0));
		TestTrue(TEXT("Renamed Grin morph preserved LOD 1 deltas"), GrinMorph->HasDataForLOD(1));
	}

	const FName MorphsToRemove[] = { FName("Blink") };
	TestTrue(TEXT("RemoveMorphTargets succeeds"), Mesh->RemoveMorphTargets(MorphsToRemove, true));
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	TestEqual(TEXT("1 morph target remains after removing Blink"), Mesh->GetMorphTargets().Num(), 1);
	TestNull(TEXT("Blink no longer found"), Mesh->FindMorphTarget(FName("Blink")));
	TestNotNull(TEXT("Grin still present"), Mesh->FindMorphTarget(FName("Grin")));

	if (GetScopedTransactionProvider() != nullptr)
	{
		TestTrue(TEXT("Undo RemoveMorphTargets command executed"), GEngine->Exec(nullptr, TEXT("TRANSACTION UNDO")));
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
		TestEqual(TEXT("2 morph targets restored after undoing remove"), Mesh->GetMorphTargets().Num(), 2);
		TestNotNull(TEXT("Blink restored after undo"), Mesh->FindMorphTarget(FName("Blink")));
		TestNotNull(TEXT("Grin still present after first undo"), Mesh->FindMorphTarget(FName("Grin")));

		TestTrue(TEXT("Undo RenameMorphTarget command executed"), GEngine->Exec(nullptr, TEXT("TRANSACTION UNDO")));
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
		TestNull(TEXT("Grin reverted after undoing rename"), Mesh->FindMorphTarget(FName("Grin")));
		TestNotNull(TEXT("Smile restored after undoing rename"), Mesh->FindMorphTarget(FName("Smile")));
	}

	return true;
}
#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS
