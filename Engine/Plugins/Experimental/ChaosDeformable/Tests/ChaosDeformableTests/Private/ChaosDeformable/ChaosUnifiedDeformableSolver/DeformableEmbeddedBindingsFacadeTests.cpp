// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "ChaosUnifiedDeformableSolver/DeformableEmbeddedBindingsFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Misc/Guid.h"

// Test: FDeformableEmbeddedBindingsFacade schema, round trip and id format
// Setup: Empty and populated FManagedArrayCollection
// Verify: Mutable facade defines its schema; embeddings round trip; invalid reads leave outputs untouched
TEST_CASE("DeformableEmbeddedBindingsFacade", "[ChaosDeformable][Bindings][unit]")
{
	using UE::Chaos::Deformable::FDeformableEmbeddedBindingsFacade;

	SECTION("ConstFacadeOnEmptyCollectionIsInvalid")
	{
		const FManagedArrayCollection Collection;
		const FDeformableEmbeddedBindingsFacade Facade(Collection);
		CHECK(Facade.IsConst());
		CHECK_FALSE(Facade.IsValid());
		CHECK(Facade.NumEmbeddings() == 0);
	}

	SECTION("MutableFacadeDefinesSchema")
	{
		FManagedArrayCollection Collection;
		const FDeformableEmbeddedBindingsFacade Facade(Collection);
		CHECK_FALSE(Facade.IsConst());
		CHECK(Facade.IsValid());
		CHECK(Collection.HasGroup(FDeformableEmbeddedBindingsFacade::GroupName));
		CHECK(Facade.NumEmbeddings() == 0);
	}

	SECTION("AddGetRoundTrip")
	{
		FManagedArrayCollection Collection;
		FDeformableEmbeddedBindingsFacade Facade(Collection);
		const FGuid GuidA = FGuid::NewGuid();
		const FGuid GuidB = FGuid::NewGuid();
		CHECK(Facade.AddEmbedding(GuidA, TEXT("MeshA"), 0) == 0);
		CHECK(Facade.AddEmbedding(GuidB, TEXT("MeshB"), 2) == 1);
		REQUIRE(Facade.NumEmbeddings() == 2);

		FGuid OutGuid;
		FString OutMeshId;
		int32 OutLOD = INDEX_NONE;
		Facade.GetEmbedding(1, OutGuid, OutMeshId, OutLOD);
		CHECK(OutGuid == GuidB);
		CHECK(OutMeshId == TEXT("MeshB"));
		CHECK(OutLOD == 2);
	}

	SECTION("ConstFacadeReadsMutableData")
	{
		FManagedArrayCollection Collection;
		const FGuid Guid = FGuid::NewGuid();
		FDeformableEmbeddedBindingsFacade(Collection).AddEmbedding(Guid, TEXT("Mesh"), 1);

		const FManagedArrayCollection& ConstCollection = Collection;
		const FDeformableEmbeddedBindingsFacade ConstFacade(ConstCollection);
		REQUIRE(ConstFacade.IsValid());
		REQUIRE(ConstFacade.NumEmbeddings() == 1);
		FGuid OutGuid;
		FString OutMeshId;
		int32 OutLOD = INDEX_NONE;
		ConstFacade.GetEmbedding(0, OutGuid, OutMeshId, OutLOD);
		CHECK(OutGuid == Guid);
		CHECK(OutLOD == 1);
	}

	SECTION("InvalidIndexLeavesOutputsUntouched")
	{
		FManagedArrayCollection Collection;
		FDeformableEmbeddedBindingsFacade Facade(Collection);
		Facade.AddEmbedding(FGuid::NewGuid(), TEXT("Mesh"), 0);

		const FGuid SentinelGuid(1, 2, 3, 4);
		FGuid OutGuid = SentinelGuid;
		FString OutMeshId = TEXT("Sentinel");
		int32 OutLOD = 42;
		Facade.GetEmbedding(5, OutGuid, OutMeshId, OutLOD);
		Facade.GetEmbedding(INDEX_NONE, OutGuid, OutMeshId, OutLOD);
		CHECK(OutGuid == SentinelGuid);
		CHECK(OutMeshId == TEXT("Sentinel"));
		CHECK(OutLOD == 42);
	}

	SECTION("MakeBindingMeshIdFormat")
	{
		const FGuid Guid(0x1, 0x2, 0x3, 0x4);
		const FName MeshId = FDeformableEmbeddedBindingsFacade::MakeBindingMeshId(Guid, TEXT("Body"));
		CHECK(MeshId.ToString() == FString(TEXT("Body_")) + Guid.ToString(EGuidFormats::Digits));
		CHECK(MeshId != FDeformableEmbeddedBindingsFacade::MakeBindingMeshId(FGuid(0x5, 0x6, 0x7, 0x8), TEXT("Body")));
		CHECK(MeshId != FDeformableEmbeddedBindingsFacade::MakeBindingMeshId(Guid, TEXT("Other")));
	}
}
