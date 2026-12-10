// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ChaosDeformableDataflowNodesTestUtils.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"
#include "DataflowNodes/ChaosDeformableInverseMuscleActivationJointsNode.h"
#include "Dataflow/DataflowFunctionProperty.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/TransformCollection.h"
#include "Misc/AutomationTest.h"

namespace UE::Chaos::Deformable::Tests::InverseMuscleActivationJoints
{
	const FName JointEnabledName("InverseDynamicsJointEnabled");

	/** Three transforms: two pure bones and one geometry-owning transform, with a stale joint flag on the first bone. */
	FManagedArrayCollection MakeSkeletonCollection()
	{
		FManagedArrayCollection Collection;
		Collection.AddGroup(FTransformCollection::TransformGroup);
		Collection.AddElements(3, FTransformCollection::TransformGroup);
		TManagedArray<FString>& BoneName = Collection.AddAttribute<FString>(FTransformCollection::BoneNameAttribute, FTransformCollection::TransformGroup);
		BoneName[0] = TEXT("Root");
		BoneName[1] = TEXT("Spine");
		BoneName[2] = TEXT("Muscle");
		TManagedArray<int32>& TransformToGeometryIndex = Collection.AddAttribute<int32>(FGeometryCollection::TransformToGeometryIndexAttribute, FTransformCollection::TransformGroup);
		TransformToGeometryIndex[0] = INDEX_NONE;
		TransformToGeometryIndex[1] = INDEX_NONE;
		TransformToGeometryIndex[2] = 0;
		TManagedArray<bool>& JointEnabled = Collection.AddAttribute<bool>(JointEnabledName, FTransformCollection::TransformGroup);
		JointEnabled[0] = true;
		JointEnabled[1] = false;
		JointEnabled[2] = false;
		return Collection;
	}

