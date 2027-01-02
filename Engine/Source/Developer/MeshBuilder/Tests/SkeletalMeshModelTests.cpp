// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// MeshBuild's imported skeletal mesh model. The tests are here because MeshBuild's own tests build without editor code.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR

#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Rendering/SoftSkinVertex.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SkeletalMeshLegacyCustomVersions.h"
#include "StripDataFlags.h"
#include "TestHarness.h"
#include "UObject/Package.h"

namespace UE::MeshBuild::Tests
{

namespace SkeletalMeshModelTest
{

/** Adds a LOD with the given number of sections. Each section is a triangle that is bound to its own bone. */
void AddLOD(FSkeletalMeshModel& Model, int32 NumSections)
{
	FSkeletalMeshLODModel& LODModel = *new FSkeletalMeshLODModel();
	Model.LODModels.Add(&LODModel);
	LODModel.NumTexCoords = 1;
	for (int32 SectionIndex = 0; SectionIndex < NumSections; ++SectionIndex)
	{
		FSkelMeshSection& Section = LODModel.Sections.AddDefaulted_GetRef();
		Section.MaterialIndex = uint16(SectionIndex);
		Section.OriginalDataSectionIndex = SectionIndex;
		Section.BaseIndex = SectionIndex * 3;
		Section.NumTriangles = 1;
		Section.BaseVertexIndex = SectionIndex * 3;
		Section.NumVertices = 3;
		Section.BoneMap.Add(FBoneIndexType(SectionIndex));
		LODModel.ActiveBoneIndices.Add(FBoneIndexType(SectionIndex));
		LODModel.RequiredBones.Add(FBoneIndexType(SectionIndex));
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			FSoftSkinVertex& Vertex = Section.SoftVertices.AddZeroed_GetRef();
			Vertex.Position = FVector3f(float(SectionIndex), float(Corner), 1.0f);
			Vertex.TangentX = FVector3f(1.0f, 0.0f, 0.0f);
			Vertex.TangentY = FVector3f(0.0f, 1.0f, 0.0f);
			Vertex.TangentZ = FVector4f(0.0f, 0.0f, 1.0f, 1.0f);
			Vertex.UVs[0] = FVector2f(float(Corner), 0.5f);
			Vertex.Color = FColor(10, 20, 30, uint8(Corner));
			Vertex.InfluenceWeights[0] = MAX_uint16;
			LODModel.IndexBuffer.Add(SectionIndex * 3 + Corner);
		}
	}
	LODModel.NumVertices = NumSections * 3;
	LODModel.MaxImportVertex = NumSections * 3 - 1;
	LODModel.SyncronizeUserSectionsDataArray();
	Model.InlineReductionCacheDatas.AddDefaulted_GetRef().SetCacheGeometryInfo(LODModel);
}

TArray<uint8> Save(FSkeletalMeshModel& Model)
{
	TArray<uint8> Bytes;
	FMemoryWriter Ar(Bytes, /*bIsPersistent=*/ true);
	Model.Serialize(Ar, GetTransientPackage(), {});
	return Bytes;
}

} // namespace SkeletalMeshModelTest

TEST_CASE("MeshBuild::SkeletalMeshModel::A loaded model is the same as the saved one", "[MeshBuild][SkeletalMesh]")
{
	using namespace SkeletalMeshModelTest;

	FSkeletalMeshModel Model;
	AddLOD(Model, 2);
	AddLOD(Model, 1);
	Model.GenerateNewGUID();
	const TArray<uint8> Saved = Save(Model);

	FSkeletalMeshModel Loaded;
	FMemoryReader Ar(Saved, /*bIsPersistent=*/ true);
	Loaded.Serialize(Ar, GetTransientPackage(), {});
	CHECK_FALSE(Ar.IsError());
	CHECK(Ar.AtEnd());

	CHECK(Loaded.SkeletalMeshModelGUID == Model.SkeletalMeshModelGUID);
	CHECK_FALSE(Loaded.bGuidIsHash);
	CHECK(Loaded.GetIdString() == Model.GetIdString());
	CHECK(Loaded.GetLODModelIdString() == Model.GetLODModelIdString());

	REQUIRE(Loaded.LODModels.Num() == 2);
	REQUIRE(Loaded.InlineReductionCacheDatas.Num() == 2);
	for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
	{
		const FSkeletalMeshLODModel& LODModel = Loaded.LODModels[LODIndex];
		const int32 NumSections = 2 - LODIndex;
		CHECK(LODModel.NumVertices == uint32(NumSections * 3));
		CHECK(LODModel.NumTexCoords == 1);
		CHECK(LODModel.MaxImportVertex == NumSections * 3 - 1);
		CHECK(LODModel.IndexBuffer == Model.LODModels[LODIndex].IndexBuffer);
		CHECK(LODModel.ActiveBoneIndices == Model.LODModels[LODIndex].ActiveBoneIndices);
		CHECK(LODModel.RequiredBones == Model.LODModels[LODIndex].RequiredBones);
		CHECK(LODModel.UserSectionsData.Num() == NumSections);
		CHECK(Loaded.InlineReductionCacheDatas[LODIndex].CacheLODVertexCount == uint32(NumSections * 3));
		CHECK(Loaded.InlineReductionCacheDatas[LODIndex].CacheLODTriCount == uint32(NumSections));

		REQUIRE(LODModel.Sections.Num() == NumSections);
		for (int32 SectionIndex = 0; SectionIndex < NumSections; ++SectionIndex)
		{
			const FSkelMeshSection& Section = LODModel.Sections[SectionIndex];
			CHECK(Section.MaterialIndex == SectionIndex);
			CHECK(Section.BoneMap == Model.LODModels[LODIndex].Sections[SectionIndex].BoneMap);
			REQUIRE(Section.SoftVertices.Num() == 3);
			const FSoftSkinVertex& Vertex = Section.SoftVertices[2];
			CHECK(Vertex.Position == FVector3f(float(SectionIndex), 2.0f, 1.0f));
			CHECK(Vertex.UVs[0] == FVector2f(2.0f, 0.5f));
			CHECK(Vertex.Color == FColor(10, 20, 30, 2));
			CHECK(Vertex.GetMaximumWeight() == MAX_uint16);
		}
	}

	CHECK(Save(Loaded) == Saved);
}

// Catches: old assets that lose their painted vertex colors, and a load that reads the color buffer as something else. Old versions
// saved the colors next to the vertices, in a buffer that is only there when the mesh has vertex colors.
TEST_CASE("MeshBuild::SkeletalMeshModel::The color buffer of an old model goes into its vertices", "[MeshBuild][SkeletalMesh]")
{
	using namespace SkeletalMeshModelTest;

	class FOldVersionWriter : public FMemoryWriter
	{
	public:
		explicit FOldVersionWriter(TArray<uint8>& Bytes) : FMemoryWriter(Bytes, /*bIsPersistent=*/ true)
		{
			FCustomVersionContainer Versions = FCurrentCustomVersions::GetAll();
			Versions.SetVersion(FSkeletalMeshCustomVersion::GUID, FSkeletalMeshCustomVersion::SplitModelAndRenderData - 1, TEXT("Old"));
			SetCustomVersions(Versions);
		}
		virtual void UsingCustomVersion(const FGuid&) override {}
	};

	FSkeletalMeshModel Model;
	AddLOD(Model, 2);
	FSkeletalMeshLODModel& LODModel = Model.LODModels[0];
	TArray<FColor> Colors;
	for (int32 VertexIndex = 0; VertexIndex < 6; ++VertexIndex)
	{
		Colors.Emplace(uint8(VertexIndex), 100, 200, 50);
	}

	for (const bool bHasVertexColors : { false, true })
	{
		CAPTURE(bHasVertexColors);
		TArray<uint8> Saved;
		FOldVersionWriter Writer(Saved);
		int32 Empty = 0;
		uint8 IndexSize = sizeof(uint16);
		int32 IndexElementSize = sizeof(uint16);
		FString BulkDataID(TEXT("ID"));
		bool bIsBuildDataAvailable = true;
		bool bIsBulkDataEmpty = true;
		{
			FStripDataFlags ModelStripFlags(Writer);
			Writer << LODModel.Sections;
			Writer << Empty; // User section data
			Writer << IndexSize << IndexElementSize << Empty; // Index buffer
			Writer << Empty; // Active bones
			Writer << Empty; // Imported mesh infos
			Writer << Empty; // Legacy size
			Writer << LODModel.NumVertices;
			Writer << Empty; // Required bones
			Writer << Empty; // Raw point indices
			Writer << BulkDataID << bIsBuildDataAvailable << bIsBulkDataEmpty;
			Writer << Empty; // Mesh to import vertex map
			Writer << LODModel.MaxImportVertex;
			Writer << LODModel.NumTexCoords;
		}
		{
			// A vertex buffer without vertices. Its strip flags are written by hand, because FStripDataFlags takes them from the caller only when cooking.
			uint8 GlobalStripFlags = static_cast<uint8>(FStripDataFlags::EStrippedData::AudioVisual);
			uint8 ClassStripFlags = 0;
			bool bFullPrecisionUVs = false;
			FVector MeshExtension(1.0);
			FVector MeshOrigin(2.0);
			Writer << GlobalStripFlags << ClassStripFlags;
			Writer << LODModel.NumTexCoords << bFullPrecisionUVs << MeshExtension << MeshOrigin;
			FSkinWeightVertexBuffer SkinWeights;
			Writer << SkinWeights;
		}
		if (bHasVertexColors)
		{
			FColorVertexBuffer ColorBuffer;
			ColorBuffer.InitFromColorArray(Colors);
			ColorBuffer.Serialize(Writer, /*bNeedsCPUAccess*/ false);
		}
		Writer << IndexSize << IndexElementSize << Empty; // Adjacency index buffer
		Writer << Empty; // Morph targets

		FSkeletalMeshLODModel Loaded;
		FMemoryReader Reader(Saved, /*bIsPersistent=*/ true);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		Loaded.Serialize(Reader, GetTransientPackage(), bHasVertexColors);
		REQUIRE_FALSE(Reader.IsError());
		CHECK(Reader.AtEnd());
		REQUIRE(Loaded.Sections.Num() == 2);
		REQUIRE(Loaded.Sections[0].SoftVertices.Num() == 3);
		REQUIRE(Loaded.Sections[1].SoftVertices.Num() == 3);
		for (int32 VertexIndex = 0; VertexIndex < 6; ++VertexIndex)
		{
			const FColor Expected = bHasVertexColors ? Colors[VertexIndex] : FColor(10, 20, 30, uint8(VertexIndex % 3));
			CHECK(Loaded.Sections[VertexIndex / 3].SoftVertices[VertexIndex % 3].Color == Expected);
		}
	}
}

} // namespace UE::MeshBuild::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR
