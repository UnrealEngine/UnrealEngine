// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "UAFAnimNodeTests.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"

#include <catch2/catch_test_macros.hpp>

// ---------------------------------------------------------------------------
// FUAFAnimGraphUpdateContext
// ---------------------------------------------------------------------------

TEST_CASE("FUAFAnimGraphUpdateContext.TLS", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;
	float DeltaTime = 0.033f;

	CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), nullptr);

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, DeltaTime);
		CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), &Context);

		{
			FUAFAnimGraphUpdateContext Context2(HostObject, VariablesOwner, GCReferences, DeltaTime);
			CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), &Context2);
		}

		CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), &Context);
	}

	CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), nullptr);
}

TEST_CASE("FUAFAnimGraphUpdateContext.PlayRate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;
	float DeltaTime = 0.033f;

	FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, DeltaTime);

	CHECK_EQUAL(Context.GetPlayRate(), 1.0f);
	CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime);

	{
		Context.PushPlayRate(2.0f);

		CHECK_EQUAL(Context.GetPlayRate(), 1.0f * 2.0f);
		CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime * 1.0f * 2.0f);

		{
			Context.PushPlayRate(0.2f);

			CHECK_EQUAL(Context.GetPlayRate(), 1.0f * 2.0f * 0.2f);
			CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime * 1.0f * 2.0f * 0.2f);

			Context.PopPlayRate();
		}

		CHECK_EQUAL(Context.GetPlayRate(), 1.0f * 2.0f);
		CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime * 1.0f * 2.0f);

		Context.PopPlayRate();
	}

	CHECK_EQUAL(Context.GetPlayRate(), 1.0f);
	CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime);
}

// ---------------------------------------------------------------------------
// UpdateGraph
//
// The helpers below build small synthetic anim graphs out of FTestNode (and
// optionally FTestInterfaceNode) so we can observe traversal order, flag
// propagation, AnimOp queueing, and interface queries through UpdateGraph.
// ---------------------------------------------------------------------------

namespace UE::UAF::UpdateGraphTests
{
	// What was observed at a single PreUpdate/PostUpdate visit
	struct FNodeVisit
	{
		int32 NodeId = 0;
		const TCHAR* Phase = nullptr;	// TEXT("Pre") or TEXT("Post")
		bool bIsBlendingOut = false;
	};

	// Shared trace recorder that all FTestNode instances append into
	struct FNodeTrace
	{
		TArray<FNodeVisit> Visits;
	};

	// A simple test interface used to validate interface queries
	struct ITestNodeInterface
	{
		// Unique interface id for this test interface
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("UAFAnimNodeUpdateTests::ITestNodeInterface"));

		virtual ~ITestNodeInterface() = default;

