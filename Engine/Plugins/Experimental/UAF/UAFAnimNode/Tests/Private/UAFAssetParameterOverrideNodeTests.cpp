// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "UAFAssetParameterOverrideTestUtils.h"

#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/UAFSubTreeInputNode.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests::AssetParameterOverrideTests
{

TEST_CASE("FUAFAssetParameterOverrideNode.SuppliesParametersToTheTreeAnAssetPlayerPlays", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* Tree = Graph.MakeTree(1);
	Graph.RootDesc = MakeOverride(MakeAssetPlayer(Tree), 5.0f);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	REQUIRE(TreeInstance->GetAssetObject() == Tree);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 5.0f);

	// The override has no entry for Count, so the tree keeps its default.
	CHECK(GetVar<int32>(*TreeInstance, Tree, TEXT("Count")) == 3);
}

TEST_CASE("FUAFAssetParameterOverrideNode.WithoutAnOverrideTheTreeKeepsItsDefaults", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* Tree = Graph.MakeTree(1);
	Graph.RootDesc = MakeAssetPlayer(Tree);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 1.0f);
}

TEST_CASE("FUAFAssetParameterOverrideNode.AnOverrideWithNoEntriesPassesAnOuterOverrideThrough", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* TreeA = Graph.MakeTree(1);
	UUAFAnimTree* TreeB = Graph.MakeTree(2);

	UUAFSharedVariables* HostAsset = Graph.MakeHost({ { TEXT("HostTree"), EPropertyBagPropertyType::Object, EUAFVariableScope::Internal, UUAFAnimTree::StaticClass() } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueObject(TEXT("HostTree"), TreeA);
	Graph.Host.InitializeFromAsset(HostAsset, nullptr);

	// The inner override has no Signature, so its bag is empty.
	FUAFAssetPlayerNodeDesc Player;
	Player.Asset.SetBinding(MakeVariableBinding(HostAsset, TEXT("HostTree")));
	FUAFAssetParameterOverrideNodeDesc EmptyOverride;
	EmptyOverride.Input = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetPlayerNodeDesc>(Player);
	Graph.RootDesc = MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetParameterOverrideNodeDesc>(EmptyOverride), 5.0f);
	Graph.Build();

	const FUAFAssetInstance* InstanceA = Graph.GetBuildOwner(1);
	REQUIRE(InstanceA != nullptr);
	CHECK(GetVar<float>(*InstanceA, TreeA, TEXT("Speed")) == 5.0f);

	// The empty override pushes nothing during the update either, so a tree built then still reads the outer override.
	CHECK(Graph.Host.WriteVariableProperty(FAnimNextVariableReference::FromName(TEXT("HostTree"), HostAsset), [TreeB](const FProperty* InProperty, TArrayView<uint8> InData)
	{
		CastFieldChecked<FObjectPropertyBase>(InProperty)->SetObjectPropertyValue(InData.GetData(), TreeB);
	}) == EPropertyBagResult::Success);
	Graph.Update();

	const FUAFAssetInstance* InstanceB = Graph.GetBuildOwner(2);
	REQUIRE(InstanceB != nullptr);
	REQUIRE(InstanceB->GetAssetObject() == TreeB);
	CHECK(GetVar<float>(*InstanceB, TreeB, TEXT("Speed")) == 5.0f);
}

TEST_CASE("FUAFAssetParameterOverrideNode.BoundParametersTrackTheirSource", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFSharedVariables* HostAsset = Graph.MakeHost({ { TEXT("HostSpeed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Internal } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueFloat(TEXT("HostSpeed"), 10.0f);
	Graph.Host.InitializeFromAsset(HostAsset, nullptr);

	UUAFAnimTree* Tree = Graph.MakeTree(1);
	FUAFAssetParameterOverrideNodeDesc Override;
	AddBinding<FBindableFloat>(Override.Parameters, TEXT("Speed")).SetBinding(MakeVariableBinding(HostAsset, TEXT("HostSpeed")));
	Override.Input = MakeAssetPlayer(Tree);
	Graph.RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetParameterOverrideNodeDesc>(Override);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 10.0f);

	CHECK(Graph.Host.SetVariable(FAnimNextVariableReference::FromName(TEXT("HostSpeed"), HostAsset), 20.0f) == EPropertyBagResult::Success);
	Graph.Update();
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 20.0f);
}

TEST_CASE("FUAFAssetParameterOverrideNode.NestedTreesDoNotReadTheParameters", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* InnerTree = Graph.MakeTree(2);
	UUAFAnimTree* OuterTree = Graph.MakeTree(MakeAssetPlayer(InnerTree));
	Graph.RootDesc = MakeOverride(MakeAssetPlayer(OuterTree), 5.0f);
	Graph.Build();

	// The outer tree takes the parameters, and its barrier hides them from the tree that it plays.
	const FUAFAssetInstance* InnerInstance = Graph.GetBuildOwner(2);
	REQUIRE(InnerInstance != nullptr);
	REQUIRE(InnerInstance->GetAssetObject() == InnerTree);
	CHECK(GetVar<float>(*InnerInstance, InnerTree, TEXT("Speed")) == 1.0f);

	const FUAFAssetInstance* OuterInstance = InnerInstance->GetHost();
	REQUIRE(OuterInstance != nullptr);
	REQUIRE(OuterInstance->GetAssetObject() == OuterTree);
	CHECK(GetVar<float>(*OuterInstance, OuterTree, TEXT("Speed")) == 5.0f);
}

TEST_CASE("FUAFAssetParameterOverrideNode.OverridesTheParametersOfAnAnimTreeNode", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* Tree = Graph.MakeTree(1);

	FUAFAnimTreeNodeDesc TreeDesc;
	TreeDesc.AnimTree = Tree;
	AddBinding<FBindableFloat>(TreeDesc.Parameters, TEXT("Speed")).SetConstantValue(7.0f);
	AddBinding<FBindableInt32>(TreeDesc.Parameters, TEXT("Count")).SetConstantValue(8);
	Graph.RootDesc = MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeDesc), 5.0f);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 5.0f);

	// The override has no entry for Count, so the node's own entry applies.
	CHECK(GetVar<int32>(*TreeInstance, Tree, TEXT("Count")) == 8);
}

