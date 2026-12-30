// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/RenderCommandPipes.h"
#include "Rendering/SkeletalMeshAttributeVertexBuffer.h"
#include "Rendering/SkeletalMeshDuplicatedVerticesBuffer.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"

namespace UE::RenderAssets::Tests
{

// The bytes of these buffers are part of cooked skeletal mesh data, so the tests pin them.

TEST_CASE("RenderAssets::SkeletalMeshBuffers::Vertex data keeps its first vertices when it is resized", "[RenderAssets][SkeletalMeshBuffers]")
{
	TSkeletalMeshVertexData<uint32> Data;
	Data.ResizeBuffer(3);
	Data[0] = 10;
	Data[1] = 11;
	Data[2] = 12;

	Data.ResizeBuffer(2);
	CHECK(Data.GetNumVertices() == 2);

	Data.ResizeBuffer(4);
	CHECK(Data.GetNumVertices() == 4);
	CHECK(Data.GetStride() == sizeof(uint32));
	CHECK(Data[0] == 10);
	CHECK(Data[1] == 11);
}

TEST_CASE("RenderAssets::SkeletalMeshBuffers::Duplicated vertices serialize to the cooked layout", "[RenderAssets][SkeletalMeshBuffers]")
{
	SECTION("Vertices that share a position")
	{
		// Vertices 0 and 2 share a position, and vertex 1 is alone
		FDuplicatedVerticesBuffer Buffer;
		Buffer.Init(3, { { 0, { 2 } }, { 2, { 0 } } });
		CHECK(Buffer.bHasOverlappingVertices);

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		Writer << Buffer;

		// The count and the duplicates, then the count and each vertex's length and first index into the duplicates
		const TArray<uint8> Expected = {
			2, 0, 0, 0,
			2, 0, 0, 0,
			0, 0, 0, 0,
			3, 0, 0, 0,
			1, 0, 0, 0, 0, 0, 0, 0,
			0, 0, 0, 0, 1, 0, 0, 0,
			1, 0, 0, 0, 1, 0, 0, 0 };
		REQUIRE(Bytes == Expected);

		FDuplicatedVerticesBuffer Loaded;
		FMemoryReader Reader(Bytes);
		Reader << Loaded;
		CHECK(Reader.Tell() == Bytes.Num());
		REQUIRE(Loaded.DupVertData.Num() == 2);
		CHECK(Loaded.DupVertData[0] == 2);
		CHECK(Loaded.DupVertData[1] == 0);
		REQUIRE(Loaded.DupVertIndexData.Num() == 3);
		CHECK(Loaded.DupVertIndexData[1].Length == 0);
		CHECK(Loaded.DupVertIndexData[2].Length == 1);
		CHECK(Loaded.DupVertIndexData[2].Index == 1);
	}

	SECTION("No shared positions")
	{
		FDuplicatedVerticesBuffer Buffer;
		Buffer.Init(2, {});
		CHECK(!Buffer.bHasOverlappingVertices);

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		Writer << Buffer;

		// One zero stands in for the duplicates, as an RHI buffer can't be empty
		const TArray<uint8> Expected = {
			1, 0, 0, 0,
			0, 0, 0, 0,
			2, 0, 0, 0,
			0, 0, 0, 0, 0, 0, 0, 0,
			0, 0, 0, 0, 0, 0, 0, 0 };
		CHECK(Bytes == Expected);
	}
}

TEST_CASE("RenderAssets::SkeletalMeshBuffers::Vertex attributes serialize to the cooked layout", "[RenderAssets][SkeletalMeshBuffers]")
{
	struct FCase
	{
		EPixelFormat PixelFormat;
		int32 NumVertices;
		int32 NumComponents;
		TArray<float> Values;
		TArray<uint8> Expected;
	};

	// The component count, pixel format and bytes per component, the bytes per vertex, then the bulk values (element size,
	// count in bytes, data). The 8 bit values are clamped to 0..1.
	const FCase Cases[] = {
		{ PF_R8, 2, 2, { 0.0f, 1.0f, 0.5f, 2.0f }, {
			2, 0, 0, 0,
			71, 0, 0, 0,
			1, 0, 0, 0,
			2, 0, 0, 0,
			1, 0, 0, 0,
			4, 0, 0, 0,
			0, 255, 127, 255 } },
		{ PF_R16F, 2, 1, { 1.0f, -2.0f }, {
			1, 0, 0, 0,
			21, 0, 0, 0,
			2, 0, 0, 0,
			2, 0, 0, 0,
			1, 0, 0, 0,
			4, 0, 0, 0,
			0, 60, 0, 192 } },
		{ PF_R32_FLOAT, 1, 3, { 1.0f, -2.0f, 0.5f }, {
			3, 0, 0, 0,
			13, 0, 0, 0,
			4, 0, 0, 0,
			12, 0, 0, 0,
			1, 0, 0, 0,
			12, 0, 0, 0,
			0, 0, 128, 63, 0, 0, 0, 192, 0, 0, 0, 63 } },
	};

	for (const FCase& Case : Cases)
	{
		CAPTURE(static_cast<int32>(Case.PixelFormat));
		FSkeletalMeshAttributeVertexBuffer Buffer;
		Buffer.Init(Case.PixelFormat, Case.NumVertices, Case.NumComponents, Case.Values);

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		Writer << Buffer;
		REQUIRE(Bytes == Case.Expected);

		FSkeletalMeshAttributeVertexBuffer Loaded;
		FMemoryReader Reader(Bytes);
		Reader << Loaded;
		CHECK(!Reader.IsError());
		CHECK(Reader.Tell() == Bytes.Num());
		CHECK(Loaded.GetResourceSize() == Buffer.GetResourceSize());

		const FSkeletalMeshAttributeVertexBuffer::FCPUData CPUData = Loaded.GetCPUData();
		CHECK(CPUData.PixelFormat == Case.PixelFormat);
		REQUIRE(CPUData.Data);
		CHECK(CPUData.Data->GetNumVertices() == static_cast<uint32>(Case.NumVertices));

		TArray<uint8> SavedAgain;
		FMemoryWriter SecondWriter(SavedAgain);
		SecondWriter << Loaded;
		CHECK(SavedAgain == Bytes);

		Loaded.CleanUp();
		CHECK(Loaded.GetResourceSize() == 0);
	}
}

TEST_CASE("RenderAssets::SkeletalMeshBuffers::Vertex attributes with a bad format fail to load", "[RenderAssets][SkeletalMeshBuffers]")
{
	// PF_R16F with four bytes per component
	const TArray<uint8> Bytes = {
		1, 0, 0, 0,
		21, 0, 0, 0,
		4, 0, 0, 0,
		4, 0, 0, 0,
		1, 0, 0, 0,
		0, 0, 0, 0 };

	FSkeletalMeshAttributeVertexBuffer Loaded;
	FMemoryReader Reader(Bytes);
	Reader << Loaded;
	CHECK(Reader.IsError());
	CHECK(Loaded.GetCPUData().Data == nullptr);
}

TEST_CASE("RenderAssets::SkeletalMeshBuffers::The skeletal mesh render command pipe is registered", "[RenderAssets][SkeletalMeshBuffers]")
{
	// A pipe gets its index only once rendering starts, which this program never does
	CHECK(FStringView(UE::RenderCommandPipe::SkeletalMesh.GetName()) == TEXTVIEW("SkeletalMesh"));
	CHECK(IConsoleManager::Get().FindConsoleVariable(TEXT("r.RenderCommandPipe.SkeletalMesh")) != nullptr);
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