	FInverseMuscleActivationJoint MakeJoint(const TCHAR* BoneName, bool bEnabled)
	{
		FInverseMuscleActivationJoint Joint;
		Joint.BoneName = BoneName;
		Joint.bEnabled = bEnabled;
		return Joint;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationJointsImportTest, "ChaosDeformable.Dataflow.InverseMuscleActivationJoints.ImportBoneNames", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationJointsImportTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableInverseMuscleActivationJointsNode> Node = AddNode<FChaosDeformableInverseMuscleActivationJointsNode>(*Graph, FName("Joints"));
	FManagedArrayCollection* const Collection = FindMember<FManagedArrayCollection>(*Node, FName("Collection"));
	TArray<FInverseMuscleActivationJoint>* const Joints = FindMember<TArray<FInverseMuscleActivationJoint>>(*Node, FName("Joints"));
	FDataflowFunctionProperty* const ImportBoneNames = FindMember<FDataflowFunctionProperty>(*Node, FName("ImportBoneNames"));
	if (!TestNotNull(TEXT("Collection member"), Collection) || !TestNotNull(TEXT("Joints member"), Joints) || !TestNotNull(TEXT("ImportBoneNames member"), ImportBoneNames))
	{
		return false;
	}
	*Collection = InverseMuscleActivationJoints::MakeSkeletonCollection();
	Joints->Add(InverseMuscleActivationJoints::MakeJoint(TEXT("Stale"), true));

	UE::Dataflow::FContextSingle Context;
	ImportBoneNames->Execute(Context);

	if (!TestEqual(TEXT("Import replaces the list with the pure bones only"), Joints->Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("First joint"), (*Joints)[0].BoneName, FString(TEXT("Root")));
	TestEqual(TEXT("Second joint"), (*Joints)[1].BoneName, FString(TEXT("Spine")));
	TestFalse(TEXT("Imported joints default to disabled"), (*Joints)[0].bEnabled || (*Joints)[1].bEnabled);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationJointsEvaluateTest, "ChaosDeformable.Dataflow.InverseMuscleActivationJoints.JointEnabledFlags", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationJointsEvaluateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableInverseMuscleActivationJointsNode> Node = AddNode<FChaosDeformableInverseMuscleActivationJointsNode>(*Graph, FName("Joints"));
	FManagedArrayCollection* const Collection = FindMember<FManagedArrayCollection>(*Node, FName("Collection"));
	TArray<FInverseMuscleActivationJoint>* const Joints = FindMember<TArray<FInverseMuscleActivationJoint>>(*Node, FName("Joints"));
	if (!TestNotNull(TEXT("Collection member"), Collection) || !TestNotNull(TEXT("Joints member"), Joints))
	{
		return false;
	}
	*Collection = InverseMuscleActivationJoints::MakeSkeletonCollection();
	Joints->Add(InverseMuscleActivationJoints::MakeJoint(TEXT("Root"), false));
	Joints->Add(InverseMuscleActivationJoints::MakeJoint(TEXT("Spine"), true));
	Joints->Add(InverseMuscleActivationJoints::MakeJoint(TEXT("UnknownBone"), true));

	UE::Dataflow::FContextSingle Context;
	const FManagedArrayCollection Output = EvaluateOutput<FManagedArrayCollection>(Context, *Node, FName("Collection"));
	const TManagedArray<bool>* const JointEnabled = Output.FindAttribute<bool>(InverseMuscleActivationJoints::JointEnabledName, FTransformCollection::TransformGroup);
	if (!TestNotNull(TEXT("InverseDynamicsJointEnabled is written on the Transform group"), JointEnabled) ||
		!TestEqual(TEXT("One flag per transform"), JointEnabled->Num(), 3))
	{
		return false;
	}
	TestFalse(TEXT("A stale upstream flag is reset when its joint is disabled"), (*JointEnabled)[0]);
	TestTrue(TEXT("An enabled joint sets its bone flag"), (*JointEnabled)[1]);
	TestFalse(TEXT("A transform without an enabled joint stays false; the unknown bone name is ignored"), (*JointEnabled)[2]);

	// A collection without the attribute gets it added, all false when no joint is enabled
	Joints->Reset();
	FManagedArrayCollection Fresh = InverseMuscleActivationJoints::MakeSkeletonCollection();
	Fresh.RemoveAttribute(InverseMuscleActivationJoints::JointEnabledName, FTransformCollection::TransformGroup);
	*Collection = MoveTemp(Fresh);
	Node->Invalidate();
	const FManagedArrayCollection FreshOutput = EvaluateOutput<FManagedArrayCollection>(Context, *Node, FName("Collection"));
	const TManagedArray<bool>* const FreshJointEnabled = FreshOutput.FindAttribute<bool>(InverseMuscleActivationJoints::JointEnabledName, FTransformCollection::TransformGroup);
	if (TestNotNull(TEXT("The attribute is added when missing"), FreshJointEnabled))
	{
		TestTrue(TEXT("All flags default to false"), !FreshJointEnabled->Contains(true));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableInverseMuscleActivationJointsMuscleBonesTest, "ChaosDeformable.Dataflow.InverseMuscleActivationJoints.MuscleBones", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableInverseMuscleActivationJointsMuscleBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using GeometryCollection::Facades::FMuscleActivationFacade;
	using ::Chaos::FInverseMuscleActivationBakeSchema;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableInverseMuscleActivationJointsNode> Node = AddNode<FChaosDeformableInverseMuscleActivationJointsNode>(*Graph, FName("Joints"));
	FManagedArrayCollection* const Collection = FindMember<FManagedArrayCollection>(*Node, FName("Collection"));
	TArray<FInverseMuscleActivationMuscleBones>* const MuscleBones = FindMember<TArray<FInverseMuscleActivationMuscleBones>>(*Node, FName("MuscleBones"));
	if (!TestNotNull(TEXT("Collection member"), Collection) || !TestNotNull(TEXT("MuscleBones member"), MuscleBones))
	{
		return false;
	}
	// Two muscles with curve names; only the second gets authored bones.
	*Collection = InverseMuscleActivationJoints::MakeSkeletonCollection();
	Collection->AddGroup(FMuscleActivationFacade::GroupName);
	Collection->AddElements(2, FMuscleActivationFacade::GroupName);
	Collection->AddAttribute<TArray<int32>>(FMuscleActivationFacade::MuscleActivationElement, FMuscleActivationFacade::GroupName);
	TManagedArray<FString>& CurveName = Collection->AddAttribute<FString>(FMuscleActivationFacade::MuscleActivationCurveName, FMuscleActivationFacade::GroupName);
	CurveName[0] = TEXT("A");
	CurveName[1] = TEXT("B");
	MuscleBones->Add({ TEXT("B"), TEXT("Root"), TEXT("Spine") });
	MuscleBones->Add({ TEXT("UnknownMuscle"), TEXT("Root"), TEXT("Spine") });

	UE::Dataflow::FContextSingle Context;
	const FManagedArrayCollection Output = EvaluateOutput<FManagedArrayCollection>(Context, *Node, FName("Collection"));
	const TManagedArray<int32>* const OriginBone = Output.FindAttribute<int32>(FInverseMuscleActivationBakeSchema::MuscleOriginBoneAttributeName, FMuscleActivationFacade::GroupName);
	const TManagedArray<int32>* const InsertionBone = Output.FindAttribute<int32>(FInverseMuscleActivationBakeSchema::MuscleInsertionBoneAttributeName, FMuscleActivationFacade::GroupName);
	if (!TestNotNull(TEXT("Origin bones are written on the muscle group"), OriginBone) || !TestNotNull(TEXT("Insertion bones are written on the muscle group"), InsertionBone))
	{
		return false;
	}
	TestEqual(TEXT("A muscle without an entry keeps the automatic origin"), (*OriginBone)[0], int32(INDEX_NONE));
	TestEqual(TEXT("A muscle without an entry keeps the automatic insertion"), (*InsertionBone)[0], int32(INDEX_NONE));
	TestEqual(TEXT("Authored origin bone index"), (*OriginBone)[1], 0);
	TestEqual(TEXT("Authored insertion bone index"), (*InsertionBone)[1], 1);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
