// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "UAFAnimNodeTests.h"
#include "UAFAssetInstance.h"
#include "UAFCallFunctionNodeTestTypes.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFCallFunctionNode.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::CallFunctionNodeTests
{
	// Leaf node that records its own updates, so a test can see where the call sits relative to the input
	class FTestLeafNode : public FUAFAnimNode
	{
	public:
		FTestLeafNode(FUAFAnimGraphUpdateContext& Context, FCallTrace& InTrace)
			: FUAFAnimNode(Context)
			, Trace(&InTrace)
		{
			InitializeAs<FTestLeafNode>(Context);

			// A leaf must produce an output
			SetPostAnimOp(&PostOp);
		}

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Trace->Events.Add(TEXT("ChildPre"));
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Trace->Events.Add(TEXT("ChildPost"));
		}

	private:
		Tests::FUAFDummyPostAnimOp PostOp;
		FCallTrace* Trace = nullptr;
	};

	// Builds a function reference that is not None, without needing a real RigVM asset
	static FAnimNextFunctionReference MakeTestFunctionReference(const TCHAR* InName)
	{
		FRigVMGraphFunctionHeader Header;
		Header.Name = InName;
		Header.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), FGuid::NewGuid());

		return FAnimNextFunctionReference::FromHeader(Header, nullptr);
	}

	// Owns the graph built from the call function descriptor, plus the asset instance that hosts
	// the recording script component. Anim nodes must be created and destroyed inside a live
	// update context, so every step below opens its own scope.
	struct FTestGraph
	{
		FCallTrace Trace;

		// Hosts above the graph's own instance, ordered from nearest to furthest.
		// Declared before Instance so that it outlives Instance.
		TArray<TSharedPtr<FUAFAssetInstance>> Hosts;

		FUAFAssetInstance Instance;
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFCallFunctionNodeDesc Desc;
		FUAFAnimNodePtr Root;

		~FTestGraph()
		{
			// Guards against a test that returns early: releasing the last reference outside a
			// live update context asserts.
			if (Root.IsValid())
			{
				Destroy();
			}
		}

		// Adds the recording script component to the asset instance. Call before Build.
		void AddScriptComponent()
		{
			AddScriptComponentTo(Instance, Trace);
		}

		// Adds a recording script component to the supplied instance, feeding the supplied trace
		static void AddScriptComponentTo(FUAFAssetInstance& InInstance, FCallTrace& InTrace)
		{
			InInstance.GetOrAddComponent<FUAFCallFunctionTestScriptComponent>().Trace = &InTrace;
		}

		// Adds one host above the chain and returns it. The first call becomes the direct host of
		// the graph's own instance; each later call becomes the host of the one before it, so the
		// last call is the root of the chain.
		FUAFAssetInstance& AddHost()
		{
			TSharedPtr<FUAFAssetInstance> NewHost = MakeShared<FUAFAssetInstance>();

			Tests::FUAFAnimNodeTestFixture::SetHost(Hosts.IsEmpty() ? Instance : *Hosts.Last(), NewHost.Get());

			Hosts.Add(NewHost);
			return *NewHost;
		}

		// Builds the graph through the descriptor, the way the runtime does, with nothing
		// describing the node's input
		void BuildWithoutInput()
		{
			FUAFAnimGraphUpdateContext Context(nullptr, &Instance, GCReferences, 0.0f);
			Root = Desc.CreateInstance(Context);
		}

		// Builds the graph with a recording leaf attached as the node's input
		void Build()
		{
			Desc.Input.InitializeAs<FUAFCallFunctionTestLeafDesc>().Trace = &Trace;
			BuildWithoutInput();
		}

		void Update()
		{
			FUAFAnimGraphUpdateContext Context(nullptr, &Instance, GCReferences, 0.033f);
			UpdateGraph(Context, *Root);
		}

		void Destroy()
		{
			FUAFAnimGraphUpdateContext Context(nullptr, &Instance, GCReferences, 0.0f);
			Root = nullptr;
		}

		// The number of dispatches the script component has recorded
		int32 NumCalls() const
		{
			return Trace.DispatchedFunctions.Num();
		}
	};
}

UE::UAF::FUAFAnimNodePtr FUAFCallFunctionTestLeafDesc::CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	return MakeAnimNode<FTestLeafNode>(Context, *Trace);
}