		// Returns the tag value the test seeded into the implementing node
		virtual int32 GetTag() const = 0;
	};

	// A minimal FUAFAnimNode subclass that records every Pre/PostUpdate call
	// into a shared trace and owns its own Pre/Post AnimOp instances so that
	// AnimOp ordering can be checked by pointer identity.
	class FTestNode : public FUAFAnimNode
	{
	public:
		FTestNode(FUAFAnimGraphUpdateContext& Context, int32 InNodeId, FNodeTrace& InTrace)
			: FUAFAnimNode(Context)
			, PreOp()
			, PostOp()
			, NodeId(InNodeId)
			, Trace(&InTrace)
		{
			InitializeAs<FTestNode>(Context);

			// All test nodes default to producing both a Pre and a Post AnimOp.
			// This also satisfies the "leaf nodes must have a PostAnimOp" invariant.
			SetPreAnimOp(&PreOp);
			SetPostAnimOp(&PostOp);
		}

		// Test-only accessor: exposes the protected AddChild so tests can build graphs
		void TestAddChild(const FUAFAnimNodePtr& Child)
		{
			AddChild(Child);

			// Our PostOp consumes every children we have
			PostOp = Tests::FUAFDummyPostAnimOp(GetNumChildren());
		}

		// Test-only accessor: seed blending-out on this nodes
		void TestSetBlendingOut(bool bValue)
		{
			SetIsBlendingOut(bValue);
		}

		// Test-only accessor: clears the PreAnimOp before this node updates
		void TestClearPreAnimOp()
		{
			SetPreAnimOp(nullptr);
		}

		// Addressable AnimOp storage owned by the node so tests can compare by pointer
		Tests::FUAFDummyPreAnimOp PreOp;
		Tests::FUAFDummyPostAnimOp PostOp;

		int32 NodeId = 0;
		FNodeTrace* Trace = nullptr;

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Trace->Visits.Add({ NodeId, TEXT("Pre"), IsBlendingOut() });
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Trace->Visits.Add({ NodeId, TEXT("Post"), IsBlendingOut() });
		}
	};

	// A test node that implements ITestNodeInterface by overriding GetInterface.
	// Used to validate the interface-query plumbing on the base type.
	class FTestInterfaceNode : public FUAFAnimNode, public ITestNodeInterface
	{
	public:
		FTestInterfaceNode(FUAFAnimGraphUpdateContext& Context, int32 InTag)
			: FUAFAnimNode(Context)
			, PostOp()
			, Tag(InTag)
		{
			InitializeAs<FTestInterfaceNode>(Context);
			// Leaf nodes must have a PostAnimOp
			SetPostAnimOp(&PostOp);
		}

		virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override
		{
			if (Id == ITestNodeInterface::InterfaceId)
			{
				return static_cast<ITestNodeInterface*>(this);
			}
			return FUAFAnimNode::GetInterface(Id, VisitorStack);
		}

		virtual int32 GetTag() const override
		{
			return Tag;
		}

		Tests::FUAFDummyPostAnimOp PostOp;
		int32 Tag = 0;
	};
}

TEST_CASE("UpdateGraph.PreAndPostUpdateOrder", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	FNodeTrace Trace;
	FUAFAnimNodePtr Root;

	// Construct our graph
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		// Build tree:  Root [ A [ A1, A2 ], B ]
		Root = MakeAnimNode<FTestNode>(Context, 0, Trace);
		FUAFAnimNodePtr A = MakeAnimNode<FTestNode>(Context, 1, Trace);
		FUAFAnimNodePtr A1 = MakeAnimNode<FTestNode>(Context, 2, Trace);
		FUAFAnimNodePtr A2 = MakeAnimNode<FTestNode>(Context, 3, Trace);
		FUAFAnimNodePtr B = MakeAnimNode<FTestNode>(Context, 4, Trace);

		static_cast<FTestNode*>(A.GetReference())->TestAddChild(A1);
		static_cast<FTestNode*>(A.GetReference())->TestAddChild(A2);
		static_cast<FTestNode*>(Root.GetReference())->TestAddChild(A);
		static_cast<FTestNode*>(Root.GetReference())->TestAddChild(B);
	}

	// Update
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Root);
	}

	REQUIRE(Trace.Visits.Num() == 10);

	// Expected DFS in addition order: Pre(Root), Pre(A), Pre(A1), Post(A1),
	// Pre(A2), Post(A2), Post(A), Pre(B), Post(B), Post(Root)
	const int32 ExpectedIds[10]     = { 0, 1, 2, 2, 3, 3, 1, 4, 4, 0 };
	const TCHAR* ExpectedPhases[10] = {
		TEXT("Pre"), TEXT("Pre"), TEXT("Pre"), TEXT("Post"), TEXT("Pre"),
		TEXT("Post"), TEXT("Post"), TEXT("Pre"), TEXT("Post"), TEXT("Post")
	};
	for (int32 VisitIndex = 0; VisitIndex < 10; ++VisitIndex)
	{
		CHECK_EQUAL(Trace.Visits[VisitIndex].NodeId, ExpectedIds[VisitIndex]);
		CHECK_EQUAL(FCString::Strcmp(Trace.Visits[VisitIndex].Phase, ExpectedPhases[VisitIndex]), 0);
	}

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		Root = nullptr;
	}
}

TEST_CASE("UpdateGraph.IsBlendingOutPropagation", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	// Case 1: Root sets blending-out, expect every descendant to observe true
	{
		FNodeTrace Trace;
		FUAFAnimNodePtr Root;

		// Construct our graph
		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

			Root = MakeAnimNode<FTestNode>(Context, 0, Trace);
			FUAFAnimNodePtr Mid = MakeAnimNode<FTestNode>(Context, 1, Trace);
			FUAFAnimNodePtr Leaf = MakeAnimNode<FTestNode>(Context, 2, Trace);
			static_cast<FTestNode*>(Mid.GetReference())->TestAddChild(Leaf);
			static_cast<FTestNode*>(Root.GetReference())->TestAddChild(Mid);
		}

		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
			static_cast<FTestNode*>(Root.GetReference())->TestSetBlendingOut(true);

			UpdateGraph(Context, *Root);
		}

		REQUIRE(Trace.Visits.Num() == 6);
		for (const FNodeVisit& Visit : Trace.Visits)
		{
			CHECK_EQUAL(Visit.bIsBlendingOut, true);
		}

		// Graph destruction
		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
			Root = nullptr;
		}
	}

	// Case 2: Root not blending out, expect every descendant to observe false
	{
		FNodeTrace Trace;
		FUAFAnimNodePtr Root;

		// Construct our graph
		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

			Root = MakeAnimNode<FTestNode>(Context, 0, Trace);
			FUAFAnimNodePtr A = MakeAnimNode<FTestNode>(Context, 1, Trace);
			FUAFAnimNodePtr A1 = MakeAnimNode<FTestNode>(Context, 2, Trace);
			FUAFAnimNodePtr B = MakeAnimNode<FTestNode>(Context, 3, Trace);
			static_cast<FTestNode*>(A.GetReference())->TestAddChild(A1);
			static_cast<FTestNode*>(Root.GetReference())->TestAddChild(A);
			static_cast<FTestNode*>(Root.GetReference())->TestAddChild(B);
		}

		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
			UpdateGraph(Context, *Root);
		}

		REQUIRE(Trace.Visits.Num() == 8);
		for (const FNodeVisit& Visit : Trace.Visits)
		{
			CHECK_EQUAL(Visit.bIsBlendingOut, false);
		}

		// Graph destruction
		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
			Root = nullptr;
		}
	}
}

TEST_CASE("UpdateGraph.AnimOpOrder", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	FNodeTrace Trace;
	FUAFAnimNodePtr Root;

	FTestNode* RootRaw = nullptr;
	FTestNode* ARaw = nullptr;
	FTestNode* A1Raw = nullptr;
	FTestNode* A2Raw = nullptr;
	FTestNode* BRaw = nullptr;

	// Construct our graph
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		// Build tree:  Root [ A [ A1, A2 ], B ]
		Root = MakeAnimNode<FTestNode>(Context, 0, Trace);
		FUAFAnimNodePtr A = MakeAnimNode<FTestNode>(Context, 1, Trace);
		FUAFAnimNodePtr A1 = MakeAnimNode<FTestNode>(Context, 2, Trace);
		FUAFAnimNodePtr A2 = MakeAnimNode<FTestNode>(Context, 3, Trace);
		FUAFAnimNodePtr B = MakeAnimNode<FTestNode>(Context, 4, Trace);

		RootRaw = static_cast<FTestNode*>(Root.GetReference());
		ARaw = static_cast<FTestNode*>(A.GetReference());
		A1Raw = static_cast<FTestNode*>(A1.GetReference());
		A2Raw = static_cast<FTestNode*>(A2.GetReference());
		BRaw = static_cast<FTestNode*>(B.GetReference());

		ARaw->TestAddChild(A1);
		ARaw->TestAddChild(A2);
		RootRaw->TestAddChild(A);
		RootRaw->TestAddChild(B);
	}

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		// Drop a few PreAnimOps to exercise the "no PreAnimOp" path (line 276)
		A1Raw->TestClearPreAnimOp();
		BRaw->TestClearPreAnimOp();

		const TArray<FUAFAnimOp*> AnimOps = UpdateGraph(Context, *Root);

		// Expected ordering:
		//   Pre(Root), Pre(A),               (no Pre(A1)), Post(A1),
		//   Pre(A2), Post(A2), Post(A),
		//   (no Pre(B)), Post(B), Post(Root)
		const TArray<FUAFAnimOp*> Expected = {
			&RootRaw->PreOp,
			&ARaw->PreOp,
			&A1Raw->PostOp,
			&A2Raw->PreOp,
			&A2Raw->PostOp,
			&ARaw->PostOp,
			&BRaw->PostOp,
			&RootRaw->PostOp,
		};

		REQUIRE(AnimOps.Num() == Expected.Num());
		for (int32 OpIndex = 0; OpIndex < Expected.Num(); ++OpIndex)
		{
			CHECK_EQUAL(AnimOps[OpIndex], Expected[OpIndex]);
		}
	}

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		Root = nullptr;
	}
}

