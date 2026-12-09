// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "UAFLayerStackModifiersTests.h"
#include "AnimNodes/UAFLayerAnimNode.h"
#include "AnimNodes/UAFLayerStackAnimNode.h"
#include "UAFAssetInstance.h"
#include "UAFLayerStack.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests::LayerStackModifiers
{
	using namespace UE::UAF::Layering;

	class FTestStackTraceLeafNode : public FUAFAnimNode
	{
	public:
		FTestStackTraceLeafNode(FUAFAnimGraphUpdateContext& Context, const FUAFTestStackTraceLeafDesc& InDesc)
			: FUAFAnimNode(Context)
			, Desc(InDesc)
		{
			InitializeAs<FTestStackTraceLeafNode>(Context);
			SetPostAnimOp(FUAFNullAnimOp::Get());

			if (Desc.Trace)
			{
				Desc.Trace->Events.Add(FString::Printf(TEXT("Build:%s"), *Desc.Tag));
				Desc.Trace->BuildOwners.Add(Desc.Tag, Context.GetVariablesOwner());
			}
		}

		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			FUAFAnimNode::PreUpdate(Context);
			if (Desc.Trace)
			{
				Desc.Trace->Events.Add(FString::Printf(TEXT("Pre:%s"), *Desc.Tag));
				Desc.Trace->UpdateOwners.Add(Desc.Tag, Context.GetVariablesOwner());
			}
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			if (Desc.Trace)
			{
				Desc.Trace->Events.Add(FString::Printf(TEXT("Post:%s"), *Desc.Tag));
			}
			FUAFAnimNode::PostUpdate(Context);
		}

	private:
		const FUAFTestStackTraceLeafDesc& Desc;
	};

	class FTestStackTraceModifierNode : public FUAFModifierAnimNode
	{
	public:
		UAF_DECLARE_ANIMNODE(FTestStackTraceModifierNode)

		FTestStackTraceModifierNode(FUAFAnimGraphUpdateContext& Context, const FUAFTestStackTraceModifierDesc& InDesc)
			: FUAFModifierAnimNode(Context)
			, Desc(InDesc)
		{
			InitializeAs<FTestStackTraceModifierNode>(Context);

			if (Desc.Trace)
			{
				Desc.Trace->Events.Add(FString::Printf(TEXT("Build:%s"), *Desc.Tag));
				Desc.Trace->BuildOwners.Add(Desc.Tag, Context.GetVariablesOwner());
			}

			InitializeModifier(Context, InDesc);
		}

		// Set to true to build a new instance of the input in the next update, as a Modifier Tree does when its tree changes.
		bool bRebuildInputOnNextUpdate = false;

		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			FUAFModifierAnimNode::PreUpdate(Context);

			if (bRebuildInputOnNextUpdate)
			{
				bRebuildInputOnNextUpdate = false;
				const FUAFAnimNodeDesc* InputDesc = Desc.Input.GetPtr();
				SetChild(Context, InputDesc != nullptr ? InputDesc->CreateInstance(Context) : FUAFAnimNodePtr());
			}

			if (Desc.Trace)
			{
				Desc.Trace->Events.Add(FString::Printf(TEXT("Pre:%s"), *Desc.Tag));
				Desc.Trace->UpdateOwners.Add(Desc.Tag, Context.GetVariablesOwner());
			}
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			if (Desc.Trace)
			{
				Desc.Trace->Events.Add(FString::Printf(TEXT("Post:%s"), *Desc.Tag));
			}
			FUAFModifierAnimNode::PostUpdate(Context);
		}

	private:
		const FUAFTestStackTraceModifierDesc& Desc;
	};

	FUAFAnimNodePtr FUAFTestStackTraceLeafDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FTestStackTraceLeafNode>(Context, *this);
	}

	FUAFAnimNodePtr FUAFTestStackTraceModifierDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FTestStackTraceModifierNode>(Context, *this);
	}

	static TInstancedStruct<FUAFAnimNodeDesc> MakeLeaf(const TCHAR* Tag, FStackModifierTrace& Trace)
	{
		FUAFTestStackTraceLeafDesc Desc;
		Desc.Tag = Tag;
		Desc.Trace = &Trace;
		return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFTestStackTraceLeafDesc>(Desc);
	}

	static TInstancedStruct<FUAFModifierAnimNodeDesc> MakeModifier(const TCHAR* Tag, FStackModifierTrace& Trace)
	{
		FUAFTestStackTraceModifierDesc Desc;
		Desc.Tag = Tag;
		Desc.Trace = &Trace;
		return TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFTestStackTraceModifierDesc>(Desc);
	}

	// A layer stack with a traced base and one traced layer.
	static TStrongObjectPtr<UUAFLayerStack> MakeLayerStack(FStackModifierTrace& Trace, bool bLayerEnabled)
	{
		TStrongObjectPtr<UUAFLayerStack> LayerStack(NewObject<UUAFLayerStack>(GetTransientPackage(), NAME_None, RF_Transient));
		LayerStack->AnimNodeLayerConfig.BaseNodeDesc = FUAFAnimNodeDescEx::Make(MakeLeaf(TEXT("Base"), Trace), {});
		LayerStack->AnimNodeLayerConfig.BaseLayerName = TEXT("Base");

		TInstancedStruct<FUAFDefaultLayerNodeDesc> Layer1 = TInstancedStruct<FUAFDefaultLayerNodeDesc>::Make();
		Layer1->LayerName = TEXT("Layer1");
		Layer1->BlendMode = EUAFLayerBlendMode::Blend;
		Layer1->LayerProperties.LayerEnabled = bLayerEnabled;
		Layer1->Content = FUAFAnimNodeDescEx::Make(MakeLeaf(TEXT("Layer1"), Trace), {});
		LayerStack->AnimNodeLayerConfig.LayerNodeDescs.Add(MoveTemp(Layer1));

		return LayerStack;
	}

	// Owns the root of a test graph and releases it inside an update context.
	// The release also runs when a REQUIRE ends the test early.
	struct FScopedRoot
	{
		FScopedRoot(FUAFAssetInstance& InHostVariables, FUAFAnimNodeReferenceCollector& InGCReferences)
			: HostVariables(InHostVariables)
			, GCReferences(InGCReferences)
		{
		}

		~FScopedRoot()
		{
			FUAFAnimGraphUpdateContext DestroyContext(nullptr, &HostVariables, GCReferences, 0.0f);
			Root = nullptr;
		}

		FUAFAssetInstance& HostVariables;
		FUAFAnimNodeReferenceCollector& GCReferences;
		FUAFAnimNodePtr Root;
	};
}

