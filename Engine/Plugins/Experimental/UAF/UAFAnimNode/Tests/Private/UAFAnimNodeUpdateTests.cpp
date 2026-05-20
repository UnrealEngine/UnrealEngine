// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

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
		bool bIsNewlyRelevant = false;
	};

	// Shared trace recorder that all FTestNode instances append into
	struct FNodeTrace
	{
		TArray<FNodeVisit> Visits;
	};

	// A simple test interface used to validate interface queries
	struct FTestInterface
	{
		// Unique interface id for this test interface
		static constexpr FUAFAnimNodeInterfaceId InterfaceId =
			FUAFAnimNodeInterfaceId::MakeFromString(TEXT("UAFAnimNodeUpdateTests::FTestInterface"));

		virtual ~FTestInterface() = default;

		// Returns the tag value the test seeded into the implementing node
		virtual int32 GetTag() const = 0;
	};

	// A minimal FUAFAnimNode subclass that records every Pre/PostUpdate call
	// into a shared trace and owns its own Pre/Post AnimOp instances so that
	// AnimOp ordering can be checked by pointer identity.
	class FTestNode : public FUAFAnimNode
	{
	public:
		FTestNode(FUAFAnimGraphUpdateContext& UpdateContext, int32 InNodeId, FNodeTrace& InTrace)
			: FUAFAnimNode(UpdateContext)
			, PreOp(ForceInit)
			, PostOp(ForceInit)
			, NodeId(InNodeId)
			, Trace(&InTrace)
		{
			InitializeAs<FTestNode>(UpdateContext);

			// All test nodes default to producing both a Pre and a Post AnimOp.
			// This also satisfies the "leaf nodes must have a PostAnimOp" invariant.
			SetPreAnimOp(&PreOp);
			SetPostAnimOp(&PostOp);
		}

		// Test-only accessor: exposes the protected AddChild so tests can build graphs
		void TestAddChild(const FUAFAnimNodePtr& Child)
		{
			AddChild(Child);
		}

		// Test-only accessor: clears the PreAnimOp before this node updates
		void TestClearPreAnimOp()
		{
			SetPreAnimOp(nullptr);
		}

		// Addressable AnimOp storage owned by the node so tests can compare by pointer
		FUAFAnimOp PreOp;
		FUAFAnimOp PostOp;

		int32 NodeId = 0;
		FNodeTrace* Trace = nullptr;

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override
		{
			Trace->Visits.Add({ NodeId, TEXT("Pre"), IsBlendingOut(), IsNewlyRelevant() });
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& GraphContext) override
		{
			Trace->Visits.Add({ NodeId, TEXT("Post"), IsBlendingOut(), IsNewlyRelevant() });
		}
	};

	// A test node that implements FTestInterface by overriding GetInterface.
	// Used to validate the interface-query plumbing on the base type.
	class FTestInterfaceNode : public FUAFAnimNode, public FTestInterface
	{
	public:
		FTestInterfaceNode(FUAFAnimGraphUpdateContext& UpdateContext, int32 InTag)
			: FUAFAnimNode(UpdateContext)
			, PostOp(ForceInit)
			, Tag(InTag)
		{
			InitializeAs<FTestInterfaceNode>(UpdateContext);
			// Leaf nodes must have a PostAnimOp
			SetPostAnimOp(&PostOp);
		}

		virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override
		{
			if (Id == FTestInterface::InterfaceId)
			{
				return static_cast<FTestInterface*>(this);
			}
			return FUAFAnimNode::GetInterface(Id, VisitorStack);
		}

		virtual int32 GetTag() const override
		{
			return Tag;
		}

		FUAFAnimOp PostOp;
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

			Root->SetIsBlendingOut(true);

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

TEST_CASE("UpdateGraph.IsNewlyRelevant.DefaultClear", "[UAF][UAFAnimNode][unit][MustPass]")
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

		Root = MakeAnimNode<FTestNode>(Context, 0, Trace);
		FUAFAnimNodePtr Mid = MakeAnimNode<FTestNode>(Context, 1, Trace);
		FUAFAnimNodePtr Leaf = MakeAnimNode<FTestNode>(Context, 2, Trace);
		static_cast<FTestNode*>(Mid.GetReference())->TestAddChild(Leaf);
		static_cast<FTestNode*>(Root.GetReference())->TestAddChild(Mid);
	}

	// First update: every node defaults to newly relevant
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Root);
	}

	REQUIRE(Trace.Visits.Num() == 6);
	for (const FNodeVisit& Visit : Trace.Visits)
	{
		CHECK_EQUAL(Visit.bIsNewlyRelevant, true);
	}

	Trace.Visits.Reset();

	// Second update: UpdateGraph cleared the flag at the end of the first pass
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Root);
	}

	REQUIRE(Trace.Visits.Num() == 6);
	for (const FNodeVisit& Visit : Trace.Visits)
	{
		CHECK_EQUAL(Visit.bIsNewlyRelevant, false);
	}

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		Root = nullptr;
	}
}

TEST_CASE("UpdateGraph.IsNewlyRelevant.ManualPropagationViaHint", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::UpdateGraphTests;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;

	FNodeTrace Trace;
	FUAFAnimNodePtr Parent;

	// Construct our graph
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		Parent = MakeAnimNode<FTestNode>(Context, 0, Trace);
		FUAFAnimNodePtr Child = MakeAnimNode<FTestNode>(Context, 1, Trace);
		static_cast<FTestNode*>(Parent.GetReference())->TestAddChild(Child);
	}

	// First update clears both flags after PostUpdate
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Parent);
	}

	// After first update, every node saw it was newly relevant
	REQUIRE(Trace.Visits.Num() == 4);
	for (const FNodeVisit& Visit : Trace.Visits)
	{
		CHECK_EQUAL(Visit.bIsNewlyRelevant, true);
	}
	Trace.Visits.Reset();

	// Update again
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
		UpdateGraph(Context, *Parent);
	}

	// After second update, every node is no longer newly relevant
	REQUIRE(Trace.Visits.Num() == 4);
	for (const FNodeVisit& Visit : Trace.Visits)
	{
		CHECK_EQUAL(Visit.bIsNewlyRelevant, false);
	}
	Trace.Visits.Reset();

	// Simulate a manual re-activation: only the parent is hinted newly relevant.
	// The parent's PreUpdate should propagate the hint to the child before the
	// child is visited, so the child should observe IsNewlyRelevant() == true.
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);

		Parent->HintNewlyRelevant(true);

		UpdateGraph(Context, *Parent);
	}

	REQUIRE(Trace.Visits.Num() == 4);
	for (const FNodeVisit& Visit : Trace.Visits)
	{
		CHECK_EQUAL(Visit.bIsNewlyRelevant, true);
	}

	// Graph destruction
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		Parent = nullptr;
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
	FTestInterface* DirectInterface = Cast<FTestInterface>(InterfaceImpl.GetReference());
	REQUIRE(DirectInterface != nullptr);
	CHECK_EQUAL(DirectInterface->GetTag(), 42);

	FTestInterface* PlainInterface = Cast<FTestInterface>(PlainChild.GetReference());
	CHECK_EQUAL(PlainInterface, static_cast<FTestInterface*>(nullptr));

	// Tree-walking search from the root should find the implementing descendant
	FTestInterface* Found = Root->FindInterface<FTestInterface>();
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
