// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "DistanceFieldVolumeData.h"
#include "MeshCardRepresentation.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"

#include <cstring>

namespace UE::RenderAssets::Tests
{

// The distance field and card representation data moved from Engine to RenderAssets for layer 1. Their serialized bytes
// are in every mesh's derived data, so these tests pin them. This executable links RenderAssets without Engine.

namespace MeshDerivedData
{
	template<typename T>
	void Append(TArray<uint8>& Bytes, T Value)
	{
		const int32 Offset = Bytes.AddUninitialized(sizeof(T));
		std::memcpy(Bytes.GetData() + Offset, &Value, sizeof(T));
	}

	void AppendVector3f(TArray<uint8>& Bytes, const FVector3f& Value)
	{
		Append(Bytes, Value.X);
		Append(Bytes, Value.Y);
		Append(Bytes, Value.Z);
	}
}

// Saving bulk data needs the editor-side bulk data; runtime bulk data only loads
#if !USE_RUNTIME_BULKDATA
TEST_CASE("RenderAssets::MeshDerivedData::Distance field volume data serializes unchanged", "[RenderAssets][MeshDerivedData]")
{
	using namespace MeshDerivedData;

	FDistanceFieldVolumeData Data;
	Data.LocalSpaceMeshBounds = FBox3f(FVector3f(-1.0f, -2.0f, -3.0f), FVector3f(4.0f, 5.0f, 6.0f));
	Data.bMostlyTwoSided = true;
	Data.Mips[0].IndirectionDimensions = FInt32Vector(2, 3, 4);
	Data.Mips[0].NumDistanceFieldBricks = 7;
	Data.Mips[0].VolumeToVirtualUVScale = FVector3f(0.5f, 0.25f, 0.125f);
	Data.Mips[0].VolumeToVirtualUVAdd = FVector3f(1.0f, 2.0f, 3.0f);
	Data.Mips[0].DistanceFieldToVolumeScaleBias = FVector2f(8.0f, -8.0f);
	Data.Mips[0].BulkOffset = 16;
	Data.Mips[0].BulkSize = 32;
	Data.AlwaysLoadedMip = { 9, 8, 7 };
	const uint8 StreamedBytes[] = { 1, 2, 3, 4 };
	Data.StreamableMips.Lock(LOCK_READ_WRITE);
	std::memcpy(Data.StreamableMips.Realloc(UE_ARRAY_COUNT(StreamedBytes)), StreamedBytes, UE_ARRAY_COUNT(StreamedBytes));
	Data.StreamableMips.Unlock();

	// Persistent, like the derived data cache archives; bulk data is skipped otherwise
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
	Data.Serialize(Writer, nullptr);

	// The bounds (min, max, valid), bMostlyTwoSided, the three mips, then AlwaysLoadedMip; the streamed mips follow inline
	TArray<uint8> Expected;
	AppendVector3f(Expected, FVector3f(-1.0f, -2.0f, -3.0f));
	AppendVector3f(Expected, FVector3f(4.0f, 5.0f, 6.0f));
	Append<uint8>(Expected, 1);
	Append<uint32>(Expected, 1);
	for (const FSparseDistanceFieldMip& Mip : Data.Mips)
	{
		Append<int32>(Expected, Mip.IndirectionDimensions.X);
		Append<int32>(Expected, Mip.IndirectionDimensions.Y);
		Append<int32>(Expected, Mip.IndirectionDimensions.Z);
		Append<int32>(Expected, Mip.NumDistanceFieldBricks);
		AppendVector3f(Expected, Mip.VolumeToVirtualUVScale);
		AppendVector3f(Expected, Mip.VolumeToVirtualUVAdd);
		Append(Expected, Mip.DistanceFieldToVolumeScaleBias.X);
		Append(Expected, Mip.DistanceFieldToVolumeScaleBias.Y);
		Append<uint32>(Expected, Mip.BulkOffset);
		Append<uint32>(Expected, Mip.BulkSize);
	}
	Append<int32>(Expected, 3);
	Append<uint8>(Expected, 9);
	Append<uint8>(Expected, 8);
	Append<uint8>(Expected, 7);

	REQUIRE(Bytes.Num() > Expected.Num());
	CHECK(TArray<uint8>(Bytes.GetData(), Expected.Num()) == Expected);

	FDistanceFieldVolumeData Loaded;
	FMemoryReader Reader(Bytes, /*bIsPersistent*/ true);
	Loaded.Serialize(Reader, nullptr);
	CHECK(Reader.Tell() == Bytes.Num());
	CHECK(Loaded.LocalSpaceMeshBounds == Data.LocalSpaceMeshBounds);
	CHECK(Loaded.bMostlyTwoSided);
	CHECK(Loaded.Mips[0].IndirectionDimensions == FInt32Vector(2, 3, 4));
	CHECK(Loaded.Mips[0].BulkSize == 32);
	CHECK(Loaded.AlwaysLoadedMip == Data.AlwaysLoadedMip);
	REQUIRE(Loaded.StreamableMips.GetBulkDataSize() == UE_ARRAY_COUNT(StreamedBytes));
	CHECK(std::memcmp(Loaded.StreamableMips.LockReadOnly(), StreamedBytes, UE_ARRAY_COUNT(StreamedBytes)) == 0);
	Loaded.StreamableMips.Unlock();
	CHECK(Loaded.IsValid());
	CHECK(Loaded.GetId() != Data.GetId());
}

#endif // !USE_RUNTIME_BULKDATA

TEST_CASE("RenderAssets::MeshDerivedData::Card representation data serializes unchanged", "[RenderAssets][MeshDerivedData]")
{
	using namespace MeshDerivedData;

	FMeshCardsBuildData Data;
	Data.Bounds = FBox(FVector(-10.0, -20.0, -30.0), FVector(10.0, 20.0, 30.0));
	Data.bMostlyTwoSided = true;
	MeshCardRepresentation::SetCardsFromBounds(Data, ELumenCardDilationMode::DilateOneTexel);
	REQUIRE(Data.CardBuildData.Num() == 6);

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Writer << Data;

	// The bounds (min, max, valid), bMostlyTwoSided, then each card's OBB (axes, origin, extent) and direction index.
	// The dilation mode isn't serialized.
	TArray<uint8> Expected;
	for (double Value : { -10.0, -20.0, -30.0, 10.0, 20.0, 30.0 })
	{
		Append(Expected, Value);
	}
	Append<uint8>(Expected, 1);
	Append<uint32>(Expected, 1);
	Append<int32>(Expected, 6);
	for (const FLumenCardBuildData& Card : Data.CardBuildData)
	{
		AppendVector3f(Expected, Card.OBB.AxisX);
		AppendVector3f(Expected, Card.OBB.AxisY);
		AppendVector3f(Expected, Card.OBB.AxisZ);
		AppendVector3f(Expected, Card.OBB.Origin);
		AppendVector3f(Expected, Card.OBB.Extent);
		Append<uint8>(Expected, Card.AxisAlignedDirectionIndex);
	}
	REQUIRE(Bytes == Expected);

	FMeshCardsBuildData Loaded;
	FMemoryReader Reader(Bytes);
	Reader << Loaded;
	CHECK(Loaded.Bounds == Data.Bounds);
	CHECK(Loaded.bMostlyTwoSided);
	REQUIRE(Loaded.CardBuildData.Num() == 6);
	for (int32 Index = 0; Index < 6; ++Index)
	{
		CHECK(Loaded.CardBuildData[Index].OBB.Origin == Data.CardBuildData[Index].OBB.Origin);
		CHECK(Loaded.CardBuildData[Index].AxisAlignedDirectionIndex == Index);
		CHECK(Loaded.CardBuildData[Index].DilationMode == ELumenCardDilationMode::Disabled);
	}
}

TEST_CASE("RenderAssets::MeshDerivedData::Cards from bounds face each axis direction", "[RenderAssets][MeshDerivedData]")
{
	for (uint32 Index = 0; Index < 6; ++Index)
	{
		const FVector3f Direction = MeshCardRepresentation::GetAxisAlignedDirection(Index);
		CHECK(MeshCardRepresentation::GetAxisAlignedDirectionIndex(Direction) == int32(Index));
	}
	CHECK(MeshCardRepresentation::GetAxisAlignedDirectionIndex(FVector3f(1.0f, 1.0f, 0.0f).GetSafeNormal()) == INDEX_NONE);

	FMeshCardsBuildData Data;
	Data.Bounds = FBox(FVector(0.0), FVector(2.0, 4.0, 6.0));
	MeshCardRepresentation::SetCardsFromBounds(Data);
	REQUIRE(Data.CardBuildData.Num() == 6);

	// The +Z card covers the X/Y extent and sits 5 units out from the center along Z.
	const FLumenCardOBBf& PlusZ = Data.CardBuildData[5].OBB;
	CHECK(PlusZ.AxisZ == FVector3f(0.0f, 0.0f, 1.0f));
	CHECK(PlusZ.Origin.Equals(FVector3f(1.0f, 2.0f, 8.0f)));
	CHECK(PlusZ.Extent.Z == 8.0f);

	Data.FitToNewBounds(FBox(FVector(0.0), FVector(4.0, 8.0, 12.0)));
	CHECK(Data.Bounds.GetExtent().Equals(FVector(3.0, 5.0, 7.0)));
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
