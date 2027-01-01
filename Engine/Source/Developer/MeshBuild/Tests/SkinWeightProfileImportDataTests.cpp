// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR

#include "Containers/ArrayView.h"
#include "Rendering/SkeletalMeshLODImporterData.h"
#include "Rendering/SkinWeightProfileImportData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"
#include "UObject/AnimObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"

namespace UE::MeshBuild::Tests::SkinWeightProfileImportData
{

/** Loads weights saved at the given versions. The weights start out filled, so an influence that the load leaves alone shows up. */
static FRawSkinWeight LoadWeights(const TArray<uint8>& Bytes, int32 AnimVersion, int32 UE5MainVersion)
{
	FRawSkinWeight Loaded;
	FMemory::Memset(&Loaded, 0xCD, sizeof(Loaded));

	FMemoryReader Reader(Bytes);
	Reader.SetCustomVersion(FAnimObjectVersion::GUID, AnimVersion, TEXT("Anim"));
	Reader.SetCustomVersion(FUE5MainStreamObjectVersion::GUID, UE5MainVersion, TEXT("UE5Main"));
	Reader << Loaded;

	CHECK_FALSE(Reader.IsError());
	CHECK(Reader.AtEnd());
	return Loaded;
}

/** Bone of an influence in the saved data. Each influence has its own, and the 16-bit ones don't fit in 8 bits. */
static FBoneIndexType GetBone(int32 InfluenceIndex, bool b16Bit)
{
	return static_cast<FBoneIndexType>((b16Bit ? 0x0100 : 0) + InfluenceIndex + 1);
}

// Skeletal mesh assets in every saved format have to load, so the bytes are written by hand here. Each format is loaded at the last version
// that has it or the first one, so a version check that is off by one fails. An 8-bit weight of 255 was the full weight, so it must become
// 65535: with only a shift, every vertex of an old profile would be weighted slightly too low.
TEST_CASE("MeshBuild::SkinWeightProfileImportData::Weights load from every saved format", "[MeshBuild][SkinWeightProfiles]")
{
	constexpr uint8 SmallWeights[] = { 255, 128, 1 };
	constexpr uint16 WidenedWeights[] = { 0xFFFF, 0x8080, 0x0101 };
	constexpr uint16 FullWeights[] = { 0xFFFF, 0xABCD, 0x0001 };

	int32 NumSavedInfluences = MAX_TOTAL_INFLUENCES;
	bool b16BitBones = true;
	bool b16BitWeights = false;
	int32 AnimVersion = FAnimObjectVersion::UnlimitedBoneInfluences;
	int32 UE5MainVersion = FUE5MainStreamObjectVersion::IncreasedSkinWeightPrecision - 1;

	SECTION("Eight influences with 8-bit bones")
	{
		NumSavedInfluences = EXTRA_BONE_INFLUENCES;
		b16BitBones = false;
		AnimVersion = FAnimObjectVersion::IncreaseBoneIndexLimitPerChunk - 1;
	}
	SECTION("Eight influences with 16-bit bones")
	{
		NumSavedInfluences = EXTRA_BONE_INFLUENCES;
		AnimVersion = FAnimObjectVersion::IncreaseBoneIndexLimitPerChunk;
	}
	SECTION("All influences, with 8-bit weights")
	{
	}
	SECTION("All influences, with 16-bit weights")
	{
		b16BitWeights = true;
		UE5MainVersion = FUE5MainStreamObjectVersion::IncreasedSkinWeightPrecision;
	}

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	for (int32 InfluenceIndex = 0; InfluenceIndex < NumSavedInfluences; ++InfluenceIndex)
	{
		FBoneIndexType Bone = GetBone(InfluenceIndex, b16BitBones);
		if (b16BitBones)
		{
			Writer << Bone;
		}
		else
		{
			uint8 SmallBone = static_cast<uint8>(Bone);
			Writer << SmallBone;
		}
		if (b16BitWeights)
		{
			uint16 Weight = FullWeights[InfluenceIndex % UE_ARRAY_COUNT(FullWeights)];
			Writer << Weight;
		}
		else
		{
			uint8 SmallWeight = SmallWeights[InfluenceIndex % UE_ARRAY_COUNT(SmallWeights)];
			Writer << SmallWeight;
		}
	}

	const TConstArrayView<uint16> Expected = b16BitWeights ? MakeArrayView(FullWeights) : MakeArrayView(WidenedWeights);
	const FRawSkinWeight Loaded = LoadWeights(Bytes, AnimVersion, UE5MainVersion);
	for (int32 InfluenceIndex = 0; InfluenceIndex < MAX_TOTAL_INFLUENCES; ++InfluenceIndex)
	{
		CAPTURE(InfluenceIndex);
		const bool bSaved = InfluenceIndex < NumSavedInfluences;
		CHECK(Loaded.InfluenceBones[InfluenceIndex] == (bSaved ? GetBone(InfluenceIndex, b16BitBones) : 0));
		CHECK(Loaded.InfluenceWeights[InfluenceIndex] == (bSaved ? Expected[InfluenceIndex % Expected.Num()] : 0));
	}
}

// The profile is stored in the imported model of a skeletal mesh asset. The mesh build chunks the mesh again from the imported influences, so
// both lists have to survive a save, with every bit of the bones and weights.
TEST_CASE("MeshBuild::SkinWeightProfileImportData::A profile saves and loads all its weights", "[MeshBuild][SkinWeightProfiles]")
{
	FImportedSkinWeightProfileData Saved;
	for (int32 VertexIndex = 0; VertexIndex < 2; ++VertexIndex)
	{
		FRawSkinWeight& Weights = Saved.SkinWeights.AddZeroed_GetRef();
		for (int32 InfluenceIndex = 0; InfluenceIndex < MAX_TOTAL_INFLUENCES; ++InfluenceIndex)
		{
			Weights.InfluenceBones[InfluenceIndex] = static_cast<FBoneIndexType>(0x1234 + VertexIndex * 0x100 + InfluenceIndex);
			Weights.InfluenceWeights[InfluenceIndex] = static_cast<uint16>(0xABCD - VertexIndex * 0x100 - InfluenceIndex);
		}
	}
	SkeletalMeshImportData::FVertInfluence& Influence = Saved.SourceModelInfluences.AddZeroed_GetRef();
	Influence.Weight = 0.25f;
	Influence.VertIndex = 70000;
	Influence.BoneIndex = 300;

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Writer << Saved;

	FImportedSkinWeightProfileData Loaded;
	FMemoryReader Reader(Bytes);
	Reader.SetCustomVersions(Writer.GetCustomVersions());
	Reader << Loaded;

	CHECK_FALSE(Reader.IsError());
	CHECK(Reader.AtEnd());
	REQUIRE(Loaded.SkinWeights.Num() == Saved.SkinWeights.Num());
	CHECK(FMemory::Memcmp(Loaded.SkinWeights.GetData(), Saved.SkinWeights.GetData(), Saved.SkinWeights.Num() * sizeof(FRawSkinWeight)) == 0);
	REQUIRE(Loaded.SourceModelInfluences.Num() == 1);
	CHECK(Loaded.SourceModelInfluences[0].Weight == 0.25f);
	CHECK(Loaded.SourceModelInfluences[0].VertIndex == 70000);
	CHECK(Loaded.SourceModelInfluences[0].BoneIndex == 300);
}

} // namespace UE::MeshBuild::Tests::SkinWeightProfileImportData

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR
