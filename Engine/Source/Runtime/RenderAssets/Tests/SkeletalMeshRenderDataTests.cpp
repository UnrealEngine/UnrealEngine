// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "Rendering/MorphTargetData.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"
#include "UObject/Package.h"

namespace UE::RenderAssets::Tests
{

namespace SkeletalMeshRenderDataTest
{

static const FName ProfileName("Heavy");

/** Larger than the buffers of AddQuadLOD, so a size that was counted is never the same. */
static constexpr uint32 PlaceholderBuffersSize = 1234;

/** Adds a LOD with a quad in one section, and data in every buffer that a mesh without cloth and morph targets can have. */
static FSkeletalMeshLODRenderData& AddQuadLOD(FSkeletalMeshRenderData& RenderData)
{
	const bool bNeedsCPUAccess = true;
	const TArray<FVector3f> Positions = { { 0.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }, { 100.0f, 50.0f, 0.0f }, { 0.0f, 50.0f, 10.0f } };

	FSkeletalMeshLODRenderData* LOD = new FSkeletalMeshLODRenderData();
	RenderData.LODRenderData.Add(LOD);

	FStaticMeshVertexBuffers& VertexBuffers = LOD->StaticVertexBuffers;
	VertexBuffers.PositionVertexBuffer.Init(Positions, bNeedsCPUAccess);
	VertexBuffers.StaticMeshVertexBuffer.Init(Positions.Num(), /*InNumTexCoords=*/ 1, bNeedsCPUAccess);
	TArray<FColor> Colors;
	TArray<FSkinWeightInfo> Weights;
	Weights.AddZeroed(Positions.Num());
	for (int32 VertexIndex = 0; VertexIndex < Positions.Num(); ++VertexIndex)
	{
		VertexBuffers.StaticMeshVertexBuffer.SetVertexTangents(VertexIndex, FVector3f(1.0f, 0.0f, 0.0f), FVector3f(0.0f, 1.0f, 0.0f), FVector3f(0.0f, 0.0f, 1.0f));
		VertexBuffers.StaticMeshVertexBuffer.SetVertexUV(VertexIndex, 0, FVector2f(0.25f * VertexIndex, 0.5f));
		Colors.Add(FColor(uint8(10 * VertexIndex), uint8(20 * VertexIndex), uint8(30 * VertexIndex), 255));
		Weights[VertexIndex].InfluenceBones[0] = static_cast<FBoneIndexType>(VertexIndex % 2);
		Weights[VertexIndex].InfluenceWeights[0] = MAX_uint16;
	}
	VertexBuffers.ColorVertexBuffer.InitFromColorArray(Colors);

	LOD->SkinWeightVertexBuffer.SetNeedsCPUAccess(bNeedsCPUAccess);
	LOD->SkinWeightVertexBuffer.SetMaxBoneInfluences(1);
	LOD->SkinWeightVertexBuffer = Weights;
	LOD->MultiSizeIndexContainer.RebuildIndexBuffer(sizeof(uint16), { 0, 1, 2, 0, 2, 3 });

	FRuntimeSkinWeightProfileData& Profile = LOD->SkinWeightProfilesData.AddOverrideData(ProfileName);
	Profile.NumWeightsPerVertex = 1;
	Profile.BoneIDs = { 1 };
	Profile.BoneWeights = { 255 };
	Profile.VertexIndexToInfluenceOffset.Add(2, 0);

#if WITH_EDITORONLY_DATA
	LOD->VertexAttributeBuffers.AddAttribute(TEXT("Wetness"), PF_R32_FLOAT, Positions.Num(), 1, { 0.0f, 0.25f, 0.5f, 0.75f });
#endif

	TResourceArray<int32> VertexToEdge;
	TResourceArray<int32> EdgeToTwinEdge;
	SkeletalMeshHalfEdgeUtility::BuildHalfEdgeBuffers(*LOD->MultiSizeIndexContainer.GetIndexBuffer(), VertexBuffers.PositionVertexBuffer, VertexToEdge, EdgeToTwinEdge);
	LOD->HalfEdgeBuffer.Init(MoveTemp(VertexToEdge), MoveTemp(EdgeToTwinEdge));

	FSkelMeshRenderSection& Section = LOD->RenderSections.AddDefaulted_GetRef();
	Section.NumTriangles = 2;
	Section.NumVertices = Positions.Num();
	Section.MaxBoneInfluences = 1;
	Section.BoneMap = FSkelMeshBoneMap(TArray<FBoneIndexType>{ 0, 1 });
	LOD->RequiredBones = { 0, 1 };
	LOD->ActiveBoneIndices = { 0, 1 };
	LOD->BuffersSize = PlaceholderBuffersSize;
	return *LOD;
}

static FSkeletalMeshLODSerializeParams MakeLODParams()
{
	FSkeletalMeshLODSerializeParams Params;
	Params.OwnerName = TEXT("SkeletalMeshRenderDataTest");
	Params.bHasVertexColors = true;
	Params.bNeedsCPUAccess = true;
	Params.bInlined = true;
	return Params;
}

static void IgnoreProfiles(FSkinWeightProfilesData&)
{
}

static TArray<uint8> SaveStreamedData(FSkeletalMeshLODRenderData& LOD)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, /*bIsPersistent=*/ true);
	LOD.SerializeStreamedData(Writer, MakeLODParams(), IgnoreProfiles);
	return Bytes;
}

