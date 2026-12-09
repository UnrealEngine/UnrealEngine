// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "BoneWeights.h"
#include "DynamicMesh/DynamicBoneAttribute.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"
#include "Engine/SkeletalMesh.h"
#include "GeometryScript/ContainmentFunctions.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "GeometryScript/MeshBasicEditFunctions.h"
#include "GeometryScript/MeshDecompositionFunctions.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "GeometryScript/MeshSelectionFunctions.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "SkeletalMeshAttributes.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

// Tests for UE-401718: EnableMatchingAttributes must copy the source's bone data, not
// just enable default-valued bone attributes of the same count, so split/copied meshes
// keep named bones for their skin weights and appends don't add unnamed bones.

namespace UE::GeometryScriptTests::BoneMatchingLocals
{

using namespace UE::Geometry;

// Root -> Spine skeleton with every vertex fully weighted to Spine.
static void AddTestBonesAndWeights(FDynamicMesh3& EditMesh)
{
	FDynamicMeshAttributeSet* const Attributes = EditMesh.Attributes();
	Attributes->EnableBones(2);
	Attributes->GetBoneNames()->SetValue(0, FName("Root"));
	Attributes->GetBoneNames()->SetValue(1, FName("Spine"));
	Attributes->GetBoneParentIndices()->SetValue(0, INDEX_NONE);
	Attributes->GetBoneParentIndices()->SetValue(1, 0);
	Attributes->GetBonePoses()->SetValue(1, FTransform(FVector(0, 0, 10)));

	FDynamicMeshVertexSkinWeightsAttribute* const SkinWeights = new FDynamicMeshVertexSkinWeightsAttribute(&EditMesh);
	UE::AnimationCore::FBoneWeights SpineWeight;
	SpineWeight.SetBoneWeight(UE::AnimationCore::FBoneWeight(1, 1.0f), UE::AnimationCore::FBoneWeightsSettings());
	for (const int32 VertexID : EditMesh.VertexIndicesItr())
	{
		SkinWeights->SetValue(VertexID, SpineWeight);
	}
	Attributes->AttachSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName, SkinWeights);
}

// True if every vertex has a single influence on Spine (bone 1), as AddTestBonesAndWeights sets.
static bool AllVerticesWeightedToSpine(const FDynamicMesh3& Mesh)
{
	const FDynamicMeshVertexSkinWeightsAttribute* const SkinWeights =
		Mesh.Attributes()->GetSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName);
	if (SkinWeights == nullptr || Mesh.VertexCount() == 0)
	{
		return false;
	}
	for (const int32 VertexID : Mesh.VertexIndicesItr())
	{
		UE::AnimationCore::FBoneWeights Weights;
		SkinWeights->GetValue(VertexID, Weights);
		if (Weights.Num() != 1 || Weights[0].GetBoneIndex() != 1)
		{
			return false;
		}
	}
	return true;
}

// Two disconnected boxes with the Root -> Spine skeleton.
static UDynamicMesh* MakeSkinnedTwoBoxMesh()
{
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	FGeometryScriptPrimitiveOptions PrimitiveOptions;
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		Mesh, PrimitiveOptions, FTransform::Identity, 10.0f, 10.0f, 10.0f);
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		Mesh, PrimitiveOptions, FTransform(FVector(100, 0, 0)), 10.0f, 10.0f, 10.0f);
	Mesh->EditMesh([](FDynamicMesh3& EditMesh)
	{
		AddTestBonesAndWeights(EditMesh);
	});
	return Mesh;
}

// Empty skeletal mesh asset outside /Engine/, which CopyMeshToSkeletalMesh refuses to modify.
static USkeletalMesh* MakeTestSkeletalMeshAsset()
{
	UPackage* const Package = CreatePackage(TEXT("/Temp/GeometryScriptTests/BoneMatching"));
	return NewObject<USkeletalMesh>(Package, NAME_None, RF_Transient);
}