TEST_CASE("UpdateGraph.InterfaceQuery", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	FNodeTrace Trace;
	FUAFAnimNodePtr Root;
	FUAFAnimNodePtr PlainChild;
	FUAFAnimNodePtr InterfaceImpl;

	// Construct our graph
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		// Build:  Root [ PlainChild, InterfaceImpl ]
		Root = MakeAnimNode<FTestNode>(Context, 0, Trace);
		PlainChild = MakeAnimNode<FTestNode>(Context, 1, Trace);
		InterfaceImpl = MakeAnimNode<FTestInterfaceNode>(Context, /*Tag=*/42);

		static_cast<FTestNode*>(Root.GetReference())->TestAddChild(PlainChild);
		static_cast<FTestNode*>(Root.GetReference())->TestAddChild(InterfaceImpl);
	}

	// Direct cast: only the implementing node returns a non-null interface
	ITestNodeInterface* DirectInterface = Cast<ITestNodeInterface>(InterfaceImpl.GetReference());
	REQUIRE(DirectInterface != nullptr);
	CHECK_EQUAL(DirectInterface->GetTag(), 42);

	ITestNodeInterface* PlainInterface = Cast<ITestNodeInterface>(PlainChild.GetReference());
	CHECK_EQUAL(PlainInterface, static_cast<ITestNodeInterface*>(nullptr));

	// Tree-walking search from the root should find the implementing descendant
	ITestNodeInterface* Found = Root->FindInterface<ITestNodeInterface>();
	CHECK_EQUAL(Found, DirectInterface);

	// Ensure the graph still updates cleanly with a node overriding GetInterface
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Root);
		CHECK_EQUAL(Trace.Visits.Num(), 4);	// Root+PlainChild visit twice each; InterfaceImpl does not record
	}

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		InterfaceImpl = nullptr;
		PlainChild = nullptr;
		Root = nullptr;
	}
}

// ---------------------------------------------------------------------------
// FUAFAnimGraphUpdateContext scoped type stack
//
// PushScoped / PopScoped must run while their owning node is
// the active node being PreUpdated / PostUpdated, so all the scoped-types
// behavior is exercised through nodes whose PreUpdate/PostUpdate hooks drive
// the stack. Observation of Find/ForEach results is captured into lambdas the
// test installs on the nodes.
// ---------------------------------------------------------------------------

namespace UE::UAF::UpdateGraphTests
{
	// Primary scoped type used by the tests below
	struct IScopedTestTypeA
	{
		static constexpr FUAFScopedTypeId TypeId = FUAFScopedTypeId::MakeFromString(TEXT("UAFAnimNodeUpdateTests::IScopedTestTypeA"));

		// The tag the node was seeded with so tests can identify which
		// instance was found on the stack
		int32 Tag = 0;
	};

	// Secondary scoped type used to validate that Find/ForEach correctly
	// filter on TypeId rather than just returning the top entry
	struct IScopedTestTypeB
	{
		static constexpr FUAFScopedTypeId TypeId = FUAFScopedTypeId::MakeFromString(TEXT("UAFAnimNodeUpdateTests::IScopedTestTypeB"));

		int32 Tag = 0;
	};

	// A test node that uses IScopedTestTypeA and pushes/pops it
	// as a scoped type during its Pre/PostUpdate. A user-supplied lambda
	// observes the scope state after the push (in PreUpdate) and before the
	// pop (in PostUpdate).
	class FScopedPushNodeA : public FUAFAnimNode
	{
	public:
		FScopedPushNodeA(FUAFAnimGraphUpdateContext& Context, int32 InTag)
			: FUAFAnimNode(Context)
			, PostOp()
		{
			InitializeAs<FScopedPushNodeA>(Context);
			SetPostAnimOp(&PostOp);

			TypeA.Tag = InTag;
		}