static void CheckQuadBuffers(const FSkeletalMeshLODRenderData& LOD)
{
	REQUIRE(LOD.GetNumVertices() == 4);
	CHECK(LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(2) == FVector3f(100.0f, 50.0f, 0.0f));
	CHECK(LOD.GetNumTexCoords() == 1);
	CHECK(LOD.StaticVertexBuffers.StaticMeshVertexBuffer.GetVertexUV(3, 0) == FVector2f(0.75f, 0.5f));
	REQUIRE(LOD.StaticVertexBuffers.ColorVertexBuffer.GetNumVertices() == 4);
	CHECK(LOD.StaticVertexBuffers.ColorVertexBuffer.VertexColor(3) == FColor(30, 60, 90, 255));
	// The buffer has room for at least one full stream of influences
	CHECK(LOD.GetVertexBufferMaxBoneInfluences() == MAX_INFLUENCES_PER_STREAM);
	TArray<uint32> Indices;
	LOD.MultiSizeIndexContainer.GetIndexBuffer(Indices);
	CHECK(Indices == TArray<uint32>{ 0, 1, 2, 0, 2, 3 });
	CHECK(LOD.SkinWeightProfilesData.ContainsProfile(ProfileName));
	CHECK(LOD.HalfEdgeBuffer.IsCPUDataValid());
#if WITH_EDITORONLY_DATA
	CHECK(LOD.VertexAttributeBuffers.GetAttributeBuffer(TEXT("Wetness")) != nullptr);
#endif
}

} // namespace SkeletalMeshRenderDataTest

TEST_CASE("RenderAssets::SkeletalMeshRenderData::Cooked out, streamed and inlined LODs roundtrip", "[RenderAssets][SkeletalMeshRenderData]")
{
	using namespace SkeletalMeshRenderDataTest;

	FSkeletalMeshRenderData Source;
	for (int32 LODIndex = 0; LODIndex < 3; ++LODIndex)
	{
		AddQuadLOD(Source);
	}
	// A game writes the values it has. An editor counts them when it saves, and these are the numbers it finds.
	Source.NumInlinedLODs = 1;
	Source.NumNonOptionalLODs = 3;

	auto GetSaveParams = [](int32 LODIndex)
	{
		FSkeletalMeshLODSerializeParams Params = MakeLODParams();
		Params.bIsLODCookedOut = LODIndex == 0;
		Params.bInlined = LODIndex == 2;
		return Params;
	};
	auto IgnoreLODProfiles = [](int32, FSkinWeightProfilesData&) {};

	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/ true);
		Source.Serialize(Writer, GetTransientPackage(), FSkeletalMeshRenderDataSerializeParams(), GetSaveParams, IgnoreLODProfiles);
	}

	TArray<int32> LODsWithLoadedProfiles;
	FSkeletalMeshRenderData Loaded;
	{
		FSkeletalMeshRenderDataSerializeParams LoadParams;
		LoadParams.bSupportRayTracing = false;
		FMemoryReader Reader(Bytes, /*bIsPersistent=*/ true);
		// Catches: a load that believes its parameters instead of the archive
		Loaded.Serialize(Reader, GetTransientPackage(), LoadParams, [](int32) { return MakeLODParams(); },
			[&LODsWithLoadedProfiles](int32 LODIndex, FSkinWeightProfilesData& Profiles)
			{
				CHECK(Profiles.ContainsProfile(ProfileName));
				LODsWithLoadedProfiles.Add(LODIndex);
			});
		CHECK(!Reader.IsError());
		CHECK(Reader.Tell() == Bytes.Num());
	}

	REQUIRE(Loaded.LODRenderData.Num() == 3);
	CHECK(LODsWithLoadedProfiles == TArray<int32>{ 2 });
	CHECK(Loaded.NumInlinedLODs == 1);
	CHECK(Loaded.NumNonOptionalLODs == 3);
	CHECK(Loaded.CurrentFirstLODIdx == 2);
	CHECK(Loaded.PendingFirstLODIdx == 2);
	CHECK(!Loaded.bSupportRayTracing);

	for (const FSkeletalMeshLODRenderData& LOD : Loaded.LODRenderData)
	{
		CHECK(LOD.IsDataReady());
		CHECK(LOD.RequiredBones == TArray<FBoneIndexType>{ 0, 1 });
	}

	// A cooked out LOD keeps only its bones
	CHECK(Loaded.LODRenderData[0].RenderSections.IsEmpty());
	CHECK(Loaded.LODRenderData[0].ActiveBoneIndices.IsEmpty());
	CHECK(Loaded.LODRenderData[0].GetNumVertices() == 0);

	// A streamed LOD has its sections, and gets its buffers later
	FSkeletalMeshLODRenderData& Streamed = Loaded.LODRenderData[1];
	CHECK(!Streamed.bStreamedDataInlined);
	REQUIRE(Streamed.RenderSections.Num() == 1);
	const TArray<uint8> StreamedBytes = SaveStreamedData(Source.LODRenderData[1]);
