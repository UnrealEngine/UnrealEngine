// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/Skeleton.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Generators/MinimalBoxMeshGenerator.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "SkinningOps/SkinBindingOp.h"

namespace UE::ModelingOperatorsTests::SkinBindingOpLocals
{

using namespace UE::Geometry;

static USkeleton* MakeTestSkeleton()
{
	USkeleton* const Skeleton = NewObject<USkeleton>();
	FReferenceSkeletonModifier Modifier(Skeleton);
	Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
	Modifier.Add(FMeshBoneInfo(TEXT("Spine"), TEXT("Spine"), 0), FTransform(FVector(0, 0, 2)));
	return Skeleton;
}

static bool RunGeodesicVoxelBind(const FDynamicMesh3& Mesh, USkeleton* Skeleton)
{
	FSkinBindingOp Op;
	Op.OriginalMesh = MakeShared<FDynamicMesh3, ESPMode::ThreadSafe>(Mesh);
	Op.OriginalMesh->EnableAttributes();
	Op.SetTransformHierarchyFromReferenceSkeleton(Skeleton->GetReferenceSkeleton());
	Op.BindType = ESkinBindingType::GeodesicVoxel;
	Op.VoxelResolution = 16;
	Op.CalculateResult(nullptr);
	return !Op.GetResultInfo().HasFailed();
}

} // namespace UE::ModelingOperatorsTests::SkinBindingOpLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinBindingOpResultInfoTest,
	"MeshModeling.SkinBindingOp.ResultInfo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkinBindingOpResultInfoTest::RunTest(const FString& Parameters)
{
	using namespace UE::ModelingOperatorsTests::SkinBindingOpLocals;
	using namespace UE::Geometry;

	USkeleton* const Skeleton = MakeTestSkeleton();

	{
		FMinimalBoxMeshGenerator Generator;
		Generator.Box = FOrientedBox3d(FVector3d::Zero(), FVector3d(5.0, 5.0, 5.0));
		Generator.Generate();
		FDynamicMesh3 BoxMesh;
		BoxMesh.Copy(&Generator);
		UTEST_TRUE("Binding a box succeeds", RunGeodesicVoxelBind(BoxMesh, Skeleton));
	}

	{
		AddExpectedMessage(TEXT("cannot voxelize a mesh with no triangles or zero-size bounds"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const FDynamicMesh3 EmptyMesh;
		UTEST_FALSE("Binding an empty mesh reports failure", RunGeodesicVoxelBind(EmptyMesh, Skeleton));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