static FGeometryScriptCopyMeshToAssetOptionsV2 MakeCreateReferenceSkeletonOptions()
{
	FGeometryScriptCopyMeshToAssetOptionsV2 Options;
	Options.BoneHierarchyMismatchHandling = EGeometryScriptBoneHierarchyMismatchHandling::CreateNewReferenceSkeleton;
	Options.bEmitTransaction = false;
	Options.bDeferMeshPostEditChange = true;
	return Options;
}

} // namespace UE::GeometryScriptTests::BoneMatchingLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptEnableMatchingBoneAttributesTest,
	"GeometryScript.BoneWeights.EnableMatchingAttributes.CopiesBones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptEnableMatchingBoneAttributesTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::BoneMatchingLocals;
	using namespace UE::Geometry;

	FDynamicMesh3 SourceMesh;
	SourceMesh.AppendVertex(FVector3d::Zero());
	SourceMesh.EnableAttributes();
	AddTestBonesAndWeights(SourceMesh);

	FDynamicMesh3 TargetMesh;
	TargetMesh.EnableAttributes();
	TargetMesh.Attributes()->EnableMatchingAttributes(*SourceMesh.Attributes());

	UTEST_TRUE("Target has bone attributes", TargetMesh.Attributes()->HasBones());
	UTEST_EQUAL("Target has the source bone count", TargetMesh.Attributes()->GetNumBones(), 2);
	UTEST_TRUE("Bone 0 name was copied", TargetMesh.Attributes()->GetBoneNames()->GetValue(0) == FName("Root"));
	UTEST_TRUE("Bone 1 name was copied", TargetMesh.Attributes()->GetBoneNames()->GetValue(1) == FName("Spine"));
	UTEST_EQUAL("Bone 0 parent was copied", TargetMesh.Attributes()->GetBoneParentIndices()->GetValue(0), (int32)INDEX_NONE);
	UTEST_EQUAL("Bone 1 parent was copied", TargetMesh.Attributes()->GetBoneParentIndices()->GetValue(1), 0);
	UTEST_TRUE("Bone 1 pose was copied",
		TargetMesh.Attributes()->GetBonePoses()->GetValue(1).Equals(FTransform(FVector(0, 0, 10))));

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptAppendMeshKeepsBoneCountTest,
	"GeometryScript.BoneWeights.AppendMesh.NoUnnamedBones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptAppendMeshKeepsBoneCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::BoneMatchingLocals;
	using namespace UE::Geometry;

	FGeometryScriptPrimitiveOptions PrimitiveOptions;

	// Boneless target
	UDynamicMesh* const TargetMesh = NewObject<UDynamicMesh>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		TargetMesh, PrimitiveOptions, FTransform::Identity, 10.0f, 10.0f, 10.0f);

	UDynamicMesh* const SkinnedMesh = NewObject<UDynamicMesh>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		SkinnedMesh, PrimitiveOptions, FTransform::Identity, 10.0f, 10.0f, 10.0f);
	SkinnedMesh->EditMesh([](FDynamicMesh3& EditMesh)
	{
		AddTestBonesAndWeights(EditMesh);
	});

	// Default combine mode enables all matching attributes on the target before appending
	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UGeometryScriptLibrary_MeshBasicEditFunctions::AppendMesh(
		TargetMesh, SkinnedMesh, FTransform(FVector(100, 0, 0)), false, FGeometryScriptAppendMeshOptions(), Debug);
	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);

	const FDynamicMeshAttributeSet* const Attributes = TargetMesh->GetMeshRef().Attributes();
	UTEST_TRUE("Target has bone attributes", Attributes->HasBones());
	UTEST_EQUAL("Target has only the appended skeleton", Attributes->GetNumBones(), 2);
	UTEST_TRUE("Bone 0 is named", Attributes->GetBoneNames()->GetValue(0) == FName("Root"));
	UTEST_TRUE("Bone 1 is named", Attributes->GetBoneNames()->GetValue(1) == FName("Spine"));
	const FDynamicMeshVertexSkinWeightsAttribute* const SkinWeights =
		Attributes->GetSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName);
	UTEST_NOT_NULL("Target kept the appended skin weights", SkinWeights);

	// The target's own vertices are unweighted; every appended vertex keeps its Spine weight
	int32 NumSpineWeightedVertices = 0;
	for (const int32 VertexID : TargetMesh->GetMeshRef().VertexIndicesItr())
	{
		UE::AnimationCore::FBoneWeights Weights;
		SkinWeights->GetValue(VertexID, Weights);
		if (Weights.Num() == 1 && Weights[0].GetBoneIndex() == 1)
		{
			++NumSpineWeightedVertices;
		}
	}
	UTEST_EQUAL("Appended vertices kept their weights", NumSpineWeightedVertices, SkinnedMesh->GetMeshRef().VertexCount());

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptSplitMeshKeepsBonesTest,
	"GeometryScript.BoneWeights.SplitMeshByComponents.KeepsBones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptSplitMeshKeepsBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::BoneMatchingLocals;
	using namespace UE::Geometry;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UDynamicMesh* const Mesh = MakeSkinnedTwoBoxMesh();

	TArray<UDynamicMesh*> ComponentMeshes;
	UGeometryScriptLibrary_MeshDecompositionFunctions::SplitMeshByComponents(Mesh, ComponentMeshes, nullptr, Debug);
	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);
	UTEST_EQUAL("Split produced two components", ComponentMeshes.Num(), 2);

	for (const UDynamicMesh* const Component : ComponentMeshes)
	{
		const FDynamicMeshAttributeSet* const Attributes = Component->GetMeshRef().Attributes();
		UTEST_TRUE("Component has bone attributes", Attributes->HasBones());
		UTEST_EQUAL("Component has the source bone count", Attributes->GetNumBones(), 2);
		UTEST_TRUE("Component bone 0 is named", Attributes->GetBoneNames()->GetValue(0) == FName("Root"));
		UTEST_TRUE("Component bone 1 is named", Attributes->GetBoneNames()->GetValue(1) == FName("Spine"));
		UTEST_TRUE("Component kept its skin weights", AllVerticesWeightedToSpine(Component->GetMeshRef()));
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptCopyMeshSelectionKeepsBonesTest,
	"GeometryScript.BoneWeights.CopyMeshSelectionToMesh.KeepsBones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptCopyMeshSelectionKeepsBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::BoneMatchingLocals;
	using namespace UE::Geometry;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UDynamicMesh* const Mesh = MakeSkinnedTwoBoxMesh();

	FGeometryScriptMeshSelection Selection;
	UGeometryScriptLibrary_MeshSelectionFunctions::CreateSelectAllMeshSelection(Mesh, Selection);

	UDynamicMesh* const Submesh = NewObject<UDynamicMesh>();
	UDynamicMesh* SubmeshOut = nullptr;
	UGeometryScriptLibrary_MeshDecompositionFunctions::CopyMeshSelectionToMesh(
		Mesh, Submesh, Selection, SubmeshOut, false, false, Debug);
	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);

	const FDynamicMeshAttributeSet* const Attributes = Submesh->GetMeshRef().Attributes();
	UTEST_TRUE("Submesh has bone attributes", Attributes->HasBones());
	UTEST_EQUAL("Submesh has the source bone count", Attributes->GetNumBones(), 2);
	UTEST_TRUE("Submesh bone 0 is named", Attributes->GetBoneNames()->GetValue(0) == FName("Root"));
	UTEST_TRUE("Submesh bone 1 is named", Attributes->GetBoneNames()->GetValue(1) == FName("Spine"));
	UTEST_EQUAL("Submesh bone 1 parent was copied", Attributes->GetBoneParentIndices()->GetValue(1), 0);
	UTEST_TRUE("Submesh kept its skin weights", AllVerticesWeightedToSpine(Submesh->GetMeshRef()));

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptConvexDecompositionKeepsBonesTest,
	"GeometryScript.BoneWeights.ComputeMeshConvexDecomposition.KeepsBones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptConvexDecompositionKeepsBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::BoneMatchingLocals;
	using namespace UE::Geometry;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UDynamicMesh* const Mesh = MakeSkinnedTwoBoxMesh();

	UDynamicMesh* const HullMesh = NewObject<UDynamicMesh>();
	UDynamicMesh* HullMeshOut = nullptr;
	FGeometryScriptConvexDecompositionOptions Options;
	Options.NumHulls = 2;
	UGeometryScriptLibrary_ContainmentFunctions::ComputeMeshConvexDecomposition(Mesh, HullMesh, HullMeshOut, Options, Debug);
	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);
	UTEST_TRUE("Hulls were generated", HullMesh->GetTriangleCount() > 0);

	const FDynamicMeshAttributeSet* const Attributes = HullMesh->GetMeshRef().Attributes();
	UTEST_TRUE("Hull mesh has bone attributes", Attributes->HasBones());
	UTEST_EQUAL("Hull mesh has the source bone count", Attributes->GetNumBones(), 2);
	UTEST_TRUE("Hull mesh bone 0 is named", Attributes->GetBoneNames()->GetValue(0) == FName("Root"));
	UTEST_TRUE("Hull mesh bone 1 is named", Attributes->GetBoneNames()->GetValue(1) == FName("Spine"));

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptSplitPartToSkeletalMeshTest,
	"GeometryScript.BoneWeights.CopyMeshToSkeletalMesh.SplitPartCreatesReferenceSkeleton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptSplitPartToSkeletalMeshTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::BoneMatchingLocals;
	using namespace UE::Geometry;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UDynamicMesh* const Mesh = MakeSkinnedTwoBoxMesh();

	TArray<UDynamicMesh*> ComponentMeshes;
	UGeometryScriptLibrary_MeshDecompositionFunctions::SplitMeshByComponents(Mesh, ComponentMeshes, nullptr, Debug);
	UTEST_EQUAL("Split produced two components", ComponentMeshes.Num(), 2);

	USkeletalMesh* const SkeletalMesh = MakeTestSkeletalMeshAsset();
	EGeometryScriptOutcomePins Outcome = EGeometryScriptOutcomePins::Failure;
	UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshToSkeletalMeshV2(
		ComponentMeshes[0], SkeletalMesh, MakeCreateReferenceSkeletonOptions(), FGeometryScriptMeshWriteLOD(), Outcome, Debug);
	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);
	UTEST_EQUAL("The part was written", Outcome, EGeometryScriptOutcomePins::Success);

	const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
	UTEST_EQUAL("Reference skeleton has the part's bones", RefSkeleton.GetRawBoneNum(), 2);
	UTEST_TRUE("Reference bone 0 is named", RefSkeleton.GetBoneName(0) == FName("Root"));
	UTEST_TRUE("Reference bone 1 is named", RefSkeleton.GetBoneName(1) == FName("Spine"));
	UTEST_EQUAL("Reference bone 1 parent", RefSkeleton.GetParentIndex(1), 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
