// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHarness.h"

#include "UAFLayerStackParameterOverrideTests.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNodes/UAFLayerAnimNode.h"
#include "AnimNodes/UAFLayerStackAnimNode.h"
#include "BindableValue/UAFBindableTypes.h"
#include "Misc/AssertionMacros.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "UAFAssetInstance.h"
#include "UAFLayerStack.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodes/UAFAssetParameterOverrideNode.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/UAFVariableScope.h"

#include <catch2/catch_test_macros.hpp>

UE::UAF::FUAFAnimNodePtr FUAFTestLayerStackProbeDesc::CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const
{
	check(BuildOwners != nullptr);
	BuildOwners->Add(Tag, Context.GetVariablesOwner());
	return UE::UAF::MakeAnimNode<UE::UAF::FUAFNullPoseNode>(Context);
}

namespace UE::UAF::Tests
{

// Friend of UUAFRigVMAsset that authors compiled variable data by hand, in place of the editor compiler.
struct FLayerStackParameterOverrideTestFixture
{
	// Adds a float Parameter variable with InDefault to InAsset.
	static void AddFloatParameter(UUAFRigVMAsset& InAsset, FName InName, float InDefault)
	{
		InAsset.VariableDefaults.AddProperty(InName, EPropertyBagPropertyType::Float);
		InAsset.VariableDefaults.SetValueFloat(InName, InDefault);
		InAsset.VariableScopes.Add(InName, EUAFVariableScope::Parameter);

		// PostLoad and the editor compiler build the name index, and an asset built by hand gets neither.
		InAsset.RebuildVariableNameIndex();
	}
};

namespace LayerStackParameterOverrideTests
{

using namespace UE::UAF::Layering;
using FFixture = FLayerStackParameterOverrideTestFixture;

// The tag of the probe that a layer stack plays as its base layer.
// The base layer is built inside the variable scope of the layer stack, so its probe records the instance of the layer stack.
constexpr int32 BaseProbeTag = 1;

// The tag of the probe at the root of the tree that a layer plays.
constexpr int32 LayerProbeTag = 2;

static float GetSpeed(const FUAFAssetInstance& InInstance, const UObject* InAsset)
{
	float Value = -1.0f;
	InInstance.GetVariable(FAnimNextVariableReference::FromName(TEXT("Speed"), InAsset), Value);
	return Value;
}

// Builds and updates a desc under a host variables owner of its own.
// Anim nodes must be destroyed inside a live update context, so the destructor makes one.
struct FLayerStackOverrideTestGraph
{
	TMap<int32, FUAFAssetInstance*> BuildOwners;
	TArray<TStrongObjectPtr<UUAFRigVMAsset>> Assets;
	FUAFAssetInstance Host;
	FUAFAnimNodeReferenceCollector GCReferences;
	TInstancedStruct<FUAFAnimNodeDesc> RootDesc;
	FUAFAnimNodePtr Root;

	~FLayerStackOverrideTestGraph()
	{
		FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
		Root = nullptr;
	}

	TInstancedStruct<FUAFAnimNodeDesc> MakeProbe(int32 InTag)
	{
		FUAFTestLayerStackProbeDesc Probe;
		Probe.Tag = InTag;
		Probe.BuildOwners = &BuildOwners;
		return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFTestLayerStackProbeDesc>(Probe);
	}

	// A layer stack with a Speed parameter (float, default 1), whose base layer is the probe with BaseProbeTag.
	UUAFLayerStack* MakeLayerStack()
	{
		UUAFLayerStack* LayerStack = NewObject<UUAFLayerStack>(GetTransientPackage());
		FFixture::AddFloatParameter(*LayerStack, TEXT("Speed"), 1.0f);
		LayerStack->AnimNodeLayerConfig.BaseNodeDesc = FUAFAnimNodeDescEx::Make(MakeProbe(BaseProbeTag), {});
		Assets.Emplace(LayerStack);
		return LayerStack;
	}

	// An Anim Tree with a Speed parameter (float, default 1), whose root is the probe with LayerProbeTag.
	UUAFAnimTree* MakeTree()
	{
		UUAFAnimTree* Tree = NewObject<UUAFAnimTree>(GetTransientPackage());
		FFixture::AddFloatParameter(*Tree, TEXT("Speed"), 1.0f);
		Tree->NodeDesc = FUAFAnimNodeDescEx::Make(MakeProbe(LayerProbeTag), {});
		Assets.Emplace(Tree);
		return Tree;
	}

	// Adds a blend layer to InLayerStack that plays InTree.
	// A layer that starts disabled is not built until a later update enables it.
	static void AddTreeLayer(UUAFLayerStack& InLayerStack, UUAFAnimTree* InTree, bool bInEnabled)
	{
		FUAFAnimTreeNodeDesc TreeDesc;
		TreeDesc.AnimTree = InTree;

		FUAFDefaultLayerNodeDesc Layer;
		Layer.LayerName = TEXT("TreeLayer");
		Layer.BlendMode = EUAFLayerBlendMode::Blend;
		Layer.LayerProperties.LayerEnabled.SetConstantValue(bInEnabled);
		Layer.Content = FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeDesc), {});
		InLayerStack.AnimNodeLayerConfig.LayerNodeDescs.Add(TInstancedStruct<FUAFDefaultLayerNodeDesc>::Make(Layer));
	}