		void TestAddChild(const FUAFAnimNodePtr& Child)
		{
			AddChild(Child);
			PostOp = Tests::FUAFDummyPostAnimOp(GetNumChildren());
		}

		TFunction<void(FUAFAnimGraphUpdateContext&)> PreObserver;
		TFunction<void(FUAFAnimGraphUpdateContext&)> PostObserver;

		Tests::FUAFDummyPostAnimOp PostOp;
		IScopedTestTypeA TypeA;

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Context.PushScoped(&TypeA);

			if (PreObserver)
			{
				PreObserver(Context);
			}
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			if (PostObserver)
			{
				PostObserver(Context);
			}

			Context.PopScoped(&TypeA);
		}
	};

	// Same shape as FScopedPushNodeA but for IScopedTestTypeB so we can
	// stack two different type ids on the same Pre/PostUpdate axis.
	class FScopedPushNodeB : public FUAFAnimNode
	{
	public:
		FScopedPushNodeB(FUAFAnimGraphUpdateContext& Context, int32 InTag)
			: FUAFAnimNode(Context)
			, PostOp()
		{
			InitializeAs<FScopedPushNodeB>(Context);
			SetPostAnimOp(&PostOp);

			TypeB.Tag = InTag;
		}

		void TestAddChild(const FUAFAnimNodePtr& Child)
		{
			AddChild(Child);
			PostOp = Tests::FUAFDummyPostAnimOp(GetNumChildren());
		}

		Tests::FUAFDummyPostAnimOp PostOp;
		IScopedTestTypeB TypeB;

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Context.PushScoped(&TypeB);
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Context.PopScoped(&TypeB);
		}
	};

	// A leaf node that runs a user-supplied lambda during its PreUpdate. This
	// is the test's window into the scope state from somewhere deeper than the
	// pushing node, exercising the "child observes parent's scope" pattern.
	class FObserverNode : public FUAFAnimNode
	{
	public:
		FObserverNode(FUAFAnimGraphUpdateContext& Context)
			: FUAFAnimNode(Context)
			, PostOp()
		{
			InitializeAs<FObserverNode>(Context);
			SetPostAnimOp(&PostOp);
		}

		TFunction<void(FUAFAnimGraphUpdateContext&)> PreObserver;

		Tests::FUAFDummyPostAnimOp PostOp;

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			if (PreObserver)
			{
				PreObserver(Context);
			}
		}
	};
}

TEST_CASE("FUAFAnimGraphUpdateContext.PushAndPopScoped_RoundTrip", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	FUAFAnimNodePtr Root;

	// A single pusher with a plain leaf observer. The pusher runs Push during
	// its PreUpdate and Pop during its PostUpdate. The observer simply confirms
	// the scope is visible from a child by capturing the pointer returned by
	// FindScoped; the actual assertions are made on captured state
	// after UpdateGraph returns so failures show up at the TEST_CASE level.
	IScopedTestTypeA* SeenDuringPusherPreUpdate = nullptr;
	IScopedTestTypeA* SeenDuringPusherPostUpdate = nullptr;
	IScopedTestTypeA* SeenDuringChildPreUpdate = nullptr;
	FScopedPushNodeA* PusherNodeRaw = nullptr;

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		Root = MakeAnimNode<FScopedPushNodeA>(Context, /*Tag=*/7);
		FUAFAnimNodePtr Observer = MakeAnimNode<FObserverNode>(Context);

		PusherNodeRaw = static_cast<FScopedPushNodeA*>(Root.GetReference());
		FObserverNode* ObserverRaw = static_cast<FObserverNode*>(Observer.GetReference());

		PusherNodeRaw->PreObserver = [&SeenDuringPusherPreUpdate](FUAFAnimGraphUpdateContext& Ctx)
		{
			SeenDuringPusherPreUpdate = Ctx.FindScoped<IScopedTestTypeA>();
		};
		PusherNodeRaw->PostObserver = [&SeenDuringPusherPostUpdate](FUAFAnimGraphUpdateContext& Ctx)
		{
			// The scope is still active here (Pop happens after the observer runs)
			SeenDuringPusherPostUpdate = Ctx.FindScoped<IScopedTestTypeA>();
		};
		ObserverRaw->PreObserver = [&SeenDuringChildPreUpdate](FUAFAnimGraphUpdateContext& Ctx)
		{
			SeenDuringChildPreUpdate = Ctx.FindScoped<IScopedTestTypeA>();
		};

		PusherNodeRaw->TestAddChild(Observer);
	}

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Root);
	}

	// The pushed type should be visible both inside the pusher's own
	// Pre/PostUpdate and from the observer node nested beneath it.
	CHECK_EQUAL(SeenDuringPusherPreUpdate, &PusherNodeRaw->TypeA);
	CHECK_EQUAL(SeenDuringPusherPostUpdate, &PusherNodeRaw->TypeA);
	CHECK_EQUAL(SeenDuringChildPreUpdate, &PusherNodeRaw->TypeA);

	// After the traversal completes Push/Pop should have balanced and the
	// stack should hold no entry of this scoped type anymore.
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		CHECK_EQUAL(Context.FindScoped<IScopedTestTypeA>(), static_cast<IScopedTestTypeA*>(nullptr));
	}

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		Root = nullptr;
	}
}