TEST_CASE("FUAFAssetParameterOverrideNode.AnOverrideThatDoesNotMatchLeavesTheNodesOwnEntry", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* Tree = Graph.MakeTree(1);

	FUAFAnimTreeNodeDesc TreeDesc;
	TreeDesc.AnimTree = Tree;
	AddBinding<FBindableFloat>(TreeDesc.Parameters, TEXT("Speed")).SetConstantValue(7.0f);

	// The tree's Speed is a float, so an int32 override does not match.
	FUAFAssetParameterOverrideNodeDesc Override;
	AddBinding<FBindableInt32>(Override.Parameters, TEXT("Speed")).SetConstantValue(60);
	Override.Input = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeDesc);
	Graph.RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetParameterOverrideNodeDesc>(Override);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 7.0f);
}

TEST_CASE("FUAFAssetParameterOverrideNode.ABoundOwnEntryDoesNotReplaceAnOverride", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFSharedVariables* HostAsset = Graph.MakeHost(
		{
			{ TEXT("HostSpeed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Internal },
			{ TEXT("HostCount"), EPropertyBagPropertyType::Int32, EUAFVariableScope::Internal },
		});
	FFixture::GetVariableDefaults(*HostAsset).SetValueFloat(TEXT("HostSpeed"), 10.0f);
	FFixture::GetVariableDefaults(*HostAsset).SetValueInt32(TEXT("HostCount"), 4);
	Graph.Host.InitializeFromAsset(HostAsset, nullptr);

	UUAFAnimTree* Tree = Graph.MakeTree(1);
	FUAFAnimTreeNodeDesc TreeDesc;
	TreeDesc.AnimTree = Tree;
	AddBinding<FBindableFloat>(TreeDesc.Parameters, TEXT("Speed")).SetBinding(MakeVariableBinding(HostAsset, TEXT("HostSpeed")));
	AddBinding<FBindableInt32>(TreeDesc.Parameters, TEXT("Count")).SetBinding(MakeVariableBinding(HostAsset, TEXT("HostCount")));
	Graph.RootDesc = MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeDesc), 5.0f);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 5.0f);
	CHECK(GetVar<int32>(*TreeInstance, Tree, TEXT("Count")) == 4);

	// The override's constant applies once, and the node's binding for Speed must not write over it when it updates.
	CHECK(Graph.Host.SetVariable(FAnimNextVariableReference::FromName(TEXT("HostSpeed"), HostAsset), 20.0f) == EPropertyBagResult::Success);
	CHECK(Graph.Host.SetVariable(FAnimNextVariableReference::FromName(TEXT("HostCount"), HostAsset), 6) == EPropertyBagResult::Success);
	Graph.Update();
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 5.0f);
	CHECK(GetVar<int32>(*TreeInstance, Tree, TEXT("Count")) == 6);
}