	// An override node with a constant Speed of InSpeed, which wraps a layer stack node for InLayerStack.
	void SetRootToOverriddenLayerStack(UUAFLayerStack* InLayerStack, float InSpeed)
	{
		FUAFLayerStackNodeDesc LayerStackDesc;
		LayerStackDesc.LayerStack = InLayerStack;

		FUAFAssetParameterOverrideNodeDesc Override;
		Override.Parameters.Bindings.AddProperty(TEXT("Speed"), EPropertyBagPropertyType::Struct, FBindableFloat::StaticStruct());
		TValueOrError<FBindableFloat*, EPropertyBagResult> Speed = Override.Parameters.Bindings.GetValueStruct<FBindableFloat>(TEXT("Speed"));
		check(Speed.HasValue());
		Speed.GetValue()->SetConstantValue(InSpeed);
		Override.Input = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFLayerStackNodeDesc>(LayerStackDesc);

		RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetParameterOverrideNodeDesc>(Override);
	}

	void Build()
	{
		FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
		Root = RootDesc.Get().CreateInstance(Context);
	}

	void Update()
	{
		FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
		UpdateGraph(Context, *Root);
	}

	// The instance that the probe with InTag was last built in, or null if it was not built.
	const FUAFAssetInstance* GetBuildOwner(int32 InTag) const
	{
		return BuildOwners.FindRef(InTag);
	}
};

TEST_CASE("FUAFLayerStackNode.AnAssetParameterOverrideReachesTheLayerStack", "[UAF][UAFLayering][unit][MustPass]")
{
	FLayerStackOverrideTestGraph Graph;
	UUAFLayerStack* LayerStack = Graph.MakeLayerStack();
	Graph.SetRootToOverriddenLayerStack(LayerStack, 5.0f);
	Graph.Build();

	const FUAFAssetInstance* LayerStackInstance = Graph.GetBuildOwner(BaseProbeTag);
	REQUIRE(LayerStackInstance != nullptr);
	REQUIRE(LayerStackInstance->GetAssetObject() == LayerStack);
	CHECK(GetSpeed(*LayerStackInstance, LayerStack) == 5.0f);
}

TEST_CASE("FUAFLayerStackNode.AnAssetParameterOverrideDoesNotReachItsLayers", "[UAF][UAFLayering][unit][MustPass]")
{
	FLayerStackOverrideTestGraph Graph;
	UUAFLayerStack* LayerStack = Graph.MakeLayerStack();
	UUAFAnimTree* Tree = Graph.MakeTree();
	FLayerStackOverrideTestGraph::AddTreeLayer(*LayerStack, Tree, true);
	Graph.SetRootToOverriddenLayerStack(LayerStack, 5.0f);
	Graph.Build();

	const FUAFAssetInstance* LayerStackInstance = Graph.GetBuildOwner(BaseProbeTag);
	REQUIRE(LayerStackInstance != nullptr);
	CHECK(GetSpeed(*LayerStackInstance, LayerStack) == 5.0f);

	// The layer stack takes the parameters, and its barrier hides them from the tree that its layer plays.
	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(LayerProbeTag);
	REQUIRE(TreeInstance != nullptr);
	REQUIRE(TreeInstance->GetAssetObject() == Tree);
	REQUIRE(TreeInstance->GetHost() == LayerStackInstance);
	CHECK(GetSpeed(*TreeInstance, Tree) == 1.0f);
}

TEST_CASE("FUAFLayerStackNode.ALayerReactivatedDuringTheUpdateDoesNotReadTheOverride", "[UAF][UAFLayering][unit][MustPass]")
{
	FLayerStackOverrideTestGraph Graph;
	UUAFLayerStack* LayerStack = Graph.MakeLayerStack();
	UUAFAnimTree* Tree = Graph.MakeTree();
	FLayerStackOverrideTestGraph::AddTreeLayer(*LayerStack, Tree, false);
	Graph.SetRootToOverriddenLayerStack(LayerStack, 5.0f);
	Graph.Build();

	const FUAFAssetInstance* LayerStackInstance = Graph.GetBuildOwner(BaseProbeTag);
	REQUIRE(LayerStackInstance != nullptr);
	CHECK(GetSpeed(*LayerStackInstance, LayerStack) == 5.0f);
	REQUIRE(Graph.GetBuildOwner(LayerProbeTag) == nullptr);

	// The layer stack builds an enabled layer in its PreUpdate, inside the update of the override node.
	LayerStack->AnimNodeLayerConfig.LayerNodeDescs[0].GetMutable().LayerProperties.LayerEnabled.SetConstantValue(true);
	Graph.Update();

	const FUAFAssetInstance* TreeInstance = Graph.GetBuildOwner(LayerProbeTag);
	REQUIRE(TreeInstance != nullptr);
	REQUIRE(TreeInstance->GetAssetObject() == Tree);
	REQUIRE(TreeInstance->GetHost() == LayerStackInstance);
	CHECK(GetSpeed(*TreeInstance, Tree) == 1.0f);
}

} // namespace LayerStackParameterOverrideTests

} // namespace UE::UAF::Tests
