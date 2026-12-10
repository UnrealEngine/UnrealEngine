// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableClothConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableInputBuffer.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"

namespace ChaosDeformableTests::Private
{
	constexpr float FleshTestSize = 10.f;
	constexpr int32 FleshTestNumVertices = 4;

	/** Minimal rest collection: a tetrahedron's 4 vertices with masses and its 4 surface triangles, no tetrahedra or bone weights. */
	TSharedPtr<FManagedArrayCollection> MakeFleshTestRestCollection(float Mass)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Collection->AddGroup(FGeometryCollection::VerticesGroup);
		Collection->AddElements(FleshTestNumVertices, FGeometryCollection::VerticesGroup);
		TManagedArray<FVector3f>& Vertex = Collection->AddAttribute<FVector3f>(FName("Vertex"), FGeometryCollection::VerticesGroup);
		TManagedArray<float>& Masses = Collection->AddAttribute<float>(FName("Mass"), FGeometryCollection::VerticesGroup);
		Vertex[0] = FVector3f(0.f, 0.f, 0.f);
		Vertex[1] = FVector3f(FleshTestSize, 0.f, 0.f);
		Vertex[2] = FVector3f(0.f, FleshTestSize, 0.f);
		Vertex[3] = FVector3f(0.f, 0.f, FleshTestSize);
		for (int32 Index = 0; Index < FleshTestNumVertices; ++Index)
		{
			Masses[Index] = Mass;
		}

