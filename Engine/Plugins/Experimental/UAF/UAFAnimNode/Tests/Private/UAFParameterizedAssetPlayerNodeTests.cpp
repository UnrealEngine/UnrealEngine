// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "UAF/AnimNodes/UAFParameterizedAssetPlayerNode.h"
#include "UAFAssetParameterOverrideTestUtils.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests::AssetParameterOverrideTests
{

TEST_CASE("FUAFParameterizedAssetPlayerNodeDesc.SuppliesParametersToTheTreeItPlays", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* Tree = Graph.MakeTree(1);

	FUAFParameterizedAssetPlayerNodeDesc Player;
	Player.Asset.SetConstantValue(Tree);
	AddBinding<FBindableFloat>(Player.Parameters, TEXT("Speed")).SetConstantValue(5.0f);
	Graph.RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFParameterizedAssetPlayerNodeDesc>(Player);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	REQUIRE(TreeInstance->GetAssetObject() == Tree);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 5.0f);
	CHECK(GetVar<int32>(*TreeInstance, Tree, TEXT("Count")) == 3);
}

TEST_CASE("FUAFParameterizedAssetPlayerNodeDesc.ATreeBuiltWhenTheBoundAssetChangesReadsTheParameters", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* TreeA = Graph.MakeTree(1);
	UUAFAnimTree* TreeB = Graph.MakeTree(2);

	UUAFSharedVariables* HostAsset = Graph.MakeHost({ { TEXT("HostTree"), EPropertyBagPropertyType::Object, EUAFVariableScope::Internal, UUAFAnimTree::StaticClass() } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueObject(TEXT("HostTree"), TreeA);
	Graph.Host.InitializeFromAsset(HostAsset, nullptr);

	FUAFParameterizedAssetPlayerNodeDesc Player;
	Player.Asset.SetBinding(MakeVariableBinding(HostAsset, TEXT("HostTree")));
	AddBinding<FBindableFloat>(Player.Parameters, TEXT("Speed")).SetConstantValue(5.0f);
	Graph.RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFParameterizedAssetPlayerNodeDesc>(Player);
	Graph.Build();

	const FUAFAssetInstance* InstanceA = Graph.GetBuildOwner(1);
	REQUIRE(InstanceA != nullptr);
	CHECK(GetVar<float>(*InstanceA, TreeA, TEXT("Speed")) == 5.0f);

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

TEST_CASE("FUAFParameterizedAssetPlayerNodeDesc.WithNoEntriesAnOuterOverrideStillApplies", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* TreeA = Graph.MakeTree(1);
	UUAFAnimTree* TreeB = Graph.MakeTree(2);

	UUAFSharedVariables* HostAsset = Graph.MakeHost({ { TEXT("HostTree"), EPropertyBagPropertyType::Object, EUAFVariableScope::Internal, UUAFAnimTree::StaticClass() } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueObject(TEXT("HostTree"), TreeA);
	Graph.Host.InitializeFromAsset(HostAsset, nullptr);

	// The player has no Signature, so its bag is empty.
	FUAFParameterizedAssetPlayerNodeDesc Player;
	Player.Asset.SetBinding(MakeVariableBinding(HostAsset, TEXT("HostTree")));
	Graph.RootDesc = MakeOverride(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFParameterizedAssetPlayerNodeDesc>(Player), 5.0f);
	Graph.Build();

	const FUAFAssetInstance* InstanceA = Graph.GetBuildOwner(1);
	REQUIRE(InstanceA != nullptr);
	CHECK(GetVar<float>(*InstanceA, TreeA, TEXT("Speed")) == 5.0f);

	// The empty player pushes nothing during the update either, so a tree built then still reads the outer override.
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

TEST_CASE("FUAFParameterizedAssetPlayerNodeDesc.ItsParametersHideAnOuterOverride", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FOverrideTestGraph Graph;
	UUAFAnimTree* Tree = Graph.MakeTree(1);

	FUAFParameterizedAssetPlayerNodeDesc Player;
	Player.Asset.SetConstantValue(Tree);
	AddBinding<FBindableFloat>(Player.Parameters, TEXT("Speed")).SetConstantValue(5.0f);

	FUAFAssetParameterOverrideNodeDesc Outer;
	AddBinding<FBindableFloat>(Outer.Parameters, TEXT("Speed")).SetConstantValue(7.0f);
	AddBinding<FBindableInt32>(Outer.Parameters, TEXT("Count")).SetConstantValue(9);
	Outer.Input = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFParameterizedAssetPlayerNodeDesc>(Player);
	Graph.RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetParameterOverrideNodeDesc>(Outer);
	Graph.Build();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(1);
	REQUIRE(TreeInstance != nullptr);
	CHECK(GetVar<float>(*TreeInstance, Tree, TEXT("Speed")) == 5.0f);
	// The nearest override replaces the outer one whole, so Count keeps the tree default rather than the outer entry.
	CHECK(GetVar<int32>(*TreeInstance, Tree, TEXT("Count")) == 3);
}

} // namespace UE::UAF::Tests::AssetParameterOverrideTests