TEST_CASE("FUAFLayerStackNode.StackModifiersWrapLayersInOrderAndShareVariableScope", "[UAF][UAFLayering][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Layering;
	using namespace UE::UAF::Tests::LayerStackModifiers;

	FStackModifierTrace Trace;
	TStrongObjectPtr<UUAFLayerStack> LayerStack = MakeLayerStack(Trace, true);

	// Index 0 (Mod1) wraps the layer stack output, and index 1 (Mod2) wraps Mod1.
	LayerStack->AnimNodeLayerConfig.BuildStackModifiers({
		MakeModifier(TEXT("Mod1"), Trace),
		MakeModifier(TEXT("Mod2"), Trace)
	});

	REQUIRE(LayerStack->AnimNodeLayerConfig.HasStackModifiers());

	FUAFAssetInstance HostVariables;
	FUAFAnimNodeReferenceCollector GCReferences;

	FUAFLayerStackNodeDesc StackDesc;
	StackDesc.LayerStack = LayerStack.Get();

	FScopedRoot ScopedRoot(HostVariables, GCReferences);
	FUAFAnimGraphUpdateContext BuildContext(nullptr, &HostVariables, GCReferences, 0.016f);
	ScopedRoot.Root = StackDesc.CreateInstance(BuildContext);
	REQUIRE(ScopedRoot.Root.IsValid());

	// Mod2 is the outermost modifier, so it builds first.
	REQUIRE(Trace.Events.Num() == 4);
	CHECK(Trace.Events[0] == TEXT("Build:Mod2"));
	CHECK(Trace.Events[1] == TEXT("Build:Mod1"));
	CHECK(Trace.Events[2] == TEXT("Build:Base"));
	CHECK(Trace.Events[3] == TEXT("Build:Layer1"));

	// Stack modifiers build under the layer stack's own asset instance, like the base.
	FUAFAssetInstance* StackOwner = Trace.BuildOwners.FindRef(TEXT("Base"));
	REQUIRE(StackOwner != nullptr);
	CHECK(StackOwner != &HostVariables);
	CHECK(Trace.BuildOwners.FindRef(TEXT("Mod1")) == StackOwner);
	CHECK(Trace.BuildOwners.FindRef(TEXT("Mod2")) == StackOwner);

	Trace.Events.Reset();
	UpdateGraph(BuildContext, *ScopedRoot.Root);

	// PreUpdate runs from the outermost modifier to the layers.
	const int32 PreMod2Index = Trace.Events.IndexOfByKey(TEXT("Pre:Mod2"));
	const int32 PreMod1Index = Trace.Events.IndexOfByKey(TEXT("Pre:Mod1"));
	const int32 PreBaseIndex = Trace.Events.IndexOfByKey(TEXT("Pre:Base"));
	REQUIRE(PreMod2Index != INDEX_NONE);
	REQUIRE(PreMod1Index != INDEX_NONE);
	REQUIRE(PreBaseIndex != INDEX_NONE);
	CHECK(PreMod2Index < PreMod1Index);
	CHECK(PreMod1Index < PreBaseIndex);

	// PostUpdate runs from the layers out, so Mod1 sees the combined layers before Mod2.
	const int32 PostBaseIndex = Trace.Events.IndexOfByKey(TEXT("Post:Base"));
	const int32 PostLayer1Index = Trace.Events.IndexOfByKey(TEXT("Post:Layer1"));
	const int32 PostMod1Index = Trace.Events.IndexOfByKey(TEXT("Post:Mod1"));
	const int32 PostMod2Index = Trace.Events.IndexOfByKey(TEXT("Post:Mod2"));
	REQUIRE(PostBaseIndex != INDEX_NONE);
	REQUIRE(PostLayer1Index != INDEX_NONE);
	REQUIRE(PostMod1Index != INDEX_NONE);
	REQUIRE(PostMod2Index != INDEX_NONE);
	CHECK(PostBaseIndex < PostLayer1Index);
	CHECK(PostLayer1Index < PostMod1Index);
	CHECK(PostMod1Index < PostMod2Index);

	// Stack modifiers also update under the layer stack's own asset instance.
	CHECK(Trace.UpdateOwners.FindRef(TEXT("Mod1")) == StackOwner);
	CHECK(Trace.UpdateOwners.FindRef(TEXT("Mod2")) == StackOwner);
	CHECK(Trace.UpdateOwners.FindRef(TEXT("Base")) == StackOwner);
}