TEST_CASE("FUAFAnimGraphUpdateContext.FindScoped_ReturnsTopMostOfMatchingType", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	// Outer pushes Tag=1, Inner pushes Tag=2 (same interface). From the leaf
	// observer beneath Inner we expect to see Inner (the most recent push).
	// After Inner pops on the way back up, the outer observer (Outer's
	// PostObserver) should see Outer again, proving the previous entry was
	// restored rather than lost.
	FUAFAnimNodePtr Root;
	IScopedTestTypeA* SeenFromLeaf = nullptr;
	IScopedTestTypeA* SeenFromOuterPost = nullptr;
	FScopedPushNodeA* OuterRaw = nullptr;
	FScopedPushNodeA* InnerRaw = nullptr;

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		Root = MakeAnimNode<FScopedPushNodeA>(Context, /*Tag=*/1);
		FUAFAnimNodePtr Inner = MakeAnimNode<FScopedPushNodeA>(Context, /*Tag=*/2);
		FUAFAnimNodePtr Leaf = MakeAnimNode<FObserverNode>(Context);

		OuterRaw = static_cast<FScopedPushNodeA*>(Root.GetReference());
		InnerRaw = static_cast<FScopedPushNodeA*>(Inner.GetReference());
		FObserverNode* LeafRaw = static_cast<FObserverNode*>(Leaf.GetReference());

		LeafRaw->PreObserver = [&SeenFromLeaf](FUAFAnimGraphUpdateContext& Ctx)
		{
			SeenFromLeaf = Ctx.FindScoped<IScopedTestTypeA>();
		};
		OuterRaw->PostObserver = [&SeenFromOuterPost](FUAFAnimGraphUpdateContext& Ctx)
		{
			SeenFromOuterPost = Ctx.FindScoped<IScopedTestTypeA>();
		};

		InnerRaw->TestAddChild(Leaf);
		OuterRaw->TestAddChild(Inner);
	}

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Root);
	}

	CHECK_EQUAL(SeenFromLeaf, &InnerRaw->TypeA);
	CHECK_EQUAL(SeenFromOuterPost, &OuterRaw->TypeA);

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		Root = nullptr;
	}
}

