// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "RawIndexBuffer.h"
#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/PositionVertexBuffer.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"

namespace UE::RenderAssets::Tests
{

// The static mesh index and vertex buffers moved from Engine to RenderAssets for layer 1. Their serialized bytes are part
// of every saved and cooked mesh, so these tests pin them. This executable links RenderAssets without Engine.

TEST_CASE("RenderAssets::MeshBuffers::A 16-bit index buffer serializes unchanged", "[RenderAssets][MeshBuffers]")
{
	FRawStaticIndexBuffer Buffer(true);
	Buffer.SetIndices({ 0, 1, 2 }, EIndexBufferStride::Force16Bit);

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Buffer.Serialize(Writer, true);

	// b32Bit, then the bulk index bytes (element size, count, data), then bShouldExpandTo32Bit
	const TArray<uint8> Expected = {
		0, 0, 0, 0,
		1, 0, 0, 0,
		6, 0, 0, 0,
		0, 0, 1, 0, 2, 0,
		0, 0, 0, 0 };
	REQUIRE(Bytes == Expected);

	FRawStaticIndexBuffer Loaded(true);
	FMemoryReader Reader(Bytes);
	Loaded.Serialize(Reader, true);
	TArray<uint32> Indices;
	Loaded.GetCopy(Indices);
	CHECK(Indices == TArray<uint32>({ 0, 1, 2 }));
	CHECK(!Loaded.Is32Bit());
}

TEST_CASE("RenderAssets::MeshBuffers::A color vertex buffer serializes unchanged", "[RenderAssets][MeshBuffers]")
{
	FColorVertexBuffer Buffer;
	Buffer.InitFromColorArray({ FColor(1, 2, 3, 4), FColor(5, 6, 7, 8) });

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Buffer.Serialize(Writer, true);

	// The strip flags, the stride and vertex count, then the bulk colors (element size, count, data)
	const TArray<uint8> Expected = {
		0, 0,
		4, 0, 0, 0,
		2, 0, 0, 0,
		4, 0, 0, 0,
		2, 0, 0, 0,
		3, 2, 1, 4, 7, 6, 5, 8 };
	REQUIRE(Bytes == Expected);

	FColorVertexBuffer Loaded;
	FMemoryReader Reader(Bytes);
	Loaded.Serialize(Reader, true);
	REQUIRE(Loaded.GetNumVertices() == 2);
	CHECK(Loaded.VertexColor(0) == FColor(1, 2, 3, 4));
	CHECK(Loaded.VertexColor(1) == FColor(5, 6, 7, 8));
	Buffer.CleanUp();
	Loaded.CleanUp();
}

TEST_CASE("RenderAssets::MeshBuffers::A position vertex buffer serializes unchanged", "[RenderAssets][MeshBuffers]")
{
	FPositionVertexBuffer Buffer;
	Buffer.Init(TArray<FVector3f>{ FVector3f(1, 0, 0), FVector3f(0, 0, 2) });

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Buffer.Serialize(Writer, true);

	// The stride and vertex count, then the bulk positions (element size, count, data)
	const TArray<uint8> Expected = {
		12, 0, 0, 0,
		2, 0, 0, 0,
		12, 0, 0, 0,
		2, 0, 0, 0,
		0, 0, 128, 63, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 64 };
	REQUIRE(Bytes == Expected);

	FPositionVertexBuffer Loaded;
	FMemoryReader Reader(Bytes);
	Loaded.Serialize(Reader, true);
	REQUIRE(Loaded.GetNumVertices() == 2);
	CHECK(Loaded.VertexPosition(0) == FVector3f(1, 0, 0));
	CHECK(Loaded.VertexPosition(1) == FVector3f(0, 0, 2));
	Buffer.CleanUp();
	Loaded.CleanUp();
}

TEST_CASE("RenderAssets::MeshBuffers::A static mesh vertex buffer serializes unchanged", "[RenderAssets][MeshBuffers]")
{
	FStaticMeshVertexBuffer Buffer;
	Buffer.Init(1, 1);
	Buffer.SetVertexTangents(0, FVector3f(1, 0, 0), FVector3f(0, 1, 0), FVector3f(0, 0, 1));
	Buffer.SetVertexUV(0, 0, FVector2f(0.5f, 1.0f));

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Buffer.Serialize(Writer, true);

	// The strip flags, the texcoord and vertex counts, the two precision flags, then the bulk packed tangents
	// (TangentX and TangentZ with the basis sign) and the bulk half precision UVs
	const TArray<uint8> Expected = {
		0, 0,
		1, 0, 0, 0,
		1, 0, 0, 0,
		0, 0, 0, 0,
		0, 0, 0, 0,
		8, 0, 0, 0,
		1, 0, 0, 0,
		127, 0, 0, 127, 0, 0, 127, 127,
		4, 0, 0, 0,
		1, 0, 0, 0,
		0, 56, 0, 60 };
	REQUIRE(Bytes == Expected);

	FStaticMeshVertexBuffer Loaded;
	FMemoryReader Reader(Bytes);
	Loaded.Serialize(Reader, true);
	REQUIRE(Loaded.GetNumVertices() == 1);
	REQUIRE(Loaded.GetNumTexCoords() == 1);
	CHECK(Loaded.VertexTangentX(0) == Buffer.VertexTangentX(0));
	CHECK(Loaded.VertexTangentZ(0) == Buffer.VertexTangentZ(0));
	CHECK(Loaded.GetVertexUV(0, 0) == FVector2f(0.5f, 1.0f));
	Buffer.CleanUp();
	Loaded.CleanUp();
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
