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
