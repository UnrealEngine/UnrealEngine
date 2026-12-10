// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Chaos/CollectionPropertyFacade.h"
#include "UObject/UObjectGlobals.h"
#include "Chaos/Deformable/MuscleActivationConstraints.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ChaosFlesh/FleshCollection.h"
#include "ChaosFlesh/InteriorBoneWeights.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationBake.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationPose.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "ClothVertBoneData.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/Facades/CollectionTetrahedralBindingsFacade.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "GeometryCollection/TransformCollection.h"
#include "HAL/IConsoleManager.h"
#include "Math/RotationMatrix.h"
#include "SkeletalMeshTypes.h"
#include "AnimNode_InverseMuscleActivation.h"
#include "Animation/AnimCurveFilter.h"
#include "Animation/Skeleton.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "InverseMuscleActivationPoseEvaluator.h"
#include "Misc/MemStack.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogInverseMuscleActivationTest, Log, All);

namespace UE::Chaos::Deformable::InverseMuscleActivationTest
{
	// Limb layout: a 30 cm bar along +X with a 4x4 cm cross-section, split into three 10 cm segments (one hexahedron each, six tetrahedra per hex).
	// Bones: 0 "Root" (x in [0,10], kinematic), 1 "Upper" (pivot x=10), 2 "Lower" (pivot x=20). Joints are enabled on bones 1 and 2.
	constexpr int32 NumSlices = 4;
	constexpr int32 NumBones = 3;
	constexpr float SegmentLength = 10.f;
	constexpr float HalfWidth = 2.f;
	constexpr float VertexMass = 1.f;
	constexpr float Stiffness = 1.0e6f;
	constexpr float GravityZ = -980.f;
	constexpr int32 NumFrames = 4;
	constexpr float DeltaTime = 1.f / 30.f;

	// Peak isometric tensions, chosen so the rest-pose solution is interior (about 0.52 for the biarticular muscle and 0.65 for the monoarticular one).
	constexpr float BiarticularPeakTension = 5.0e4f;
	constexpr float MonoarticularPeakTension = 1.2e5f;

	inline int32 VertexIndex(int32 Slice, int32 YIndex, int32 ZIndex)
	{
		return Slice * 4 + YIndex * 2 + ZIndex;
	}

	inline FVector3f VertexPosition(int32 Slice, int32 YIndex, int32 ZIndex)
	{
		return FVector3f(SegmentLength * float(Slice), YIndex ? HalfWidth : -HalfWidth, ZIndex ? HalfWidth : -HalfWidth);
	}

