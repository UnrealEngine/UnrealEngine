// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "MeshBatch.h"

#include "TestHarness.h"

TEST_CASE("RenderScene::MeshBatch::Defaults", "[RenderScene][MeshBatch]")
{
	const FMeshBatch Mesh;

	// A mesh batch starts with one element, drawn in the world depth group as a triangle list.
	REQUIRE(Mesh.Elements.Num() == 1);
	CHECK(Mesh.DepthPriorityGroup == 0); // SDPG_World
	CHECK(Mesh.Type == PT_TriangleList);
	CHECK(Mesh.CastShadow);
	CHECK(Mesh.bUseForMaterial);
	CHECK(!Mesh.BatchHitProxyId.IsValid());

	const FMeshBatchElement& Element = Mesh.Elements[0];
	CHECK(Element.PrimitiveIdMode == PrimID_FromPrimitiveSceneInfo);
	CHECK(Element.NumInstances == 1);
	CHECK(Element.PrimitiveUniformBuffer == nullptr);
	CHECK(Element.PrimitiveUniformBufferResource == nullptr);
}

TEST_CASE("RenderScene::MeshBatch::NumPrimitives", "[RenderScene][MeshBatch]")
{
	FMeshBatch Mesh;
	Mesh.Elements[0].NumPrimitives = 10;
	Mesh.Elements[0].NumInstances = 3;
	CHECK(Mesh.GetNumPrimitives() == 30);
	CHECK(Mesh.HasAnyDrawCalls());

	// Instance runs [0, 1] and [4, 4] are three instances; NumInstances counts the runs.
	uint32 Runs[] = { 0, 1, 4, 4 };
	Mesh.Elements[0].InstanceRuns = Runs;
	Mesh.Elements[0].bIsInstanceRuns = true;
	Mesh.Elements[0].NumInstances = 2;
	CHECK(Mesh.GetNumPrimitives() == 30);

	// No primitives and no indirect arguments: nothing to draw.
	FMeshBatch Empty;
	Empty.Elements[0].NumPrimitives = 0;
	CHECK(!Empty.HasAnyDrawCalls());
}

TEST_CASE("RenderScene::HitProxyId::Color", "[RenderScene][HitProxyId]")
{
	// The ID survives the round trip through the hit proxy buffer's color.
	const FColor Color(0x12, 0x34, 0x56, 0x78);
	const FHitProxyId Id(Color);
	CHECK(Id.GetColor() == Color);
	CHECK(Id.IsValid());
	CHECK(Id == FHitProxyId(Color));

	CHECK(!FHitProxyId().IsValid());
	CHECK(!FHitProxyId::InvisibleHitProxyId.IsValid());
	CHECK(FHitProxyId::InvisibleHitProxyId != FHitProxyId());
	CHECK(!FHitProxyId::InvisibleHitProxyId.AlwaysAllowsTranslucentPrimitives());
}

#endif // WITH_LOW_LEVEL_TESTS