#if WITH_EDITOR
	// Catches: a save that doesn't count the size. The count leaves out the names of the skin weight profile and the vertex attribute.
	CHECK(Streamed.BuffersSize > 0);
	CHECK(Streamed.BuffersSize != PlaceholderBuffersSize);
	CHECK(Streamed.BuffersSize <= static_cast<uint32>(StreamedBytes.Num()));
#else
	CHECK(Streamed.BuffersSize == PlaceholderBuffersSize);
#endif
	CHECK(Streamed.GetNumVertices() == 0);

	CHECK(Loaded.LODRenderData[2].bStreamedDataInlined);
	CheckQuadBuffers(Loaded.LODRenderData[2]);

	// Catches: streamed data that differs from what an inlined LOD has, or that reads past its end
	int32 NumProfileLoads = 0;
	FMemoryReader StreamedReader(StreamedBytes, /*bIsPersistent=*/ true);
	Streamed.SerializeStreamedData(StreamedReader, MakeLODParams(), [&NumProfileLoads](FSkinWeightProfilesData&) { ++NumProfileLoads; });
	CHECK(!StreamedReader.IsError());
	CHECK(StreamedReader.Tell() == StreamedBytes.Num());
	CHECK(NumProfileLoads == 1);
	CheckQuadBuffers(Streamed);
	CHECK(SaveStreamedData(Streamed) == StreamedBytes);

	TArray<uint8> SavedAgain;
	{
		FMemoryWriter Writer(SavedAgain, /*bIsPersistent=*/ true);
		Loaded.Serialize(Writer, GetTransientPackage(), FSkeletalMeshRenderDataSerializeParams(), GetSaveParams, IgnoreLODProfiles);
	}
	CHECK(SavedAgain == Bytes);

	// Catches: buffers that stay in memory when a LOD is streamed out
	Streamed.ReleaseCPUResources(/*bForStreaming=*/ true);
	CHECK(!Streamed.HalfEdgeBuffer.IsCPUDataValid());
	CHECK(Streamed.RenderSections.Num() == 1);
}