TEST_CASE("FUAFAssetParameterOverrideNode.EntriesThatDoNotMatchThePlayedTreeAreSkipped", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* Tree = Graph.MakeTree(1);

	// A signature that disagrees with the played tree: Speed has another type, and the tree has no Missing.
	FUAFAssetParameterOverrideNodeDesc Override;
	AddBinding<FBindableInt32>(Override.Parameters, TEXT("Speed")).SetConstantValue(60);
	AddBinding<FBindableFloat>(Override.Parameters, TEXT("Missing")).SetConstantValue(70.0f);
	AddBinding<FBindableInt32>(Override.Parameters, TEXT("Count")).SetConstantValue(9);
	Override.Input = MakeAssetPlayer(Tree);
	Graph.RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetParameterOverrideNodeDesc>(Override);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 1.0f);
	CHECK(GetVar<int32>(*TreeInstance, Tree, TEXT("Count")) == 9);
}

TEST_CASE("FUAFAssetParameterOverrideNode.ATreeBuiltWhenTheBoundAssetChangesReadsTheParameters", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* TreeA = Graph.MakeTree(1);
	UUAFAnimTree* TreeB = Graph.MakeTree(2);

	UUAFSharedVariables* HostAsset = Graph.MakeHost({ { TEXT("HostTree"), EPropertyBagPropertyType::Object, EUAFVariableScope::Internal, UUAFAnimTree::StaticClass() } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueObject(TEXT("HostTree"), TreeA);
	Graph.Host.InitializeFromAsset(HostAsset, nullptr);

	FUAFAssetPlayerNodeDesc Player;
	Player.Asset.SetBinding(MakeVariableBinding(HostAsset, TEXT("HostTree")));
	Graph.RootDesc = MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetPlayerNodeDesc>(Player), 5.0f);
	Graph.Build();

	const FUAFAssetInstance* InstanceA = Graph.GetBuildOwner(1);
	REQUIRE(InstanceA != nullptr);
	CHECK(GetVar<float>(*InstanceA, TreeA, TEXT("Speed")) == 5.0f);

	// The Asset Player builds the new tree in its PreUpdate, inside the update of the override node.
	const FAnimNextVariableReference HostTree = FAnimNextVariableReference::FromName(TEXT("HostTree"), HostAsset);
	CHECK(Graph.Host.WriteVariableProperty(HostTree, [TreeB](const FProperty* InProperty, TArrayView<uint8> InData)
	{
		CastFieldChecked<FObjectPropertyBase>(InProperty)->SetObjectPropertyValue(InData.GetData(), TreeB);
	}) == EPropertyBagResult::Success);
	Graph.Update();

	const FUAFAssetInstance* InstanceB = Graph.GetBuildOwner(2);
	REQUIRE(InstanceB != nullptr);
	REQUIRE(InstanceB->GetAssetObject() == TreeB);
	CHECK(GetVar<float>(*InstanceB, TreeB, TEXT("Speed")) == 5.0f);
}

TEST_CASE("FUAFAssetParameterOverrideNode.TheInputOfAModifierTreeReadsTheParameters", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* InputTree = Graph.MakeTree(1);

	// A modifier tree whose chain is one modifier over its Modifier Input node.
	FUAFModifierTreeTestModifierDesc Modifier;
	Modifier.Tag = 2;
	Modifier.Log = &Graph.Log;
	Modifier.Input.InitializeAs<FUAFModifierInputNodeDesc>();
	UUAFAnimTree* ModifierTree = Graph.MakeTree(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFModifierTreeTestModifierDesc>(Modifier), EUAFAnimTreeInputKind::Modifier);

	FUAFModifierTreeNodeDesc Host;
	Host.AnimTree.SetConstantValue(ModifierTree);
	Host.Input = MakeAssetPlayer(InputTree);
	Graph.RootDesc = MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFModifierTreeNodeDesc>(Host), 5.0f);
	Graph.Build();

	// The input is authored next to the override node, so the barrier of the modifier tree does not hide the override from it.
	const FUAFAssetInstance* InputInstance = Graph.GetBuildOwner(1);
	REQUIRE(InputInstance != nullptr);
	REQUIRE(InputInstance->GetAssetObject() == InputTree);
	CHECK(GetVar<float>(*InputInstance, InputTree, TEXT("Speed")) == 5.0f);

	// The modifier tree plays for its host, so its own parameters keep their defaults.
	const FUAFAssetInstance* ModifierInstance = Graph.GetBuildOwner(2);
	REQUIRE(ModifierInstance != nullptr);
	REQUIRE(ModifierInstance->GetAssetObject() == ModifierTree);
	CHECK(GetVar<float>(*ModifierInstance, ModifierTree, TEXT("Speed")) == 1.0f);

	// The update pushes the same scopes as the build, so the modifier tree and its input update without an assert.
	Graph.Update();
	CHECK(Graph.Log.CountUpdates(1) == 1);
}

