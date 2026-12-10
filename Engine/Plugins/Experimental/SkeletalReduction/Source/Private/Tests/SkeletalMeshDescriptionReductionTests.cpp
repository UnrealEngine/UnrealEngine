// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BoneWeights.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "IMeshReductionInterfaces.h"
#include "Math/Matrix.h"
#include "Math/Quat.h"
#include "Math/QuatRotationTranslationMatrix.h"
#include "Math/ScaleMatrix.h"
#include "Math/Transform.h"
#include "Math/TranslationMatrix.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshReductionSettings.h"
#include "SkinWeightsAttributesRef.h"
#include "StaticMeshAttributes.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SkeletalSimplifier::Tests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	// The test mesh is a flat grid in the XY plane. Its left half is one polygon group and its right half another.
	constexpr int32 GridSize = 16;
	constexpr float CellSize = 10.0f;
	constexpr float GridExtent = GridSize * CellSize;
	constexpr int32 NumGridVertices = (GridSize + 1) * (GridSize + 1);
	constexpr int32 NumGridTriangles = GridSize * GridSize * 2;

	// The bones form a chain. The root has no vertices weighted to it.
	constexpr int32 NumBones = 3;
	constexpr int32 NearBoneIndex = 1;
	constexpr int32 FarBoneIndex = 2;
	const FName BoneNames[NumBones] = { FName("Root"), FName("Near"), FName("Far") };

	// The default skin weights go linearly from the near bone at X = 0 to the far bone at X = GridExtent.
	// The rigid profile weights every vertex fully to whichever of the two bones is closer.
	const FName RigidProfileName("Rigid");

	const FName UniformMorphName("Uniform");
	const FName ZeroMorphName("Zero");
	const FVector3f UniformMorphDelta(1.0f, 2.0f, 5.0f);

	constexpr float WeightTolerance = 1.0e-3f;

	float GetFarBoneWeightOfGridColumn(const int32 Column)
	{
		return static_cast<float>(Column) / static_cast<float>(GridSize);
	}

	void MakeGridMesh(FMeshDescription& OutMeshDescription)
	{
		FSkeletalMeshAttributes Attributes(OutMeshDescription);
		Attributes.Register();
		Attributes.RegisterSkinWeightAttribute(RigidProfileName);
		Attributes.RegisterMorphTargetAttribute(UniformMorphName, /*bIncludeNormals*/ false);
		Attributes.RegisterMorphTargetAttribute(ZeroMorphName, /*bIncludeNormals*/ false);

		Attributes.ReserveNewBones(NumBones);
		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			const FBoneID BoneID = Attributes.CreateBone();
			Attributes.GetBoneNames().Set(BoneID, BoneNames[BoneIndex]);
			Attributes.GetBoneParentIndices().Set(BoneID, BoneIndex - 1);
			Attributes.GetBonePoses().Set(BoneID, FTransform::Identity);
		}

		TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
		FSkinWeightsVertexAttributesRef DefaultSkinWeights = Attributes.GetVertexSkinWeights();
		FSkinWeightsVertexAttributesRef RigidSkinWeights = Attributes.GetVertexSkinWeights(RigidProfileName);
		TVertexAttributesRef<FVector3f> UniformMorphDeltas = Attributes.GetVertexMorphPositionDelta(UniformMorphName);
		TVertexAttributesRef<FVector3f> ZeroMorphDeltas = Attributes.GetVertexMorphPositionDelta(ZeroMorphName);

		TArray<FVertexID> GridVertexIDs;
		GridVertexIDs.Reserve(NumGridVertices);
		OutMeshDescription.ReserveNewVertices(NumGridVertices);
		for (int32 Row = 0; Row <= GridSize; ++Row)
		{
			for (int32 Column = 0; Column <= GridSize; ++Column)
			{
				const FVertexID VertexID = OutMeshDescription.CreateVertex();
				GridVertexIDs.Add(VertexID);

				Positions.Set(VertexID, FVector3f(Column * CellSize, Row * CellSize, 0.0f));

				const float FarBoneWeight = GetFarBoneWeightOfGridColumn(Column);
				const UE::AnimationCore::FBoneWeight DefaultWeights[2] =
				{
					UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(NearBoneIndex), 1.0f - FarBoneWeight),
					UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(FarBoneIndex), FarBoneWeight)
				};
				DefaultSkinWeights.Set(VertexID, DefaultWeights);

				const UE::AnimationCore::FBoneWeight RigidWeights[1] =
				{
					UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(Column < GridSize / 2 ? NearBoneIndex : FarBoneIndex), 1.0f)
				};
				RigidSkinWeights.Set(VertexID, RigidWeights);

				UniformMorphDeltas.Set(VertexID, UniformMorphDelta);
				ZeroMorphDeltas.Set(VertexID, FVector3f::ZeroVector);
			}
		}

		const FPolygonGroupID LeftPolygonGroupID = OutMeshDescription.CreatePolygonGroup();
		const FPolygonGroupID RightPolygonGroupID = OutMeshDescription.CreatePolygonGroup();
		Attributes.GetPolygonGroupMaterialSlotNames().Set(LeftPolygonGroupID, FName("Left"));
		Attributes.GetPolygonGroupMaterialSlotNames().Set(RightPolygonGroupID, FName("Right"));

		TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
		TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();

		const auto CreateCorner = [&OutMeshDescription, &GridVertexIDs, &Normals, &Tangents, &BinormalSigns, &Colors, &UVs](const int32 Column, const int32 Row)
		{
			const FVertexInstanceID VertexInstanceID = OutMeshDescription.CreateVertexInstance(GridVertexIDs[Row * (GridSize + 1) + Column]);
			Normals.Set(VertexInstanceID, FVector3f::ZAxisVector);
			Tangents.Set(VertexInstanceID, FVector3f::XAxisVector);
			BinormalSigns.Set(VertexInstanceID, 1.0f);
			Colors.Set(VertexInstanceID, FVector4f(1.0f, 1.0f, 1.0f, 1.0f));
			UVs.Set(VertexInstanceID, 0, FVector2f(static_cast<float>(Column) / GridSize, static_cast<float>(Row) / GridSize));
			return VertexInstanceID;
		};

		OutMeshDescription.ReserveNewVertexInstances(NumGridTriangles * 3);
		OutMeshDescription.ReserveNewTriangles(NumGridTriangles);
		for (int32 Row = 0; Row < GridSize; ++Row)
		{
			for (int32 Column = 0; Column < GridSize; ++Column)
			{
				const FPolygonGroupID PolygonGroupID = (Column < GridSize / 2) ? LeftPolygonGroupID : RightPolygonGroupID;

				const FVertexInstanceID FirstTriangle[3] = { CreateCorner(Column, Row), CreateCorner(Column + 1, Row), CreateCorner(Column + 1, Row + 1) };
				OutMeshDescription.CreateTriangle(PolygonGroupID, FirstTriangle);

				const FVertexInstanceID SecondTriangle[3] = { CreateCorner(Column, Row), CreateCorner(Column + 1, Row + 1), CreateCorner(Column, Row + 1) };
				OutMeshDescription.CreateTriangle(PolygonGroupID, SecondTriangle);
			}
		}
	}

	FSkeletalMeshOptimizationSettings MakeReductionSettings(const float TrianglePercentage = 0.25f)
	{
		FSkeletalMeshOptimizationSettings Settings;
		Settings.TerminationCriterion = SMTC_NumOfTriangles;
		Settings.NumOfTrianglesPercentage = TrianglePercentage;
		return Settings;
	}

	FSkeletalMeshDescriptionReductionParams MakeReductionParams(const ESkeletalMeshReductionInfluenceTransfer InfluenceTransfer = ESkeletalMeshReductionInfluenceTransfer::NearestVertex)
	{
		FSkeletalMeshDescriptionReductionParams Params;
		Params.InfluenceTransfer = InfluenceTransfer;
		Params.MeshName = TEXT("SkeletalMeshDescriptionReductionTestGrid");
		return Params;
	}

	const IMeshReduction& GetReducer()
	{
		return *FModuleManager::Get().LoadModuleChecked<IMeshReductionModule>("SkeletalMeshReduction").GetSkeletalMeshReductionInterface();
	}

	float GetBoneWeight(const FSkinWeightsVertexAttributesConstRef& SkinWeights, const FVertexID VertexID, const int32 BoneIndex)
	{
		float Weight = 0.0f;
		for (const UE::AnimationCore::FBoneWeight BoneWeight : SkinWeights.Get(VertexID))
		{
			if (BoneWeight.GetBoneIndex() == BoneIndex)
			{
				Weight += BoneWeight.GetWeight();
			}
		}
		return Weight;
	}

	float GetTotalBoneWeight(const FSkinWeightsVertexAttributesConstRef& SkinWeights, const FVertexID VertexID)
	{
		float Weight = 0.0f;
		for (const UE::AnimationCore::FBoneWeight BoneWeight : SkinWeights.Get(VertexID))
		{
			Weight += BoneWeight.GetWeight();
		}
		return Weight;
	}

	/** How far the weight is from the default skin weight of the closest column of the source grid. */
	float GetDistanceToSourceFarBoneWeight(const float FarBoneWeight)
	{
		const float ScaledWeight = FarBoneWeight * GridSize;
		return FMath::Abs(ScaledWeight - FMath::RoundToFloat(ScaledWeight)) / GridSize;
	}

	/** Count the vertices whose skin weights of the given profile do not add up to one over the near and far bones. */
	int32 CountUnnormalizedVertices(const FMeshDescription& MeshDescription, const FName ProfileName)
	{
		const FSkeletalMeshConstAttributes Attributes(MeshDescription);
		const FSkinWeightsVertexAttributesConstRef SkinWeights = Attributes.GetVertexSkinWeights(ProfileName);

		int32 NumUnnormalizedVertices = 0;
		for (const FVertexID VertexID : MeshDescription.Vertices().GetElementIDs())
		{
			const float NearAndFarWeight = GetBoneWeight(SkinWeights, VertexID, NearBoneIndex) + GetBoneWeight(SkinWeights, VertexID, FarBoneIndex);
			if (!FMath::IsNearlyEqual(NearAndFarWeight, 1.0f, WeightTolerance) || !FMath::IsNearlyEqual(GetTotalBoneWeight(SkinWeights, VertexID), 1.0f, WeightTolerance))
			{
				++NumUnnormalizedVertices;
			}
		}
		return NumUnnormalizedVertices;
	}

	/** Count the vertices whose delta in the given morph target differs from the expected one. */
	int32 CountMismatchedMorphDeltas(const FMeshDescription& MeshDescription, const FName MorphTargetName, const FVector3f& ExpectedDelta)
	{
		const FSkeletalMeshConstAttributes Attributes(MeshDescription);
		const TVertexAttributesConstRef<FVector3f> Deltas = Attributes.GetVertexMorphPositionDelta(MorphTargetName);

		int32 NumMismatchedDeltas = 0;
		for (const FVertexID VertexID : MeshDescription.Vertices().GetElementIDs())
		{
			if (!Deltas.Get(VertexID).Equals(ExpectedDelta, 1.0e-3f))
			{
				++NumMismatchedDeltas;
			}
		}
		return NumMismatchedDeltas;
	}

	/**
	* Give a UV channel of the grid UVs that go linearly from UVAtOrigin to UVAtFarCorner across it.
	*/
	void SetGridUVs(FMeshDescription& MeshDescription, const FVector2f& UVAtOrigin, const FVector2f& UVAtFarCorner, const int32 UVChannel = 0)
	{
		FSkeletalMeshAttributes Attributes(MeshDescription);
		const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		for (const FVertexInstanceID VertexInstanceID : MeshDescription.VertexInstances().GetElementIDs())
		{
			const FVector3f Position = Positions[MeshDescription.GetVertexInstanceVertex(VertexInstanceID)];
			const FVector2f Alpha(Position.X / GridExtent, Position.Y / GridExtent);
			UVs.Set(VertexInstanceID, UVChannel, UVAtOrigin + (UVAtFarCorner - UVAtOrigin) * Alpha);
		}
	}

	/** Get how far the UVs of a channel of a mesh are, at most, from the ones SetGridUVs gives a vertex at the same position. */
	float GetMaxGridUVError(const FMeshDescription& MeshDescription, const FVector2f& UVAtOrigin, const FVector2f& UVAtFarCorner, const int32 UVChannel = 0)
	{
		const FSkeletalMeshConstAttributes Attributes(MeshDescription);
		const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
		const TVertexInstanceAttributesConstRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		float MaxError = 0.0f;
		for (const FVertexInstanceID VertexInstanceID : MeshDescription.VertexInstances().GetElementIDs())
		{
			const FVector3f Position = Positions[MeshDescription.GetVertexInstanceVertex(VertexInstanceID)];
			const FVector2f Alpha(Position.X / GridExtent, Position.Y / GridExtent);
			const FVector2f Error = UVs.Get(VertexInstanceID, UVChannel) - (UVAtOrigin + (UVAtFarCorner - UVAtOrigin) * Alpha);
			MaxError = FMath::Max3(MaxError, FMath::Abs(Error.X), FMath::Abs(Error.Y));
		}
		return MaxError;
	}

	/** Count the vertex instances of a mesh whose UVs are not the UVs of any vertex instance of another mesh. */
	int32 CountUVsMissingFrom(const FMeshDescription& MeshDescription, const FMeshDescription& OtherMeshDescription)
	{
		const TVertexInstanceAttributesConstRef<FVector2f> OtherUVs = FSkeletalMeshConstAttributes(OtherMeshDescription).GetVertexInstanceUVs();
		TSet<FVector2f> OtherUVSet;
		for (const FVertexInstanceID VertexInstanceID : OtherMeshDescription.VertexInstances().GetElementIDs())
		{
			OtherUVSet.Add(OtherUVs.Get(VertexInstanceID, 0));
		}

		const TVertexInstanceAttributesConstRef<FVector2f> UVs = FSkeletalMeshConstAttributes(MeshDescription).GetVertexInstanceUVs();
		int32 NumMissing = 0;
		for (const FVertexInstanceID VertexInstanceID : MeshDescription.VertexInstances().GetElementIDs())
		{
			if (!OtherUVSet.Contains(UVs.Get(VertexInstanceID, 0)))
			{
				++NumMissing;
			}
		}
		return NumMissing;
	}

	bool HaveSameGeometry(const FMeshDescription& MeshDescriptionA, const FMeshDescription& MeshDescriptionB)
	{
		if (MeshDescriptionA.Vertices().Num() != MeshDescriptionB.Vertices().Num() || MeshDescriptionA.Triangles().Num() != MeshDescriptionB.Triangles().Num())
		{
			return false;
		}

		const TVertexAttributesConstRef<FVector3f> PositionsA = MeshDescriptionA.GetVertexPositions();
		const TVertexAttributesConstRef<FVector3f> PositionsB = MeshDescriptionB.GetVertexPositions();
		for (const FVertexID VertexID : MeshDescriptionA.Vertices().GetElementIDs())
		{
			if (!MeshDescriptionB.IsVertexValid(VertexID) || PositionsA.Get(VertexID) != PositionsB.Get(VertexID))
			{
				return false;
			}
		}

		for (const FTriangleID TriangleID : MeshDescriptionA.Triangles().GetElementIDs())
		{
			if (!MeshDescriptionB.IsTriangleValid(TriangleID))
			{
				return false;
			}

			const TArrayView<const FVertexID> TriangleA = MeshDescriptionA.GetTriangleVertices(TriangleID);
			const TArrayView<const FVertexID> TriangleB = MeshDescriptionB.GetTriangleVertices(TriangleID);
			if (TriangleA[0] != TriangleB[0] || TriangleA[1] != TriangleB[1] || TriangleA[2] != TriangleB[2])
			{
				return false;
			}
		}

		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionGeometryTest, "System.SkeletalMeshReduction.MeshDescription.Geometry", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionGeometryTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);
	TestEqual(TEXT("Source vertex count"), SourceMesh.Vertices().Num(), NumGridVertices);
	TestEqual(TEXT("Source triangle count"), SourceMesh.Triangles().Num(), NumGridTriangles);

	FMeshDescription ReducedMesh;
	if (!TestTrue(TEXT("Reduction succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), MakeReductionParams())))
	{
		return false;
	}

	TestTrue(TEXT("Reduced mesh has triangles"), ReducedMesh.Triangles().Num() > 0);
	TestTrue(TEXT("Reduced mesh has at most half the triangles of the source"), ReducedMesh.Triangles().Num() <= NumGridTriangles / 2);
	TestTrue(TEXT("Reduced mesh has fewer vertices than the source"), ReducedMesh.Vertices().Num() < NumGridVertices);
	TestTrue(TEXT("Reduced mesh has three vertex instances per triangle at most"), ReducedMesh.VertexInstances().Num() <= ReducedMesh.Triangles().Num() * 3);
	TestEqual(TEXT("Both polygon groups are kept"), ReducedMesh.PolygonGroups().Num(), 2);

	const FSkeletalMeshConstAttributes Attributes(ReducedMesh);
	TestEqual(TEXT("Bones are kept"), Attributes.GetNumBones(), NumBones);
	TestTrue(TEXT("Skin weight profile is kept"), Attributes.GetSkinWeightProfileNames().Contains(RigidProfileName));
	TestTrue(TEXT("Uniform morph target is kept"), Attributes.HasMorphTargetPositionsAttribute(UniformMorphName));
	TestTrue(TEXT("Zero morph target is kept"), Attributes.HasMorphTargetPositionsAttribute(ZeroMorphName));

	// The source is flat and square, and so should the reduced mesh be.
	int32 NumVerticesOutsideSource = 0;
	const TVertexAttributesConstRef<FVector3f> Positions = ReducedMesh.GetVertexPositions();
	for (const FVertexID VertexID : ReducedMesh.Vertices().GetElementIDs())
	{
		const FVector3f Position = Positions.Get(VertexID);
		const bool bIsInsideSource =
			Position.X >= -0.01f && Position.X <= GridExtent + 0.01f &&
			Position.Y >= -0.01f && Position.Y <= GridExtent + 0.01f &&
			FMath::Abs(Position.Z) <= 0.01f;
		if (!bIsInsideSource)
		{
			++NumVerticesOutsideSource;
		}
	}
	TestEqual(TEXT("Vertices outside of the source grid"), NumVerticesOutsideSource, 0);

	FMeshDescription ReducedInPlaceMesh = SourceMesh;
	TestTrue(TEXT("Reduction in place succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedInPlaceMesh, ReducedInPlaceMesh, MakeReductionSettings(), MakeReductionParams()));
	TestTrue(TEXT("Reduction in place gives the same geometry"), HaveSameGeometry(ReducedMesh, ReducedInPlaceMesh));

	FMeshDescription UnreducedMesh;
	TestTrue(TEXT("Reduction to all of the triangles succeeds"), GetReducer().ReduceSkeletalMeshDescription(UnreducedMesh, SourceMesh, MakeReductionSettings(1.0f), MakeReductionParams()));
	TestEqual(TEXT("Vertex count when keeping all of the triangles"), UnreducedMesh.Vertices().Num(), NumGridVertices);
	TestEqual(TEXT("Triangle count when keeping all of the triangles"), UnreducedMesh.Triangles().Num(), NumGridTriangles);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionInfluenceTest, "System.SkeletalMeshReduction.MeshDescription.Influences", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionInfluenceTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);

	FMeshDescription NearestMesh;
	FMeshDescription InterpolatedMesh;
	const bool bReducedNearest = GetReducer().ReduceSkeletalMeshDescription(NearestMesh, SourceMesh, MakeReductionSettings(), MakeReductionParams(ESkeletalMeshReductionInfluenceTransfer::NearestVertex));
	const bool bReducedInterpolated = GetReducer().ReduceSkeletalMeshDescription(InterpolatedMesh, SourceMesh, MakeReductionSettings(), MakeReductionParams(ESkeletalMeshReductionInfluenceTransfer::Interpolated));
	if (!TestTrue(TEXT("Reduction succeeds"), bReducedNearest && bReducedInterpolated))
	{
		return false;
	}

	TestTrue(TEXT("The way influences are transferred does not change the geometry"), HaveSameGeometry(NearestMesh, InterpolatedMesh));

	TestEqual(TEXT("Nearest: unnormalized default skin weights"), CountUnnormalizedVertices(NearestMesh, NAME_None), 0);
	TestEqual(TEXT("Nearest: unnormalized profile skin weights"), CountUnnormalizedVertices(NearestMesh, RigidProfileName), 0);
	TestEqual(TEXT("Interpolated: unnormalized default skin weights"), CountUnnormalizedVertices(InterpolatedMesh, NAME_None), 0);
	TestEqual(TEXT("Interpolated: unnormalized profile skin weights"), CountUnnormalizedVertices(InterpolatedMesh, RigidProfileName), 0);

	const FSkeletalMeshConstAttributes NearestAttributes(NearestMesh);
	const FSkinWeightsVertexAttributesConstRef NearestDefaultWeights = NearestAttributes.GetVertexSkinWeights();
	const FSkinWeightsVertexAttributesConstRef NearestRigidWeights = NearestAttributes.GetVertexSkinWeights(RigidProfileName);

	// Weights copied from a source vertex are those of a column of the source grid, and stay rigid in the rigid profile.
	int32 NumNearestVerticesOffSource = 0;
	int32 NumNearestVerticesNotRigid = 0;
	for (const FVertexID VertexID : NearestMesh.Vertices().GetElementIDs())
	{
		if (GetDistanceToSourceFarBoneWeight(GetBoneWeight(NearestDefaultWeights, VertexID, FarBoneIndex)) > WeightTolerance)
		{
			++NumNearestVerticesOffSource;
		}

		const float RigidFarBoneWeight = GetBoneWeight(NearestRigidWeights, VertexID, FarBoneIndex);
		if (RigidFarBoneWeight > WeightTolerance && RigidFarBoneWeight < 1.0f - WeightTolerance)
		{
			++NumNearestVerticesNotRigid;
		}
	}
	TestEqual(TEXT("Nearest: vertices with default skin weights that no source vertex has"), NumNearestVerticesOffSource, 0);
	TestEqual(TEXT("Nearest: vertices of the rigid profile weighted to more than one bone"), NumNearestVerticesNotRigid, 0);

	const FSkeletalMeshConstAttributes InterpolatedAttributes(InterpolatedMesh);
	const FSkinWeightsVertexAttributesConstRef InterpolatedDefaultWeights = InterpolatedAttributes.GetVertexSkinWeights();
	const TVertexAttributesConstRef<FVector3f> InterpolatedPositions = InterpolatedMesh.GetVertexPositions();

	// The default skin weights are linear in X, so interpolated weights should follow the position of the vertex more
	// closely than the weights of the nearest source vertex do.
	int32 NumInterpolatedVerticesOffSource = 0;
	double InterpolatedError = 0.0;
	double NearestError = 0.0;
	for (const FVertexID VertexID : InterpolatedMesh.Vertices().GetElementIDs())
	{
		const float ExpectedFarBoneWeight = InterpolatedPositions.Get(VertexID).X / GridExtent;
		const float InterpolatedFarBoneWeight = GetBoneWeight(InterpolatedDefaultWeights, VertexID, FarBoneIndex);

		InterpolatedError += FMath::Abs(InterpolatedFarBoneWeight - ExpectedFarBoneWeight);
		NearestError += FMath::Abs(GetBoneWeight(NearestDefaultWeights, VertexID, FarBoneIndex) - ExpectedFarBoneWeight);

		if (GetDistanceToSourceFarBoneWeight(InterpolatedFarBoneWeight) > WeightTolerance)
		{
			++NumInterpolatedVerticesOffSource;
		}
	}
	TestTrue(TEXT("Interpolated: some vertices have default skin weights that no source vertex has"), NumInterpolatedVerticesOffSource > 0);
	TestTrue(TEXT("Interpolated: default skin weights follow the vertex positions at least as closely as the nearest ones"), InterpolatedError <= NearestError + UE_KINDA_SMALL_NUMBER);
	AddInfo(FString::Printf(TEXT("Summed default skin weight error over %d vertices: nearest %f, interpolated %f. %d interpolated vertices have weights that no source vertex has."),
		InterpolatedMesh.Vertices().Num(), NearestError, InterpolatedError, NumInterpolatedVerticesOffSource));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionMorphTargetTest, "System.SkeletalMeshReduction.MeshDescription.MorphTargets", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionMorphTargetTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);

	for (const ESkeletalMeshReductionInfluenceTransfer InfluenceTransfer : { ESkeletalMeshReductionInfluenceTransfer::NearestVertex, ESkeletalMeshReductionInfluenceTransfer::Interpolated })
	{
		FMeshDescription ReducedMesh;
		if (!TestTrue(TEXT("Reduction succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), MakeReductionParams(InfluenceTransfer))))
		{
			return false;
		}

		TestEqual(TEXT("Vertices that lost the delta of the uniform morph target"), CountMismatchedMorphDeltas(ReducedMesh, UniformMorphName, UniformMorphDelta), 0);
		TestEqual(TEXT("Vertices that gained a delta in the zero morph target"), CountMismatchedMorphDeltas(ReducedMesh, ZeroMorphName, FVector3f::ZeroVector), 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionBakePoseTest, "System.SkeletalMeshReduction.MeshDescription.BakePose", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionBakePoseTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);

	// Lifting the far bone tilts the grid, since the default skin weights are linear in X.
	const float FarBoneLift = 40.0f;
	const FMatrix BakePose[NumBones] = { FMatrix::Identity, FMatrix::Identity, FTranslationMatrix(FVector(0.0, 0.0, FarBoneLift)) };
	const FName BonesToRemove[1] = { BoneNames[FarBoneIndex] };

	FSkeletalMeshDescriptionReductionParams Params = MakeReductionParams();
	Params.BakePoseBoneTransforms = BakePose;
	Params.BonesToRemove = BonesToRemove;

	FMeshDescription ReducedMesh;
	if (!TestTrue(TEXT("Reduction succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), Params)))
	{
		return false;
	}

	int32 NumVerticesOffPosedSource = 0;
	const TVertexAttributesConstRef<FVector3f> Positions = ReducedMesh.GetVertexPositions();
	for (const FVertexID VertexID : ReducedMesh.Vertices().GetElementIDs())
	{
		const FVector3f Position = Positions.Get(VertexID);
		if (!FMath::IsNearlyEqual(Position.Z, FarBoneLift * Position.X / GridExtent, 0.05f))
		{
			++NumVerticesOffPosedSource;
		}
	}
	TestEqual(TEXT("Vertices that are not on the posed source grid"), NumVerticesOffPosedSource, 0);

	// A translation of the bones does not change the direction of a morph target delta.
	TestEqual(TEXT("Vertices that lost the delta of the uniform morph target"), CountMismatchedMorphDeltas(ReducedMesh, UniformMorphName, UniformMorphDelta), 0);

	const FSkeletalMeshConstAttributes Attributes(ReducedMesh);
	// Removing a bone only unbinds the vertices from it. The bone itself stays, so that bone indices keep their meaning.
	TestEqual(TEXT("Bone count after removing the far bone"), Attributes.GetNumBones(), NumBones);

	// The weights of the removed bone move to its parent, in every skin weight profile.
	for (const FName ProfileName : { FName(NAME_None), RigidProfileName })
	{
		const FSkinWeightsVertexAttributesConstRef SkinWeights = Attributes.GetVertexSkinWeights(ProfileName);

		int32 NumVerticesNotOnNearBone = 0;
		for (const FVertexID VertexID : ReducedMesh.Vertices().GetElementIDs())
		{
			if (!FMath::IsNearlyEqual(GetBoneWeight(SkinWeights, VertexID, NearBoneIndex), 1.0f, WeightTolerance) || !FMath::IsNearlyEqual(GetTotalBoneWeight(SkinWeights, VertexID), 1.0f, WeightTolerance))
			{
				++NumVerticesNotOnNearBone;
			}
		}
		TestEqual(*FString::Printf(TEXT("Vertices not fully weighted to the near bone in profile '%s'"), *ProfileName.ToString()), NumVerticesNotOnNearBone, 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionBakeRotationTest, "System.SkeletalMeshReduction.MeshDescription.BakeRotation", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionBakeRotationTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);

	// With every bone given the same rotation the whole mesh is rotated rigidly, and so are the morph target deltas.
	const FMatrix Rotation = FQuatRotationMatrix(FQuat(FVector::XAxisVector, UE_DOUBLE_HALF_PI));
	const FMatrix BakePose[NumBones] = { Rotation, Rotation, Rotation };

	FSkeletalMeshDescriptionReductionParams Params = MakeReductionParams();
	Params.BakePoseBoneTransforms = BakePose;

	FMeshDescription ReducedMesh;
	if (!TestTrue(TEXT("Reduction succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), Params)))
	{
		return false;
	}

	const FVector3f ExpectedDelta(FVector(Rotation.TransformVector(FVector(UniformMorphDelta))));
	TestEqual(TEXT("Vertices whose uniform morph target delta was not rotated with the mesh"), CountMismatchedMorphDeltas(ReducedMesh, UniformMorphName, ExpectedDelta), 0);
	TestEqual(TEXT("Vertices that gained a delta in the zero morph target"), CountMismatchedMorphDeltas(ReducedMesh, ZeroMorphName, FVector3f::ZeroVector), 0);

	int32 NumVerticesOffPosedSource = 0;
	const TVertexAttributesConstRef<FVector3f> Positions = ReducedMesh.GetVertexPositions();
	for (const FVertexID VertexID : ReducedMesh.Vertices().GetElementIDs())
	{
		// The grid lies in the XY plane, which the rotation takes to the XZ plane.
		if (FMath::Abs(Positions.Get(VertexID).Y) > 0.05f)
		{
			++NumVerticesOffPosedSource;
		}
	}
	TestEqual(TEXT("Vertices that are not on the posed source grid"), NumVerticesOffPosedSource, 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionBakeShearTest, "System.SkeletalMeshReduction.MeshDescription.BakeShear", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionBakeShearTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);

	// A rotation followed by a non-uniform scale shears, which is what a bone below a non-uniformly scaled bone gets. A transform cannot hold it.
	const FMatrix Shear = FQuatRotationMatrix(FQuat(FVector::ZAxisVector, 0.25 * UE_DOUBLE_PI)) * FScaleMatrix(FVector(1.0, 3.0, 1.0));
	const FMatrix BakePose[NumBones] = { Shear, Shear, Shear };

	FSkeletalMeshDescriptionReductionParams Params = MakeReductionParams();
	Params.BakePoseBoneTransforms = BakePose;

	FMeshDescription ReducedMesh;
	if (!TestTrue(TEXT("Reduction succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), Params)))
	{
		return false;
	}

	const FVector3f ExpectedDelta(FVector(Shear.TransformVector(FVector(UniformMorphDelta))));
	TestEqual(TEXT("Vertices whose uniform morph target delta was not sheared with the mesh"), CountMismatchedMorphDeltas(ReducedMesh, UniformMorphName, ExpectedDelta), 0);
	TestEqual(TEXT("Vertices that gained a delta in the zero morph target"), CountMismatchedMorphDeltas(ReducedMesh, ZeroMorphName, FVector3f::ZeroVector), 0);

	// The shear above leaves the normals of the grid alone. One that tilts the grid tells normals that stay perpendicular to it from normals posed like tangents.
	// The second one also shrinks the grid, which a normal has to come through at unit length.
	const FMatrix TiltingShear = FQuatRotationMatrix(FQuat(FVector::XAxisVector, 0.25 * UE_DOUBLE_PI)) * FScaleMatrix(FVector(1.0, 3.0, 1.0));
	const FMatrix TiltingShears[] = { TiltingShear, TiltingShear * FScaleMatrix(0.005) };

	const FVector3f ExpectedNormal(FVector::CrossProduct(TiltingShear.TransformVector(FVector::XAxisVector), TiltingShear.TransformVector(FVector::YAxisVector)).GetSafeNormal());

	for (const FMatrix& TiltingBoneMatrix : TiltingShears)
	{
		const FMatrix TiltingBakePose[NumBones] = { TiltingBoneMatrix, TiltingBoneMatrix, TiltingBoneMatrix };
		Params.BakePoseBoneTransforms = TiltingBakePose;

		FMeshDescription TiltedMesh;
		if (!TestTrue(TEXT("Reduction with a tilting shear succeeds"), GetReducer().ReduceSkeletalMeshDescription(TiltedMesh, SourceMesh, MakeReductionSettings(), Params)))
		{
			return false;
		}

		const TVertexInstanceAttributesConstRef<FVector3f> TiltedNormals = FSkeletalMeshConstAttributes(TiltedMesh).GetVertexInstanceNormals();

		int32 NumNormalsOffPerpendicular = 0;
		for (const FVertexInstanceID VertexInstanceID : TiltedMesh.VertexInstances().GetElementIDs())
		{
			if (!TiltedNormals[VertexInstanceID].Equals(ExpectedNormal, 1.0e-3f))
			{
				++NumNormalsOffPerpendicular;
			}
		}
		TestTrue(TEXT("The sheared mesh has vertex instances"), TiltedMesh.VertexInstances().Num() > 0);
		TestEqual(TEXT("Normals that are not perpendicular to the sheared grid"), NumNormalsOffPerpendicular, 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionPolygonGroupTest, "System.SkeletalMeshReduction.MeshDescription.PolygonGroups", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionPolygonGroupTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);

	const FPolygonGroupID LeftPolygonGroupID(0);
	const FPolygonGroupID RightPolygonGroupID(1);

	{
		const FPolygonGroupID PolygonGroupsToExclude[1] = { RightPolygonGroupID };
		FSkeletalMeshDescriptionReductionParams Params = MakeReductionParams();
		Params.PolygonGroupsToExclude = PolygonGroupsToExclude;

		FMeshDescription ReducedMesh;
		if (!TestTrue(TEXT("Reduction with an excluded polygon group succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), Params)))
		{
			return false;
		}

		TestEqual(TEXT("Polygon groups left after excluding one"), ReducedMesh.PolygonGroups().Num(), 1);
		TestTrue(TEXT("The polygon group that was not excluded is kept"), ReducedMesh.IsPolygonGroupValid(LeftPolygonGroupID));

		int32 NumVerticesInExcludedHalf = 0;
		const TVertexAttributesConstRef<FVector3f> Positions = ReducedMesh.GetVertexPositions();
		for (const FVertexID VertexID : ReducedMesh.Vertices().GetElementIDs())
		{
			if (Positions.Get(VertexID).X > GridExtent * 0.5f + 0.01f)
			{
				++NumVerticesInExcludedHalf;
			}
		}
		TestEqual(TEXT("Vertices left in the excluded half of the grid"), NumVerticesInExcludedHalf, 0);
	}

	{
		const auto CountTriangles = [](const FMeshDescription& MeshDescription, const FPolygonGroupID PolygonGroupID)
		{
			return MeshDescription.IsPolygonGroupValid(PolygonGroupID) ? MeshDescription.GetNumPolygonGroupTriangles(PolygonGroupID) : 0;
		};

		const FPolygonGroupID PolygonGroupsToPrioritize[1] = { LeftPolygonGroupID };
		FSkeletalMeshDescriptionReductionParams Params = MakeReductionParams();
		Params.PolygonGroupsToPrioritize = PolygonGroupsToPrioritize;
		Params.WeightOfPrioritization = 100.0f;

		FMeshDescription ReducedMesh;
		if (!TestTrue(TEXT("Reduction with a prioritized polygon group succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), Params)))
		{
			return false;
		}

		const int32 NumLeftTriangles = CountTriangles(ReducedMesh, LeftPolygonGroupID);
		const int32 NumRightTriangles = CountTriangles(ReducedMesh, RightPolygonGroupID);
		TestTrue(TEXT("The prioritized polygon group keeps more triangles than the other one"), NumLeftTriangles > NumRightTriangles);
		AddInfo(FString::Printf(TEXT("Triangles kept: %d in the prioritized polygon group, %d in the other one."), NumLeftTriangles, NumRightTriangles));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionUVTest, "System.SkeletalMeshReduction.MeshDescription.UVs", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionUVTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	// The UVs are linear in the position of the vertices of a flat mesh, so the ones of the reduced mesh have to be too.
	struct FUVRange
	{
		const TCHAR* Name;
		FVector2f UVAtOrigin;
		FVector2f UVAtFarCorner;
		float Tolerance;
	};
	const FUVRange UVRanges[] =
	{
		{ TEXT("UVs within the unit square"), FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f), 1.0e-3f },
		// Far larger than what the simplifier is given, which must not show in the result.
		{ TEXT("UVs in the thousands"), FVector2f(-2000.0f, 500.0f), FVector2f(6000.0f, 3500.0f), 1.0f },
		{ TEXT("UVs in the millions"), FVector2f(1.0e6f, -3.0e6f), FVector2f(5.0e6f, 2.0e6f), 1.0e3f },
	};

	// With this setting on, UVs are not interpolated across triangles in a plane through the origin, which the grid is in.
	FSkeletalMeshOptimizationSettings Settings = MakeReductionSettings();
	Settings.bImproveTrianglesForCloth = false;

	for (const FUVRange& UVRange : UVRanges)
	{
		FMeshDescription SourceMesh;
		MakeGridMesh(SourceMesh);
		SetGridUVs(SourceMesh, UVRange.UVAtOrigin, UVRange.UVAtFarCorner);

		FMeshDescription ReducedMesh;
		if (!TestTrue(TEXT("Reduction succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, Settings, MakeReductionParams())))
		{
			return false;
		}
		TestTrue(TEXT("Triangle count is reduced"), ReducedMesh.Triangles().Num() < NumGridTriangles);

		const float MaxError = GetMaxGridUVError(ReducedMesh, UVRange.UVAtOrigin, UVRange.UVAtFarCorner);
		AddInfo(FString::Printf(TEXT("%s: largest UV error of the reduced mesh is %g."), UVRange.Name, MaxError));
		TestTrue(FString::Printf(TEXT("%s stay linear across the reduced mesh"), UVRange.Name), MaxError <= UVRange.Tolerance);

		FMeshDescription UnreducedMesh;
		TestTrue(TEXT("Reduction to 100% succeeds"), GetReducer().ReduceSkeletalMeshDescription(UnreducedMesh, SourceMesh, MakeReductionSettings(1.0f), MakeReductionParams()));
		TestEqual(FString::Printf(TEXT("%s are unchanged when nothing is reduced"), UVRange.Name), GetMaxGridUVError(UnreducedMesh, UVRange.UVAtOrigin, UVRange.UVAtFarCorner), 0.0f);

		const int32 NearestVertexUVChannels[] = { 0 };
		FSkeletalMeshDescriptionReductionParams NearestParams = MakeReductionParams();
		NearestParams.NearestVertexUVChannels = NearestVertexUVChannels;
		FMeshDescription NearestMesh;
		TestTrue(TEXT("Reduction with UVs from the nearest vertex succeeds"), GetReducer().ReduceSkeletalMeshDescription(NearestMesh, SourceMesh, Settings, NearestParams));
		TestTrue(TEXT("Where the UVs come from does not change the geometry"), HaveSameGeometry(ReducedMesh, NearestMesh));
		TestEqual(FString::Printf(TEXT("%s from the nearest vertex that no source vertex has"), UVRange.Name), CountUVsMissingFrom(NearestMesh, SourceMesh), 0);
		TestTrue(FString::Printf(TEXT("Interpolated %s include ones that no source vertex has"), UVRange.Name), CountUVsMissingFrom(ReducedMesh, SourceMesh) > 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionMissingSkinWeightsTest, "System.SkeletalMeshReduction.MeshDescription.MissingSkinWeights", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionMissingSkinWeightsTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);
	FSkeletalMeshAttributes(SourceMesh).UnregisterSkinWeightAttribute(RigidProfileName);
	SourceMesh.VertexAttributes().UnregisterAttribute(MeshAttribute::Vertex::SkinWeights);

	AddExpectedMessagePlain(TEXT("Cannot reduce a mesh description that has no skin weights"), ELogVerbosity::Warning);

	FMeshDescription ReducedMesh;
	TestFalse(TEXT("Reduction of a mesh without skin weights fails"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), MakeReductionParams()));
	TestTrue(TEXT("A failed reduction leaves the destination alone"), ReducedMesh.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionUVChannelCountTest, "System.SkeletalMeshReduction.MeshDescription.UVChannelCounts", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionUVChannelCountTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	// As in the UVs test, so that the UVs the simplifier is given stay linear across the flat grid.
	FSkeletalMeshOptimizationSettings Settings = MakeReductionSettings();
	Settings.bImproveTrianglesForCloth = false;

	// Every channel gets a range of its own, so that one channel ending up in another shows.
	const auto GetUVAtOrigin = [](const int32 UVChannel) { return FVector2f(static_cast<float>(UVChannel), static_cast<float>(-UVChannel)); };
	const auto GetUVAtFarCorner = [](const int32 UVChannel) { return FVector2f(static_cast<float>(2 * UVChannel + 1), 1.0f); };

	// The simplifier takes four UV channels at most, and works with quadrics of a size of their own for each number of channels
	// up to that. The channels past the fourth are carried over by replaying the collapses.
	constexpr int32 MaxNumSimplifiedUVChannels = 4;
	for (const int32 NumUVChannels : { 0, 1, 2, 3, 4, 6 })
	{
		FMeshDescription SourceMesh;
		MakeGridMesh(SourceMesh);
		if (NumUVChannels == 0)
		{
			SourceMesh.VertexInstanceAttributes().UnregisterAttribute(MeshAttribute::VertexInstance::TextureCoordinate);
		}
		else
		{
			FSkeletalMeshAttributes(SourceMesh).GetVertexInstanceUVs().SetNumChannels(NumUVChannels);
			for (int32 UVChannel = 0; UVChannel < NumUVChannels; ++UVChannel)
			{
				SetGridUVs(SourceMesh, GetUVAtOrigin(UVChannel), GetUVAtFarCorner(UVChannel), UVChannel);
			}
		}

		FMeshDescription ReducedMesh;
		if (!TestTrue(FString::Printf(TEXT("Reduction of a mesh with %d UV channels succeeds"), NumUVChannels), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, Settings, MakeReductionParams())))
		{
			return false;
		}
		TestTrue(FString::Printf(TEXT("Triangle count of a mesh with %d UV channels is reduced"), NumUVChannels), ReducedMesh.Triangles().Num() < NumGridTriangles);

		if (NumUVChannels == 0)
		{
			continue;
		}

		const TVertexInstanceAttributesConstRef<FVector2f> ReducedUVs = FSkeletalMeshConstAttributes(ReducedMesh).GetVertexInstanceUVs();
		if (!TestTrue(FString::Printf(TEXT("A mesh with %d UV channels still has UVs when reduced"), NumUVChannels), ReducedUVs.IsValid()) ||
			!TestEqual(FString::Printf(TEXT("UV channels of a reduced mesh that had %d"), NumUVChannels), ReducedUVs.GetNumChannels(), NumUVChannels))
		{
			return false;
		}

		for (int32 UVChannel = 0; UVChannel < NumUVChannels; ++UVChannel)
		{
			const FVector2f UVAtOrigin = GetUVAtOrigin(UVChannel);
			const FVector2f UVAtFarCorner = GetUVAtFarCorner(UVChannel);
			if (UVChannel < MaxNumSimplifiedUVChannels)
			{
				const float MaxError = GetMaxGridUVError(ReducedMesh, UVAtOrigin, UVAtFarCorner, UVChannel);
				TestTrue(FString::Printf(TEXT("UV channel %d of %d stays linear across the reduced mesh (largest error %g)"), UVChannel, NumUVChannels, MaxError), MaxError <= 1.0e-2f);
			}
			else
			{
				// Interpolated along the collapsed edges, which keeps the UVs within the range of the source but not linear in the position.
				int32 NumUVsOutOfRange = 0;
				for (const FVertexInstanceID VertexInstanceID : ReducedMesh.VertexInstances().GetElementIDs())
				{
					const FVector2f UV = ReducedUVs.Get(VertexInstanceID, UVChannel);
					if (UV.X < UVAtOrigin.X - 1.0e-3f || UV.X > UVAtFarCorner.X + 1.0e-3f || UV.Y < UVAtOrigin.Y - 1.0e-3f || UV.Y > UVAtFarCorner.Y + 1.0e-3f)
					{
						++NumUVsOutOfRange;
					}
				}
				TestEqual(FString::Printf(TEXT("UVs of channel %d of %d outside the range of the source"), UVChannel, NumUVChannels), NumUVsOutOfRange, 0);
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionMorphNormalTest, "System.SkeletalMeshReduction.MeshDescription.MorphNormals", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionMorphNormalTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	const FName NormalMorphName("Normals");
	const FVector3f NormalDelta(0.3f, -0.2f, 0.1f);

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);
	{
		FSkeletalMeshAttributes Attributes(SourceMesh);
		Attributes.RegisterMorphTargetAttribute(NormalMorphName, /*bIncludeNormals*/ true);
		TVertexInstanceAttributesRef<FVector3f> NormalDeltas = Attributes.GetVertexInstanceMorphNormalDelta(NormalMorphName);
		for (const FVertexInstanceID VertexInstanceID : SourceMesh.VertexInstances().GetElementIDs())
		{
			NormalDeltas.Set(VertexInstanceID, NormalDelta);
		}
	}

	// What a matrix does to a normal: it keeps it perpendicular to the surface, which is the inverse transpose of what it does to the surface.
	const auto PoseNormal = [](const FMatrix& BoneMatrix, const FVector& Normal)
	{
		return FVector(BoneMatrix.Inverse().GetTransposed().TransformVector(Normal)).GetSafeNormal();
	};

	// The normals of the grid are all the Z axis, and the morphed normals all the Z axis with the delta added.
	// Posing takes each of the two to where the matrix takes a normal, and the delta is what is between them then.
	const auto GetExpectedDelta = [&PoseNormal, &NormalDelta](const FMatrix& BoneMatrix)
	{
		const FVector MorphedNormal = FVector::ZAxisVector + FVector(NormalDelta);
		return FVector3f(PoseNormal(BoneMatrix, MorphedNormal) * MorphedNormal.Size() - PoseNormal(BoneMatrix, FVector::ZAxisVector));
	};

	struct FPose
	{
		const TCHAR* Name;
		bool bIsPosed;
		FMatrix BoneMatrix;
	};
	const FPose Poses[] =
	{
		{ TEXT("the reference pose"), false, FMatrix::Identity },
		{ TEXT("a rotated pose"), true, FQuatRotationMatrix(FQuat(FVector::XAxisVector, 0.25 * UE_DOUBLE_PI)) },
		{ TEXT("a sheared pose"), true, FQuatRotationMatrix(FQuat(FVector::XAxisVector, 0.25 * UE_DOUBLE_PI)) * FScaleMatrix(FVector(1.0, 3.0, 1.0)) },
		{ TEXT("a mirrored pose"), true, FScaleMatrix(FVector(1.0, 1.0, -1.0)) },
	};

	for (const FPose& Pose : Poses)
	{
		const FMatrix BakePose[NumBones] = { Pose.BoneMatrix, Pose.BoneMatrix, Pose.BoneMatrix };
		FSkeletalMeshDescriptionReductionParams Params = MakeReductionParams();
		if (Pose.bIsPosed)
		{
			Params.BakePoseBoneTransforms = BakePose;
		}

		FMeshDescription ReducedMesh;
		if (!TestTrue(FString::Printf(TEXT("Reduction in %s succeeds"), Pose.Name), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), Params)))
		{
			return false;
		}
		TestTrue(TEXT("Triangle count is reduced"), ReducedMesh.Triangles().Num() < NumGridTriangles);

		const TVertexInstanceAttributesConstRef<FVector3f> ReducedDeltas = FSkeletalMeshConstAttributes(ReducedMesh).GetVertexInstanceMorphNormalDelta(NormalMorphName);
		if (!TestTrue(FString::Printf(TEXT("The normal deltas of the morph target are kept in %s"), Pose.Name), ReducedDeltas.IsValid()))
		{
			return false;
		}

		// A rotation takes the delta along like any other vector, which the general case has to come down to.
		const FVector3f ExpectedDelta = GetExpectedDelta(Pose.BoneMatrix);
		if (Pose.BoneMatrix.Equals(FMatrix::Identity))
		{
			TestTrue(TEXT("The expected delta in the reference pose is the delta of the source"), ExpectedDelta.Equals(NormalDelta, 1.0e-4f));
		}

		int32 NumMismatchedDeltas = 0;
		for (const FVertexInstanceID VertexInstanceID : ReducedMesh.VertexInstances().GetElementIDs())
		{
			if (!ReducedDeltas.Get(VertexInstanceID).Equals(ExpectedDelta, 1.0e-3f))
			{
				++NumMismatchedDeltas;
			}
		}
		TestTrue(TEXT("The reduced mesh has vertex instances"), ReducedMesh.VertexInstances().Num() > 0);
		TestEqual(FString::Printf(TEXT("Normal deltas of the morph target that are not posed with their normal in %s"), Pose.Name), NumMismatchedDeltas, 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionBonePriorityTest, "System.SkeletalMeshReduction.MeshDescription.BonesToPrioritize", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionBonePriorityTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);

	// The vertices of the left polygon group are mainly weighted to the near bone, and those of the right one to the far bone.
	const FPolygonGroupID LeftPolygonGroupID(0);
	const FPolygonGroupID RightPolygonGroupID(1);
	const auto CountTriangles = [](const FMeshDescription& MeshDescription, const FPolygonGroupID PolygonGroupID)
	{
		return MeshDescription.IsPolygonGroupValid(PolygonGroupID) ? MeshDescription.GetNumPolygonGroupTriangles(PolygonGroupID) : 0;
	};

	struct FPriority
	{
		FName BoneName;
		FPolygonGroupID PrioritizedPolygonGroupID;
		FPolygonGroupID OtherPolygonGroupID;
	};
	const FPriority Priorities[] =
	{
		{ BoneNames[NearBoneIndex], LeftPolygonGroupID, RightPolygonGroupID },
		{ BoneNames[FarBoneIndex], RightPolygonGroupID, LeftPolygonGroupID },
	};

	for (const FPriority& Priority : Priorities)
	{
		const FName BonesToPrioritize[1] = { Priority.BoneName };
		FSkeletalMeshDescriptionReductionParams Params = MakeReductionParams();
		Params.BonesToPrioritize = BonesToPrioritize;
		Params.WeightOfPrioritization = 100.0f;

		FMeshDescription ReducedMesh;
		if (!TestTrue(TEXT("Reduction with a prioritized bone succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(), Params)))
		{
			return false;
		}

		const int32 NumPrioritizedTriangles = CountTriangles(ReducedMesh, Priority.PrioritizedPolygonGroupID);
		const int32 NumOtherTriangles = CountTriangles(ReducedMesh, Priority.OtherPolygonGroupID);
		TestTrue(FString::Printf(TEXT("The half of the grid weighted to the prioritized bone '%s' keeps more triangles than the other half"), *Priority.BoneName.ToString()), NumPrioritizedTriangles > NumOtherTriangles);
		AddInfo(FString::Printf(TEXT("Triangles kept with bone '%s' prioritized: %d in its half, %d in the other one."), *Priority.BoneName.ToString(), NumPrioritizedTriangles, NumOtherTriangles));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshDescriptionReductionPolygonTest, "System.SkeletalMeshReduction.MeshDescription.Polygons", SkeletalSimplifier::Tests::TestFlags)
bool FSkeletalMeshDescriptionReductionPolygonTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	const FName CellAttributeName("TestGridCell");

	// The cell of the grid that a triangle of the source is in, counted row by row.
	const auto GetCellOfSourceTriangle = [](const FMeshDescription& MeshDescription, const FTriangleID TriangleID)
	{
		const TVertexAttributesConstRef<FVector3f> Positions = MeshDescription.GetVertexPositions();
		FVector3f Center = FVector3f::ZeroVector;
		for (const FVertexID VertexID : MeshDescription.GetTriangleVertices(TriangleID))
		{
			Center += Positions.Get(VertexID) / 3.0f;
		}
		const int32 Column = FMath::Clamp(FMath::FloorToInt32(Center.X / CellSize), 0, GridSize - 1);
		const int32 Row = FMath::Clamp(FMath::FloorToInt32(Center.Y / CellSize), 0, GridSize - 1);
		return Row * GridSize + Column;
	};
	const auto GetObjectNameOfCell = [](const int32 Cell)
	{
		return FName(TEXT("Row"), Cell / GridSize + 1);
	};

	// The two triangles of each cell are made one polygon, named after its row. Each triangle is told which cell it is in.
	FMeshDescription SourceMesh;
	MakeGridMesh(SourceMesh);
	{
		FStaticMeshAttributes Attributes(SourceMesh);
		Attributes.RegisterTrianglePolygonAssociationAttribute();
		TTriangleAttributesRef<int32> PolygonAssociation = Attributes.GetPolygonAssociation();
		for (const FTriangleID TriangleID : SourceMesh.Triangles().GetElementIDs())
		{
			PolygonAssociation.Set(TriangleID, GetCellOfSourceTriangle(SourceMesh, TriangleID));
		}
		SourceMesh.PolygonizeMesh(MeshAttribute::Triangle::PolygonAssociation);
		Attributes.UnregisterTrianglePolygonAssociationAttribute();

		Attributes.RegisterPolygonObjectNameAttribute();
		TPolygonAttributesRef<FName> ObjectNames = Attributes.GetPolygonObjectNames();
		for (const FPolygonID PolygonID : SourceMesh.Polygons().GetElementIDs())
		{
			ObjectNames.Set(PolygonID, GetObjectNameOfCell(GetCellOfSourceTriangle(SourceMesh, SourceMesh.GetPolygonTriangles(PolygonID)[0])));
		}

		TTriangleAttributesRef<int32> Cells = SourceMesh.TriangleAttributes().RegisterAttribute<int32>(CellAttributeName, 1, INDEX_NONE);
		for (const FTriangleID TriangleID : SourceMesh.Triangles().GetElementIDs())
		{
			Cells.Set(TriangleID, GetCellOfSourceTriangle(SourceMesh, TriangleID));
		}
	}
	if (!TestEqual(TEXT("Polygons of the source grid"), SourceMesh.Polygons().Num(), GridSize * GridSize))
	{
		return false;
	}

	struct FPolygonCounts
	{
		int32 NumPolygonsOfSeveralTriangles = 0;
		int32 NumPolygonsOfSeveralCells = 0;
		int32 NumPolygonsWithWrongObjectName = 0;
		int32 NumTrianglesWithoutCell = 0;
		int32 NumTrianglesInWrongPolygonGroup = 0;
	};
	const auto CountPolygons = [&CellAttributeName, &GetObjectNameOfCell](const FMeshDescription& MeshDescription, FPolygonCounts& OutCounts)
	{
		const TTriangleAttributesConstRef<int32> Cells = MeshDescription.TriangleAttributes().GetAttributesRef<int32>(CellAttributeName);
		const TPolygonAttributesConstRef<FName> ObjectNames = FStaticMeshConstAttributes(MeshDescription).GetPolygonObjectNames();
		if (!Cells.IsValid() || !ObjectNames.IsValid())
		{
			return false;
		}

		for (const FPolygonID PolygonID : MeshDescription.Polygons().GetElementIDs())
		{
			const TArrayView<const FTriangleID> TriangleIDs = MeshDescription.GetPolygonTriangles(PolygonID);
			const int32 Cell = Cells.Get(TriangleIDs[0]);
			OutCounts.NumPolygonsOfSeveralTriangles += (TriangleIDs.Num() > 1) ? 1 : 0;

			bool bIsOfOneCell = true;
			for (const FTriangleID TriangleID : TriangleIDs)
			{
				const int32 TriangleCell = Cells.Get(TriangleID);
				bIsOfOneCell = bIsOfOneCell && TriangleCell == Cell;
				if (TriangleCell == INDEX_NONE)
				{
					++OutCounts.NumTrianglesWithoutCell;
				}
				// The left half of the columns of the grid is the first polygon group, and the right half the second.
				else if (MeshDescription.GetTrianglePolygonGroup(TriangleID).GetValue() != ((TriangleCell % GridSize < GridSize / 2) ? 0 : 1))
				{
					++OutCounts.NumTrianglesInWrongPolygonGroup;
				}
			}
			OutCounts.NumPolygonsOfSeveralCells += bIsOfOneCell ? 0 : 1;
			OutCounts.NumPolygonsWithWrongObjectName += (Cell != INDEX_NONE && ObjectNames.Get(PolygonID) == GetObjectNameOfCell(Cell)) ? 0 : 1;
		}
		return true;
	};

	// With nothing reduced, every polygon is as it was.
	{
		FMeshDescription UnreducedMesh;
		if (!TestTrue(TEXT("Reduction to all of the triangles succeeds"), GetReducer().ReduceSkeletalMeshDescription(UnreducedMesh, SourceMesh, MakeReductionSettings(1.0f), MakeReductionParams())))
		{
			return false;
		}
		TestEqual(TEXT("Triangle count when keeping all of the triangles"), UnreducedMesh.Triangles().Num(), NumGridTriangles);
		TestEqual(TEXT("Polygon count when keeping all of the triangles"), UnreducedMesh.Polygons().Num(), GridSize * GridSize);

		FPolygonCounts Counts;
		if (!TestTrue(TEXT("The triangle and polygon attributes are kept when keeping all of the triangles"), CountPolygons(UnreducedMesh, Counts)))
		{
			return false;
		}
		TestEqual(TEXT("Unreduced: polygons of two triangles"), Counts.NumPolygonsOfSeveralTriangles, GridSize * GridSize);
		TestEqual(TEXT("Unreduced: polygons with triangles of more than one cell"), Counts.NumPolygonsOfSeveralCells, 0);
		TestEqual(TEXT("Unreduced: polygons without the name of their row"), Counts.NumPolygonsWithWrongObjectName, 0);
		TestEqual(TEXT("Unreduced: triangles that lost their cell"), Counts.NumTrianglesWithoutCell, 0);
		TestEqual(TEXT("Unreduced: triangles whose cell is not in their polygon group"), Counts.NumTrianglesInWrongPolygonGroup, 0);

		int32 NumTrianglesInWrongCell = 0;
		const TTriangleAttributesConstRef<int32> Cells = UnreducedMesh.TriangleAttributes().GetAttributesRef<int32>(CellAttributeName);
		for (const FTriangleID TriangleID : UnreducedMesh.Triangles().GetElementIDs())
		{
			if (Cells.Get(TriangleID) != GetCellOfSourceTriangle(UnreducedMesh, TriangleID))
			{
				++NumTrianglesInWrongCell;
			}
		}
		TestEqual(TEXT("Unreduced: triangles with the cell of another triangle"), NumTrianglesInWrongCell, 0);
	}

	// Reduced, the triangles left of a cell are one polygon where they still can be, and a polygon each where not.
	for (const float TrianglePercentage : { 0.75f, 0.25f })
	{
		FMeshDescription ReducedMesh;
		if (!TestTrue(TEXT("Reduction succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, SourceMesh, MakeReductionSettings(TrianglePercentage), MakeReductionParams())))
		{
			return false;
		}
		TestTrue(TEXT("Triangle count is reduced"), ReducedMesh.Triangles().Num() < NumGridTriangles);
		TestTrue(TEXT("Reduced: there are no more polygons than triangles"), ReducedMesh.Polygons().Num() <= ReducedMesh.Triangles().Num());

		FPolygonCounts Counts;
		if (!TestTrue(TEXT("The triangle and polygon attributes are kept when reducing"), CountPolygons(ReducedMesh, Counts)))
		{
			return false;
		}
		TestEqual(TEXT("Reduced: polygons with triangles of more than one cell"), Counts.NumPolygonsOfSeveralCells, 0);
		TestEqual(TEXT("Reduced: polygons without the name of their row"), Counts.NumPolygonsWithWrongObjectName, 0);
		TestEqual(TEXT("Reduced: triangles that lost their cell"), Counts.NumTrianglesWithoutCell, 0);
		TestEqual(TEXT("Reduced: triangles whose cell is not in their polygon group"), Counts.NumTrianglesInWrongPolygonGroup, 0);
		TestEqual(TEXT("Reduced: polygons of several triangles"), Counts.NumPolygonsOfSeveralTriangles, ReducedMesh.Triangles().Num() - ReducedMesh.Polygons().Num());
		if (TrianglePercentage > 0.5f)
		{
			// Not all of the cells can have lost a triangle with this many left.
			TestTrue(TEXT("Lightly reduced: some cells are still one polygon"), Counts.NumPolygonsOfSeveralTriangles > 0);
		}
		AddInfo(FString::Printf(TEXT("Reduced to %d%%: %d triangles in %d polygons, %d of them of two triangles."),
			FMath::RoundToInt32(TrianglePercentage * 100.0f), ReducedMesh.Triangles().Num(), ReducedMesh.Polygons().Num(), Counts.NumPolygonsOfSeveralTriangles));
	}

	// A source of a polygon per triangle stays one.
	{
		FMeshDescription TriangleMesh;
		MakeGridMesh(TriangleMesh);
		FMeshDescription ReducedMesh;
		TestTrue(TEXT("Reduction of a mesh of a polygon per triangle succeeds"), GetReducer().ReduceSkeletalMeshDescription(ReducedMesh, TriangleMesh, MakeReductionSettings(), MakeReductionParams()));
		TestEqual(TEXT("Polygons of a reduced mesh that had a polygon per triangle"), ReducedMesh.Polygons().Num(), ReducedMesh.Triangles().Num());
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