TEST_CASE("FUAFLayerStackNode.StackModifierRebuildsInputDuringUpdate", "[UAF][UAFLayering][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Layering;
	using namespace UE::UAF::Tests::LayerStackModifiers;

	FStackModifierTrace Trace;
	TStrongObjectPtr<UUAFLayerStack> LayerStack = MakeLayerStack(Trace, true);
	LayerStack->AnimNodeLayerConfig.BuildStackModifiers({ MakeModifier(TEXT("Mod1"), Trace) });

	FUAFAssetInstance HostVariables;
	FUAFAnimNodeReferenceCollector GCReferences;

	FUAFLayerStackNodeDesc StackDesc;
	StackDesc.LayerStack = LayerStack.Get();

	FScopedRoot ScopedRoot(HostVariables, GCReferences);
	FUAFAnimGraphUpdateContext Context(nullptr, &HostVariables, GCReferences, 0.016f);
	ScopedRoot.Root = StackDesc.CreateInstance(Context);
	REQUIRE(ScopedRoot.Root.IsValid());
	REQUIRE(ScopedRoot.Root->GetNumChildren() == 1);

	// The type check comes before the cast, so a wrong child fails the test instead of crashing it.
	FUAFAnimNode* RootChild = ScopedRoot.Root->GetChildAt(0).GetReference();
	REQUIRE(RootChild != nullptr);
	REQUIRE(RootChild->GetTypeId() == FTestStackTraceModifierNode::AnimNodeTypeId);
	FTestStackTraceModifierNode* Modifier = static_cast<FTestStackTraceModifierNode*>(RootChild);
	const FUAFAnimNode* OldLayerHost = Modifier->GetChild().GetReference();

	// The rebuild runs in the modifier's PreUpdate, after the layer stack finished building.
	Trace.Events.Reset();
	Modifier->bRebuildInputOnNextUpdate = true;
	UpdateGraph(Context, *ScopedRoot.Root);

	// The new layer host holds the base and the layer again, and does not fall back to a null pose.
	const FUAFAnimNodePtr& NewLayerHost = Modifier->GetChild();
	REQUIRE(NewLayerHost.IsValid());
	CHECK(NewLayerHost.GetReference() != OldLayerHost);
	CHECK(NewLayerHost->GetNumChildren() == 2);
	CHECK(Trace.Events.Contains(TEXT("Build:Base")));
	CHECK(Trace.Events.Contains(TEXT("Build:Layer1")));
	CHECK(Trace.Events.Contains(TEXT("Post:Base")));
}