TEST_CASE("FUAFAssetParameterOverrideNode.ATreeNestedInTheOverriddenTreeAndBuiltDuringTheUpdateDoesNotReadTheParameters", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* InnerTreeA = Graph.MakeTree(1);
	UUAFAnimTree* InnerTreeB = Graph.MakeTree(2);

	// The outer tree plays the tree in its Inner variable, so a write to Inner rebuilds the nested tree during the update.
	UUAFAnimTree* OuterTree = FFixture::CreateAsset<UUAFAnimTree>(
		{
			{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
			{ TEXT("Inner"), EPropertyBagPropertyType::Object, EUAFVariableScope::Internal, UUAFAnimTree::StaticClass() },
		});
	FFixture::GetVariableDefaults(*OuterTree).SetValueFloat(TEXT("Speed"), 1.0f);
	FFixture::GetVariableDefaults(*OuterTree).SetValueObject(TEXT("Inner"), InnerTreeA);
	FUAFAssetPlayerNodeDesc InnerPlayer;
	InnerPlayer.Asset.SetBinding(MakeVariableBinding(OuterTree, TEXT("Inner")));
	OuterTree->NodeDesc = FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetPlayerNodeDesc>(InnerPlayer), {});
	Graph.Assets.Emplace(OuterTree);

	Graph.RootDesc = MakeOverride(MakeAssetPlayer(OuterTree), 5.0f);
	Graph.Build();

	const FUAFAssetInstance* InstanceA = Graph.GetBuildOwner(1);
	REQUIRE(InstanceA != nullptr);
	CHECK(GetVar<float>(*InstanceA, InnerTreeA, TEXT("Speed")) == 1.0f);

	FUAFAssetInstance* OuterInstance = InstanceA->GetHost();
	REQUIRE(OuterInstance != nullptr);
	REQUIRE(OuterInstance->GetAssetObject() == OuterTree);
	CHECK(GetVar<float>(*OuterInstance, OuterTree, TEXT("Speed")) == 5.0f);

	// The outer tree pushes its barrier in its PreUpdate, so the tree built below it during the update does not read the override.
	CHECK(OuterInstance->WriteVariableProperty(FAnimNextVariableReference::FromName(TEXT("Inner"), OuterTree), [InnerTreeB](const FProperty* InProperty, TArrayView<uint8> InData)
	{
		CastFieldChecked<FObjectPropertyBase>(InProperty)->SetObjectPropertyValue(InData.GetData(), InnerTreeB);
	}) == EPropertyBagResult::Success);
	Graph.Update();

	const FUAFAssetInstance* InstanceB = Graph.GetBuildOwner(2);
	REQUIRE(InstanceB != nullptr);
	REQUIRE(InstanceB->GetAssetObject() == InnerTreeB);
	CHECK(GetVar<float>(*InstanceB, InnerTreeB, TEXT("Speed")) == 1.0f);
}

