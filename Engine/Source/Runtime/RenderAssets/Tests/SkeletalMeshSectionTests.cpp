// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StripDataFlags.h"
#include "TestHarness.h"

namespace UE::RenderAssets::Tests
{

namespace SkeletalMeshSectionTest
{

/** A section where every serialized member differs from its default, so one that is skipped or swapped shows. */
static FSkelMeshRenderSection MakeSection(bool bUnifiedBoneMap)
{
	FMeshToMeshVertData Mapping;
	Mapping.PositionBaryCoordsAndDist = FVector4f(0.25f, 0.5f, 0.25f, 1.0f);
	Mapping.NormalBaryCoordsAndDist = FVector4f(0.5f, 0.25f, 0.25f, 2.0f);
	Mapping.TangentBaryCoordsAndDist = FVector4f(0.25f, 0.25f, 0.5f, 3.0f);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Mapping.SourceMeshVertIndices[Index] = static_cast<uint16>(10 + Index);
	}
	Mapping.Weight = 0.75f;

	FSkelMeshRenderSection Section;
	Section.MaterialIndex = 3;
	Section.BaseIndex = 12;
	Section.NumTriangles = 2;
	Section.bRecomputeTangent = true;
	Section.RecomputeTangentsVertexMaskChannel = ESkinVertexColorChannel::Green;
	Section.bCastShadow = false;
	Section.bVisibleInRayTracing = false;
	Section.BaseVertexIndex = 5;
	// The mapping of this LOD, none for the next one, and one for the LOD after it
	Section.ClothMappingDataLODs = { { Mapping, Mapping, Mapping }, {}, { Mapping } };
	Section.BoneMap = FSkelMeshBoneMap(TArray<FBoneIndexType>{ 4, 0, 700 });
	Section.NumVertices = 3;
	Section.MaxBoneInfluences = 8;
	Section.bUnifiedBoneMap = bUnifiedBoneMap;
	Section.CorrespondClothAssetIndex = 1;
	Section.ClothingData.AssetGuid = FGuid(1, 2, 3, 4);
	Section.ClothingData.AssetLodIndex = 2;
	Section.DuplicatedVerticesBuffer.Init(3, { { 0, { 2 } }, { 2, { 0 } } });
	Section.bDisabled = true;
	return Section;
}

/** Writes the section the way cooked data has it: one value after the other. */
static void WriteExpected(FArchive& Ar, FSkelMeshRenderSection& Section, uint32 PackedInfluences)
{
	const uint8 ClassDataStripFlags = 0;
	FStripDataFlags StripFlags(Ar, ClassDataStripFlags);
	Ar << Section.MaterialIndex;
	Ar << Section.BaseIndex;
	Ar << Section.NumTriangles;
	Ar << Section.bRecomputeTangent;
	Ar << Section.RecomputeTangentsVertexMaskChannel;
	Ar << Section.bCastShadow;
	Ar << Section.bVisibleInRayTracing;
	Ar << Section.BaseVertexIndex;
	Ar << Section.ClothMappingDataLODs;
	Ar << Section.BoneMap;
	Ar << Section.NumVertices;
	Ar << PackedInfluences;
	Ar << Section.CorrespondClothAssetIndex;
	Ar << Section.ClothingData;
	Ar << Section.DuplicatedVerticesBuffer;
	Ar << Section.bDisabled;
}

} // namespace SkeletalMeshSectionTest

TEST_CASE("RenderAssets::SkeletalMeshSections::Sections serialize to the cooked layout", "[RenderAssets][SkeletalMeshSections]")
{
	using namespace SkeletalMeshSectionTest;

	FSkelMeshRenderSectionSerializeParams Params;
#if WITH_EDITOR
	// Cooked data has no wireframe values. Without a target platform to cook for, an editor writes them by default.
	Params.bDerivedDataHasWireframe = false;
#endif
	TArray<FSkelMeshRenderSection> Sections;
	Sections.Add(MakeSection(/*bUnifiedBoneMap=*/ true));
	Sections.Add(MakeSection(/*bUnifiedBoneMap=*/ false));

	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		FSkelMeshRenderSection::SerializeArray(Writer, Sections, Params);
	}

	// Catches: a member that is added, dropped or moved, or a unified bone map flag in another bit than the highest
	TArray<uint8> Expected;
	{
		FMemoryWriter Writer(Expected);
		int32 NumSections = 2;
		Writer << NumSections;
		WriteExpected(Writer, Sections[0], 0x80000008u);
		WriteExpected(Writer, Sections[1], 8u);
	}
	CHECK(Bytes == Expected);

	TArray<FSkelMeshRenderSection> Loaded;
	Loaded.AddDefaulted(3);
	FMemoryReader Reader(Bytes);
	FSkelMeshRenderSection::SerializeArray(Reader, Loaded, Params);
	CHECK(!Reader.IsError());
	CHECK(Reader.Tell() == Bytes.Num());

	// Catches: a load that adds to the sections that were there before it
	REQUIRE(Loaded.Num() == 2);
	CHECK(Loaded[0].HasUnifiedBoneMap());
	CHECK(!Loaded[1].HasUnifiedBoneMap());
	for (const FSkelMeshRenderSection& Section : Loaded)
	{
		CHECK(Section.MaxBoneInfluences == 8);
		CHECK(Section.RecomputeTangentsVertexMaskChannel == ESkinVertexColorChannel::Green);
		CHECK(Section.BoneMap == Sections[0].BoneMap);
		CHECK(Section.HasClothingData());
		CHECK(Section.GetNumClothInfluencesPerVertex() == 1);
		CHECK(Section.ClothMappingDataLODs == Sections[0].ClothMappingDataLODs);
		CHECK(Section.ClothingData.IsValid());
		CHECK(Section.DuplicatedVerticesBuffer.DupVertData.Num() == 2);
		CHECK(!Section.IsValid());
	}

	TArray<uint8> SavedAgain;
	FMemoryWriter SecondWriter(SavedAgain);
	FSkelMeshRenderSection::SerializeArray(SecondWriter, Loaded, Params);
	CHECK(SavedAgain == Bytes);
}

