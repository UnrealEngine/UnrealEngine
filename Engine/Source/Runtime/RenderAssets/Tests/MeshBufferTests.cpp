// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Components.h"
#include "CoreTypes.h"
#include "RawIndexBuffer.h"
#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/PositionVertexBuffer.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "Rendering/StaticMeshVertexBuffers.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StaticMeshSection.h"
#include "TestHarness.h"
#include "UObject/RenderingObjectVersion.h"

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

TEST_CASE("RenderAssets::MeshBuffers::A static mesh section serializes unchanged", "[RenderAssets][MeshBuffers]")
{
	FStaticMeshSection Section;
	Section.MaterialIndex = 2;
	Section.FirstIndex = 3;
	Section.NumTriangles = 4;
	Section.MinVertexIndex = 5;
	Section.MaxVertexIndex = 6;
	Section.bEnableCollision = true;
	Section.bCastShadow = false;
	Section.bForceOpaque = true;
	Section.bVisibleInRayTracing = false;
	Section.bAffectDistanceFieldLighting = true;
#if WITH_EDITORONLY_DATA
	Section.UVDensities[0] = 1.0f;
	Section.Weights[0] = 2.0f;
#endif

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Writer << Section;

	// The indices and ranges, then bEnableCollision, bCastShadow and bForceOpaque, the editor-only UV densities and
	// weights (interleaved per texture coordinate), then bVisibleInRayTracing and bAffectDistanceFieldLighting
	TArray<uint8> Expected = {
		2, 0, 0, 0,
		3, 0, 0, 0,
		4, 0, 0, 0,
		5, 0, 0, 0,
		6, 0, 0, 0,
		1, 0, 0, 0,
		0, 0, 0, 0,
		1, 0, 0, 0 };
#if WITH_EDITORONLY_DATA
	Expected.Append({ 0, 0, 128, 63, 0, 0, 0, 64 });
	Expected.AddZeroed((MAX_STATIC_TEXCOORDS - 1) * 8);
#endif
	Expected.Append({
		0, 0, 0, 0,
		1, 0, 0, 0 });
	REQUIRE(Bytes == Expected);

	FStaticMeshSection Loaded;
	FMemoryReader Reader(Bytes);
	Reader.SetCustomVersion(FRenderingObjectVersion::GUID, FRenderingObjectVersion::LatestVersion, TEXT("Dev-Rendering"));
	Reader << Loaded;
	CHECK(Loaded.MaterialIndex == 2);
	CHECK(Loaded.MaxVertexIndex == 6);
	CHECK(Loaded.bEnableCollision);
	CHECK(!Loaded.bCastShadow);
	CHECK(Loaded.bForceOpaque);
	CHECK(!Loaded.bVisibleInRayTracing);
	CHECK(Loaded.bAffectDistanceFieldLighting);
	CHECK(Reader.Tell() == Bytes.Num());
}

TEST_CASE("RenderAssets::MeshBuffers::InitComponentVF binds the three vertex buffers", "[RenderAssets][MeshBuffers]")
{
	// One vertex with two texture coordinates and a color, so each buffer binds itself rather than a default
	FStaticMeshVertexBuffers Buffers;
	Buffers.PositionVertexBuffer.Init(TArray<FVector3f>{ FVector3f(0, 0, 0) });
	Buffers.StaticMeshVertexBuffer.Init(1, 2);
	Buffers.ColorVertexBuffer.InitFromColorArray({ FColor(1, 2, 3, 4) });
	FStaticMeshDataType Data;
	Buffers.InitComponentVF(nullptr, 1, false, Data);
	CHECK(Data.PositionComponent.VertexBuffer == &Buffers.PositionVertexBuffer);
	CHECK(Data.ColorComponent.VertexBuffer == &Buffers.ColorVertexBuffer);
	CHECK(Data.LightMapCoordinateIndex == 1);

	// With an override, the default color buffer is bound in place of the mesh's own colors
	FStaticMeshDataType OverrideData;
	Buffers.InitComponentVF(nullptr, 0, true, OverrideData);
	CHECK(OverrideData.ColorComponent.VertexBuffer != &Buffers.ColorVertexBuffer);
	Buffers.PositionVertexBuffer.CleanUp();
	Buffers.StaticMeshVertexBuffer.CleanUp();
	Buffers.ColorVertexBuffer.CleanUp();
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