TEST_CASE("FUAFAssetParameterOverrideNode.TheInputOfAModifierTreeRebuiltDuringTheUpdateReadsTheParameters", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* InputTreeA = Graph.MakeTree(1);
	UUAFAnimTree* InputTreeB = Graph.MakeTree(2);

	UUAFSharedVariables* HostAsset = Graph.MakeHost({ { TEXT("HostTree"), EPropertyBagPropertyType::Object, EUAFVariableScope::Internal, UUAFAnimTree::StaticClass() } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueObject(TEXT("HostTree"), InputTreeA);
	Graph.Host.InitializeFromAsset(HostAsset, nullptr);

	FUAFModifierInputNodeDesc ModifierInput;
	UUAFAnimTree* ModifierTree = Graph.MakeTree(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFModifierInputNodeDesc>(ModifierInput), EUAFAnimTreeInputKind::Modifier);

	FUAFAssetPlayerNodeDesc InputPlayer;
	InputPlayer.Asset.SetBinding(MakeVariableBinding(HostAsset, TEXT("HostTree")));
	FUAFModifierTreeNodeDesc Host;
	Host.AnimTree.SetConstantValue(ModifierTree);
	Host.Input = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetPlayerNodeDesc>(InputPlayer);
	Graph.RootDesc = MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFModifierTreeNodeDesc>(Host), 5.0f);
	Graph.Build();

	const FUAFAssetInstance* InstanceA = Graph.GetBuildOwner(1);
	REQUIRE(InstanceA != nullptr);
	CHECK(GetVar<float>(*InstanceA, InputTreeA, TEXT("Speed")) == 5.0f);

	// The Modifier Input node pushes the override of its host in its PreUpdate, so a tree that the input builds during the update reads it.
	CHECK(Graph.Host.WriteVariableProperty(FAnimNextVariableReference::FromName(TEXT("HostTree"), HostAsset), [InputTreeB](const FProperty* InProperty, TArrayView<uint8> InData)
	{
		CastFieldChecked<FObjectPropertyBase>(InProperty)->SetObjectPropertyValue(InData.GetData(), InputTreeB);
	}) == EPropertyBagResult::Success);
	Graph.Update();

	const FUAFAssetInstance* InstanceB = Graph.GetBuildOwner(2);
	REQUIRE(InstanceB != nullptr);
	REQUIRE(InstanceB->GetAssetObject() == InputTreeB);
	CHECK(GetVar<float>(*InstanceB, InputTreeB, TEXT("Speed")) == 5.0f);
}

TEST_CASE("FUAFAssetParameterOverrideNode.AnOverrideInsideAModifierTreeDoesNotReachItsInput", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* InputTree = Graph.MakeTree(1);

	// The override wraps the Modifier Input node inside the modifier tree, and no override is above the host.
	FUAFModifierInputNodeDesc ModifierInput;
	UUAFAnimTree* ModifierTree = Graph.MakeTree(MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFModifierInputNodeDesc>(ModifierInput), 5.0f), EUAFAnimTreeInputKind::Modifier);

	FUAFModifierTreeNodeDesc Host;
	Host.AnimTree.SetConstantValue(ModifierTree);
	Host.Input = MakeAssetPlayer(InputTree);
	Graph.RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFModifierTreeNodeDesc>(Host);
	Graph.Build();

	// The input is authored next to the host, so the Modifier Input node hides the override of the modifier tree from it.
	const FUAFAssetInstance* InputInstance = Graph.GetBuildOwner(1);
	REQUIRE(InputInstance != nullptr);
	REQUIRE(InputInstance->GetAssetObject() == InputTree);
	CHECK(GetVar<float>(*InputInstance, InputTree, TEXT("Speed")) == 1.0f);

	Graph.Update();
	CHECK(Graph.Log.CountUpdates(1) == 1);
}

TEST_CASE("FUAFAssetParameterOverrideNode.AnOverrideInsideATreeDoesNotReachThePoseItsHostSupplies", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* PoseTree = Graph.MakeTree(1);

	// A tree whose root is an override over a Sub Tree Input node bound to its Pose parameter.
	UUAFAnimTree* Tree = FFixture::CreateAsset<UUAFAnimTree>(
		{
			{ TEXT("Pose"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() },
		});
	FUAFSubTreeInputNodeDesc SubTreeInput;
	SubTreeInput.Input.SetBinding(MakeVariableBinding(Tree, TEXT("Pose")));
	Tree->NodeDesc = FUAFAnimNodeDescEx::Make(MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSubTreeInputNodeDesc>(SubTreeInput), 5.0f), {});
	Graph.Assets.Emplace(Tree);

	// The host supplies a pose that plays PoseTree.
	FUAFSubTreeInput Pose;
	Pose.SetSubTree(FUAFAnimNodeDescEx::Make(MakeAssetPlayer(PoseTree), {}));
	FUAFAnimTreeNodeDesc TreeDesc;
	TreeDesc.AnimTree = Tree;
	FBindableStruct& PoseEntry = AddBinding<FBindableStruct>(TreeDesc.Parameters, TEXT("Pose"));
	PoseEntry.SetStructClass(FUAFSubTreeInput::StaticStruct());
	PoseEntry.SetConstantValue(FInstancedStruct::Make(Pose));
	Graph.RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeDesc);
	Graph.Build();

	// The pose was authored next to the host, outside the tree that holds the override.
	const FUAFAssetInstance* PoseInstance = Graph.GetBuildOwner(1);
	REQUIRE(PoseInstance != nullptr);
	REQUIRE(PoseInstance->GetAssetObject() == PoseTree);
	CHECK(GetVar<float>(*PoseInstance, PoseTree, TEXT("Speed")) == 1.0f);

	// The update pushes the same scopes as the build, so the pose updates without an assert.
	Graph.Update();
	CHECK(Graph.Log.CountUpdates(1) == 1);
}

} // namespace UE::UAF::Tests::AssetParameterOverrideTests