TEST_CASE("FUAFLayerStackNode.StackModifiersReactivateEnabledLayer", "[UAF][UAFLayering][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Layering;
	using namespace UE::UAF::Tests::LayerStackModifiers;

	FStackModifierTrace Trace;
	TStrongObjectPtr<UUAFLayerStack> LayerStack = MakeLayerStack(Trace, false);
	LayerStack->AnimNodeLayerConfig.BuildStackModifiers({ MakeModifier(TEXT("Mod1"), Trace) });

	FUAFAssetInstance HostVariables;
	FUAFAnimNodeReferenceCollector GCReferences;

	FUAFLayerStackNodeDesc StackDesc;
	StackDesc.LayerStack = LayerStack.Get();

	FScopedRoot ScopedRoot(HostVariables, GCReferences);
	FUAFAnimGraphUpdateContext Context(nullptr, &HostVariables, GCReferences, 0.016f);
	ScopedRoot.Root = StackDesc.CreateInstance(Context);
	REQUIRE(ScopedRoot.Root.IsValid());

	// A disabled layer builds no node.
	CHECK_FALSE(Trace.Events.Contains(TEXT("Build:Layer1")));

	// The layer host under the stack modifier tracks the layer and builds it once it is enabled.
	LayerStack->AnimNodeLayerConfig.LayerNodeDescs[0]->LayerProperties.LayerEnabled = true;
	Trace.Events.Reset();
	UpdateGraph(Context, *ScopedRoot.Root);

	CHECK(Trace.Events.Contains(TEXT("Build:Layer1")));
}

TEST_CASE("FUAFLayerStackNode.EmptyStackModifiersKeepsDirectChildren", "[UAF][UAFLayering][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Layering;
	using namespace UE::UAF::Tests::LayerStackModifiers;

	FStackModifierTrace Trace;

	TStrongObjectPtr<UUAFLayerStack> LayerStack(NewObject<UUAFLayerStack>(GetTransientPackage(), NAME_None, RF_Transient));
	LayerStack->AnimNodeLayerConfig.BaseNodeDesc = FUAFAnimNodeDescEx::Make(MakeLeaf(TEXT("Base"), Trace), {});
	LayerStack->AnimNodeLayerConfig.BuildStackModifiers({});

	CHECK_FALSE(LayerStack->AnimNodeLayerConfig.HasStackModifiers());

	FUAFAssetInstance HostVariables;
	FUAFAnimNodeReferenceCollector GCReferences;

	FUAFLayerStackNodeDesc StackDesc;
	StackDesc.LayerStack = LayerStack.Get();

	FScopedRoot ScopedRoot(HostVariables, GCReferences);
	FUAFAnimGraphUpdateContext Context(nullptr, &HostVariables, GCReferences, 0.016f);
	ScopedRoot.Root = StackDesc.CreateInstance(Context);
	REQUIRE(ScopedRoot.Root.IsValid());

	// Without stack modifiers, the base leaf is a direct child of FUAFLayerStackNode.
	REQUIRE(ScopedRoot.Root->GetNumChildren() == 1);
	CHECK(ScopedRoot.Root->GetChildAt(0)->GetNumChildren() == 0);
}

TEST_CASE("FUAFLayerStackNode.InvalidStackModifiersKeepDirectChildren", "[UAF][UAFLayering][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Layering;

	FUAFLayerConfig LayerConfig;
	LayerConfig.BuildStackModifiers({ TInstancedStruct<FUAFModifierAnimNodeDesc>() });

	// A list with only empty entries builds no chain, so the stack keeps its flat hierarchy.
	CHECK_FALSE(LayerConfig.HasStackModifiers());
}
