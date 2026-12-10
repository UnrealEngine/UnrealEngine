// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "UAFLayerStackParameterOverrideTests.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNodes/UAFLayerAnimNode.h"
#include "AnimNodes/UAFLayerStackAnimNode.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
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
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodes/UAFAssetParameterOverrideNode.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimNodes/UAFSubTreeInputNode.h"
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

	// Adds a UAF Sub Tree Input Parameter variable with InDefault to InAsset.
	static void AddSubTreeInputParameter(UUAFRigVMAsset& InAsset, FName InName, const FUAFSubTreeInput& InDefault)
	{
		InAsset.VariableDefaults.AddProperty(InName, EPropertyBagPropertyType::Struct, FUAFSubTreeInput::StaticStruct());
		InAsset.VariableDefaults.SetValueStruct(InName, FConstStructView::Make(InDefault));
		InAsset.VariableScopes.Add(InName, EUAFVariableScope::Parameter);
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

// The tag of the probe that a Sub Tree Input layer plays.
constexpr int32 SubTreeProbeTag = 3;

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

	// A sub tree input that plays the probe with InTag.
	FUAFSubTreeInput MakeSubTree(int32 InTag)
	{
		FUAFSubTreeInput SubTreeInput;
		SubTreeInput.SetSubTree(FUAFAnimNodeDescEx::Make(MakeProbe(InTag), {}));
		return SubTreeInput;
	}

	// Gives InLayerStack a Pose parameter with InDefault, and a blend layer whose content is a Sub Tree Input node bound to Pose.
	static void AddSubTreeInputLayer(UUAFLayerStack& InLayerStack, const FUAFSubTreeInput& InDefault)
	{
		FFixture::AddSubTreeInputParameter(InLayerStack, TEXT("Pose"), InDefault);

		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::Variable;
		Binding.SourceVariable = FAnimNextVariableReference::FromName(TEXT("Pose"), &InLayerStack);

		FUAFSubTreeInputNodeDesc SubTreeInputDesc;
		SubTreeInputDesc.Input.SetBinding(MoveTemp(Binding));

		FUAFDefaultLayerNodeDesc Layer;
		Layer.LayerName = TEXT("SubTreeInputLayer");
		Layer.BlendMode = EUAFLayerBlendMode::Blend;
		Layer.LayerProperties.LayerEnabled.SetConstantValue(true);
		Layer.Content = FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSubTreeInputNodeDesc>(SubTreeInputDesc), {});
		InLayerStack.AnimNodeLayerConfig.LayerNodeDescs.Add(TInstancedStruct<FUAFDefaultLayerNodeDesc>::Make(Layer));
	}

	// A layer stack node for InLayerStack that supplies InPose to its Pose parameter.
	void SetRootToLayerStackSupplyingPose(UUAFLayerStack* InLayerStack, const FUAFSubTreeInput& InPose)
	{
		FUAFLayerStackNodeDesc LayerStackDesc;
		LayerStackDesc.LayerStack = InLayerStack;
		LayerStackDesc.Parameters.Bindings.AddProperty(TEXT("Pose"), EPropertyBagPropertyType::Struct, FBindableStruct::StaticStruct());
		TValueOrError<FBindableStruct*, EPropertyBagResult> Pose = LayerStackDesc.Parameters.Bindings.GetValueStruct<FBindableStruct>(TEXT("Pose"));
		check(Pose.HasValue());
		Pose.GetValue()->SetStructClass(FUAFSubTreeInput::StaticStruct());
		Pose.GetValue()->SetConstantValue(FInstancedStruct::Make(InPose));

		RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFLayerStackNodeDesc>(LayerStackDesc);
	}

	// A layer stack node for InLayerStack with no parameter entries, as when an Asset Player plays the stack.
	void SetRootToLayerStack(UUAFLayerStack* InLayerStack)
	{
		FUAFLayerStackNodeDesc LayerStackDesc;
		LayerStackDesc.LayerStack = InLayerStack;
		RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFLayerStackNodeDesc>(LayerStackDesc);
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

TEST_CASE("FUAFLayerStackNode.ASubTreeInputLayerPlaysThePoseTheHostSupplies", "[UAF][UAFLayering][unit][MustPass]")
{
	FLayerStackOverrideTestGraph Graph;
	UUAFLayerStack* LayerStack = Graph.MakeLayerStack();
	FLayerStackOverrideTestGraph::AddSubTreeInputLayer(*LayerStack, FUAFSubTreeInput());
	Graph.SetRootToLayerStackSupplyingPose(LayerStack, Graph.MakeSubTree(SubTreeProbeTag));
	Graph.Build();

	// The host authored the pose, so the pose reads the host's variables and not those of the layer stack.
	const FUAFAssetInstance* PoseOwner = Graph.GetBuildOwner(SubTreeProbeTag);
	REQUIRE(PoseOwner != nullptr);
	CHECK(PoseOwner == &Graph.Host);
}

TEST_CASE("FUAFLayerStackNode.ASubTreeInputLayerWithoutASuppliedPosePlaysTheDefault", "[UAF][UAFLayering][unit][MustPass]")
{
	FLayerStackOverrideTestGraph Graph;
	UUAFLayerStack* LayerStack = Graph.MakeLayerStack();
	FLayerStackOverrideTestGraph::AddSubTreeInputLayer(*LayerStack, Graph.MakeSubTree(SubTreeProbeTag));
	Graph.SetRootToLayerStack(LayerStack);
	Graph.Build();

	// The layer stack authored its own default, so the default reads the variables of the layer stack.
	const FUAFAssetInstance* PoseOwner = Graph.GetBuildOwner(SubTreeProbeTag);
	REQUIRE(PoseOwner != nullptr);
	CHECK(PoseOwner->GetAssetObject() == LayerStack);
}

} // namespace LayerStackParameterOverrideTests

} // namespace UE::UAF::Tests