TEST_CASE("RenderAssets::SkeletalMeshRenderData::A duplicate keeps the layout and morph metadata of its source", "[RenderAssets][SkeletalMeshRenderData]")
{
	using namespace SkeletalMeshRenderDataTest;

	FSkeletalMeshRenderData Source;
	FSkeletalMeshLODRenderData& InlinedLOD = AddQuadLOD(Source);
	InlinedLOD.bStreamedDataInlined = true;
	FMorphTargetLODRenderMetadata& Metadata = InlinedLOD.MorphTargetMetadata.AddDefaulted_GetRef();
	Metadata.SectionIndices = { 0 };
	Metadata.NumDeltas = 7;
	AddQuadLOD(Source).bStreamedDataInlined = false;
	Source.NumInlinedLODs = 1;
	Source.NumNonOptionalLODs = 2;

#if WITH_EDITOR
	// An editor takes the metadata from the morph targets of the asset when it saves
	FMorphTargetLODModel MorphTarget;
	MorphTarget.SectionIndices = { 0 };
	MorphTarget.Vertices.SetNum(7);
	InlinedLOD.MorphTargetMetadata.Reset();
#endif

	// Parameters that say the opposite must not change the layout
	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/ true);
		Writer.SetPortFlags(PPF_Duplicate);
		Source.Serialize(Writer, GetTransientPackage(), FSkeletalMeshRenderDataSerializeParams(),
			[&](int32 LODIndex)
			{
				FSkeletalMeshLODSerializeParams Params = MakeLODParams();
				Params.bIsLODCookedOut = true;
				Params.bInlined = LODIndex == 1;
#if WITH_EDITOR
				if (LODIndex == 0)
				{
					Params.MorphTargets = { &MorphTarget };
				}
#endif
				return Params;
			},
			[](int32, FSkinWeightProfilesData&) {});
	}

	FSkeletalMeshRenderData Duplicate;
	FMemoryReader Reader(Bytes, /*bIsPersistent=*/ true);
	Reader.SetPortFlags(PPF_Duplicate);
	Duplicate.Serialize(Reader, GetTransientPackage(), FSkeletalMeshRenderDataSerializeParams(), [](int32) { return MakeLODParams(); }, [](int32, FSkinWeightProfilesData&) {});
	CHECK(!Reader.IsError());
	CHECK(Reader.Tell() == Bytes.Num());

	REQUIRE(Duplicate.LODRenderData.Num() == 2);
	CHECK(Duplicate.LODRenderData[0].bStreamedDataInlined);
	CheckQuadBuffers(Duplicate.LODRenderData[0]);
	CHECK(!Duplicate.LODRenderData[1].bStreamedDataInlined);
	CHECK(Duplicate.LODRenderData[1].RenderSections.Num() == 1);
	CHECK(Duplicate.LODRenderData[1].GetNumVertices() == 0);

	REQUIRE(Duplicate.LODRenderData[0].MorphTargetMetadata.Num() == 1);
	CHECK(Duplicate.LODRenderData[0].MorphTargetMetadata[0].SectionIndices == TArray<int32>{ 0 });
	CHECK(Duplicate.LODRenderData[0].MorphTargetMetadata[0].NumDeltas == 7);
	CHECK(Duplicate.LODRenderData[0].HasMorphTargetData(0));
	CHECK(!Duplicate.LODRenderData[0].HasMorphTargetData(1));
	CHECK(Duplicate.LODRenderData[1].MorphTargetMetadata.IsEmpty());
}

TEST_CASE("RenderAssets::SkeletalMeshRenderData::LODs without vertices are left out of the LOD choice", "[RenderAssets][SkeletalMeshRenderData]")
{
	using namespace SkeletalMeshRenderDataTest;

	FSkeletalMeshRenderData RenderData;
	CHECK(RenderData.GetFirstValidLODIdx(0) == INDEX_NONE);
	CHECK(RenderData.GetLastValidLODIdx() == INDEX_NONE);

	// The first LOD is streamed out, so it has no buffers
	RenderData.LODRenderData.Add(new FSkeletalMeshLODRenderData());
	AddQuadLOD(RenderData).RenderSections[0].bCastShadow = true;
	AddQuadLOD(RenderData).RenderSections[0].bCastShadow = false;

	// Catches: drawing a LOD that has no vertices
	CHECK(RenderData.GetFirstValidLODIdx(0) == 1);
	CHECK(RenderData.GetFirstValidLODIdx(2) == 2);
	CHECK(RenderData.GetLastValidLODIdx() == 2);

	// Catches: a shadow that depends on a LOD below the minimum
	CHECK(RenderData.AnyRenderSectionCastsShadows(0));
	CHECK(!RenderData.AnyRenderSectionCastsShadows(2));

	// The last LOD can be without vertices too
	RenderData.LODRenderData.Add(new FSkeletalMeshLODRenderData());
	CHECK(RenderData.GetLastValidLODIdx() == 2);
	CHECK(RenderData.GetFirstValidLODIdx(3) == INDEX_NONE);
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
