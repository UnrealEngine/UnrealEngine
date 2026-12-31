// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshLegacyImportData.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/MorphTarget.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSourceModel.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MeshDescription.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SkeletalMeshLODImporterData.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkinWeightProfile.h"
#include "SkeletalMeshAttributes.h"
#include "UObject/Package.h"

/** Gives a source model the raw mesh that an old asset would have loaded. */
struct FSkeletalMeshSourceModelTestAccess
{
	static void SetRawMesh(FSkeletalMeshSourceModel& SourceModel, FSkeletalMeshImportData& ImportData, int32 LODIndex)
	{
		SourceModel.RawMeshBulkData = MakeShared<FRawSkeletalMeshBulkData>();
		SourceModel.RawMeshBulkData->SaveRawMesh(ImportData);
		SourceModel.RawMeshBulkDataLODIndex = LODIndex;
	}

	static bool HasRawMesh(const FSkeletalMeshSourceModel& SourceModel)
	{
		return SourceModel.RawMeshBulkData.IsValid();
	}
};

namespace UE::SkeletalMesh::LegacyImportDataTests
{

/** One triangle for each material, with its own points, all bound to one bone. */
static FSkeletalMeshImportData MakeTriangles(TConstArrayView<const TCHAR*> Materials)
{
	FSkeletalMeshImportData Data;
	Data.NumTexCoords = 1;
	Data.MaxMaterialIndex = Materials.Num() - 1;

	SkeletalMeshImportData::FBone& Bone = Data.RefBonesBinary.AddZeroed_GetRef();
	Bone.Name = TEXT("Root");
	Bone.ParentIndex = INDEX_NONE;
	Bone.BonePos.Transform = FTransform3f::Identity;

	const FVector3f Corners[] = { { 0.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 100.0f } };
	for (int32 MaterialIndex = 0; MaterialIndex < Materials.Num(); ++MaterialIndex)
	{
		Data.Materials.AddDefaulted_GetRef().MaterialImportName = Materials[MaterialIndex];

		SkeletalMeshImportData::FTriangle& Face = Data.Faces.AddZeroed_GetRef();
		Face.MatIndex = uint16(MaterialIndex);
		Face.SmoothingGroups = 1;
		Face.PolygonId = INDEX_NONE;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 PointIndex = Data.Points.Add(Corners[Corner] + FVector3f(0.0f, 50.0f * MaterialIndex, 0.0f));
			Data.PointToRawMap.Add(PointIndex);
			Data.Influences.Add({ 1.0f, PointIndex, 0 });

			SkeletalMeshImportData::FVertex& Wedge = Data.Wedges.AddDefaulted_GetRef();
			Wedge.VertexIndex = PointIndex;
			Wedge.MatIndex = uint8(MaterialIndex);
			Face.WedgeIndex[Corner] = Data.Wedges.Num() - 1;
		}
	}
	return Data;
}

/** The influences as text, one for each, so that a failed test shows them. */
static FString ToText(const TArray<SkeletalMeshImportData::FRawBoneInfluence>& Influences)
{
	return FString::JoinBy(Influences, TEXT(" "), [](const SkeletalMeshImportData::FRawBoneInfluence& Influence)
	{
		return FString::Printf(TEXT("%d:%d=%.2f"), Influence.VertexIndex, Influence.BoneIndex, Influence.Weight);
	});
}

} // namespace UE::SkeletalMesh::LegacyImportDataTests