TEST_CASE("FUAFAnimGraphUpdateContext.FindScoped_SkipsNonMatchingTypeIds", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	// Outer pushes IScopedTestTypeA, Inner pushes IScopedTestTypeB.
	// A Find from the leaf for InterfaceA must walk past the top entry
	// (InterfaceB) and return Outer's pointer. A Find for InterfaceB must
	// return Inner. A Find for an interface that was never pushed must
	// return nullptr.
	FUAFAnimNodePtr Root;
	IScopedTestTypeA* SeenA = nullptr;
	IScopedTestTypeB* SeenB = nullptr;
	IScopedTestTypeA* SeenAWhenNonePresent = nullptr;
	FScopedPushNodeA* OuterRaw = nullptr;
	FScopedPushNodeB* InnerRaw = nullptr;

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		// Before anything is pushed Find should return nullptr (sentinel-only stack)
		SeenAWhenNonePresent = Context.FindScoped<IScopedTestTypeA>();

		Root = MakeAnimNode<FScopedPushNodeA>(Context, /*Tag=*/10);
		FUAFAnimNodePtr Inner = MakeAnimNode<FScopedPushNodeB>(Context, /*Tag=*/20);
		FUAFAnimNodePtr Leaf = MakeAnimNode<FObserverNode>(Context);

		OuterRaw = static_cast<FScopedPushNodeA*>(Root.GetReference());
		InnerRaw = static_cast<FScopedPushNodeB*>(Inner.GetReference());
		FObserverNode* LeafRaw = static_cast<FObserverNode*>(Leaf.GetReference());

		LeafRaw->PreObserver = [&SeenA, &SeenB](FUAFAnimGraphUpdateContext& Ctx)
		{
			SeenA = Ctx.FindScoped<IScopedTestTypeA>();
			SeenB = Ctx.FindScoped<IScopedTestTypeB>();
		};

		InnerRaw->TestAddChild(Leaf);
		OuterRaw->TestAddChild(Inner);
	}

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Root);
	}

	CHECK_EQUAL(SeenAWhenNonePresent, nullptr);
	CHECK_EQUAL(SeenA, &OuterRaw->TypeA);
	CHECK_EQUAL(SeenB, &InnerRaw->TypeB);

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		Root = nullptr;
	}
}

TEST_CASE("FUAFAnimGraphUpdateContext.ForEachScoped_VisitsAllMatchingFromTopDown", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	// Build Outer (Tag=1) -> Inner (Tag=2) -> Leaf. From the leaf, ForEach
	// over IScopedTestTypeA must visit Inner first (top of stack) then
	// Outer, in that order. Returning Continue from every callback should
	// result in both being visited exactly once.
	FUAFAnimNodePtr Root;
	TArray<int32> VisitedTagsContinue;
	TArray<int32> VisitedTagsStop;
	int32 VisitedCountNoMatches = 0;

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		// Empty/sentinel stack: ForEach should never call the lambda
		Context.ForEachScoped<IScopedTestTypeA>(
			[&VisitedCountNoMatches](IScopedTestTypeA*) -> EUAFIterationResult
			{
				++VisitedCountNoMatches;
				return EUAFIterationResult::Continue;
			});

		Root = MakeAnimNode<FScopedPushNodeA>(Context, /*Tag=*/1);
		FUAFAnimNodePtr Inner = MakeAnimNode<FScopedPushNodeA>(Context, /*Tag=*/2);
		FUAFAnimNodePtr Leaf = MakeAnimNode<FObserverNode>(Context);

		FScopedPushNodeA* OuterRaw = static_cast<FScopedPushNodeA*>(Root.GetReference());
		FScopedPushNodeA* InnerRaw = static_cast<FScopedPushNodeA*>(Inner.GetReference());
		FObserverNode* LeafRaw = static_cast<FObserverNode*>(Leaf.GetReference());

		LeafRaw->PreObserver = [&VisitedTagsContinue, &VisitedTagsStop](FUAFAnimGraphUpdateContext& Ctx)
		{
			Ctx.ForEachScoped<IScopedTestTypeA>(
				[&VisitedTagsContinue](IScopedTestTypeA* ScopedData) -> EUAFIterationResult
				{
					VisitedTagsContinue.Add(ScopedData->Tag);
					return EUAFIterationResult::Continue;
				});

			Ctx.ForEachScoped<IScopedTestTypeA>(
				[&VisitedTagsStop](IScopedTestTypeA* ScopedData) -> EUAFIterationResult
				{
					VisitedTagsStop.Add(ScopedData->Tag);
					return EUAFIterationResult::Stop;
				});
		};

		InnerRaw->TestAddChild(Leaf);
		OuterRaw->TestAddChild(Inner);
	}

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Root);
	}

	// No matching entries on the stack -> the callback must not run
	CHECK_EQUAL(VisitedCountNoMatches, 0);

	// Continue: every matching entry visited from top (Inner=2) down (Outer=1)
	REQUIRE(VisitedTagsContinue.Num() == 2);
	CHECK_EQUAL(VisitedTagsContinue[0], 2);
	CHECK_EQUAL(VisitedTagsContinue[1], 1);

	// Stop: only the first matching entry is visited
	REQUIRE(VisitedTagsStop.Num() == 1);
	CHECK_EQUAL(VisitedTagsStop[0], 2);

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		Root = nullptr;
	}
}