#if WITH_EDITOR
TEST_CASE("RenderAssets::SkeletalMeshSections::An editor keeps the wireframe of a section", "[RenderAssets][SkeletalMeshSections]")
{
	using namespace SkeletalMeshSectionTest;

	TArray<FSkelMeshRenderSection> Sections;
	Sections.Add(MakeSection(/*bUnifiedBoneMap=*/ true));
	Sections[0].WireframeBaseIndex = 21;
	Sections[0].NumWireLines = 9;

	// Catches: wireframe values that are lost, or that are written where the parameters say there are none
	for (const bool bHasWireframe : { true, false })
	{
		CAPTURE(bHasWireframe);
		FSkelMeshRenderSectionSerializeParams Params;
		Params.bDerivedDataHasWireframe = bHasWireframe;

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FSkelMeshRenderSection::SerializeArray(Writer, Sections, Params);

		TArray<FSkelMeshRenderSection> Loaded;
		FMemoryReader Reader(Bytes);
		FSkelMeshRenderSection::SerializeArray(Reader, Loaded, Params);
		CHECK(!Reader.IsError());
		CHECK(Reader.Tell() == Bytes.Num());
		REQUIRE(Loaded.Num() == 1);
		const FSkelMeshRenderSection Default;
		CHECK(Loaded[0].WireframeBaseIndex == (bHasWireframe ? 21 : Default.WireframeBaseIndex));
		CHECK(Loaded[0].NumWireLines == (bHasWireframe ? 9 : Default.NumWireLines));
	}
}
#endif // WITH_EDITOR

TEST_CASE("RenderAssets::SkeletalMeshSections::A bad section count fails to load", "[RenderAssets][SkeletalMeshSections]")
{
	// Catches: an allocation with the size of a corrupt count
	const TArray<uint8> Bytes = { 0xff, 0xff, 0xff, 0xff };
	TArray<FSkelMeshRenderSection> Loaded;
	FMemoryReader Reader(Bytes);
	FSkelMeshRenderSection::SerializeArray(Reader, Loaded, FSkelMeshRenderSectionSerializeParams());
	CHECK(Reader.IsError());
	CHECK(Loaded.IsEmpty());
}

TEST_CASE("RenderAssets::SkeletalMeshSections::A vertex is found in its section", "[RenderAssets][SkeletalMeshSections]")
{
	FSkeletalMeshLODRenderData* LOD = new FSkeletalMeshLODRenderData(/*bAddRef=*/ false);
	TRefCountPtr<FSkeletalMeshLODRenderData> LODRef(LOD);
	const uint32 VertexCounts[] = { 3, 4, 2 };
	uint32 BaseVertexIndex = 0;
	for (uint32 VertexCount : VertexCounts)
	{
		FSkelMeshRenderSection& Section = LOD->RenderSections.AddDefaulted_GetRef();
		Section.BaseVertexIndex = BaseVertexIndex;
		Section.NumVertices = VertexCount;
		Section.NumTriangles = 1;
		BaseVertexIndex += VertexCount;
	}

	struct FCase { int32 Vertex; int32 Section; int32 SectionVertex; };
	// Catches: an off by one at the first or last vertex of a section
	for (const FCase& Case : { FCase{ 0, 0, 0 }, FCase{ 2, 0, 2 }, FCase{ 3, 1, 0 }, FCase{ 6, 1, 3 }, FCase{ 7, 2, 0 }, FCase{ 8, 2, 1 } })
	{
		CAPTURE(Case.Vertex);
		int32 SectionIndex = INDEX_NONE;
		int32 SectionVertex = INDEX_NONE;
		LOD->GetSectionFromVertexIndex(Case.Vertex, SectionIndex, SectionVertex);
		CHECK(SectionIndex == Case.Section);
		CHECK(SectionVertex == Case.SectionVertex);
	}

	CHECK(LOD->GetTotalFaces() == 3);
	CHECK(LOD->NumNonClothingSections() == 3);
	CHECK(!LOD->HasClothData());
	CHECK(LOD->FindSectionIndex(LOD->RenderSections[2]) == 2);
	const FSkelMeshRenderSection OtherSection;
	CHECK(LOD->FindSectionIndex(OtherSection) == static_cast<uint32>(INDEX_NONE));
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