		Collection->AddGroup(FGeometryCollection::FacesGroup);
		Collection->AddElements(4, FGeometryCollection::FacesGroup);
		TManagedArray<FIntVector>& Indices = Collection->AddAttribute<FIntVector>(FName("Indices"), FGeometryCollection::FacesGroup);
		Indices[0] = FIntVector(0, 2, 1);
		Indices[1] = FIntVector(0, 1, 3);
		Indices[2] = FIntVector(0, 3, 2);
		Indices[3] = FIntVector(1, 2, 3);
		return Collection;
	}

	/** Single LOD mesh whose only payload is the flesh rest collection; the LOD index it reports is settable. */
	class FFleshTestMesh final : public Chaos::FClothingSimulationMesh
	{
	public:
		explicit FFleshTestMesh(const TSharedPtr<const FManagedArrayCollection>& InRestCollection)
			: FClothingSimulationMesh(TEXT("FleshTestMesh"))
			, RestCollection(InRestCollection)
		{
		}

		void SetLODIndex(int32 InLODIndex) { LODIndex = InLODIndex; }

		virtual int32 GetNumLODs() const override { return 1; }
		virtual int32 GetLODIndex() const override { return LODIndex; }
		virtual int32 GetOwnerLODIndex(int32 InLODIndex) const override { return InLODIndex; }
		virtual bool IsValidLODIndex(int32 InLODIndex) const override { return InLODIndex == 0; }
		virtual int32 GetNumPoints(int32 InLODIndex) const override { return IsValidLODIndex(InLODIndex) ? FleshTestNumVertices : 0; }
		virtual int32 GetNumPatternPoints(int32 InLODIndex) const override { return 0; }
		virtual TConstArrayView<FVector3f> GetPositions(int32 InLODIndex) const override { return TConstArrayView<FVector3f>(); }
		virtual TConstArrayView<FVector2f> GetPatternPositions(int32 InLODIndex) const override { return TConstArrayView<FVector2f>(); }
		virtual TConstArrayView<FVector3f> GetNormals(int32 InLODIndex) const override { return TConstArrayView<FVector3f>(); }
		virtual TConstArrayView<uint32> GetIndices(int32 InLODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TConstArrayView<uint32> GetPatternIndices(int32 InLODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TConstArrayView<uint32> GetPatternToWeldedIndices(int32 InLODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TArray<FName> GetWeightMapNames(int32 InLODIndex) const override { return TArray<FName>(); }
		virtual TMap<FString, int32> GetWeightMapIndices(int32 InLODIndex) const override { return TMap<FString, int32>(); }
		virtual TArray<TConstArrayView<Chaos::FRealSingle>> GetWeightMaps(int32 InLODIndex) const override { return TArray<TConstArrayView<Chaos::FRealSingle>>(); }
		virtual TMap<FString, const TSet<int32>*> GetVertexSets(int32 InLODIndex) const override { return TMap<FString, const TSet<int32>*>(); }
		virtual TMap<FString, const TSet<int32>*> GetFaceSets(int32 InLODIndex) const override { return TMap<FString, const TSet<int32>*>(); }
		virtual TMap<FString, TConstArrayView<int32>> GetFaceIntMaps(int32 InLODIndex) const override { return TMap<FString, TConstArrayView<int32>>(); }
		virtual TArray<TConstArrayView<TTuple<int32, int32, float>>> GetTethers(int32 InLODIndex, bool bUseGeodesicTethers) const override { return TArray<TConstArrayView<TTuple<int32, int32, float>>>(); }
		virtual int32 GetReferenceBoneIndex() const override { return INDEX_NONE; }
		virtual FTransform GetReferenceBoneTransform() const override { return FTransform::Identity; }
		virtual const TArray<FTransform>& GetBoneTransforms() const override { return BoneTransforms; }
		virtual const FTransform& GetComponentToWorldTransform() const override { return ComponentToWorldTransform; }
		virtual const TArray<FMatrix44f>& GetRefToLocalMatrices() const override { return RefToLocalMatrices; }
		virtual TConstArrayView<int32> GetBoneMap() const override { return TConstArrayView<int32>(); }
		virtual TConstArrayView<FClothVertBoneData> GetBoneData(int32 InLODIndex) const override { return TConstArrayView<FClothVertBoneData>(); }
		virtual TConstArrayView<FMeshToMeshVertData> GetTransitionUpSkinData(int32 InLODIndex) const override { return TConstArrayView<FMeshToMeshVertData>(); }
		virtual TConstArrayView<FMeshToMeshVertData> GetTransitionDownSkinData(int32 InLODIndex) const override { return TConstArrayView<FMeshToMeshVertData>(); }

		virtual TSharedPtr<const FManagedArrayCollection> GetManagedArrayCollection(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? RestCollection : TSharedPtr<const FManagedArrayCollection>();
		}

	private:
		TSharedPtr<const FManagedArrayCollection> RestCollection;
		int32 LODIndex = 0;
		FTransform ComponentToWorldTransform = FTransform::Identity;
		TArray<FTransform> BoneTransforms;
		TArray<FMatrix44f> RefToLocalMatrices;
	};

	/** Owns a flesh deformable with its mesh and config; must be declared before the scene so it outlives the solver teardown. */
	struct FFleshTestDeformable
	{
		explicit FFleshTestDeformable(float Mass = 2.f, uint32 GroupId = 0)
			: Mesh(MakeFleshTestRestCollection(Mass))
			, Config(TArray<TSharedPtr<const FManagedArrayCollection>>({ MakeFleshTestPropertyCollection() }))
			, Flesh(&Config, &Mesh, TArray<Chaos::FDeformableSimulationCollider*>(), GroupId)
		{
		}

		static TSharedPtr<const FManagedArrayCollection> MakeFleshTestPropertyCollection()
		{
			TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
			Chaos::Softs::FCollectionPropertyMutableFacade(Collection).DefineSchema();
			return Collection;
		}

		FFleshTestMesh Mesh;
		Chaos::FDeformableSimulationConfig Config;
		Chaos::FDeformableSimulationFlesh Flesh;
	};
}

// Test: FDeformableSimulationFlesh driven by a minimal rest collection through the unified solver
// Setup: 4 vertex tetrahedron surface (no tetrahedra, no bone weights) with per vertex masses, one LOD
// Verify: Particles, masses and constraints come from the collection; the flesh falls freely; frame input pushes are guarded
TEST_CASE("DeformableSimulationFlesh", "[ChaosDeformable][Flesh][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	SECTION("ParticlesFromRestCollection")
	{
		FFleshTestDeformable Deformable(/*Mass =*/ 2.f);
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);

		Chaos::FDeformableSimulationFlesh& Flesh = Deformable.Flesh;
		CHECK(Flesh.GetSolver() == &Scene.GetSolver());
		CHECK(Flesh.GetLODIndex() == 0);
		CHECK(Flesh.GetNumLODData() == 1);
		CHECK(GetCurrentNumParticles(Flesh) == FleshTestNumVertices);
		CHECK(Flesh.GetParticleRangeIds().Num() == 1);
		CHECK(Flesh.GetNumActiveDynamicParticles() == FleshTestNumVertices);
		CHECK(Flesh.GetNumActiveKinematicParticles() == 0);
		CHECK(Scene.GetEvolution().IsSoftBodyActive(GetCurrentParticleRangeId(Flesh)));

		const Chaos::FDeformableSimulationBase& Base = Flesh;
		const Chaos::FTriangleMesh* const TriangleMesh = Base.GetTriangleMesh(0);
		REQUIRE(TriangleMesh != nullptr);
		CHECK(TriangleMesh->GetNumElements() == 4);
		CHECK(Base.GetTriangleMesh(1) == nullptr);

		for (const float InvMass : Flesh.GetParticleInvMasses())
		{
			CHECK_THAT(InvMass, Catch::Matchers::WithinRel(0.5f, 1.e-5f));
		}
		const TConstArrayView<FSolverVec3> Positions = Flesh.GetParticlePositions();
		REQUIRE(Positions.Num() == FleshTestNumVertices);
		CHECK((Positions[3] - FSolverVec3(0.f, 0.f, FleshTestSize)).Size() < 1.e-4f);
	}

	SECTION("ConstraintsAreFleshTyped")
	{
		FFleshTestDeformable Deformable;
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);
		const int32 ParticleRangeId = GetCurrentParticleRangeId(Deformable.Flesh);
		const Chaos::FDeformableFleshConstraints* const FleshConstraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableFleshConstraints>(ParticleRangeId);
		REQUIRE(FleshConstraints != nullptr);
		CHECK(Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableClothConstraints>(ParticleRangeId) == nullptr);
		CHECK(FleshConstraints->GetExternalForces().IsValid());
		CHECK(FleshConstraints->GetCollisionConstraint().IsValid());
		// No tetrahedra in the rest collection, so no elastic model
		CHECK_FALSE(FleshConstraints->GetCorotatedConstraints().IsValid());
	}

	SECTION("FallsUnderGravity")
	{
		FFleshTestDeformable Deformable;
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);
		const TArray<FSolverVec3> StartPositions = CopyPositions(Deformable.Flesh.GetParticlePositions());

		constexpr int32 NumFrames = 5;
		Scene.Simulate(NumFrames);
		const float ExpectedFall = FMath::Abs(SolverTestDefaultGravityZ) * SolverTestDeltaTime * SolverTestDeltaTime * (float)(NumFrames * (NumFrames + 1)) * 0.5f;
		const float Fall = GetAveragePosition(StartPositions).Z - GetAveragePosition(Deformable.Flesh.GetParticlePositions()).Z;
		INFO("Flesh fall = " << Fall << ", expected = " << ExpectedFall);
		CHECK(AreAllFinite(Deformable.Flesh.GetParticlePositions()));
		CHECK_THAT(Fall, Catch::Matchers::WithinRel(ExpectedFall, 1.e-2f));
	}

	SECTION("PushFrameInputsOutOfRangeGroupIsNoOp")
	{
		FFleshTestDeformable Deformable(/*Mass =*/ 2.f, /*GroupId =*/ 2);
		FFleshTestDeformable Reference(/*Mass =*/ 2.f, /*GroupId =*/ 2);
		FDeformableSolverTestScene Scene;
		FDeformableSolverTestScene ReferenceScene;
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);
		ReferenceScene.GetSolver().AddDeformable(&Reference.Flesh);

		Chaos::Softs::FUnifiedDeformableInputBuffer EmptyBuffer;
		Deformable.Flesh.PushFrameInputs(EmptyBuffer);
		Chaos::Softs::FUnifiedDeformableInputBuffer OneModelBuffer;
		Chaos::Softs::FUnifiedDeformableInputBuffer::FMuscleActivationOverride& Override = OneModelBuffer.MuscleActivationPerGroup.AddDefaulted_GetRef();
		Override.MuscleIndices = { 0, 1 };
		Override.MuscleActivation = { 1.f, 1.f };
		Deformable.Flesh.PushFrameInputs(OneModelBuffer);

		Scene.Simulate(3);
		ReferenceScene.Simulate(3);
		CHECK(GetMaxDistanceBetween(Deformable.Flesh.GetParticlePositions(), Reference.Flesh.GetParticlePositions()) < 1.e-5f);
	}

	SECTION("PushFrameInputsWithoutMusclesIsHarmless")
	{
		FFleshTestDeformable Deformable;
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);

		Chaos::Softs::FUnifiedDeformableInputBuffer Buffer;
		Chaos::Softs::FUnifiedDeformableInputBuffer::FMuscleActivationOverride& Override = Buffer.MuscleActivationPerGroup.AddDefaulted_GetRef();
		Override.MuscleIndices = { 0, 7 };
		Override.MuscleActivation = { 0.5f, 1.f };
		Deformable.Flesh.PushFrameInputs(Buffer);
		Scene.Simulate(2);
		CHECK(AreAllFinite(Deformable.Flesh.GetParticlePositions()));
	}

	SECTION("PushFrameInputsWithoutSolverIsNoOp")
	{
		FFleshTestDeformable Deformable;
		Chaos::Softs::FUnifiedDeformableInputBuffer Buffer;
		Buffer.MuscleActivationPerGroup.AddDefaulted();
		Deformable.Flesh.PushFrameInputs(Buffer);
		CHECK(Deformable.Flesh.GetSolver() == nullptr);
	}

	SECTION("RemoveResetsSolverData")
	{
		FFleshTestDeformable Deformable;
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);
		Scene.GetSolver().RemoveDeformable(&Deformable.Flesh);
		CHECK(Deformable.Flesh.GetSolver() == nullptr);
		CHECK(Deformable.Flesh.GetLODIndex() == INDEX_NONE);
		const TArray<int32> ParticleRangeIds = Deformable.Flesh.GetParticleRangeIds();
		REQUIRE(ParticleRangeIds.Num() == 1);
		CHECK(ParticleRangeIds[0] == INDEX_NONE);
	}

	SECTION("InvalidMeshLODHasNoCurrentParticles")
	{
		FFleshTestDeformable Deformable;
		Deformable.Mesh.SetLODIndex(INDEX_NONE);
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);
		CHECK(Deformable.Flesh.GetLODIndex() == INDEX_NONE);
		CHECK(Deformable.Flesh.GetParticlePositions().IsEmpty());
		CHECK(Deformable.Flesh.GetNumActiveDynamicParticles() == 0);
	}
}

// Test: FDeformableSimulationFlesh with a mesh reporting an LOD index past its single LOD
// Setup: Minimal flesh, the mesh switches to LOD 1 after the first update
// Verify: The flesh treats the LOD as invalid instead of indexing its LOD data
// Regression: the base Update used to pass an out-of-range mesh LOD through and the flesh indexed LODData past its end
TEST_CASE("DeformableSimulationFleshOutOfRangeLOD", "[ChaosDeformable][Flesh]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	FFleshTestDeformable Deformable;
	FDeformableSolverTestScene Scene;
	Scene.GetSolver().AddDeformable(&Deformable.Flesh);
	Scene.Simulate(1);

	Deformable.Mesh.SetLODIndex(1);
	Scene.Update(0.f);
	CHECK(Deformable.Flesh.GetParticlePositions().IsEmpty());
	CHECK(Deformable.Flesh.GetNumActiveDynamicParticles() == 0);

	Deformable.Mesh.SetLODIndex(0);
	Scene.Update(0.f);
	CHECK(GetCurrentNumParticles(Deformable.Flesh) == FleshTestNumVertices);
	CHECK(AreAllFinite(Deformable.Flesh.GetParticlePositions()));
}