TEST_CASE("FUAFCallFunctionNode.OnCreateCallsOnce", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::OnCreate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();
	Graph.Update();
	Graph.Update();

	// The call site fires once per node instance, no matter how many updates run
	CHECK_EQUAL(Graph.NumCalls(), 1);

	REQUIRE(Graph.Trace.Events.Num() == 5);
	CHECK(Graph.Trace.Events[0] == TEXT("Call"));
	CHECK(Graph.Trace.Events[1] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[2] == TEXT("ChildPost"));
	CHECK(Graph.Trace.Events[3] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[4] == TEXT("ChildPost"));

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.PreUpdateCallsBeforeInput", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::PreUpdate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();
	Graph.Update();
	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 2);

	REQUIRE(Graph.Trace.Events.Num() == 6);
	CHECK(Graph.Trace.Events[0] == TEXT("Call"));
	CHECK(Graph.Trace.Events[1] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[2] == TEXT("ChildPost"));
	CHECK(Graph.Trace.Events[3] == TEXT("Call"));
	CHECK(Graph.Trace.Events[4] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[5] == TEXT("ChildPost"));

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.PostUpdateCallsAfterInput", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::PostUpdate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();
	Graph.Update();
	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 2);

	REQUIRE(Graph.Trace.Events.Num() == 6);
	CHECK(Graph.Trace.Events[0] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[1] == TEXT("ChildPost"));
	CHECK(Graph.Trace.Events[2] == TEXT("Call"));
	CHECK(Graph.Trace.Events[3] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[4] == TEXT("ChildPost"));
	CHECK(Graph.Trace.Events[5] == TEXT("Call"));

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.DispatchesTheConfiguredFunction", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	const FAnimNextFunctionReference Reference = MakeTestFunctionReference(TEXT("MyFunction"));

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::OnCreate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(Reference);

	Graph.Build();
	Graph.Update();

	REQUIRE(Graph.Trace.DispatchedFunctions.Num() == 1);
	CHECK(Graph.Trace.DispatchedFunctions[0] == Reference.GetDebugName());

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.NoFunctionMakesNoCall", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::PreUpdate;

	// FunctionCall is left at its default, which is None
	REQUIRE(Graph.Desc.FunctionCall.IsNone());

	Graph.Build();
	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 0);

	// The input still updates: the node stays a pass-through
	REQUIRE(Graph.Trace.Events.Num() == 2);
	CHECK(Graph.Trace.Events[0] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[1] == TEXT("ChildPost"));

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.NoFunctionStillCollapsesOnCreate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::OnCreate;

	// FunctionCall is left at its default, which is None
	REQUIRE(Graph.Desc.FunctionCall.IsNone());

	Graph.Build();

	// Nothing to call, but the call site still decides the shape of the branch
	REQUIRE(Graph.Root.IsValid());
	CHECK(!Graph.Root->IsModifier());

	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 0);

	REQUIRE(Graph.Trace.Events.Num() == 2);
	CHECK(Graph.Trace.Events[0] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[1] == TEXT("ChildPost"));

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.NoScriptComponentMakesNoCall", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;

	// Deliberately skip AddScriptComponent: the instance has nothing to dispatch through
	Graph.Desc.CallSite = EUAFCallFunctionSite::PreUpdate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();
	Graph.Update();
	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 0);

	// The input still updates
	REQUIRE(Graph.Trace.Events.Num() == 4);
	CHECK(Graph.Trace.Events[0] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[3] == TEXT("ChildPost"));

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.NearestHostScriptComponentWins", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	// Declared before the graph so that both traces outlive the hosts that write to them
	FCallTrace MiddleTrace;
	FCallTrace RootTrace;

	FTestGraph Graph;

	// A referenced graph pushes its own variables owner, which need not host a script component.
	// Here the graph's own instance hosts none, and both hosts above it do.
	FUAFAssetInstance& MiddleHost = Graph.AddHost();
	FUAFAssetInstance& RootHost = Graph.AddHost();
	FTestGraph::AddScriptComponentTo(MiddleHost, MiddleTrace);
	FTestGraph::AddScriptComponentTo(RootHost, RootTrace);

	Graph.Desc.CallSite = EUAFCallFunctionSite::OnCreate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();
	Graph.Update();

	// The search stops at the nearest host, which keeps the dispatch in the closest variable scope
	CHECK_EQUAL(MiddleTrace.DispatchedFunctions.Num(), 1);
	CHECK_EQUAL(RootTrace.DispatchedFunctions.Num(), 0);

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.RootHostScriptComponentDispatches", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	// Declared before the graph so that the trace outlives the host that writes to it
	FCallTrace RootTrace;

	FTestGraph Graph;

	// Neither the graph's own instance nor the middle host hosts a script component
	Graph.AddHost();
	FUAFAssetInstance& RootHost = Graph.AddHost();
	FTestGraph::AddScriptComponentTo(RootHost, RootTrace);

	Graph.Desc.CallSite = EUAFCallFunctionSite::PreUpdate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();
	Graph.Update();
	Graph.Update();

	// The search walks past the middle host and reaches the root of the chain
	CHECK_EQUAL(RootTrace.DispatchedFunctions.Num(), 2);

	// Nothing dispatched through the graph's own instance
	CHECK_EQUAL(Graph.NumCalls(), 0);

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.NoInputStillCalls", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::OnCreate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.BuildWithoutInput();
	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 1);

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.OnCreateFiresAgainForANewInstance", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::OnCreate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();
	Graph.Update();
	Graph.Destroy();

	CHECK_EQUAL(Graph.NumCalls(), 1);

	// Rebuilding the branch from the same desc produces a fresh instance, which calls again
	Graph.Build();
	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 2);

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.OnCreateCollapsesOntoItsInput", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::OnCreate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();

	// The call is spent at creation, so no node survives to wrap the input
	REQUIRE(Graph.Root.IsValid());
	CHECK(!Graph.Root->IsModifier());

	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 1);

	// The input took the node's place and still updates
	REQUIRE(Graph.Trace.Events.Num() == 3);
	CHECK(Graph.Trace.Events[0] == TEXT("Call"));
	CHECK(Graph.Trace.Events[1] == TEXT("ChildPre"));
	CHECK(Graph.Trace.Events[2] == TEXT("ChildPost"));

	Graph.Destroy();
}

TEST_CASE("FUAFCallFunctionNode.DescCreatesTheNode", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::CallFunctionNodeTests;

	FTestGraph Graph;
	Graph.AddScriptComponent();
	Graph.Desc.CallSite = EUAFCallFunctionSite::PreUpdate;
	Graph.Desc.FunctionCall = FUAFFunctionCall(MakeTestFunctionReference(TEXT("TestFunction")));

	Graph.Build();

	// A per-update call site needs something to update, so the branch keeps a live node
	REQUIRE(Graph.Root.IsValid());
	CHECK(Graph.Root->IsModifier());

	Graph.Update();

	CHECK_EQUAL(Graph.NumCalls(), 1);

	Graph.Destroy();
}