	// Barycentric coordinates of P in the tetrahedron (A, B, C, D).
	static FVector4f ComputeBarycentric(const FVector3f& P, const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
	{
		const FVector3d E1 = FVector3d(B - A);
		const FVector3d E2 = FVector3d(C - A);
		const FVector3d E3 = FVector3d(D - A);
		const FVector3d R = FVector3d(P - A);
		const double Det = FVector3d::DotProduct(E1, FVector3d::CrossProduct(E2, E3));
		if (FMath::Abs(Det) < UE_DOUBLE_SMALL_NUMBER)
		{
			return FVector4f(-1.f, -1.f, -1.f, -1.f);
		}
		const double WB = FVector3d::DotProduct(R, FVector3d::CrossProduct(E2, E3)) / Det;
		const double WC = FVector3d::DotProduct(E1, FVector3d::CrossProduct(R, E3)) / Det;
		const double WD = FVector3d::DotProduct(E1, FVector3d::CrossProduct(E2, R)) / Det;
		return FVector4f(float(1.0 - WB - WC - WD), float(WB), float(WC), float(WD));
	}

	struct FStreamlineDesc
	{
		int32 MuscleIndex = INDEX_NONE;
		TArray<FVector3f> Points;
	};

	// Builds the tetrahedral limb collection with bones, joints, bone weights, kinematic root, muscles, streamlines and streamline tet bindings.
	static TSharedPtr<FFleshCollection> BuildLimbCollection()
	{
		// Vertices and tetrahedra (Kuhn subdivision of each hex, conforming across the shared faces).
		TArray<FVector> Vertices;
		Vertices.SetNum(NumSlices * 4);
		for (int32 Slice = 0; Slice < NumSlices; ++Slice)
		{
			for (int32 YIndex = 0; YIndex < 2; ++YIndex)
			{
				for (int32 ZIndex = 0; ZIndex < 2; ++ZIndex)
				{
					Vertices[VertexIndex(Slice, YIndex, ZIndex)] = FVector(VertexPosition(Slice, YIndex, ZIndex));
				}
			}
		}
		const int32 AxisPermutations[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
		TArray<FIntVector4> Elements;
		for (int32 Segment = 0; Segment < NumSlices - 1; ++Segment)
		{
			for (const int32 (&Permutation)[3] : AxisPermutations)
			{
				int32 Corner[3] = { 0, 0, 0 };
				int32 TetVertices[4];
				TetVertices[0] = VertexIndex(Segment, 0, 0);
				for (int32 Step = 0; Step < 3; ++Step)
				{
					Corner[Permutation[Step]] = 1;
					TetVertices[Step + 1] = VertexIndex(Segment + Corner[0], Corner[1], Corner[2]);
				}
				// Keep a positive orientation.
				const FVector3d A = Vertices[TetVertices[0]];
				const double SignedVolume = FVector3d::DotProduct(Vertices[TetVertices[1]] - A, FVector3d::CrossProduct(Vertices[TetVertices[2]] - A, Vertices[TetVertices[3]] - A));
				if (SignedVolume < 0.0)
				{
					Swap(TetVertices[2], TetVertices[3]);
				}
				Elements.Add(FIntVector4(TetVertices[0], TetVertices[1], TetVertices[2], TetVertices[3]));
			}
		}
		TSharedPtr<FFleshCollection> Collection(FFleshCollection::NewFleshCollection(Vertices, Elements, /*bReverseVertexOrder = */ false));
		check(Collection.IsValid());

		// Per-vertex mass and stiffness.
		TManagedArray<float>& Mass = Collection->ModifyAttribute<float>("Mass", FGeometryCollection::VerticesGroup);
		TManagedArray<float>& VertexStiffness = Collection->AddAttribute<float>("Stiffness", FGeometryCollection::VerticesGroup);
		for (int32 VertexIdx = 0; VertexIdx < Mass.Num(); ++VertexIdx)
		{
			Mass[VertexIdx] = VertexMass;
			VertexStiffness[VertexIdx] = Stiffness;
		}

		// Bones (the geometry collection already has the root transform) and enabled joints.
		const int32 NumExistingBones = Collection->NumElements(FTransformCollection::TransformGroup);
		if (NumExistingBones < NumBones)
		{
			Collection->AddElements(NumBones - NumExistingBones, FTransformCollection::TransformGroup);
		}
		TManagedArray<int32>& Parent = Collection->ModifyAttribute<int32>(FTransformCollection::ParentAttribute, FTransformCollection::TransformGroup);
		TManagedArray<FString>& BoneName = Collection->ModifyAttribute<FString>(FTransformCollection::BoneNameAttribute, FTransformCollection::TransformGroup);
		TManagedArray<bool>& JointEnabled = Collection->AddAttribute<bool>("InverseDynamicsJointEnabled", FTransformCollection::TransformGroup);
		const TCHAR* const BoneNames[NumBones] = { TEXT("Root"), TEXT("Upper"), TEXT("Lower") };
		for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
		{
			Parent[BoneIdx] = BoneIdx - 1;
			BoneName[BoneIdx] = BoneNames[BoneIdx];
			JointEnabled[BoneIdx] = BoneIdx > 0;
		}

		// Bone weights: slices 0-1 follow the root and are kinematic, slice 2 follows "Upper", slice 3 follows "Lower".
		GeometryCollection::Facades::FVertexBoneWeightsFacade BoneWeights(*Collection);
		BoneWeights.DefineSchema();
		const int32 SliceBone[NumSlices] = { 0, 0, 1, 2 };
		for (int32 Slice = 0; Slice < NumSlices; ++Slice)
		{
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				const int32 VertexIdx = Slice * 4 + Corner;
				BoneWeights.ModifyBoneWeight(VertexIdx, { SliceBone[Slice] }, { 1.f });
				BoneWeights.SetVertexKinematic(VertexIdx, Slice < 2);
			}
		}

		// Muscles: 0 is biarticular (root -> lower, crosses both joints, two fibers), 1 is monoarticular (root -> upper, one fiber).
		GeometryCollection::Facades::FMuscleActivationFacade MuscleFacade(*Collection);
		const FIntVector2 OriginInsertion[2] = { FIntVector2(VertexIndex(0, 1, 1), VertexIndex(3, 1, 1)), FIntVector2(VertexIndex(1, 1, 1), VertexIndex(2, 1, 1)) };
		const float PeakTension[2] = { BiarticularPeakTension, MonoarticularPeakTension };
		for (int32 MuscleIdx = 0; MuscleIdx < 2; ++MuscleIdx)
		{
			GeometryCollection::Facades::FMuscleActivationData MuscleData;
			MuscleData.GeometryGroupIndex = 0;
			MuscleData.OriginInsertionPair = OriginInsertion[MuscleIdx];
			MuscleData.OriginInsertionRestLength = float((Vertices[OriginInsertion[MuscleIdx][0]] - Vertices[OriginInsertion[MuscleIdx][1]]).Size());
			MuscleData.PeakIsometricTension = PeakTension[MuscleIdx];
			verify(MuscleFacade.AddMuscleActivationData(MuscleData) == MuscleIdx);
		}
		TManagedArray<FString>& CurveName = Collection->ModifyAttribute<FString>(GeometryCollection::Facades::FMuscleActivationFacade::MuscleActivationCurveName, GeometryCollection::Facades::FMuscleActivationFacade::GroupName);
		CurveName[0] = TEXT("IMA_Biarticular");
		CurveName[1] = TEXT("IMA_Monoarticular");

		// Streamlines (contiguous in fiber order, with differing point counts to exercise the running point cursor).
		TArray<FStreamlineDesc> Streamlines;
		Streamlines.Add({ 0, { FVector3f(2.f, 1.f, 1.5f), FVector3f(9.f, 1.f, 1.5f), FVector3f(16.f, 1.f, 1.5f), FVector3f(23.f, 1.f, 1.5f), FVector3f(28.f, 1.f, 1.5f) } });
		Streamlines.Add({ 0, { FVector3f(2.f, -1.f, 1.5f), FVector3f(12.f, -1.f, 1.5f), FVector3f(22.f, -1.f, 1.5f), FVector3f(28.f, -1.f, 1.5f) } });
		Streamlines.Add({ 1, { FVector3f(5.f, 0.f, 1.f), FVector3f(11.f, 0.f, 1.f), FVector3f(17.f, 0.f, 1.f) } });
		int32 NumPoints = 0;
		for (const FStreamlineDesc& Streamline : Streamlines)
		{
			NumPoints += Streamline.Points.Num();
		}
		using FMuscleActivationFacade = GeometryCollection::Facades::FMuscleActivationFacade;
		Collection->AddElements(Streamlines.Num(), FMuscleActivationFacade::StreamlineGroupName);
		Collection->AddElements(NumPoints, FMuscleActivationFacade::StreamlinePointGroupName);
		TManagedArray<int32>& StreamlineMuscleIndex = Collection->ModifyAttribute<int32>(FMuscleActivationFacade::StreamlineMuscleIndex, FMuscleActivationFacade::StreamlineGroupName);
		TManagedArray<float>& StreamlineRestLength = Collection->ModifyAttribute<float>(FMuscleActivationFacade::StreamlineRestLength, FMuscleActivationFacade::StreamlineGroupName);
		TManagedArray<int32>& StreamlinePointStart = Collection->ModifyAttribute<int32>(FMuscleActivationFacade::StreamlinePointStart, FMuscleActivationFacade::StreamlineGroupName);
		TManagedArray<int32>& StreamlinePointCount = Collection->ModifyAttribute<int32>(FMuscleActivationFacade::StreamlinePointCount, FMuscleActivationFacade::StreamlineGroupName);
		TManagedArray<FVector3f>& StreamlinePointPosition = Collection->ModifyAttribute<FVector3f>(FMuscleActivationFacade::StreamlinePointPosition, FMuscleActivationFacade::StreamlinePointGroupName);
		int32 PointCursor = 0;
		for (int32 StreamlineIdx = 0; StreamlineIdx < Streamlines.Num(); ++StreamlineIdx)
		{
			const TArray<FVector3f>& Points = Streamlines[StreamlineIdx].Points;
			float RestLength = 0.f;
			for (int32 PointIdx = 0; PointIdx < Points.Num(); ++PointIdx)
			{
				StreamlinePointPosition[PointCursor + PointIdx] = Points[PointIdx];
				if (PointIdx > 0)
				{
					RestLength += (Points[PointIdx] - Points[PointIdx - 1]).Size();
				}
			}
			StreamlineMuscleIndex[StreamlineIdx] = Streamlines[StreamlineIdx].MuscleIndex;
			StreamlineRestLength[StreamlineIdx] = RestLength;
			StreamlinePointStart[StreamlineIdx] = PointCursor;
			StreamlinePointCount[StreamlineIdx] = Points.Num();
			PointCursor += Points.Num();
		}

		// Streamline point tet bindings (MeshId "MuscleStreamlines"), as ComputeFiberStreamline would author them.
		TArray<FIntVector4> BindingParents;
		TArray<FVector4f> BindingWeights;
		TArray<FVector3f> BindingOffsets;
		TArray<float> BindingMasks;
		for (int32 PointIdx = 0; PointIdx < NumPoints; ++PointIdx)
		{
			const FVector3f& Point = StreamlinePointPosition[PointIdx];
			int32 FoundElement = INDEX_NONE;
			FVector4f FoundWeights(0.f);
			for (int32 ElementIdx = 0; ElementIdx < Elements.Num() && FoundElement == INDEX_NONE; ++ElementIdx)
			{
				const FIntVector4& Tet = Elements[ElementIdx];
				const FVector4f Weights = ComputeBarycentric(Point, FVector3f(Vertices[Tet[0]]), FVector3f(Vertices[Tet[1]]), FVector3f(Vertices[Tet[2]]), FVector3f(Vertices[Tet[3]]));
				if (Weights.X >= -UE_KINDA_SMALL_NUMBER && Weights.Y >= -UE_KINDA_SMALL_NUMBER && Weights.Z >= -UE_KINDA_SMALL_NUMBER && Weights.W >= -UE_KINDA_SMALL_NUMBER)
				{
					FoundElement = ElementIdx;
					FoundWeights = Weights;
				}
			}
			check(FoundElement != INDEX_NONE);
			BindingParents.Add(Elements[FoundElement]);
			BindingWeights.Add(FoundWeights);
			BindingOffsets.Add(FVector3f::ZeroVector);
			BindingMasks.Add(1.f);
		}
		GeometryCollection::Facades::FTetrahedralBindings TetBindings(*Collection);
		TetBindings.DefineSchema();
		TetBindings.AddBindingsGroup(/*TetMeshIdx = */ 0, FMuscleActivationFacade::StreamlineBindingsMeshId, /*LOD = */ 0);
		TetBindings.SetBindingsData(BindingParents, BindingWeights, BindingOffsets, BindingMasks);

		return Collection;
	}

	// Rest pose: component-space bone transforms at the joint pivots, identity skinning matrices.
	static TArray<FTransform> BuildBoneTransforms()
	{
		TArray<FTransform> BoneTransforms;
		for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
		{
			BoneTransforms.Add(FTransform(FVector(SegmentLength * float(BoneIdx), 0., 0.)));
		}
		return BoneTransforms;
	}

	// Minimal single-LOD flesh mesh feeding the solver from the collection and a fixed pose.
	class FTestFleshMesh final : public ::Chaos::FClothingSimulationMesh
	{
	public:
		FTestFleshMesh(const TSharedPtr<const FManagedArrayCollection>& InCollection, const TArray<FTransform>& InBoneTransforms)
			: FClothingSimulationMesh(TEXT("InverseMuscleActivationTestMesh"))
			, Collection(InCollection)
			, BoneTransforms(InBoneTransforms)
			, ComponentToWorld(FTransform::Identity)
		{
			RefToLocalMatrices.Init(FMatrix44f::Identity, BoneTransforms.Num());
			for (int32 BoneIdx = 0; BoneIdx < BoneTransforms.Num(); ++BoneIdx)
			{
				BoneMap.Add(BoneIdx);
			}
		}

		//~ Begin FClothingSimulationMesh Interface
		virtual int32 GetNumLODs() const override { return 1; }
		virtual int32 GetLODIndex() const override { return 0; }
		virtual int32 GetOwnerLODIndex(int32 LODIndex) const override { return LODIndex; }
		virtual bool IsValidLODIndex(int32 LODIndex) const override { return LODIndex == 0; }
		virtual int32 GetNumPoints(int32 LODIndex) const override { return 0; }
		virtual int32 GetNumPatternPoints(int32 LODIndex) const override { return 0; }
		virtual TConstArrayView<FVector3f> GetPositions(int32 LODIndex) const override { return TConstArrayView<FVector3f>(); }
		virtual TConstArrayView<FVector2f> GetPatternPositions(int32 LODIndex) const override { return TConstArrayView<FVector2f>(); }
		virtual TConstArrayView<FVector3f> GetNormals(int32 LODIndex) const override { return TConstArrayView<FVector3f>(); }
		virtual TConstArrayView<uint32> GetIndices(int32 LODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TConstArrayView<uint32> GetPatternIndices(int32 LODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TConstArrayView<uint32> GetPatternToWeldedIndices(int32 LODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TArray<FName> GetWeightMapNames(int32 LODIndex) const override { return TArray<FName>(); }
		virtual TMap<FString, int32> GetWeightMapIndices(int32 LODIndex) const override { return TMap<FString, int32>(); }
		virtual TArray<TConstArrayView<::Chaos::FRealSingle>> GetWeightMaps(int32 LODIndex) const override { return TArray<TConstArrayView<::Chaos::FRealSingle>>(); }
		virtual TMap<FString, const TSet<int32>*> GetVertexSets(int32 LODIndex) const override { return TMap<FString, const TSet<int32>*>(); }
		virtual TMap<FString, const TSet<int32>*> GetFaceSets(int32 LODIndex) const override { return TMap<FString, const TSet<int32>*>(); }
		virtual TMap<FString, TConstArrayView<int32>> GetFaceIntMaps(int32 LODIndex) const override { return TMap<FString, TConstArrayView<int32>>(); }
		virtual TArray<TConstArrayView<TTuple<int32, int32, float>>> GetTethers(int32 LODIndex, bool bUseGeodesicTethers) const override { return TArray<TConstArrayView<TTuple<int32, int32, float>>>(); }
		virtual int32 GetReferenceBoneIndex() const override { return 0; }
		virtual FTransform GetReferenceBoneTransform() const override { return BoneTransforms[0] * ComponentToWorld; }
		virtual const TArray<FTransform>& GetBoneTransforms() const override { return BoneTransforms; }
		virtual const FTransform& GetComponentToWorldTransform() const override { return ComponentToWorld; }
		virtual const TArray<FMatrix44f>& GetRefToLocalMatrices() const override { return RefToLocalMatrices; }
		virtual TConstArrayView<int32> GetBoneMap() const override { return BoneMap; }
		virtual TConstArrayView<FClothVertBoneData> GetBoneData(int32 LODIndex) const override { return TConstArrayView<FClothVertBoneData>(); }
		virtual TConstArrayView<FMeshToMeshVertData> GetTransitionUpSkinData(int32 LODIndex) const override { return TConstArrayView<FMeshToMeshVertData>(); }
		virtual TConstArrayView<FMeshToMeshVertData> GetTransitionDownSkinData(int32 LODIndex) const override { return TConstArrayView<FMeshToMeshVertData>(); }
		virtual TSharedPtr<const FManagedArrayCollection> GetManagedArrayCollection(int32 LODIndex) const override
		{
			return LODIndex == 0 ? Collection : TSharedPtr<const FManagedArrayCollection>();
		}
		//~ End FClothingSimulationMesh Interface

	private:
		TSharedPtr<const FManagedArrayCollection> Collection;
		TArray<FTransform> BoneTransforms;
		FTransform ComponentToWorld;
		TArray<FMatrix44f> RefToLocalMatrices;
		TArray<int32> BoneMap;
	};

	// Solver state captured right before the once-per-frame inverse activation solve (the solver's pre-solve event fires after the
	// pre-simulation transforms and before FDeformableSimulationFlesh::PreSimulate).
	struct FSolveInputSnapshot
	{
		TArray<::Chaos::Softs::FSolverVec3> SolverX;
		TArray<FVector3f> X;
		TArray<float> InvM;
		FVector3f Gravity = FVector3f::ZeroVector;
		FVector LocalSpaceLocation = FVector::ZeroVector;
		double LocalSpaceScale = 1.;
		bool bCaptured = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationSolverParityTest, "Physics.ChaosDeformable.InverseMuscleActivation.SolverParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationSolverParityTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::InverseMuscleActivationTest;
	using namespace ::Chaos;
	using namespace ::Chaos::Softs;

	// The core is fed the exact solver inputs and runs the exact same float/double operations, so the result is expected to be
	// bit-identical; 1e-5 absolute only leaves headroom for compiler floating-point contraction differences between translation units.
	constexpr float ParityTolerance = 1.0e-5f;
	constexpr float TrivialEpsilon = 1.0e-6f;

	const TSharedPtr<FFleshCollection> Collection = BuildLimbCollection();
	const TSharedPtr<const FManagedArrayCollection> RestCollection = Collection;
	const TArray<FTransform> BoneTransforms = BuildBoneTransforms();
	const int32 NumMuscles = GeometryCollection::Facades::FMuscleActivationFacade(*RestCollection).NumMuscles();

	// Properties (shared by the solver config, the flesh config and the LOD-invariant collection). Flesh tests use the Gauss-Seidel solver.
	const TSharedPtr<FManagedArrayCollection> Properties = MakeShared<FManagedArrayCollection>();
	{
		FCollectionPropertyMutableFacade PropertyFacade(Properties);
		PropertyFacade.DefineSchema();
		PropertyFacade.AddValue(FName("NumIterations"), int32(10));
		PropertyFacade.AddValue(FName("MaxNumIterations"), int32(10));
		PropertyFacade.AddValue(FName("NumSubsteps"), int32(1));
		PropertyFacade.AddValue(FName("UseGaussSeidelConstraints"), true);
		PropertyFacade.AddValue(FName("DoInverseMuscleActivation"), true);
		PropertyFacade.AddValue(FName("ClampInverseActivationToOne"), true);
	}
	TArray<TSharedPtr<const FManagedArrayCollection>> PropertyCollections;
	PropertyCollections.Add(Properties);
	FDeformableSimulationConfig SolverConfig(PropertyCollections);
	FDeformableSimulationConfig FleshConfig(PropertyCollections);

	FTestFleshMesh Mesh(RestCollection, BoneTransforms);
	FDeformableSimulationFlesh Flesh(&FleshConfig, &Mesh, TArray<FDeformableSimulationCollider*>(), /*InGroupId = */ 0);
	FSolveInputSnapshot Snapshot;

	FUnifiedDeformableSolver Solver(&SolverConfig);
	Solver.SetLODInvariantCollection(Properties);
	Solver.SetGravity(FSolverVec3(0.f, 0.f, GravityZ));
	Solver.AddDeformable(&Flesh);

	const FDeformableSimulationBase& FleshBase = Flesh;
	const int32 ParticleRangeId = FleshBase.GetParticleRangeId();
	if (!TestTrue(TEXT("Flesh particles were added to the solver"), ParticleRangeId != INDEX_NONE))
	{
		return false;
	}
	FDeformableFleshConstraints* const FleshConstraints = Solver.GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(ParticleRangeId);
	if (!TestNotNull(TEXT("Flesh constraints"), FleshConstraints)
		|| !TestTrue(TEXT("Flesh uses the Gauss-Seidel solver (UseGaussSeidelConstraints)"), FleshConstraints->GetGSMainConstraint().IsValid())
		|| !TestTrue(TEXT("Muscle activation constraints were created"), FleshConstraints->GetMuscleActivationConstraints().IsValid()))
	{
		return false;
	}
	const TSharedPtr<FMuscleActivationTetrahedralConstraints>& MuscleConstraints = FleshConstraints->GetMuscleActivationConstraints();

	Solver.AddPreAdvanceCallback(FSolverPreAdvance::FDelegate::CreateLambda([&Snapshot, &Solver, ParticleRangeId](FReal /*Dt*/)
		{
			const TConstArrayView<FSolverVec3> Xs = Solver.GetParticleXsView(ParticleRangeId);
			const TConstArrayView<FPAndInvM> PAndInvMs = Solver.GetParticlePandInvMsView(ParticleRangeId);
			Snapshot.SolverX = TArray<FSolverVec3>(Xs.GetData(), Xs.Num());
			Snapshot.X.SetNumUninitialized(Xs.Num());
			for (int32 Index = 0; Index < Xs.Num(); ++Index)
			{
				Snapshot.X[Index] = FVector3f(Xs[Index]);
			}
			Snapshot.InvM.SetNumUninitialized(PAndInvMs.Num());
			for (int32 Index = 0; Index < PAndInvMs.Num(); ++Index)
			{
				Snapshot.InvM[Index] = PAndInvMs[Index].InvM;
			}
			Snapshot.Gravity = FVector3f(Solver.GetGravity());
			Snapshot.LocalSpaceLocation = Solver.GetLocalSpaceLocation();
			Snapshot.LocalSpaceScale = Solver.GetLocalSpaceScale();
			Snapshot.bCaptured = true;
		}));

	// Core side: rig and streamline evaluator built from the same rest collection.
	FInverseMuscleActivationRig Rig;
	if (!TestTrue(TEXT("Core rig builds from the collection"), FInverseMuscleActivationRig::BuildFromCollection(*RestCollection, /*bInClampToOne = */ true, Rig))
		|| !TestEqual(TEXT("Core rig muscle count"), Rig.NumMuscles, NumMuscles)
		|| !TestEqual(TEXT("Core rig joint count"), Rig.NumJoints, 2)
		|| !TestEqual(TEXT("Core rig fiber count"), Rig.NumFibers, 3))
	{
		return false;
	}
	TestEqual(TEXT("Core rig curve name of muscle 0"), Rig.MuscleCurveName[0], FName("IMA_Biarticular"));
	GeometryCollection::Facades::FTetrahedralBindings StreamlineBindings(*RestCollection);
	if (!TestTrue(TEXT("Streamline bindings are readable"), StreamlineBindings.ReadBindingsGroup(/*TetMeshIdx = */ 0, GeometryCollection::Facades::FMuscleActivationFacade::StreamlineBindingsMeshId, /*LOD = */ 0)))
	{
		return false;
	}
	const TManagedArray<FVector3f>* RestVertex = RestCollection->FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
	const TUniquePtr<GeometryCollection::Facades::FTetrahedralBindings::Evaluator> StreamlineEvaluator = StreamlineBindings.InitEvaluator(RestVertex);
	if (!TestTrue(TEXT("Streamline evaluator is valid"), StreamlineEvaluator.IsValid() && StreamlineEvaluator->IsValid()))
	{
		return false;
	}
	float MaxParityError = 0.f;

	FUnifiedDeformableSolver::FPhysicsThreadAccess PhysicsThreadSolver(&Solver, FPhysicsThreadAccessor());
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		Snapshot.bCaptured = false;
		PhysicsThreadSolver.Simulate(DeltaTime);
		if (!TestTrue(FString::Printf(TEXT("Frame %d: pre-solve snapshot captured"), Frame), Snapshot.bCaptured))
		{
			return false;
		}

		// In-solver activations, as written by FInverseMuscleActivationConstraints::Solve (SetMuscleActivation clamps to [0,1]).
		TArray<float> SolverActivations;
		SolverActivations.SetNum(NumMuscles);
		bool bAllZero = true;
		bool bAllOne = true;
		for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
		{
			SolverActivations[MuscleIdx] = float(MuscleConstraints->GetMuscleActivation(MuscleIdx));
			bAllZero = bAllZero && SolverActivations[MuscleIdx] <= TrivialEpsilon;
			bAllOne = bAllOne && SolverActivations[MuscleIdx] >= 1.f - TrivialEpsilon;
			UE_LOGF(LogInverseMuscleActivationTest, Display, "IMA_GOLDEN SolverParity.Frame%d %d %.9g", Frame, MuscleIdx, double(SolverActivations[MuscleIdx]));
		}
		TestFalse(FString::Printf(TEXT("Frame %d: in-solver activations are not all 0"), Frame), bAllZero);
		TestFalse(FString::Printf(TEXT("Frame %d: in-solver activations are not all 1"), Frame), bAllOne);

		// Core side, fed the identical solver inputs (the evaluator consumes the solver positions as-is, like the solver adapter does).
		const TArray<FSolverVec3>& CurrentVertices = Snapshot.SolverX;
		TArray<FVector3f> StreamlinePoints;
		StreamlinePoints.SetNumUninitialized(Rig.NumStreamlinePoints);
		for (int32 PointIdx = 0; PointIdx < Rig.NumStreamlinePoints; ++PointIdx)
		{
			StreamlinePoints[PointIdx] = StreamlineEvaluator->GetEmbeddedPosition(PointIdx, CurrentVertices);
		}

		// Component -> solver-local space, as FDeformableSimulationFlesh::ComputeComponentToLocalSpace builds it.
		FTransform ComponentToLocalSpaceReal = Mesh.GetComponentToWorldTransform();
		ComponentToLocalSpaceReal.AddToTranslation(-Snapshot.LocalSpaceLocation);
		const double LocalSpaceScaleInv = 1. / Snapshot.LocalSpaceScale;
		ComponentToLocalSpaceReal.MultiplyScale3D(FVector(LocalSpaceScaleInv));
		ComponentToLocalSpaceReal.ScaleTranslation(LocalSpaceScaleInv);
		const FTransform3f ComponentToLocalSpace(ComponentToLocalSpaceReal);
		TArray<FVector3f> JointPivots;
		JointPivots.SetNum(Rig.NumJoints);
		for (int32 JointIdx = 0; JointIdx < Rig.NumJoints; ++JointIdx)
		{
			const int32 SkeletonBone = Mesh.GetBoneMap()[Rig.JointBoneIndices[JointIdx]];
			JointPivots[JointIdx] = ComponentToLocalSpace.TransformPosition(FVector3f(BoneTransforms[SkeletonBone].GetLocation()));
		}

		TArray<FVector3f> JointTorque;
		ComputeGravityTorqueFromVertices(Rig, JointPivots, Snapshot.X, Snapshot.InvM, Snapshot.Gravity, JointTorque);
		FInverseMuscleActivationInput Input;
		Input.StreamlinePoints = StreamlinePoints;
		Input.JointPivots = JointPivots;
		Input.JointExternalTorque = JointTorque;
		TArray<float> CoreActivations;
		if (!TestTrue(FString::Printf(TEXT("Frame %d: core solve succeeds"), Frame), SolveInverseMuscleActivation(Rig, Input, CoreActivations)))
		{
			return false;
		}
		for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
		{
			// The solver path stores the activation through SetMuscleActivation, which clamps to [0,1].
			const float CoreActivation = FMath::Clamp(CoreActivations[MuscleIdx], 0.f, 1.f);
			const float Error = FMath::Abs(CoreActivation - SolverActivations[MuscleIdx]);
			MaxParityError = FMath::Max(MaxParityError, Error);
			TestNearlyEqual(FString::Printf(TEXT("Frame %d muscle %d: core activation matches the in-solver activation"), Frame, MuscleIdx),
				CoreActivation, SolverActivations[MuscleIdx], ParityTolerance);
		}
	}
	AddInfo(FString::Printf(TEXT("Max |core - solver| activation error over %d frames: %.9g (tolerance %.9g)"), NumFrames, double(MaxParityError), double(ParityTolerance)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationCoreHelpersTest, "Physics.ChaosDeformable.InverseMuscleActivation.CoreHelpers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationCoreHelpersTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::InverseMuscleActivationTest;
	using namespace ::Chaos;

	constexpr float Tolerance = 1.0e-4f;

	// Bake schema round trip: data written through the schema names is picked up by BuildFromCollection.
	const TSharedPtr<FFleshCollection> Collection = BuildLimbCollection();
	FInverseMuscleActivationRig UnbakedRig;
	if (!TestTrue(TEXT("Rig builds without bake data"), FInverseMuscleActivationRig::BuildFromCollection(*Collection, /*bInClampToOne = */ true, UnbakedRig)))
	{
		return false;
	}
	TestFalse(TEXT("Unbaked rig has no bone mass"), UnbakedRig.HasBoneMass());
	TestFalse(TEXT("Unbaked rig has no streamline point skinning"), UnbakedRig.HasStreamlinePointSkinning());

	FInverseMuscleActivationBakeSchema::DefineSchema(*Collection);
	const int32 NumPoints = Collection->NumElements(GeometryCollection::Facades::FMuscleActivationFacade::StreamlinePointGroupName);
	TestEqual(TEXT("Bake point group matches the streamline point group"), Collection->NumElements(FInverseMuscleActivationBakeSchema::StreamlinePointGroupName), NumPoints);
	TManagedArray<TArray<int32>>& PointBoneIndices = Collection->ModifyAttribute<TArray<int32>>(FInverseMuscleActivationBakeSchema::PointBoneIndicesAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName);
	TManagedArray<TArray<float>>& PointBoneWeights = Collection->ModifyAttribute<TArray<float>>(FInverseMuscleActivationBakeSchema::PointBoneWeightsAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName);
	for (int32 PointIdx = 0; PointIdx < NumPoints; ++PointIdx)
	{
		PointBoneIndices[PointIdx] = { 2 };
		PointBoneWeights[PointIdx] = { 1.f };
	}
	TManagedArray<float>& BoneMass = Collection->ModifyAttribute<float>(FInverseMuscleActivationBakeSchema::BoneMassAttributeName, FTransformCollection::TransformGroup);
	TManagedArray<FVector3f>& BoneRestCOM = Collection->ModifyAttribute<FVector3f>(FInverseMuscleActivationBakeSchema::BoneRestCOMAttributeName, FTransformCollection::TransformGroup);
	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		BoneMass[BoneIdx] = (BoneIdx == 0) ? 0.f : 4.f * VertexMass;
		BoneRestCOM[BoneIdx] = FVector3f(SegmentLength * float(BoneIdx + 1), 0.f, 0.f);
	}
	FInverseMuscleActivationRig Rig;
	if (!TestTrue(TEXT("Rig builds with bake data"), FInverseMuscleActivationRig::BuildFromCollection(*Collection, /*bInClampToOne = */ true, Rig))
		|| !TestTrue(TEXT("Baked rig has bone mass"), Rig.HasBoneMass())
		|| !TestTrue(TEXT("Baked rig has streamline point skinning"), Rig.HasStreamlinePointSkinning()))
	{
		return false;
	}
	TestTrue(TEXT("Joint 0 distal bones are { 1, 2 }"), Rig.JointDistalBones[0] == TArray<int32>({ 1, 2 }));
	TestTrue(TEXT("Joint 1 distal bones are { 2 }"), Rig.JointDistalBones[1] == TArray<int32>({ 2 }));
	TestEqual(TEXT("Bone 2 name"), Rig.BoneName[2], FName("Lower"));
	// Point skinning that moves every point with bone 2 does not move the fiber ends like the origin/insertion bones, so the shares fall back
	// to the origin/insertion halves of the unbaked rig.
	TestTrue(TEXT("Point shares fall back to the origin/insertion halves"), Rig.FiberJointPointShares == UnbakedRig.FiberJointPointShares);
	for (int32 FiberIdx = 0; FiberIdx < Rig.NumFibers; ++FiberIdx)
	{
		TestEqual(FString::Printf(TEXT("Fiber %d couplings match the unbaked rig"), FiberIdx), Rig.FiberJointCouplings[FiberIdx].Num(), UnbakedRig.FiberJointCouplings[FiberIdx].Num());
	}

	// Per-bone gravity torque at the rest pose: joint 0 (pivot x=10) carries bones 1 and 2, joint 1 (pivot x=20) carries bone 2.
	const TArray<FVector3f> JointPivots = { FVector3f(10.f, 0.f, 0.f), FVector3f(20.f, 0.f, 0.f) };
	TArray<FMatrix44f> RefToComponent;
	RefToComponent.Init(FMatrix44f::Identity, NumBones);
	TArray<FVector3f> BoneCOM;
	ComputePosedBoneCOM(Rig, RefToComponent, BoneCOM);
	TArray<FVector3f> JointTorque;
	const FVector3f Gravity(0.f, 0.f, GravityZ);
	ComputeGravityTorqueFromBones(Rig, JointPivots, BoneCOM, Gravity, JointTorque);
	const float Weight = -4.f * VertexMass * GravityZ;
	TestNearlyEqual(TEXT("Joint 0 bone gravity torque (Y)"), JointTorque[0].Y, Weight * (10.f + 20.f), Tolerance);
	TestNearlyEqual(TEXT("Joint 1 bone gravity torque (Y)"), JointTorque[1].Y, Weight * 10.f, Tolerance);

	// External point force (a 10 N-equivalent weight held at the tip of bone 2) adds to both joints; one on bone 1 only to joint 0.
	TArray<FVector3f> ExternalTorque;
	ExternalTorque.Init(FVector3f::ZeroVector, Rig.NumJoints);
	AddExternalPointForceTorque(Rig, JointPivots, /*BoneIndex = */ 2, FVector3f(0.f, 0.f, -10.f), FVector3f(30.f, 0.f, 0.f), ExternalTorque);
	TestNearlyEqual(TEXT("External force torque about joint 0 (Y)"), ExternalTorque[0].Y, 200.f, Tolerance);
	TestNearlyEqual(TEXT("External force torque about joint 1 (Y)"), ExternalTorque[1].Y, 100.f, Tolerance);
	AddExternalPointForceTorque(Rig, JointPivots, /*BoneIndex = */ 1, FVector3f(0.f, 0.f, -10.f), FVector3f(15.f, 0.f, 0.f), ExternalTorque);
	TestNearlyEqual(TEXT("Bone 1 external force adds to joint 0 (Y)"), ExternalTorque[0].Y, 250.f, Tolerance);
	TestNearlyEqual(TEXT("Bone 1 external force leaves joint 1 unchanged (Y)"), ExternalTorque[1].Y, 100.f, Tolerance);

	// Skinning: every point follows bone 2, translated by +5 in Z.
	RefToComponent[2].SetOrigin(FVector3f(0.f, 0.f, 5.f));
	TArray<FVector3f> SkinnedPoints;
	SkinStreamlinePoints(Rig, Rig.RestStreamlinePoints, RefToComponent, SkinnedPoints);
	if (TestEqual(TEXT("Skinned point count"), SkinnedPoints.Num(), Rig.NumStreamlinePoints))
	{
		for (int32 PointIdx = 0; PointIdx < SkinnedPoints.Num(); ++PointIdx)
		{
			TestTrue(FString::Printf(TEXT("Skinned point %d is translated"), PointIdx),
				SkinnedPoints[PointIdx].Equals(Rig.RestStreamlinePoints[PointIdx] + FVector3f(0.f, 0.f, 5.f), Tolerance));
		}
	}

	// Rest-pose solve with the vertex gravity torque (kinematic slices excluded): interior activations, as in the hand calculation
	// (muscle 0: 2 fibers * 1.5 cm * sigma_fiber * a0 = 39200 -> a0 ~= 0.52; muscle 1: 117600 - 39200 = 1 cm * sigma * a1 -> a1 ~= 0.65).
	// The unbaked rig couples the fiber ends through the muscles' origin/insertion bones (the baked rig above has every point on bone 2).
	TArray<FVector3f> RestX;
	TArray<float> RestInvM;
	const TManagedArray<FVector3f>& RestVertex = Collection->GetAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
	for (int32 VertexIdx = 0; VertexIdx < RestVertex.Num(); ++VertexIdx)
	{
		RestX.Add(RestVertex[VertexIdx]);
		RestInvM.Add(VertexIdx < 2 * 4 ? 0.f : 1.f / VertexMass);
	}
	ComputeGravityTorqueFromVertices(UnbakedRig, JointPivots, RestX, RestInvM, Gravity, JointTorque);
	FInverseMuscleActivationInput Input;
	Input.StreamlinePoints = UnbakedRig.RestStreamlinePoints;
	Input.JointPivots = JointPivots;
	Input.JointExternalTorque = JointTorque;
	TArray<float> Activations;
	if (TestTrue(TEXT("Rest-pose core solve succeeds"), SolveInverseMuscleActivation(UnbakedRig, Input, Activations)))
	{
		TestNearlyEqual(TEXT("Rest-pose biarticular activation"), Activations[0], 39200.f / (2.f * 1.5f * 0.5f * BiarticularPeakTension), 1.0e-3f);
		TestNearlyEqual(TEXT("Rest-pose monoarticular activation"), Activations[1], 78400.f / MonoarticularPeakTension, 1.0e-3f);
	}

	// Rest torque (interior optimum) and three times the rest torque (the monoarticular muscle passes 1, so fibers sit at the upper bound):
	// every solve method, cold and warm started, must reach the same activations.
	IConsoleVariable* const MethodCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Deformable.InverseMuscleActivation.Method"));
	if (TestNotNull(TEXT("Solve method cvar exists"), MethodCVar))
	{
		const int32 MethodDefault = MethodCVar->GetInt();
		const TArray<FVector3f> RestTorque = JointTorque;
		TArray<FVector3f> SaturatingTorque = JointTorque;
		for (FVector3f& Torque : SaturatingTorque)
		{
			Torque *= 3.f;
		}
		const TArray<FVector3f>* const TorqueCases[] = { &RestTorque, &SaturatingTorque };
		for (const TArray<FVector3f>* const Torques : TorqueCases)
		{
			const TCHAR* const Case = (Torques == &RestTorque) ? TEXT("rest torque") : TEXT("3x rest torque");
			Input.JointExternalTorque = *Torques;

			MethodCVar->Set(0, ECVF_SetByCode);
			TArray<float> Reference;
			if (!TestTrue(FString::Printf(TEXT("%s: active set solve succeeds"), Case), SolveInverseMuscleActivation(UnbakedRig, Input, Reference)))
			{
				continue;
			}
			if (Torques == &SaturatingTorque)
			{
				TestTrue(TEXT("3x rest torque reaches the upper bound"), FMath::Max(Reference) >= 1.f - 1.0e-4f);
			}
			for (const int32 Method : { 0, 1 })
			{
				MethodCVar->Set(Method, ECVF_SetByCode);
				FInverseMuscleActivationWarmStart WarmStart;
				TArray<float> Cold, Warm;
				const bool bSolved = SolveInverseMuscleActivation(UnbakedRig, Input, Cold, &WarmStart) && SolveInverseMuscleActivation(UnbakedRig, Input, Warm, &WarmStart);
				if (TestTrue(FString::Printf(TEXT("%s: method %d solves succeed"), Case, Method), bSolved))
				{
					for (int32 MuscleIdx = 0; MuscleIdx < Reference.Num(); ++MuscleIdx)
					{
						TestNearlyEqual(FString::Printf(TEXT("%s, muscle %d: method %d matches the active set"), Case, MuscleIdx, Method), Cold[MuscleIdx], Reference[MuscleIdx], 1.0e-4f);
						TestNearlyEqual(FString::Printf(TEXT("%s, muscle %d: method %d warm start matches its cold start"), Case, MuscleIdx, Method), Warm[MuscleIdx], Cold[MuscleIdx], 1.0e-4f);
					}
				}
			}
		}
		MethodCVar->Set(MethodDefault, ECVF_SetByCode);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationBakeAndPoseTest, "Physics.ChaosDeformable.InverseMuscleActivation.BakeAndPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationBakeAndPoseTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::InverseMuscleActivationTest;
	using namespace ::Chaos;

	// Weights are renormalized in float: the sum is 1 to a few ulps.
	constexpr float WeightSumTolerance = 1.0e-5f;
	constexpr float MassTolerance = 1.0e-4f;
	// Bone vs vertex activation tolerance. At the rest pose the anim path sees exactly the same problem as the vertex path: identity skinning
	// reproduces the rest streamline points (up to the weight normalization rounding, ~1e-6 cm here), and sum_i m_i (x_i - p) x g equals
	// M (COM - p) x g exactly in real arithmetic, so the gravity torques only differ by float summation order (~1e-6 relative). The system is
	// well conditioned with interior activations of ~0.5, so the activations agree to ~1e-5; 1e-4 leaves margin for compiler contraction.
	// No solver is involved: both paths are the same core solve on two constructions of the same input.
	constexpr float ActivationTolerance = 1.0e-4f;

	const TSharedPtr<FFleshCollection> Collection = BuildLimbCollection();
	FInverseMuscleActivationBakeSettings BakeSettings;
	FInverseMuscleActivationBakeResult BakeResult;
	if (!TestTrue(TEXT("Bake succeeds"), BakeInverseMuscleActivation(*Collection, BakeSettings, BakeResult)))
	{
		return false;
	}
	for (const FString& Warning : BakeResult.Warnings)
	{
		AddInfo(FString::Printf(TEXT("Bake warning: %s"), *Warning));
	}
	TestEqual(TEXT("The limb bakes without warnings"), BakeResult.Warnings.Num(), 0);
	TestEqual(TEXT("Every streamline point is skinned"), BakeResult.NumUnskinnedStreamlinePoints, 0);

	// Per streamline point weights: at most K influences on valid bones, summing to 1.
	const int32 NumPoints = Collection->NumElements(GeometryCollection::Facades::FMuscleActivationFacade::StreamlinePointGroupName);
	const TManagedArray<TArray<int32>>& PointBoneIndices = Collection->GetAttribute<TArray<int32>>(FInverseMuscleActivationBakeSchema::PointBoneIndicesAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName);
	const TManagedArray<TArray<float>>& PointBoneWeights = Collection->GetAttribute<TArray<float>>(FInverseMuscleActivationBakeSchema::PointBoneWeightsAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName);
	TestEqual(TEXT("One bake entry per streamline point"), PointBoneIndices.Num(), NumPoints);
	for (int32 PointIdx = 0; PointIdx < PointBoneIndices.Num(); ++PointIdx)
	{
		TestTrue(FString::Printf(TEXT("Point %d has between 1 and K influences"), PointIdx),
			PointBoneIndices[PointIdx].Num() >= 1 && PointBoneIndices[PointIdx].Num() <= BakeSettings.MaxBoneInfluences && PointBoneIndices[PointIdx].Num() == PointBoneWeights[PointIdx].Num());
		float WeightSum = 0.f;
		for (int32 InfluenceIdx = 0; InfluenceIdx < PointBoneWeights[PointIdx].Num(); ++InfluenceIdx)
		{
			WeightSum += PointBoneWeights[PointIdx][InfluenceIdx];
			TestTrue(FString::Printf(TEXT("Point %d influence %d is a valid bone"), PointIdx, InfluenceIdx),
				PointBoneIndices[PointIdx][InfluenceIdx] >= 0 && PointBoneIndices[PointIdx][InfluenceIdx] < NumBones);
		}
		TestNearlyEqual(FString::Printf(TEXT("Point %d weights sum to 1"), PointIdx), WeightSum, 1.f, WeightSumTolerance);
	}

	// Per bone mass: sums to the dynamic (non-kinematic) vertex mass, and the centers of mass are the slice centers.
	const GeometryCollection::Facades::FVertexBoneWeightsFacade BoneWeights(*Collection);
	const TManagedArray<float>& VertexMassAttribute = Collection->GetAttribute<float>("Mass", FGeometryCollection::VerticesGroup);
	TArray<float> RestInvM;
	float ExpectedDynamicMass = 0.f;
	for (int32 VertexIdx = 0; VertexIdx < VertexMassAttribute.Num(); ++VertexIdx)
	{
		const bool bDynamic = !BoneWeights.IsKinematicVertex(VertexIdx) && !FMath::IsNearlyZero(VertexMassAttribute[VertexIdx]);
		ExpectedDynamicMass += bDynamic ? VertexMassAttribute[VertexIdx] : 0.f;
		RestInvM.Add(bDynamic ? 1.f / VertexMassAttribute[VertexIdx] : 0.f);
	}
	const TManagedArray<float>& BoneMass = Collection->GetAttribute<float>(FInverseMuscleActivationBakeSchema::BoneMassAttributeName, FTransformCollection::TransformGroup);
	const TManagedArray<FVector3f>& BoneRestCOM = Collection->GetAttribute<FVector3f>(FInverseMuscleActivationBakeSchema::BoneRestCOMAttributeName, FTransformCollection::TransformGroup);
	float BoneMassSum = 0.f;
	for (int32 BoneIdx = 0; BoneIdx < BoneMass.Num(); ++BoneIdx)
	{
		BoneMassSum += BoneMass[BoneIdx];
	}
	TestNearlyEqual(TEXT("Bone masses sum to the dynamic vertex mass"), BoneMassSum, ExpectedDynamicMass, MassTolerance);
	TestNearlyEqual(TEXT("Bake result reports the dynamic mass"), float(BakeResult.TotalDynamicMass), ExpectedDynamicMass, MassTolerance);
	TestNearlyEqual(TEXT("Dynamic mass of the limb (two non-kinematic slices)"), ExpectedDynamicMass, 8.f * VertexMass, MassTolerance);
	TestNearlyEqual(TEXT("Kinematic root bone carries no mass"), BoneMass[0], 0.f, MassTolerance);
	TestTrue(TEXT("Upper bone center of mass is slice 2's center"), BoneRestCOM[1].Equals(FVector3f(2.f * SegmentLength, 0.f, 0.f), MassTolerance));
	TestTrue(TEXT("Lower bone center of mass is slice 3's center"), BoneRestCOM[2].Equals(FVector3f(3.f * SegmentLength, 0.f, 0.f), MassTolerance));

	FInverseMuscleActivationRig Rig;
	if (!TestTrue(TEXT("Rig builds from the baked collection"), FInverseMuscleActivationRig::BuildFromCollection(*Collection, /*bInClampToOne = */ true, Rig))
		|| !TestTrue(TEXT("Baked rig has bone mass"), Rig.HasBoneMass())
		|| !TestTrue(TEXT("Baked rig has streamline point skinning"), Rig.HasStreamlinePointSkinning()))
	{
		return false;
	}
	for (const float Share : Rig.FiberJointPointShares)
	{
		if (!TestTrue(TEXT("Point joint shares are skin weight sums in [0, 1]"), Share >= 0.f && Share <= 1.f + UE_KINDA_SMALL_NUMBER))
		{
			break;
		}
	}
	for (int32 FiberIdx = 0; FiberIdx < Rig.NumFibers; ++FiberIdx)
	{
		const int32 MuscleIdx = Rig.FiberMuscleIndex[FiberIdx];
		for (const FInverseMuscleActivationRig::FFiberJointCoupling& Coupling : Rig.FiberJointCouplings[FiberIdx])
		{
			const TArray<int32>& Distal = Rig.JointDistalBones[Coupling.JointIndex];
			TestTrue(TEXT("A fiber only couples to joints between its origin and insertion bones"),
				Distal.Contains(Rig.MuscleOriginBone[MuscleIdx]) != Distal.Contains(Rig.MuscleInsertionBone[MuscleIdx]));
		}
	}
	for (int32 MuscleIdx = 0; MuscleIdx < Rig.MuscleOriginBone.Num(); ++MuscleIdx)
	{
		TestTrue(FString::Printf(TEXT("Muscle %d origin and insertion bones cross an enabled joint"), MuscleIdx),
			Rig.JointDistalBones.ContainsByPredicate([&Rig, MuscleIdx](const TArray<int32>& Distal)
			{
				return Distal.Contains(Rig.MuscleOriginBone[MuscleIdx]) != Distal.Contains(Rig.MuscleInsertionBone[MuscleIdx]);
			}));
	}
	{
		// Authored attachment bones override the end-vertex bones; INDEX_NONE keeps the automatic bone.
		FManagedArrayCollection Authored = *Collection;
		const FName MuscleGroup = GeometryCollection::Facades::FMuscleActivationFacade::GroupName;
		TManagedArray<int32>& AuthoredOrigin = Authored.AddAttribute<int32>(FInverseMuscleActivationBakeSchema::MuscleOriginBoneAttributeName, MuscleGroup);
		TManagedArray<int32>& AuthoredInsertion = Authored.AddAttribute<int32>(FInverseMuscleActivationBakeSchema::MuscleInsertionBoneAttributeName, MuscleGroup);
		AuthoredOrigin.Fill(INDEX_NONE);
		AuthoredInsertion.Fill(INDEX_NONE);
		AuthoredOrigin[0] = 0;
		AuthoredInsertion[0] = NumBones - 1;
		FInverseMuscleActivationRig AuthoredRig;
		if (TestTrue(TEXT("Rig builds with authored attachment bones"), FInverseMuscleActivationRig::BuildFromCollection(Authored, /*bInClampToOne = */ true, AuthoredRig)))
		{
			TestEqual(TEXT("Authored origin bone is used"), AuthoredRig.MuscleOriginBone[0], 0);
			TestEqual(TEXT("Authored insertion bone is used"), AuthoredRig.MuscleInsertionBone[0], NumBones - 1);
			for (int32 MuscleIdx = 1; MuscleIdx < AuthoredRig.MuscleOriginBone.Num(); ++MuscleIdx)
			{
				TestEqual(TEXT("Unauthored muscles keep the automatic origin"), AuthoredRig.MuscleOriginBone[MuscleIdx], Rig.MuscleOriginBone[MuscleIdx]);
				TestEqual(TEXT("Unauthored muscles keep the automatic insertion"), AuthoredRig.MuscleInsertionBone[MuscleIdx], Rig.MuscleInsertionBone[MuscleIdx]);
			}
		}
	}

	// Vertex-based reference at the rest pose: the inputs the in-solver path would build from the rest vertices.
	const FVector3f Gravity(0.f, 0.f, GravityZ);
	const TArray<FVector3f> RestPivots = { FVector3f(SegmentLength, 0.f, 0.f), FVector3f(2.f * SegmentLength, 0.f, 0.f) };
	const TManagedArray<FVector3f>& RestVertex = Collection->GetAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
	const TArray<FVector3f> RestX(RestVertex.GetConstArray());
	TArray<FVector3f> VertexTorque;
	ComputeGravityTorqueFromVertices(Rig, RestPivots, RestX, RestInvM, Gravity, VertexTorque);
	FInverseMuscleActivationInput VertexInput;
	VertexInput.StreamlinePoints = Rig.RestStreamlinePoints;
	VertexInput.JointPivots = RestPivots;
	VertexInput.JointExternalTorque = VertexTorque;
	TArray<float> VertexActivations;
	if (!TestTrue(TEXT("Vertex-based rest-pose solve succeeds"), SolveInverseMuscleActivation(Rig, VertexInput, VertexActivations)))
	{
		return false;
	}

	// Anim path at the rest pose: identity skinning matrices, baked bone gravity.
	TArray<FMatrix44f> RefToComponent;
	RefToComponent.Init(FMatrix44f::Identity, NumBones);
	FInverseMuscleActivationPoseSolver PoseSolver;
	if (!TestTrue(TEXT("Bone-based rest-pose solve succeeds"), PoseSolver.Solve(Rig, RefToComponent, RestPivots, Gravity, TConstArrayView<FInverseMuscleActivationPointForce>())))
	{
		return false;
	}
	for (int32 PointIdx = 0; PointIdx < Rig.NumStreamlinePoints; ++PointIdx)
	{
		TestTrue(FString::Printf(TEXT("Rest-pose skinned point %d matches the rest point"), PointIdx),
			PoseSolver.GetStreamlinePoints()[PointIdx].Equals(Rig.RestStreamlinePoints[PointIdx], 1.0e-4f));
	}
	for (int32 JointIdx = 0; JointIdx < Rig.NumJoints; ++JointIdx)
	{
		TestTrue(FString::Printf(TEXT("Joint %d: bone gravity torque matches the vertex gravity torque"), JointIdx),
			PoseSolver.GetJointExternalTorques()[JointIdx].Equals(VertexTorque[JointIdx], 1.0e-5f * VertexTorque[JointIdx].Size() + 1.0e-3f));
	}
	for (int32 MuscleIdx = 0; MuscleIdx < Rig.NumMuscles; ++MuscleIdx)
	{
		TestNearlyEqual(FString::Printf(TEXT("Rest pose muscle %d: bone-based activation matches the vertex-based activation"), MuscleIdx),
			PoseSolver.GetMuscleActivations()[MuscleIdx], VertexActivations[MuscleIdx], ActivationTolerance);
	}

	// Same rest pose with a weight held at the tip of the lower bone: the external force is routed to both joints in both paths.
	const FInverseMuscleActivationPointForce HeldWeight = { /*BoneIndex = */ 2, FVector3f(0.f, 0.f, -10.f), FVector3f(3.f * SegmentLength, 0.f, 0.f) };
	AddExternalPointForceTorque(Rig, RestPivots, HeldWeight.BoneIndex, HeldWeight.Force, HeldWeight.ApplicationPoint, VertexTorque);
	if (TestTrue(TEXT("Vertex-based solve with a held weight succeeds"), SolveInverseMuscleActivation(Rig, VertexInput, VertexActivations))
		&& TestTrue(TEXT("Bone-based solve with a held weight succeeds"), PoseSolver.Solve(Rig, RefToComponent, RestPivots, Gravity, MakeArrayView(&HeldWeight, 1))))
	{
		for (int32 MuscleIdx = 0; MuscleIdx < Rig.NumMuscles; ++MuscleIdx)
		{
			TestNearlyEqual(FString::Printf(TEXT("Held weight muscle %d: bone-based activation matches the vertex-based activation"), MuscleIdx),
				PoseSolver.GetMuscleActivations()[MuscleIdx], VertexActivations[MuscleIdx], ActivationTolerance);
		}
	}

	// Rigidly rotating the whole limb about the gravity axis leaves the torques' magnitudes, hence the activations, unchanged.
	if (!TestTrue(TEXT("Bone-based rest-pose solve succeeds again"), PoseSolver.Solve(Rig, RefToComponent, RestPivots, Gravity, TConstArrayView<FInverseMuscleActivationPointForce>())))
	{
		return false;
	}
	const TArray<float> RestPoseActivations(PoseSolver.GetMuscleActivations());
	const FMatrix44f Rotation(FRotationMatrix(FRotator(0., 90., 0.)));
	RefToComponent.Init(Rotation, NumBones);
	TArray<FVector3f> RotatedPivots;
	for (const FVector3f& Pivot : RestPivots)
	{
		RotatedPivots.Add(FVector3f(Rotation.TransformPosition(Pivot)));
	}
	if (TestTrue(TEXT("Bone-based rotated-pose solve succeeds"), PoseSolver.Solve(Rig, RefToComponent, RotatedPivots, Gravity, TConstArrayView<FInverseMuscleActivationPointForce>())))
	{
		for (int32 MuscleIdx = 0; MuscleIdx < Rig.NumMuscles; ++MuscleIdx)
		{
			TestNearlyEqual(FString::Printf(TEXT("Rotated pose muscle %d: activation is invariant"), MuscleIdx),
				PoseSolver.GetMuscleActivations()[MuscleIdx], RestPoseActivations[MuscleIdx], ActivationTolerance);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationLineOfActionTest, "Physics.ChaosDeformable.InverseMuscleActivation.LineOfAction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationLineOfActionTest::RunTest(const FString& Parameters)
{
	using namespace ::Chaos;

	// One fiber comes in along y = R, wraps half way around a bone of radius R centered on the joint pivot and ends on it (like a deltoid over
	// the humeral head). Only the segment leaving the bone pulls it, so the moment arm about the pivot is R, which the end segment alone misses.
	constexpr float Radius = 2.f;
	constexpr float PeakTension = 1000.f;
	constexpr float TargetActivation = 0.5f;
	TArray<FVector3f> Points = { FVector3f(-10.f, Radius, 0.f) };
	for (int32 Step = 0; Step <= 6; ++Step)
	{
		const float Angle = FMath::DegreesToRadians(90.f - 30.f * float(Step));
		Points.Add(FVector3f(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), 0.f));
	}
	float Length = 0.f;
	for (int32 PointIdx = 1; PointIdx < Points.Num(); ++PointIdx)
	{
		Length += (Points[PointIdx] - Points[PointIdx - 1]).Size();
	}

	FInverseMuscleActivationRig Rig;
	Rig.NumMuscles = 1;
	Rig.NumFibers = 1;
	Rig.NumJoints = 1;
	Rig.NumStreamlinePoints = Points.Num();
	Rig.NumFiberPoints = Points.Num();
	Rig.FiberMuscleIndex = { 0 };
	Rig.FiberPointStart = { 0 };
	Rig.FiberPointCount = { Points.Num() };
	Rig.FiberRestLength = { Length };
	Rig.FiberWeight = { 1.f };
	Rig.FiberSigmaMax = { PeakTension };
	Rig.MuscleFiberWeight = { 1.f };
	Rig.JointBoneIndices = { 0 };
	// The first point is on the parent side of the joint, the wrapped points move with the bone.
	Rig.FiberJointCouplings = { { { /*JointIndex = */ 0, /*ShareStart = */ 0 } } };
	Rig.FiberJointPointShares = { 0.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f };
	if (!TestTrue(TEXT("Hand-built rig is valid"), Rig.IsValid()))
	{
		return false;
	}

	const TArray<FVector3f> Pivots = { FVector3f::ZeroVector };
	const TArray<FVector3f> ExternalTorque = { FVector3f(0.f, 0.f, -TargetActivation * PeakTension * Radius) };
	FInverseMuscleActivationInput Input;
	Input.StreamlinePoints = Points;
	Input.JointPivots = Pivots;
	Input.JointExternalTorque = ExternalTorque;
	TArray<float> Activations;
	if (TestTrue(TEXT("Wrapped fiber solve succeeds"), SolveInverseMuscleActivation(Rig, Input, Activations)))
	{
		TestNearlyEqual(TEXT("Moment arm of the wrapped fiber is the bone radius"), Activations[0], TargetActivation, 1.0e-4f);
	}

	// The same fiber moving rigidly with the bone (every point shared) transmits no torque about the joint.
	Rig.FiberJointPointShares = { 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f };
	const TArray<FVector3f> NoTorque = { FVector3f::ZeroVector };
	Input.JointExternalTorque = NoTorque;
	if (TestTrue(TEXT("Rigid fiber solve succeeds"), SolveInverseMuscleActivation(Rig, Input, Activations)))
	{
		TestNearlyEqual(TEXT("A fiber that does not cross the joint stays inactive"), Activations[0], 0.f, 1.0e-4f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationInteriorBoneWeightsTest, "Physics.ChaosDeformable.InverseMuscleActivation.InteriorBoneWeights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationInteriorBoneWeightsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::InverseMuscleActivationTest;
	using namespace ::Chaos;

	// Drop the weights of slice 2 (x = 20) as if it were interior: the harmonic fill between slice 1 (root, x = 10) and slice 3 (lower, x = 30)
	// is linear in x, so slice 2 gets half of each.
	const TSharedPtr<FFleshCollection> Collection = BuildLimbCollection();
	using FBoneWeightsFacade = GeometryCollection::Facades::FVertexBoneWeightsFacade;
	TManagedArray<TArray<int32>>& BoneIndices = Collection->ModifyAttribute<TArray<int32>>(FBoneWeightsFacade::BoneIndicesAttributeName, FGeometryCollection::VerticesGroup);
	TManagedArray<TArray<float>>& BoneWeightValues = Collection->ModifyAttribute<TArray<float>>(FBoneWeightsFacade::BoneWeightsAttributeName, FGeometryCollection::VerticesGroup);
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		BoneIndices[2 * 4 + Corner].Reset();
		BoneWeightValues[2 * 4 + Corner].Reset();
	}

	const ChaosFlesh::FInteriorBoneWeightsStats Stats = ChaosFlesh::FillInteriorBoneWeights(*Collection, ChaosFlesh::FInteriorBoneWeightsParams());
	TestEqual(TEXT("The four slice 2 vertices are filled"), Stats.NumFilled, 4);
	TestEqual(TEXT("No vertex is left without weights"), Stats.NumUnreached, 0);
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		const int32 VertexIdx = 2 * 4 + Corner;
		if (TestEqual(FString::Printf(TEXT("Vertex %d has two influences"), VertexIdx), BoneIndices[VertexIdx].Num(), 2))
		{
			for (int32 Influence = 0; Influence < 2; ++Influence)
			{
				TestTrue(FString::Printf(TEXT("Vertex %d influence %d is the root or the lower bone"), VertexIdx, Influence), BoneIndices[VertexIdx][Influence] == 0 || BoneIndices[VertexIdx][Influence] == 2);
				TestNearlyEqual(FString::Printf(TEXT("Vertex %d influence %d is half"), VertexIdx, Influence), BoneWeightValues[VertexIdx][Influence], 0.5f, 1.0e-3f);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationPoseEvaluatorTest, "Physics.ChaosDeformable.InverseMuscleActivation.PoseEvaluator",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationPoseEvaluatorTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::InverseMuscleActivationTest;
	using namespace ::Chaos;
	using UE::Chaos::Deformable::FInverseMuscleActivationPoseEvaluator;

	// The hand-built inputs repeat the evaluator's transform products in the same order; the tolerance only covers float conversions.
	constexpr float InputTolerance = 1.0e-4f;
	// Well conditioned interior solve (see BakeAndPose), so input rounding of 1e-4 cm moves the activations far less than this.
	constexpr float ActivationTolerance = 1.0e-4f;
	constexpr float HeldMass = 2.f;

	const TSharedPtr<FFleshCollection> Collection = BuildLimbCollection();
	FInverseMuscleActivationBakeResult BakeResult;
	FInverseMuscleActivationRig Rig;
	if (!TestTrue(TEXT("Bake succeeds"), BakeInverseMuscleActivation(*Collection, FInverseMuscleActivationBakeSettings(), BakeResult))
		|| !TestTrue(TEXT("Rig builds from the baked collection"), FInverseMuscleActivationRig::BuildFromCollection(*Collection, /*bInClampToOne = */ true, Rig)))
	{
		return false;
	}

	// Skeleton of the limb: its reference pose puts the joint bones on the collection's rest pivots (x = 10 and 20).
	USkeleton* const Skeleton = NewObject<USkeleton>(GetTransientPackage());
	{
		FReferenceSkeletonModifier Modifier(Skeleton);
		const FName BoneNames[NumBones] = { FName("Root"), FName("Upper"), FName("Lower") };
		for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
		{
			Modifier.Add(FMeshBoneInfo(BoneNames[BoneIdx], BoneNames[BoneIdx].ToString(), BoneIdx - 1), FTransform(FVector(BoneIdx > 0 ? SegmentLength : 0.f, 0., 0.)));
		}
	}
	const TArray<FBoneIndexType> RequiredBoneIndices = { 0, 1, 2 };
	FBoneContainer RequiredBones;
	RequiredBones.InitializeTo(RequiredBoneIndices, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Skeleton);

	FInverseMuscleActivationPoseEvaluator Evaluator;
	Evaluator.RefreshRig(Collection, /*bClampActivationToOne = */ true, /*bBakeIfMissing = */ false, FString(), TMap<FName, FName>());
	Evaluator.CacheBoneMapping(RequiredBones);
	if (!TestTrue(TEXT("Evaluator maps every limb bone"), Evaluator.IsReady()))
	{
		return false;
	}

	// Bent elbow-like pose in a rotated, translated component, holding a weight at the tip of the lower bone.
	FMemMark Mark(FMemStack::Get());
	FCompactPose Pose;
	Pose.SetBoneContainer(&RequiredBones);
	Pose.ResetToRefPose();
	Pose[FCompactPoseBoneIndex(1)].SetRotation(FQuat(FVector::YAxisVector, FMath::DegreesToRadians(-30.)));
	Pose[FCompactPoseBoneIndex(2)].SetRotation(FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(20.)));
	const FTransform ComponentTransform(FRotator(0., 40., 0.), FVector(100., 0., 0.));
	const FVector Gravity(0., 0., GravityZ);
	FInverseMuscleActivationExternalForce HeldWeight;
	HeldWeight.BoneName = FName("Lower");
	HeldWeight.HeldMass = HeldMass;
	HeldWeight.LocalOffset = FVector(SegmentLength, 0., 0.);
	const TArray<FInverseMuscleActivationExternalForce> ExternalForces = { HeldWeight };

	if (!TestTrue(TEXT("Evaluator solve succeeds"), Evaluator.Evaluate(Pose, ComponentTransform, Gravity, ExternalForces)))
	{
		return false;
	}
	const TArray<float> EvaluatorActivations(Evaluator.GetMuscleActivations());

	// The pose solver fed the evaluator's own inputs runs the identical computation.
	FInverseMuscleActivationPoseSolver SameInputSolver;
	if (TestTrue(TEXT("Pose solve on the evaluator inputs succeeds"),
		SameInputSolver.Solve(Rig, Evaluator.GetBoneRefToComponent(), Evaluator.GetJointPivots(), FVector3f(Evaluator.GetComponentGravity()), Evaluator.GetPointForces())))
	{
		for (int32 MuscleIdx = 0; MuscleIdx < Rig.NumMuscles; ++MuscleIdx)
		{
			TestTrue(FString::Printf(TEXT("Muscle %d: evaluator activation is the pose solver activation"), MuscleIdx), SameInputSolver.GetMuscleActivations()[MuscleIdx] == EvaluatorActivations[MuscleIdx]);
		}
	}

	// Inputs built by hand from the pose, as the anim node did before the evaluator existed.
	TArray<FTransform> RefComponentSpace;
	TArray<FTransform> ComponentSpace;
	TArray<FMatrix44f> BoneRefToComponent;
	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		const FTransform& RefLocal = RequiredBones.GetRefPoseTransform(FCompactPoseBoneIndex(BoneIdx));
		const FTransform& Local = Pose[FCompactPoseBoneIndex(BoneIdx)];
		RefComponentSpace.Add(BoneIdx > 0 ? RefLocal * RefComponentSpace[BoneIdx - 1] : RefLocal);
		ComponentSpace.Add(BoneIdx > 0 ? Local * ComponentSpace[BoneIdx - 1] : Local);
		BoneRefToComponent.Add(FMatrix44f(RefComponentSpace[BoneIdx].ToMatrixWithScale().Inverse() * ComponentSpace[BoneIdx].ToMatrixWithScale()));
		TestTrue(FString::Printf(TEXT("Bone %d: skinning matrix matches"), BoneIdx), Evaluator.GetBoneRefToComponent()[BoneIdx].Equals(BoneRefToComponent[BoneIdx], InputTolerance));
	}
	const TArray<FVector3f> Pivots = { FVector3f(ComponentSpace[1].GetLocation()), FVector3f(ComponentSpace[2].GetLocation()) };
	for (int32 JointIdx = 0; JointIdx < Rig.NumJoints; ++JointIdx)
	{
		TestTrue(FString::Printf(TEXT("Joint %d: pivot matches"), JointIdx), Evaluator.GetJointPivots()[JointIdx].Equals(Pivots[JointIdx], InputTolerance));
	}
	const FVector ComponentGravity = ComponentTransform.InverseTransformVectorNoScale(Gravity);
	const FInverseMuscleActivationPointForce PointForce = { /*BoneIndex = */ 2, FVector3f(double(HeldMass) * ComponentGravity), FVector3f(ComponentSpace[2].TransformPosition(HeldWeight.LocalOffset)) };
	if (TestEqual(TEXT("One resolved external force"), Evaluator.GetPointForces().Num(), 1))
	{
		TestEqual(TEXT("Held weight loads the lower bone"), Evaluator.GetPointForces()[0].BoneIndex, PointForce.BoneIndex);
		TestTrue(TEXT("Held weight force matches"), Evaluator.GetPointForces()[0].Force.Equals(PointForce.Force, InputTolerance));
		TestTrue(TEXT("Held weight application point matches"), Evaluator.GetPointForces()[0].ApplicationPoint.Equals(PointForce.ApplicationPoint, InputTolerance));
	}
	FInverseMuscleActivationPoseSolver HandBuiltSolver;
	if (TestTrue(TEXT("Hand-built pose solve succeeds"), HandBuiltSolver.Solve(Rig, BoneRefToComponent, Pivots, FVector3f(ComponentGravity), MakeArrayView(&PointForce, 1))))
	{
		for (int32 MuscleIdx = 0; MuscleIdx < Rig.NumMuscles; ++MuscleIdx)
		{
			TestNearlyEqual(FString::Printf(TEXT("Muscle %d: evaluator activation matches the hand-built inputs"), MuscleIdx),
				HandBuiltSolver.GetMuscleActivations()[MuscleIdx], EvaluatorActivations[MuscleIdx], ActivationTolerance);
		}
	}

	// Diagnostics are read-only: the activations do not change, and the rows balance by construction.
	FInverseMuscleActivationDiagnostics Diagnostics;
	Evaluator.ResetWarmStart();
	if (!TestTrue(TEXT("Evaluator solve with diagnostics succeeds"), Evaluator.Evaluate(Pose, ComponentTransform, Gravity, ExternalForces, 1.f, FInverseMuscleActivationSolveOptions(), &Diagnostics)))
	{
		return false;
	}
	for (int32 MuscleIdx = 0; MuscleIdx < Rig.NumMuscles; ++MuscleIdx)
	{
		TestTrue(FString::Printf(TEXT("Muscle %d: diagnostics do not change the activation"), MuscleIdx), Evaluator.GetMuscleActivations()[MuscleIdx] == EvaluatorActivations[MuscleIdx]);
	}
	const int32 NumRows = 3 * Rig.NumJoints;
	if (TestEqual(TEXT("One residual per joint row"), Diagnostics.Residual.Num(), NumRows)
		&& TestEqual(TEXT("One normalized length per fiber"), Diagnostics.FiberNormalizedLength.Num(), Rig.NumFibers))
	{
		for (int32 Row = 0; Row < NumRows; ++Row)
		{
			const double Balance = Diagnostics.ActiveTorque[Row] + Diagnostics.PassiveTorque[Row] + Diagnostics.ExternalTorque[Row];
			TestNearlyEqual(FString::Printf(TEXT("Row %d: residual is active + passive + external"), Row), Diagnostics.Residual[Row], Balance, 1.0e-9 * (FMath::Abs(Diagnostics.ExternalTorque[Row]) + 1.0));
			TestTrue(FString::Printf(TEXT("Row %d: active torque is within the achievable range"), Row),
				Diagnostics.ActiveTorque[Row] <= Diagnostics.MaxPositiveActiveTorque[Row] + 1.0e-6 && Diagnostics.ActiveTorque[Row] >= Diagnostics.MaxNegativeActiveTorque[Row] - 1.0e-6);
		}
		for (int32 FiberIdx = 0; FiberIdx < Rig.NumFibers; ++FiberIdx)
		{
			TestTrue(FString::Printf(TEXT("Fiber %d: normalized length is positive"), FiberIdx), Diagnostics.FiberNormalizedLength[FiberIdx] > 0.0);
		}
	}

	// Knobs: no body weight and no held weight leaves no external load; doubling the peak tension doubles the achievable torque.
	FInverseMuscleActivationDiagnostics ScaledDiagnostics;
	FInverseMuscleActivationSolveOptions ScaledOptions;
	ScaledOptions.PeakTensionScale = 2.f;
	if (TestTrue(TEXT("Scaled solve succeeds"), Evaluator.Evaluate(Pose, ComponentTransform, Gravity, TConstArrayView<FInverseMuscleActivationExternalForce>(), 0.f, ScaledOptions, &ScaledDiagnostics)))
	{
		for (int32 Row = 0; Row < NumRows; ++Row)
		{
			TestTrue(FString::Printf(TEXT("Row %d: zero bone mass scale removes the external torque"), Row), ScaledDiagnostics.ExternalTorque[Row] == 0.0);
			TestNearlyEqual(FString::Printf(TEXT("Row %d: doubled peak tension doubles the achievable torque"), Row),
				ScaledDiagnostics.MaxPositiveActiveTorque[Row], 2.0 * Diagnostics.MaxPositiveActiveTorque[Row], 1.0e-9 * FMath::Abs(Diagnostics.MaxPositiveActiveTorque[Row]) + 1.0e-9);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