// Catches: restored morph targets that move the wrong import points, or that read past the end of the vertex map or the points.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshLegacyMorphTargetTest, "System.Engine.SkeletalMesh.LegacyImportData.MorphTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshLegacyMorphTargetTest::RunTest(const FString& Parameters)
{
	FSkeletalMeshImportData Data = UE::SkeletalMesh::LegacyImportDataTests::MakeTriangles({ TEXT("Body") });

	// LOD model vertex 0 is import point 2, and vertex 2 has a point that doesn't exist. Vertex 7 isn't in the map.
	const TArray<uint32> VertexMap = { 2, 0, 50 };
	FMorphTargetLODModel MorphTarget;
	for (const uint32 SourceIndex : { 0u, 1u, 2u, 7u })
	{
		FMorphTargetDelta& Delta = MorphTarget.Vertices.AddDefaulted_GetRef();
		Delta.PositionDelta = FVector3f(0.0f, 1.0f + SourceIndex, 0.0f);
		Delta.TangentZDelta = FVector3f::ZeroVector;
		Delta.SourceIdx = SourceIndex;
	}
	UE::SkeletalMesh::Private::AddMorphTarget(Data, TEXT("Smile"), MorphTarget, VertexMap);

	TestTrue(TEXT("The name is added"), Data.MorphTargetNames == TArray<FString>({ TEXT("Smile") }));
	if (!TestEqual(TEXT("One morph target"), Data.MorphTargets.Num(), 1) || !TestEqual(TEXT("One set of modified points"), Data.MorphTargetModifiedPoints.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("The deltas move the mapped points"), Data.MorphTargetModifiedPoints[0].Array() == TArray<uint32>({ 2, 0 }));
	TestTrue(TEXT("The positions are the points plus the deltas"),
		Data.MorphTargets[0].Points == TArray<FVector3f>({ Data.Points[2] + FVector3f(0.0f, 1.0f, 0.0f), Data.Points[0] + FVector3f(0.0f, 2.0f, 0.0f) }));
	return true;
}

// Catches: restored skin weight profiles with doubled weights, with bones of the LOD model instead of the skeleton, or without weights on split points.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshLegacySkinWeightProfileTest, "System.Engine.SkeletalMesh.LegacyImportData.SkinWeightProfile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshLegacySkinWeightProfileTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkeletalMesh::LegacyImportDataTests;

	FImportedSkinWeightProfileData Profile;
	const auto AddWeights = [&Profile](uint16 FirstWeight, uint16 SecondWeight)
	{
		FRawSkinWeight& Weights = Profile.SkinWeights.AddZeroed_GetRef();
		Weights.InfluenceBones[1] = 1;
		Weights.InfluenceWeights[0] = FirstWeight;
		Weights.InfluenceWeights[1] = SecondWeight;
	};
	// The second and third vertices of the LOD model come from the same point.
	AddWeights(65535, 0);
	AddWeights(16384, 49151);
	AddWeights(65535, 0);
	const TArray<int32> VertexMap = { 0, 1, 1 };
	const TArray<FBoneIndexType> BoneIndexMap = { 4, 7 };

	// Point 2 was split from point 1.
	FSkeletalMeshImportData Data = MakeTriangles({ TEXT("Body") });
	Data.PointToRawMap = { 0, 1, 1 };
	UE::SkeletalMesh::Private::AddSkinWeightProfile(Data, TEXT("Heavy"), Profile, VertexMap, BoneIndexMap);

	TestTrue(TEXT("The name is added"), Data.AlternateInfluenceProfileNames == TArray<FString>({ TEXT("Heavy") }));
	if (!TestEqual(TEXT("One profile"), Data.AlternateInfluences.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("The profile has the mesh's points"), Data.AlternateInfluences[0].Points == Data.Points);
	TestEqual(TEXT("The profile has the mesh's faces"), Data.AlternateInfluences[0].Faces.Num(), Data.Faces.Num());
	TestEqual(TEXT("The profile has the mesh's wedges"), Data.AlternateInfluences[0].Wedges.Num(), Data.Wedges.Num());
	TestEqual(TEXT("The profile has the mesh's bones"), Data.AlternateInfluences[0].RefBonesBinary.Num(), Data.RefBonesBinary.Num());

	// The order of the points that were split from one point isn't fixed.
	TArray<SkeletalMeshImportData::FRawBoneInfluence> Influences = Data.AlternateInfluences[0].Influences;
	Influences.StableSort([](const SkeletalMeshImportData::FRawBoneInfluence& A, const SkeletalMeshImportData::FRawBoneInfluence& B) { return A.VertexIndex < B.VertexIndex; });
	TestEqual(TEXT("Both split points get the weights of the first vertex"), ToText(Influences), TEXT("0:4=1.00 1:4=0.25 1:7=0.75 2:4=0.25 2:7=0.75"));

	// Without the map of split points, the vertex map gives the points.
	FSkeletalMeshImportData Unsplit = MakeTriangles({ TEXT("Body") });
	Unsplit.PointToRawMap.Empty();
	UE::SkeletalMesh::Private::AddSkinWeightProfile(Unsplit, TEXT("Heavy"), Profile, VertexMap, BoneIndexMap);
	TestEqual(TEXT("The mapped points get the weights"), ToText(Unsplit.AlternateInfluences[0].Influences), TEXT("0:4=1.00 1:4=0.25 1:7=0.75"));
	return true;
}

// Catches: old raw meshes that lose the order of the mesh's material slots when they are converted.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshLegacyRawMeshTest, "System.Engine.SkeletalMesh.LegacyImportData.RawMesh", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshLegacyRawMeshTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkeletalMesh::LegacyImportDataTests;

	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	ON_SCOPE_EXIT { Mesh->MarkAsGarbage(); };

	// The slots are in another order than the raw mesh's materials.
	TArray<FSkeletalMaterial> Materials;
	for (const TCHAR* SlotName : { TEXT("Head"), TEXT("Body") })
	{
		Materials.AddDefaulted_GetRef().ImportedMaterialSlotName = SlotName;
	}
	Mesh->SetMaterials(Materials);

	Mesh->AddLODInfo();
	Mesh->GetImportedModel()->LODModels.Add(new FSkeletalMeshLODModel());

	FSkeletalMeshImportData Data = MakeTriangles({ TEXT("Body"), TEXT("Head") });
	FSkeletalMeshSourceModel& SourceModel = Mesh->GetSourceModel(0);
	FSkeletalMeshSourceModelTestAccess::SetRawMesh(SourceModel, Data, 0);

	const FMeshDescription* MeshDescription = Mesh->GetMeshDescription(0);
	if (!TestNotNull(TEXT("The raw mesh is converted"), MeshDescription))
	{
		return false;
	}
	TestFalse(TEXT("The raw mesh is released"), FSkeletalMeshSourceModelTestAccess::HasRawMesh(SourceModel));
	TestEqual(TEXT("Triangles"), MeshDescription->Triangles().Num(), 2);
	TestEqual(TEXT("The statistics are updated"), SourceModel.GetTriangleCountFast(), 2);

	const FSkeletalMeshConstAttributes Attributes(*MeshDescription);
	TArray<FName> GroupNames;
	for (const FPolygonGroupID GroupID : MeshDescription->PolygonGroups().GetElementIDs())
	{
		GroupNames.Add(Attributes.GetPolygonGroupMaterialSlotNames()[GroupID]);
	}
	TestTrue(TEXT("The polygon groups are in the order of the mesh's slots"), GroupNames == TArray<FName>({ TEXT("Head"), TEXT("Body") }));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
