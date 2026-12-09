// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "TestHarness.h"
#include "Tests/EnsureScope.h"

#include "UAFAnimNodeTests.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeCluster.h"
#include "UAF/AnimNodeCore/UAFAnimNodeConfig.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFScopedTypeId.h"
#include "UAF/AnimNodes/UAFSimpleTransitionNode.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAFAssetInstance.h"

#include <string>

#include <catch2/catch_test_macros.hpp>
#include <catch2/benchmark/catch_benchmark.hpp>

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS

// ---------------------------------------------------------------------------
// Tests of the anim node cluster traversal.
//
// The differential tests build one tree twice with the same builder. One copy updates with UpdateGraph, the other
// with UpdateGraphWithClusters, for several frames, with the same changes. After each frame the tests compare, entry
// by entry:
// - the visits: node, phase, total weight, play rate, delta time, blending out, the scoped entry, the variables
//   owner, the number of AnimOps already appended (only for Always nodes), and whether the active node is the node;
// - the AnimOp lists: the node and the side (pre or post) of each AnimOp, its type, and CompareScriptStruct.
// Each differential test runs in every cluster configuration: with and without the frame skip and the prefetch.
//
// The formation tests check the shape of the clusters: their members, their steps and their lifetime.
// ---------------------------------------------------------------------------

namespace UE::UAF::ClusterTests
{
	struct FScopedTag
	{
		static constexpr FUAFScopedTypeId TypeId = FUAFScopedTypeId::MakeFromString(TEXT("UAFAnimNodeClusterTests::FScopedTag"));

		int32 Tag = 0;
	};

	struct FVisit
	{
		int32 NodeId = 0;
		bool bPost = false;
		float TotalWeight = 0.0f;
		float PlayRate = 0.0f;
		float DeltaTime = 0.0f;
		bool bIsBlendingOut = false;
		bool bActiveNodeIsSelf = false;
		int32 ScopedTag = INDEX_NONE;
		const FUAFAssetInstance* VariablesOwner = nullptr;
		int32 NumAnimOps = 0;

		bool operator==(const FVisit& Other) const
		{
			return NodeId == Other.NodeId && bPost == Other.bPost && TotalWeight == Other.TotalWeight && PlayRate == Other.PlayRate
				&& DeltaTime == Other.DeltaTime && bIsBlendingOut == Other.bIsBlendingOut && bActiveNodeIsSelf == Other.bActiveNodeIsSelf
				&& ScopedTag == Other.ScopedTag && VariablesOwner == Other.VariablesOwner && NumAnimOps == Other.NumAnimOps;
		}

		FString ToString() const
		{
			return FString::Printf(TEXT("%d %s w=%g rate=%g dt=%g out=%d active=%d scoped=%d owner=%p ops=%d"), NodeId, bPost ? TEXT("Post") : TEXT("Pre"),
				TotalWeight, PlayRate, DeltaTime, bIsBlendingOut ? 1 : 0, bActiveNodeIsSelf ? 1 : 0, ScopedTag, VariablesOwner, NumAnimOps);
		}
	};

	struct FTrace
	{
		TArray<FVisit> Visits;
	};

	// What a test node pushes on the context in its PreUpdate, and pops in its PostUpdate
	struct FNodeConfig
	{
		// 0 means no push
		float PlayRate = 0.0f;

		// Pushes the blending out flag if set
		TOptional<bool> BlendingOut;

		// Pushes a scoped entry with this tag if not INDEX_NONE
		int32 ScopedTag = INDEX_NONE;

		// Pushes an absolute weight if set
		TOptional<float> AbsoluteWeight;

		// Pushes this variables owner if not null
		FUAFAssetInstance* VariablesOwner = nullptr;

		// Whether the node has a PreAnimOp
		bool bHasPreAnimOp = true;

		// Whether the node is Always (never in a cluster). It also reads GetNumAnimOps, like a modifier.
		bool bAlways = false;

		// The blend weight of each child. A child without an entry has the weight 1 / NumChildren.
		TArray<float> ChildWeights;
	};

	// The common part of the test nodes. It overrides neither PreUpdate nor PostUpdate.
	class FClusterTestNodeBase : public FUAFAnimNode
	{
	public:
		FClusterTestNodeBase(FUAFAnimGraphUpdateContext& Context, int32 InNodeId, FTrace& InTrace, const FNodeConfig& InConfig)
			: FUAFAnimNode(Context)
			, PreOp()
			, PostOp()
			, NodeId(InNodeId)
			, Trace(&InTrace)
			, Config(InConfig)
		{
		}

		void TestAddChild(const FUAFAnimNodePtr& Child)
		{
			AddChild(Child);
			PostOp = Tests::FUAFDummyPostAnimOp(GetNumChildren());
		}

		void TestRemoveChild(const FUAFAnimNodePtr& Child)
		{
			RemoveChild(Child);
			PostOp = Tests::FUAFDummyPostAnimOp(GetNumChildren());
		}

		void TestReplaceChildren(TConstArrayView<FUAFAnimNodePtr> NewChildren)
		{
			ReplaceChildren(NewChildren);
			PostOp = Tests::FUAFDummyPostAnimOp(GetNumChildren());
		}

		void TestSetChildAt(int32 ChildIndex, const FUAFAnimNodePtr& Child)
		{
			SetChildAt(ChildIndex, Child);
			RefreshPostOp();
		}

		// Adds a child and keeps the PostAnimOp until the next PreUpdate, for a change after the children updated in
		// this frame: the AnimOps of this frame consume what this frame produced. A node can add a child at any time.
		void TestAddChildDeferred(const FUAFAnimNodePtr& Child)
		{
			AddChild(Child);
			bRefreshPostOp = true;
		}

		// Makes the PostAnimOp consume one input for each child that is not null
		void RefreshPostOp()
		{
			int32 NumValidChildren = 0;
			for (const FUAFAnimNodePtr& Entry : GetChildren())
			{
				NumValidChildren += Entry.IsValid() ? 1 : 0;
			}
			PostOp = Tests::FUAFDummyPostAnimOp(static_cast<uint8>(NumValidChildren));
		}

		void TestSetPreAnimOp(FUAFAnimOp* AnimOp)
		{
			SetPreAnimOp(AnimOp);
		}

		void TestSetPostAnimOp(FUAFAnimOp* AnimOp)
		{
			SetPostAnimOp(AnimOp);
		}

		virtual float GetChildBlendWeight(int32 ChildIndex) const override
		{
			if (Config.ChildWeights.IsValidIndex(ChildIndex))
			{
				return Config.ChildWeights[ChildIndex];
			}
			return GetNumChildren() > 0 ? 1.0f / float(GetNumChildren()) : 1.0f;
		}

		Tests::FUAFDummyPreAnimOp PreOp;
		Tests::FUAFDummyPostAnimOp PostOp;

		// A second post AnimOp, to swap with PostOp
		Tests::FUAFDummyPostAnimOp AltPostOp;

		int32 NodeId = 0;
		FTrace* Trace = nullptr;
		FNodeConfig Config;
		FScopedTag ScopedTag;

		// Set by the deferred child changes, the next PreUpdate refreshes the PostAnimOp
		bool bRefreshPostOp = false;

		// Called at the start of PreUpdate and at the end of PostUpdate, for changes during the traversal. Only the
		// node types that override PreUpdate or PostUpdate call them.
		TFunction<void(FClusterTestNodeBase&, FUAFAnimGraphUpdateContext&)> OnPreUpdate;
		TFunction<void(FClusterTestNodeBase&, FUAFAnimGraphUpdateContext&)> OnPostUpdate;

	protected:
		void SetupAnimOps()
		{
			if (Config.bAlways)
			{
				SetTopologyChangeRate(EUAFAnimNodeChangeRate::Always);
			}

			if (Config.bHasPreAnimOp)
			{
				SetPreAnimOp(&PreOp);
			}
			SetPostAnimOp(&PostOp);
		}

		void Record(FUAFAnimGraphUpdateContext& Context, bool bPost)
		{
			FVisit Visit;
			Visit.NodeId = NodeId;
			Visit.bPost = bPost;
			Visit.TotalWeight = Context.GetTotalWeight();
			Visit.PlayRate = Context.GetPlayRate();
			Visit.DeltaTime = Context.GetDeltaTime();
			Visit.bIsBlendingOut = Context.IsBlendingOut();
			Visit.bActiveNodeIsSelf = Context.GetCurrentActiveNode() == this;
			const FScopedTag* Scoped = Context.FindScoped<FScopedTag>();
			Visit.ScopedTag = Scoped != nullptr ? Scoped->Tag : INDEX_NONE;
			Visit.VariablesOwner = Context.GetVariablesOwner();
			// Only an Always node reads GetNumAnimOps, as the modifiers do
			Visit.NumAnimOps = Config.bAlways ? Context.GetNumAnimOps() : -1;
			Trace->Visits.Add(Visit);
		}

		void PushContext(FUAFAnimGraphUpdateContext& Context)
		{
			if (Config.AbsoluteWeight.IsSet())
			{
				Context.PushAbsoluteWeight(Config.AbsoluteWeight.GetValue());
			}
			if (Config.PlayRate != 0.0f)
			{
				Context.PushPlayRate(Config.PlayRate);
			}
			if (Config.BlendingOut.IsSet())
			{
				Context.PushIsBlendingOut(Config.BlendingOut.GetValue());
			}
			if (Config.ScopedTag != INDEX_NONE)
			{
				ScopedTag.Tag = Config.ScopedTag;
				Context.PushScoped(&ScopedTag);
			}
			if (Config.VariablesOwner != nullptr)
			{
				Context.PushVariablesOwner(Config.VariablesOwner);
			}
		}

		void PopContext(FUAFAnimGraphUpdateContext& Context)
		{
			if (Config.VariablesOwner != nullptr)
			{
				Context.PopVariablesOwner();
			}
			if (Config.ScopedTag != INDEX_NONE)
			{
				Context.PopScoped(&ScopedTag);
			}
			if (Config.BlendingOut.IsSet())
			{
				Context.PopIsBlendingOut();
			}
			if (Config.PlayRate != 0.0f)
			{
				Context.PopPlayRate();
			}
			if (Config.AbsoluteWeight.IsSet())
			{
				Context.PopWeight();
			}
		}
	};

	// A node that overrides PreUpdate and PostUpdate, both protected. It pushes context values and records its visits.
	class FClusterTestNode : public FClusterTestNodeBase
	{
	public:
		FClusterTestNode(FUAFAnimGraphUpdateContext& Context, int32 InNodeId, FTrace& InTrace, const FNodeConfig& InConfig)
			: FClusterTestNodeBase(Context, InNodeId, InTrace, InConfig)
		{
			InitializeAs<FClusterTestNode>(Context);
			SetupAnimOps();
		}

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			if (bRefreshPostOp)
			{
				RefreshPostOp();
				bRefreshPostOp = false;
			}

			if (OnPreUpdate)
			{
				OnPreUpdate(*this, Context);
			}

			PushContext(Context);
			Record(Context, false);
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Record(Context, true);
			PopContext(Context);

			if (OnPostUpdate)
			{
				OnPostUpdate(*this, Context);
			}
		}
	};

	// A node that inherits the protected overrides of FClusterTestNode and declares none of its own
	class FClusterDerivedTestNode : public FClusterTestNode
	{
	public:
		FClusterDerivedTestNode(FUAFAnimGraphUpdateContext& Context, int32 InNodeId, FTrace& InTrace, const FNodeConfig& InConfig)
			: FClusterTestNode(Context, InNodeId, InTrace, InConfig)
		{
			InitializeAs<FClusterDerivedTestNode>(Context);
		}
	};

	// A node that overrides neither PreUpdate nor PostUpdate
	class FClusterIdleNode : public FClusterTestNodeBase
	{
	public:
		FClusterIdleNode(FUAFAnimGraphUpdateContext& Context, int32 InNodeId, FTrace& InTrace, const FNodeConfig& InConfig)
			: FClusterTestNodeBase(Context, InNodeId, InTrace, InConfig)
		{
			InitializeAs<FClusterIdleNode>(Context);
			SetupAnimOps();
		}
	};

	// A node that overrides PreUpdate only, as a public function
	class FClusterPreOnlyNode : public FClusterTestNodeBase
	{
	public:
		FClusterPreOnlyNode(FUAFAnimGraphUpdateContext& Context, int32 InNodeId, FTrace& InTrace, const FNodeConfig& InConfig)
			: FClusterTestNodeBase(Context, InNodeId, InTrace, InConfig)
		{
			InitializeAs<FClusterPreOnlyNode>(Context);
			SetupAnimOps();
		}

		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			if (OnPreUpdate)
			{
				OnPreUpdate(*this, Context);
			}

			Record(Context, false);
		}
	};

	// A node that overrides PostUpdate only, as a private function
	class FClusterPostOnlyNode : public FClusterTestNodeBase
	{
	public:
		FClusterPostOnlyNode(FUAFAnimGraphUpdateContext& Context, int32 InNodeId, FTrace& InTrace, const FNodeConfig& InConfig)
			: FClusterTestNodeBase(Context, InNodeId, InTrace, InConfig)
		{
			InitializeAs<FClusterPostOnlyNode>(Context);
			SetupAnimOps();
		}

	private:
		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Record(Context, true);

			if (OnPostUpdate)
			{
				OnPostUpdate(*this, Context);
			}
		}
	};

	enum class ENodeKind : uint8
	{
		Test,
		Derived,
		Idle,
		PreOnly,
		PostOnly,
	};

	// One copy of a test tree
	struct FTreeInstance
	{
		FUAFAnimNodeReferenceCollector GCReferences;
		FTrace Trace;
		FUAFAnimNodePtr Root;
		TMap<int32, FClusterTestNodeBase*> Nodes;

		// The ids that each AnimOp of a test node maps to: node id * 4 + 0 (pre), 1 (post), 2 (alternate post)
		TMap<const FUAFAnimOp*, int32> OpIds;

		FClusterTestNodeBase* Make(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr& OutPtr, int32 NodeId, const FNodeConfig& Config = FNodeConfig(), ENodeKind Kind = ENodeKind::Test)
		{
			switch (Kind)
			{
			case ENodeKind::Test:		OutPtr = MakeAnimNode<FClusterTestNode>(Context, NodeId, Trace, Config); break;
			case ENodeKind::Derived:	OutPtr = MakeAnimNode<FClusterDerivedTestNode>(Context, NodeId, Trace, Config); break;
			case ENodeKind::Idle:		OutPtr = MakeAnimNode<FClusterIdleNode>(Context, NodeId, Trace, Config); break;
			case ENodeKind::PreOnly:	OutPtr = MakeAnimNode<FClusterPreOnlyNode>(Context, NodeId, Trace, Config); break;
			case ENodeKind::PostOnly:	OutPtr = MakeAnimNode<FClusterPostOnlyNode>(Context, NodeId, Trace, Config); break;
			}

			FClusterTestNodeBase* Node = static_cast<FClusterTestNodeBase*>(OutPtr.GetReference());
			Nodes.Add(NodeId, Node);
			OpIds.Add(&Node->PreOp, NodeId * 4);
			OpIds.Add(&Node->PostOp, NodeId * 4 + 1);
			OpIds.Add(&Node->AltPostOp, NodeId * 4 + 2);
			return Node;
		}

		FClusterTestNodeBase* Get(int32 NodeId) const
		{
			return Nodes.FindChecked(NodeId);
		}

		// A failed REQUIRE unwinds the test with the tree alive, and a node can only be destroyed inside an update context
		~FTreeInstance()
		{
			if (Root)
			{
				FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
				Root = nullptr;
			}
		}
	};

	using FBuildFunction = TFunction<FUAFAnimNodePtr(FTreeInstance&, FUAFAnimGraphUpdateContext&)>;
	using FFrameFunction = TFunction<void(FTreeInstance&, FUAFAnimGraphUpdateContext&, int32 Frame)>;

	// A description of an AnimOp that does not depend on the tree copy
	struct FOpDesc
	{
		int32 OpId = INDEX_NONE;
		const UScriptStruct* Struct = nullptr;
		const FUAFAnimOp* Op = nullptr;
	};

	static TArray<FOpDesc> DescribeOps(const FTreeInstance& Tree, const TArray<FUAFAnimOp*>& AnimOps)
	{
		TArray<FOpDesc> Result;
		for (const FUAFAnimOp* Op : AnimOps)
		{
			const int32* OpId = Tree.OpIds.Find(Op);
			Result.Add({ OpId != nullptr ? *OpId : INDEX_NONE, Op->GetStruct(), Op });
		}
		return Result;
	}

	// One cluster configuration
	struct FClusterConfig
	{
		bool bSkipIdleFrames = true;
		bool bPrefetch = true;

		const char* ToString() const
		{
			if (bPrefetch)
			{
				return bSkipIdleFrames ? "skip idle frames, prefetch" : "all frames, prefetch";
			}
			return bSkipIdleFrames ? "skip idle frames, no prefetch" : "all frames, no prefetch";
		}
	};

	static const FClusterConfig AllClusterConfigs[] =
	{
		{ true, true },
		{ false, true },
		{ true, false },
	};

	// Sets the cluster CVars for the scope of a test and restores them after
	struct FScopedClusterConfig
	{
		explicit FScopedClusterConfig(const FClusterConfig& Config)
			: bPreviousEnable(bEnableAnimNodeClusters)
			, bPreviousSkipIdleFrames(bSkipIdleAnimNodeClusterFrames)
			, bPreviousPrefetch(bPrefetchAnimNodeClusterMembers)
		{
			bEnableAnimNodeClusters = true;
			bSkipIdleAnimNodeClusterFrames = Config.bSkipIdleFrames;
			bPrefetchAnimNodeClusterMembers = Config.bPrefetch;
		}

		~FScopedClusterConfig()
		{
			bEnableAnimNodeClusters = bPreviousEnable;
			bSkipIdleAnimNodeClusterFrames = bPreviousSkipIdleFrames;
			bPrefetchAnimNodeClusterMembers = bPreviousPrefetch;
		}

		bool bPreviousEnable;
		bool bPreviousSkipIdleFrames;
		bool bPreviousPrefetch;
	};

	// Lets every ensure call site fire again.
	// Goes through the console command because the ResetEnsureState function is not available in every stream that this file is merged to.
	static void ResetEnsureStateForTest()
	{
		IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(TEXT("core.ResetEnsureState"));
		if (IConsoleCommand* ResetCommand = ConsoleObject ? ConsoleObject->AsCommand() : nullptr)
		{
			ResetCommand->Execute(TArray<FString>(), nullptr, *GLog);
		}
	}

	// Counts the ensures in its scope, and fails the test once for each ensure.
	// An ensure fires once for each call site in the process, and the test runner reports the same ensure message once.
	// The counter re-arms the call sites, so that each test and each cluster configuration can fail on its own ensures.
	// Declare it before the trees, so that it also counts the ensures of their destructors.
	struct FScopedEnsureCounter
	{
		FScopedEnsureCounter()
			: EnsureScope([](const FEnsureHandlerArgs& Args)
			{
				UE_LOGF(LogTemp, Error, "Ensure in a cluster test: %s %ls", Args.Expression, Args.Message != nullptr ? Args.Message : TEXT(""));
				return true;
			})
		{
			ResetEnsureStateForTest();
		}

		~FScopedEnsureCounter()
		{
			CheckNoNewEnsures();
		}

		// Fails the test if an ensure fired since the last check.
		// The handler logs the message of each ensure, so the log names the cause of a failure.
		void CheckNoNewEnsures()
		{
			const int32 NumEnsures = EnsureScope.GetCount();
			CHECK(NumEnsures == NumCheckedEnsures);
			NumCheckedEnsures = NumEnsures;
		}

		FEnsureScope EnsureScope;
		int32 NumCheckedEnsures = 0;
	};

	// Updates the clustered copy in place of UpdateGraphWithClusters, see RunDifferentialWithConfig.
	using FUpdateFunction = TFunction<TArray<FUAFAnimOp*>(FTreeInstance&, FUAFAnimGraphUpdateContext&)>;

	// Updates both copies for NumFrames frames, in one cluster configuration, and compares them after each frame.
	// The reference copy updates with UpdateGraph, and the clustered copy with UpdateClustered if set, else with UpdateGraphWithClusters.
	static void RunDifferentialWithConfig(const FClusterConfig& ClusterConfig, const FBuildFunction& Build, int32 NumFrames, const FFrameFunction& BeforeFrame, float DeltaTime,
		const FUpdateFunction& UpdateClustered = FUpdateFunction())
	{
		FScopedClusterConfig ScopedConfig(ClusterConfig);
		INFO("Cluster configuration: " << ClusterConfig.ToString());

		// The traversals check their results with ensures.
		// The counter checks each frame, and checks the build and the teardown when it goes out of scope after the trees.
		FScopedEnsureCounter EnsureCounter;

#if DO_CHECK
		const int32 LiveClustersBefore = FUAFAnimNodeCluster::GetNumLiveClusters();
#endif

		UObject* HostObject = nullptr;
		FTreeInstance Reference;
		FTreeInstance Clustered;

		{
			FUAFAnimGraphUpdateContext Context(HostObject, nullptr, Reference.GCReferences, DeltaTime);
			Reference.Root = Build(Reference, Context);
		}
		{
			FUAFAnimGraphUpdateContext Context(HostObject, nullptr, Clustered.GCReferences, DeltaTime);
			Clustered.Root = Build(Clustered, Context);
		}

		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			Reference.Trace.Visits.Reset();
			Clustered.Trace.Visits.Reset();

			TArray<FOpDesc> ReferenceOps;
			TArray<FOpDesc> ClusteredOps;
			{
				FUAFAnimGraphUpdateContext Context(HostObject, nullptr, Reference.GCReferences, DeltaTime);
				if (BeforeFrame)
				{
					BeforeFrame(Reference, Context, Frame);
				}
				ReferenceOps = DescribeOps(Reference, UpdateGraph(Context, *Reference.Root));
			}
			{
				FUAFAnimGraphUpdateContext Context(HostObject, nullptr, Clustered.GCReferences, DeltaTime);
				if (BeforeFrame)
				{
					BeforeFrame(Clustered, Context, Frame);
				}
				ClusteredOps = DescribeOps(Clustered, UpdateClustered ? UpdateClustered(Clustered, Context) : UpdateGraphWithClusters(Context, *Clustered.Root));
			}

			INFO("Frame " << Frame);
			EnsureCounter.CheckNoNewEnsures();

			CHECK(Reference.Trace.Visits.Num() == Clustered.Trace.Visits.Num());
			const int32 NumVisits = FMath::Min(Reference.Trace.Visits.Num(), Clustered.Trace.Visits.Num());
			for (int32 VisitIndex = 0; VisitIndex < NumVisits; ++VisitIndex)
			{
				if (!(Reference.Trace.Visits[VisitIndex] == Clustered.Trace.Visits[VisitIndex]))
				{
					INFO("Visit " << VisitIndex << ": expected [" << TCHAR_TO_UTF8(*Reference.Trace.Visits[VisitIndex].ToString())
						<< "] got [" << TCHAR_TO_UTF8(*Clustered.Trace.Visits[VisitIndex].ToString()) << "]");
					CHECK(Reference.Trace.Visits[VisitIndex] == Clustered.Trace.Visits[VisitIndex]);
				}
			}

			CHECK(ReferenceOps.Num() == ClusteredOps.Num());
			const int32 NumOps = FMath::Min(ReferenceOps.Num(), ClusteredOps.Num());
			for (int32 OpIndex = 0; OpIndex < NumOps; ++OpIndex)
			{
				if (ReferenceOps[OpIndex].OpId != ClusteredOps[OpIndex].OpId || ReferenceOps[OpIndex].Struct != ClusteredOps[OpIndex].Struct)
				{
					INFO("AnimOp " << OpIndex << ": expected id " << ReferenceOps[OpIndex].OpId << " got id " << ClusteredOps[OpIndex].OpId);
					CHECK(ReferenceOps[OpIndex].OpId == ClusteredOps[OpIndex].OpId);
					CHECK(ReferenceOps[OpIndex].Struct == ClusteredOps[OpIndex].Struct);
				}
				else if (ReferenceOps[OpIndex].Struct != nullptr)
				{
					CHECK(ReferenceOps[OpIndex].Struct->CompareScriptStruct(ReferenceOps[OpIndex].Op, ClusteredOps[OpIndex].Op, PPF_None));
				}
			}
		}

		{
			FUAFAnimGraphUpdateContext Context(HostObject, nullptr, Reference.GCReferences, 0.0f);
			Reference.Root = nullptr;
		}
		{
			FUAFAnimGraphUpdateContext Context(HostObject, nullptr, Clustered.GCReferences, 0.0f);
			Clustered.Root = nullptr;
		}

		// Releasing the tree releases all its clusters
#if DO_CHECK
		CHECK(FUAFAnimNodeCluster::GetNumLiveClusters() == LiveClustersBefore);
#endif
	}

	// Runs the differential test in every cluster configuration
	static void RunDifferential(const FBuildFunction& Build, int32 NumFrames, const FFrameFunction& BeforeFrame = FFrameFunction(), float DeltaTime = 0.033f)
	{
		for (const FClusterConfig& ClusterConfig : AllClusterConfigs)
		{
			RunDifferentialWithConfig(ClusterConfig, Build, NumFrames, BeforeFrame, DeltaTime);
		}
	}

	using FConfigFunction = TFunctionRef<FNodeConfig(int32)>;
	using FKindFunction = TFunctionRef<ENodeKind(int32)>;

	static FNodeConfig DefaultConfig(int32)
	{
		return FNodeConfig();
	}

	static ENodeKind TestKind(int32)
	{
		return ENodeKind::Test;
	}

	// Builds a chain of single-child nodes with ids [FirstId, FirstId + Length), returns its head
	static FUAFAnimNodePtr BuildChain(FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 FirstId, int32 Length, FConfigFunction GetConfig, FKindFunction GetKind = TestKind)
	{
		FUAFAnimNodePtr Head;
		FClusterTestNodeBase* Previous = nullptr;
		for (int32 Index = 0; Index < Length; ++Index)
		{
			FUAFAnimNodePtr Node;
			FClusterTestNodeBase* Raw = Tree.Make(Context, Node, FirstId + Index, GetConfig(FirstId + Index), GetKind(FirstId + Index));
			if (Previous != nullptr)
			{
				Previous->TestAddChild(Node);
			}
			else
			{
				Head = Node;
			}
			Previous = Raw;
		}
		return Head;
	}

	static FNodeConfig WeightedBlendConfig(TArray<float> Weights)
	{
		FNodeConfig Config;
		Config.ChildWeights = MoveTemp(Weights);
		return Config;
	}

	// Builds a full binary tree of blends of the specified depth, leaves are single nodes. Ids start at NextId and
	// follow the preorder. Returns its root.
	static FUAFAnimNodePtr BuildBlendTree(FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32& NextId, int32 Depth)
	{
		FUAFAnimNodePtr Node;
		const int32 NodeId = NextId++;
		if (Depth == 0)
		{
			Tree.Make(Context, Node, NodeId);
			return Node;
		}

		Tree.Make(Context, Node, NodeId, WeightedBlendConfig({ 0.25f + 0.05f * float(Depth), 0.75f - 0.05f * float(Depth) }));
		FUAFAnimNodePtr Left = BuildBlendTree(Tree, Context, NextId, Depth - 1);
		FUAFAnimNodePtr Right = BuildBlendTree(Tree, Context, NextId, Depth - 1);
		Tree.Get(NodeId)->TestAddChild(Left);
		Tree.Get(NodeId)->TestAddChild(Right);
		return Node;
	}

	// Builds chain 0..3, then blend 10 below node 3, with chains 20..22 and 30..32 and the specified weights.
	static FUAFAnimNodePtr BuildChainToBlend(FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, TArray<float> Weights)
	{
		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 4, DefaultConfig);
		FUAFAnimNodePtr Blend;
		Tree.Make(Context, Blend, 10, WeightedBlendConfig(MoveTemp(Weights)));
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 20, 3, DefaultConfig));
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 30, 3, DefaultConfig));
		Tree.Get(3)->TestAddChild(Blend);
		return Root;
	}

	// Returns the number of distinct clusters of the tree, and the ids of their roots in order
	static int32 CountClusters(const FTreeInstance& Tree, TArray<int32>& OutRoots)
	{
		TSet<const FUAFAnimNodeCluster*> Clusters;
		for (const TPair<int32, FClusterTestNodeBase*>& Pair : Tree.Nodes)
		{
			if (const FUAFAnimNodeCluster* Cluster = FUAFAnimNodeCluster::Find(*Pair.Value))
			{
				Clusters.Add(Cluster);
				if (FUAFAnimNodeCluster::GetMemberIndex(*Pair.Value) == 0)
				{
					OutRoots.Add(Pair.Key);
				}
			}
		}
		OutRoots.Sort();
		return Clusters.Num();
	}

	// Checks that the members of each cluster are in depth-first preorder, starting at the root of the cluster
	static void CheckClustersArePreorder(const FTreeInstance& Tree)
	{
		for (const TPair<int32, FClusterTestNodeBase*>& Pair : Tree.Nodes)
		{
			const FUAFAnimNodeCluster* Cluster = FUAFAnimNodeCluster::Find(*Pair.Value);
			if (Cluster == nullptr || FUAFAnimNodeCluster::GetMemberIndex(*Pair.Value) != 0)
			{
				continue;
			}

			CHECK_FALSE(Cluster->IsStale());

			// Walk the subtree of the root in preorder, through members only
			TArray<const FUAFAnimNode*> Preorder;
			TArray<const FUAFAnimNode*> Pending;
			Pending.Add(Pair.Value);
			while (!Pending.IsEmpty())
			{
				const FUAFAnimNode* Node = Pending.Pop();
				Preorder.Add(Node);

				const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = Node->GetChildren();
				for (int32 ChildIndex = Children.Num() - 1; ChildIndex >= 0; --ChildIndex)
				{
					if (Children[ChildIndex] && FUAFAnimNodeCluster::Find(*Children[ChildIndex]) == Cluster)
					{
						Pending.Add(Children[ChildIndex].GetReference());
					}
				}
			}

			REQUIRE(Preorder.Num() == Cluster->GetNumNodes());
			for (int32 MemberIndex = 0; MemberIndex < Preorder.Num(); ++MemberIndex)
			{
				CHECK(Cluster->GetNode(MemberIndex) == Preorder[MemberIndex]);
			}
		}
	}

	// Updates the tree with clusters for the specified number of frames
	static void UpdateWithClusters(FTreeInstance& Tree, int32 NumFrames)
	{
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			Tree.Trace.Visits.Reset();
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
			UpdateGraphWithClusters(Context, *Tree.Root);
		}
	}

	static void ReleaseTree(FTreeInstance& Tree)
	{
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.0f);
		Tree.Root = nullptr;
	}

	// Returns the cluster of the specified node, and fails the test if the node has none
	static const FUAFAnimNodeCluster& RequireCluster(const FTreeInstance& Tree, int32 NodeId)
	{
		const FUAFAnimNodeCluster* Cluster = FUAFAnimNodeCluster::Find(*Tree.Get(NodeId));
		REQUIRE(Cluster != nullptr);
		return *Cluster;
	}
}

// ---------------------------------------------------------------------------
// Differential tests: the cluster traversal gives the same result as UpdateGraph
// ---------------------------------------------------------------------------

TEST_CASE("UpdateGraphWithClusters.LongChain", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A chain longer than two clusters, with some nodes without a PreAnimOp
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		return BuildChain(Tree, Context, 0, 2 * FUAFAnimNodeCluster::MAX_NODES + 3, [](int32 Id)
		{
			FNodeConfig Config;
			Config.bHasPreAnimOp = (Id % 3) != 0;
			return Config;
		});
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.TwoWayBlend", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Root -> Chain -> Blend [ ChainA, ChainB ]
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 3, DefaultConfig);
		FUAFAnimNodePtr Blend;
		Tree.Make(Context, Blend, 10, WeightedBlendConfig({ 0.25f, 0.75f }));
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 20, 4, DefaultConfig));
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 30, 2, DefaultConfig));
		Tree.Get(2)->TestAddChild(Blend);
		return Root;
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.BlendSpace", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A blend of three samples, each a short chain, under a blend of two
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr Root;
		Tree.Make(Context, Root, 0, WeightedBlendConfig({ 0.6f, 0.4f }));
		FUAFAnimNodePtr Space;
		Tree.Make(Context, Space, 1, WeightedBlendConfig({ 0.2f, 0.3f, 0.5f }));
		for (int32 Sample = 0; Sample < 3; ++Sample)
		{
			Tree.Get(1)->TestAddChild(BuildChain(Tree, Context, 10 + 10 * Sample, 2, DefaultConfig));
		}
		Tree.Get(0)->TestAddChild(Space);
		Tree.Get(0)->TestAddChild(BuildChain(Tree, Context, 50, 3, DefaultConfig));
		return Root;
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.BlendTree", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A full binary tree of blends, 63 nodes: clusters span blends and fill up
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		int32 NextId = 0;
		return BuildBlendTree(Tree, Context, NextId, 5);
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.WideBlend", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A blend with more children than a cluster lists one by one, under a chain. The children of the wide blend are
	// visited with a Children step.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 2, DefaultConfig);
		FUAFAnimNodePtr Wide;
		TArray<float> Weights;
		for (int32 ChildIndex = 0; ChildIndex < 21; ++ChildIndex)
		{
			Weights.Add(float(ChildIndex + 1) / 231.0f);
		}
		Tree.Make(Context, Wide, 10, WeightedBlendConfig(Weights));
		for (int32 ChildIndex = 0; ChildIndex < 20; ++ChildIndex)
		{
			Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 100 + 10 * ChildIndex, 1 + (ChildIndex % 3), DefaultConfig));
		}
		Tree.Get(1)->TestAddChild(Wide);
		return Root;
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.TransitionBetweenBlends", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Root -> Transition [ Blend [ A, B ] -> source, Chain -> target ], as a blend by bool in a transition
	// The transition completes during the test and drops its source
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 2, DefaultConfig);
		FUAFAnimNodePtr Source;
		Tree.Make(Context, Source, 10, WeightedBlendConfig({ 1.0f, 0.0f }));
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 20, 2, DefaultConfig));
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 30, 2, DefaultConfig));
		FUAFAnimNodePtr Target = BuildChain(Tree, Context, 40, 3, DefaultConfig);
		FUAFAnimNodePtr Transition = MakeAnimNode<FUAFSimpleTransitionNode>(Context, Source, Target, 0.2f, EAlphaBlendOption::Linear, EUAFTimedTransitionPhaseSync::None);
		Tree.Get(1)->TestAddChild(Transition);
		return Root;
	}, 10);
}

TEST_CASE("UpdateGraphWithClusters.AlwaysNodes", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Chain -> Always (modifier tree) -> Chain -> Always (modifier input) -> Blend [ Chain, Chain ]
	// The Always nodes read GetNumAnimOps, which must be exact for them
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FNodeConfig AlwaysConfig;
		AlwaysConfig.bAlways = true;
		AlwaysConfig.AbsoluteWeight = 1.0f;

		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 3, DefaultConfig);
		FUAFAnimNodePtr Tree0;
		Tree.Make(Context, Tree0, 10, AlwaysConfig);
		Tree.Get(2)->TestAddChild(Tree0);
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 20, 3, DefaultConfig));
		FUAFAnimNodePtr Input;
		Tree.Make(Context, Input, 30, AlwaysConfig);
		Tree.Get(22)->TestAddChild(Input);
		FUAFAnimNodePtr Blend;
		Tree.Make(Context, Blend, 40, WeightedBlendConfig({ 0.5f, 0.5f }));
		Tree.Get(30)->TestAddChild(Blend);
		Tree.Get(40)->TestAddChild(BuildChain(Tree, Context, 50, 2, DefaultConfig));
		Tree.Get(40)->TestAddChild(BuildChain(Tree, Context, 60, 2, DefaultConfig));
		return Root;
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.AlwaysNodesUnderBlend", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A blend whose children are an Always node, a chain and an Always node: the External steps around the Always
	// nodes must append the AnimOps of the cluster before the Always nodes read GetNumAnimOps
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FNodeConfig AlwaysConfig;
		AlwaysConfig.bAlways = true;

		FUAFAnimNodePtr Root;
		Tree.Make(Context, Root, 0, WeightedBlendConfig({ 0.2f, 0.5f, 0.3f }));
		FUAFAnimNodePtr Always0;
		Tree.Make(Context, Always0, 10, AlwaysConfig);
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 11, 2, DefaultConfig));
		FUAFAnimNodePtr Always1;
		Tree.Make(Context, Always1, 30, AlwaysConfig);
		Tree.Get(0)->TestAddChild(Always0);
		Tree.Get(0)->TestAddChild(BuildChain(Tree, Context, 20, 3, DefaultConfig));
		Tree.Get(0)->TestAddChild(Always1);
		return Root;
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.ContextPushes", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	static FUAFAssetInstance OwnerA;
	static FUAFAssetInstance OwnerB;

	// A chain whose nodes push each kind of context value, over a blend whose children push again
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 6, [](int32 Id)
		{
			FNodeConfig Config;
			switch (Id)
			{
			case 1: Config.PlayRate = 2.0f; break;
			case 2: Config.ScopedTag = 7; break;
			case 3: Config.VariablesOwner = &OwnerA; break;
			case 4: Config.BlendingOut = true; break;
			case 5: Config.AbsoluteWeight = 0.5f; break;
			default: break;
			}
			return Config;
		});
		FUAFAnimNodePtr Blend;
		Tree.Make(Context, Blend, 10, WeightedBlendConfig({ 0.3f, 0.7f }));
		Tree.Get(5)->TestAddChild(Blend);
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 20, 3, [](int32 Id)
		{
			FNodeConfig Config;
			Config.PlayRate = Id == 20 ? 0.5f : 0.0f;
			Config.ScopedTag = Id == 21 ? 9 : INDEX_NONE;
			return Config;
		}));
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 30, 3, [](int32 Id)
		{
			FNodeConfig Config;
			Config.VariablesOwner = Id == 30 ? &OwnerB : nullptr;
			Config.BlendingOut = Id == 31 ? TOptional<bool>(false) : TOptional<bool>();
			return Config;
		}));
		return Root;
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.NodeKinds", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Nodes that override PreUpdate, PostUpdate, both or neither, in chains and under blends. The traversal skips
	// the calls that a node does not override, and the nodes without updates can skip their frame.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		auto Kind = [](int32 Id)
		{
			switch (Id % 5)
			{
			case 0: return ENodeKind::Test;
			case 1: return ENodeKind::Idle;
			case 2: return ENodeKind::PreOnly;
			case 3: return ENodeKind::PostOnly;
			default: return ENodeKind::Derived;
			}
		};

		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 7, DefaultConfig, Kind);
		FUAFAnimNodePtr Blend;
		Tree.Make(Context, Blend, 100, WeightedBlendConfig({ 0.4f, 0.6f }), ENodeKind::Idle);
		Tree.Get(100)->TestAddChild(BuildChain(Tree, Context, 200, 6, DefaultConfig, Kind));
		Tree.Get(100)->TestAddChild(BuildChain(Tree, Context, 300, 4, DefaultConfig, Kind));
		Tree.Get(6)->TestAddChild(Blend);
		return Root;
	}, 3);
}

TEST_CASE("UpdateGraphWithClusters.TopologyChanges", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Root chain 0..5, node 5 has a chain 10..12. Between frames and during the traversal: add a child, remove a
	// child, replace children.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 6, DefaultConfig);
		Tree.Get(5)->TestAddChild(BuildChain(Tree, Context, 10, 3, DefaultConfig));
		return Root;
	}, 9, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 Frame)
	{
		switch (Frame)
		{
		case 2:
			// Add a second child to a node in the middle of a cluster
			Tree.Get(3)->TestAddChild(BuildChain(Tree, Context, 100, 2, DefaultConfig));
			break;
		case 3:
			// Remove the first child of that node, the chain below it goes away
			Tree.Get(3)->TestRemoveChild(FUAFAnimNodePtr(Tree.Get(4)));
			break;
		case 4:
			// Replace the children of the root with a new chain
			Tree.Get(0)->TestReplaceChildren({ BuildChain(Tree, Context, 200, 4, DefaultConfig) });
			break;
		case 5:
			// A change during the traversal: node 201 replaces its child in its PreUpdate, once
			Tree.Get(201)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Node.TestReplaceChildren({ BuildChain(Tree, UpdateContext, 300, 3, DefaultConfig) });
				Node.OnPreUpdate = nullptr;
			};
			break;
		case 6:
			// Remove all the children of a node in the middle of a cluster
			Tree.Get(300)->TestReplaceChildren({});
			break;
		case 7:
			// A change during PostUpdate: node 201 adds a second child, which updates from the next frame on
			Tree.Get(201)->OnPostUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Node.TestAddChildDeferred(BuildChain(Tree, UpdateContext, 400, 2, DefaultConfig));
				Node.OnPostUpdate = nullptr;
			};
			break;
		default:
			break;
		}
	});
}

TEST_CASE("UpdateGraphWithClusters.TopologyChangesInBlendTree", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Changes in the middle of clusters that span blends: the members after the changed node leave, and the
	// traversal visits them from the rebuilt steps in the same frame
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		int32 NextId = 0;
		return BuildBlendTree(Tree, Context, NextId, 4);
	}, 8, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 Frame)
	{
		switch (Frame)
		{
		case 1:
			// Node 2 is a blend inside the first cluster. It swaps its children in its PreUpdate.
			Tree.Get(2)->OnPreUpdate = [](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext&)
			{
				FUAFAnimNodePtr First = Node.GetChildren()[0];
				FUAFAnimNodePtr Second = Node.GetChildren()[1];
				Node.TestReplaceChildren({ Second, First });
				Node.OnPreUpdate = nullptr;
			};
			break;
		case 2:
			// Node 1 adds a third child in its PreUpdate, a new chain
			Tree.Get(1)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Node.TestAddChild(BuildChain(Tree, UpdateContext, 500, 3, DefaultConfig));
				Node.OnPreUpdate = nullptr;
			};
			break;
		case 3:
			// Node 3 adds a third child in its PostUpdate, which updates from the next frame on. A node can only
			// remove or replace a child before its PreUpdate ends.
			Tree.Get(3)->OnPostUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Node.TestAddChildDeferred(BuildChain(Tree, UpdateContext, 550, 2, DefaultConfig));
				Node.OnPostUpdate = nullptr;
			};
			break;
		case 4:
			// Node 3 drops its first child again, in its PreUpdate
			Tree.Get(3)->OnPreUpdate = [](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext&)
			{
				Node.TestSetChildAt(0, FUAFAnimNodePtr());
				Node.OnPreUpdate = nullptr;
			};
			break;
		case 5:
			// The root replaces all its children with a chain in its PreUpdate
			Tree.Get(0)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Node.TestReplaceChildren({ BuildChain(Tree, UpdateContext, 600, 20, DefaultConfig) });
				Node.OnPreUpdate = nullptr;
			};
			break;
		default:
			break;
		}
	});
}

TEST_CASE("UpdateGraphWithClusters.TopologyChangesOfOtherNodes", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A node changes the children of another node during the traversal. UpdateGraph already queued the children of
	// an ancestor, so the change shows from the next frame on. The cluster traversal must give the same result,
	// which it does by leaving the rest of the cluster to the single node traversal.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr Root;
		Tree.Make(Context, Root, 0, WeightedBlendConfig({ 0.5f, 0.5f }));
		Tree.Get(0)->TestAddChild(BuildChain(Tree, Context, 10, 4, DefaultConfig));
		FUAFAnimNodePtr Blend;
		Tree.Make(Context, Blend, 20, WeightedBlendConfig({ 0.3f, 0.7f }));
		Tree.Get(20)->TestAddChild(BuildChain(Tree, Context, 30, 2, DefaultConfig));
		FNodeConfig AlwaysConfig;
		AlwaysConfig.bAlways = true;
		FUAFAnimNodePtr Always;
		Tree.Make(Context, Always, 40, AlwaysConfig);
		Tree.Get(40)->TestAddChild(BuildChain(Tree, Context, 41, 2, DefaultConfig));
		Tree.Get(20)->TestAddChild(Always);
		Tree.Get(0)->TestAddChild(Blend);
		return Root;
	}, 8, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 Frame)
	{
		switch (Frame)
		{
		case 1:
			// A descendant in the same cluster changes the root
			Tree.Get(12)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Tree.Get(0)->TestAddChildDeferred(BuildChain(Tree, UpdateContext, 700, 2, DefaultConfig));
				Node.OnPreUpdate = nullptr;
			};
			break;
		case 3:
			// A node under an Always node adds a child to a blend in the cluster above, while that cluster waits for it
			// A node can add a child at any time, but it can only remove or replace one before its PreUpdate ends.
			Tree.Get(42)->OnPostUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Tree.Get(20)->TestAddChildDeferred(BuildChain(Tree, UpdateContext, 750, 2, DefaultConfig));
				Node.OnPostUpdate = nullptr;
			};
			break;
		case 5:
			// A node changes a node that comes after it in the same cluster
			Tree.Get(10)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Tree.Get(13)->TestAddChild(BuildChain(Tree, UpdateContext, 800, 2, DefaultConfig));
				Node.OnPreUpdate = nullptr;
			};
			break;
		default:
			break;
		}
	});
}

TEST_CASE("UpdateGraphWithClusters.AnimOpChanges", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Members add, remove and replace their AnimOps between frames and during their updates. The cached AnimOps
	// of the clusters must follow.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		return BuildChainToBlend(Tree, Context, { 0.5f, 0.5f });
	}, 8, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 Frame)
	{
		switch (Frame)
		{
		case 1:
			// Between frames: remove a PreAnimOp, replace a PostAnimOp
			Tree.Get(1)->TestSetPreAnimOp(nullptr);
			Tree.Get(21)->AltPostOp = Tests::FUAFDummyPostAnimOp(1);
			Tree.Get(21)->TestSetPostAnimOp(&Tree.Get(21)->AltPostOp);
			break;
		case 2:
			// During PreUpdate: add the PreAnimOp back, replace the PostAnimOp of a blend input
			Tree.Get(1)->OnPreUpdate = [](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext&)
			{
				Node.TestSetPreAnimOp(&Node.PreOp);
				Node.OnPreUpdate = nullptr;
			};
			Tree.Get(30)->OnPreUpdate = [](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext&)
			{
				Node.AltPostOp = Tests::FUAFDummyPostAnimOp(1);
				Node.TestSetPostAnimOp(&Node.AltPostOp);
				Node.OnPreUpdate = nullptr;
			};
			break;
		case 3:
			// During PostUpdate: swap a PostAnimOp back, before it is appended
			Tree.Get(21)->OnPostUpdate = [](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext&)
			{
				Node.TestSetPostAnimOp(&Node.PostOp);
				Node.OnPostUpdate = nullptr;
			};
			break;
		case 5:
			// Remove the PreAnimOp of every node of a chain at once
			for (int32 NodeId = 20; NodeId < 23; ++NodeId)
			{
				Tree.Get(NodeId)->TestSetPreAnimOp(nullptr);
			}
			break;
		default:
			break;
		}
	});
}

TEST_CASE("UpdateGraphWithClusters.LateAnimOpSet", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A node may set a null AnimOp after its own step, for the next frame. UpdateGraph appended the AnimOp of the
	// step already, so the new AnimOp must not reach the current frame.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		return BuildChainToBlend(Tree, Context, { 0.25f, 0.75f });
	}, 6, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 Frame)
	{
		switch (Frame)
		{
		case 1:
			// Between frames: clear a PreAnimOp, and the PostAnimOp of a node with one child
			Tree.Get(21)->TestSetPreAnimOp(nullptr);
			Tree.Get(2)->TestSetPostAnimOp(nullptr);
			break;
		case 2:
			// The node sets its own PreAnimOp after its PreUpdate, and a parent sets the PostAnimOp of its child after
			// the child post-updated
			Tree.Get(21)->OnPostUpdate = [](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext&)
			{
				Node.TestSetPreAnimOp(&Node.PreOp);
				Node.OnPostUpdate = nullptr;
			};
			Tree.Get(1)->OnPostUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext&)
			{
				FClusterTestNodeBase* Child = Tree.Get(2);
				Child->TestSetPostAnimOp(&Child->PostOp);
				Node.OnPostUpdate = nullptr;
			};
			break;
		default:
			break;
		}
	});
}

TEST_CASE("UpdateGraphWithClusters.LateAnimOpSetAfterTopologyChange", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A topology change in a callback, then a late AnimOp set in the same callback, on a node whose step ran.
	// The truncation appends the AnimOps of the steps that ran, so the new AnimOp must not reach the current frame.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		return BuildChainToBlend(Tree, Context, { 0.25f, 0.75f });
	}, 7, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 Frame)
	{
		switch (Frame)
		{
		case 1:
			Tree.Get(2)->TestSetPostAnimOp(nullptr);
			break;
		case 2:
			// Node 1 adds a child in its PostUpdate, so the members after node 1 leave and the walk rebuilds.
			// Then node 1 sets the PostAnimOp of its child, node 2, which post-updated.
			Tree.Get(1)->OnPostUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Node.TestAddChildDeferred(BuildChain(Tree, UpdateContext, 700, 1, DefaultConfig));
				FClusterTestNodeBase* Child = Tree.Get(2);
				Child->TestSetPostAnimOp(&Child->PostOp);
				Node.OnPostUpdate = nullptr;
			};
			break;
		case 3:
			Tree.Get(20)->TestSetPreAnimOp(nullptr);
			break;
		case 4:
			// Node 21 adds a child to its ancestor, blend 10, in its PreUpdate, so node 21 leaves and the walk abandons.
			// Then node 21 sets the PreAnimOp of its parent, node 20, which pre-updated.
			Tree.Get(21)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				Tree.Get(10)->TestAddChildDeferred(BuildChain(Tree, UpdateContext, 750, 1, DefaultConfig));
				FClusterTestNodeBase* Parent = Tree.Get(20);
				Parent->TestSetPreAnimOp(&Parent->PreOp);
				Node.OnPreUpdate = nullptr;
			};
			break;
		default:
			break;
		}
	});
}

namespace UE::UAF::ClusterTests
{
	// Root chain 0..1, then blend 10 with NumChildren chains, and a distinct weight for each of 21 children.
	static FUAFAnimNodePtr BuildWideBlend(FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 NumChildren)
	{
		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 2, DefaultConfig);
		FUAFAnimNodePtr Wide;
		TArray<float> Weights;
		for (int32 ChildIndex = 0; ChildIndex < 21; ++ChildIndex)
		{
			Weights.Add(static_cast<float>(ChildIndex + 1) / 231.0f);
		}
		Tree.Make(Context, Wide, 10, WeightedBlendConfig(Weights));
		for (int32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
		{
			Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 100 + 10 * ChildIndex, 1 + (ChildIndex % 3), DefaultConfig));
		}
		Tree.Get(1)->TestAddChild(Wide);
		return Root;
	}
}

TEST_CASE("UpdateGraphWithClusters.ChildrenStepBecomesListedInPreUpdate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Blend 10 visits its 20 children with a Children step. In its PreUpdate it keeps 3 of them, so it lists them
	// after the rebuild, and its children take their edge weights from the queue.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		return BuildWideBlend(Tree, Context, 20);
	}, 3, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext&, int32 Frame)
	{
		if (Frame == 1)
		{
			Tree.Get(10)->OnPreUpdate = [](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext&)
			{
				const TArray<FUAFAnimNodePtr> Kept = { Node.GetChildren()[0], Node.GetChildren()[1], Node.GetChildren()[2] };
				Node.TestReplaceChildren(Kept);
				Node.OnPreUpdate = nullptr;
			};
		}
	});
}

TEST_CASE("UpdateGraphWithClusters.ListedChildrenBecomeChildrenStepInPreUpdate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Blend 10 lists its 3 children. In its PreUpdate it adds 17 more, so it visits them with a Children step after
	// the rebuild, and it queues no edge weight.
	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		return BuildWideBlend(Tree, Context, 3);
	}, 3, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext&, int32 Frame)
	{
		if (Frame == 1)
		{
			Tree.Get(10)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
			{
				for (int32 ChildIndex = 3; ChildIndex < 20; ++ChildIndex)
				{
					Node.TestAddChild(BuildChain(Tree, UpdateContext, 100 + 10 * ChildIndex, 1 + (ChildIndex % 3), DefaultConfig));
				}
				Node.OnPreUpdate = nullptr;
			};
		}
	});
}

TEST_CASE("UpdateGraphWithClusters.RebuildAfterExternalStep", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// Blend 0 [Always 10 -> chain 11..12, chain 20..21, Always 30].
	// The cluster of node 0 visits node 10 at an External step.
	// At that step, the walk appends the cached AnimOps of the steps that ran, before node 20 runs.
	// In frame 1, node 20 replaces its child in its PreUpdate, so the walk rebuilds the cluster after a block append.
	// Always node 30 reads GetNumAnimOps after the rebuild.
	const FBuildFunction Build = [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FNodeConfig AlwaysConfig;
		AlwaysConfig.bAlways = true;

		FUAFAnimNodePtr Root;
		Tree.Make(Context, Root, 0, WeightedBlendConfig({ 0.2f, 0.3f, 0.5f }));
		FUAFAnimNodePtr AlwaysFirst;
		Tree.Make(Context, AlwaysFirst, 10, AlwaysConfig);
		Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 11, 2, DefaultConfig));
		Tree.Get(0)->TestAddChild(AlwaysFirst);
		Tree.Get(0)->TestAddChild(BuildChain(Tree, Context, 20, 2, DefaultConfig));
		FUAFAnimNodePtr AlwaysLast;
		Tree.Make(Context, AlwaysLast, 30, AlwaysConfig);
		Tree.Get(0)->TestAddChild(AlwaysLast);
		return Root;
	};

	const auto ReplaceChildOfNode20 = [](FTreeInstance& Tree)
	{
		Tree.Get(20)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
		{
			Node.TestReplaceChildren({ BuildChain(Tree, UpdateContext, 40, 3, DefaultConfig) });
			Node.OnPreUpdate = nullptr;
		};
	};

	RunDifferential(Build, 3, [&ReplaceChildOfNode20](FTreeInstance& Tree, FUAFAnimGraphUpdateContext&, int32 Frame)
	{
		if (Frame == 1)
		{
			ReplaceChildOfNode20(Tree);
		}
	});

	// The differential passes also when the walk abandons the cluster, so check that the walk keeps and rebuilds it.
	FScopedClusterConfig ScopedConfig(FClusterConfig{});
	FScopedEnsureCounter EnsureCounter;

	FTreeInstance Tree;
	{
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
		Tree.Root = Build(Tree, Context);
	}
	UpdateWithClusters(Tree, 1);

	// The Always nodes cannot be members, so the cluster of node 0 holds 0, 20 and 21.
	const FUAFAnimNodeCluster* Cluster = &RequireCluster(Tree, 0);
	REQUIRE(Cluster->GetNumNodes() == 3);
	CHECK(&RequireCluster(Tree, 20) == Cluster);
	CHECK(&RequireCluster(Tree, 21) == Cluster);
	const int32 RebuildsBefore = Cluster->GetNumRebuilds();

	ReplaceChildOfNode20(Tree);
	UpdateWithClusters(Tree, 1);

	// The update context destroyed node 21, so the tree forgets its id.
	Tree.Nodes.Remove(21);

	// Node 20 was the last member at its Pre step, so the cluster took the new chain in one rebuild.
	REQUIRE(&RequireCluster(Tree, 0) == Cluster);
	CHECK(Cluster->GetNumRebuilds() == RebuildsBefore + 1);
	CHECK(Cluster->GetNumNodes() == 5);
	for (int32 NodeId = 40; NodeId <= 42; ++NodeId)
	{
		CHECK(&RequireCluster(Tree, NodeId) == Cluster);
	}
	CheckClustersArePreorder(Tree);

	ReleaseTree(Tree);
}

TEST_CASE("UpdateGraphWithClusters.NestedUpdateGraph", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// A member runs UpdateGraph on a separate tree during its PreUpdate. The outer traversal must keep its own
	// AnimOps and context.
	static TMap<const FTreeInstance*, FUAFAnimNodePtr> SubTreeRoots;

	RunDifferential([](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, 5, DefaultConfig);
		SubTreeRoots.Add(&Tree, BuildChain(Tree, Context, 100, 3, DefaultConfig));
		const FTreeInstance* TreePtr = &Tree;
		Tree.Get(2)->OnPreUpdate = [TreePtr](FClusterTestNodeBase&, FUAFAnimGraphUpdateContext& UpdateContext)
		{
			UpdateGraph(UpdateContext, *SubTreeRoots.FindChecked(TreePtr));
		};
		return Root;
	}, 3, [](FTreeInstance& Tree, FUAFAnimGraphUpdateContext&, int32 Frame)
	{
		if (Frame == 2)
		{
			Tree.Get(2)->OnPreUpdate = nullptr;
			SubTreeRoots.Remove(&Tree);
		}
	});

	SubTreeRoots.Reset();
}

// ---------------------------------------------------------------------------
// Formation and lifetime of the clusters
// ---------------------------------------------------------------------------

TEST_CASE("UpdateGraphWithClusters.Formation", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	FScopedClusterConfig ScopedConfig(FClusterConfig{});
	FScopedEnsureCounter EnsureCounter;
#if DO_CHECK
	const int32 LiveBefore = FUAFAnimNodeCluster::GetNumLiveClusters();
#endif

	FTreeInstance Tree;
	{
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);

		// 0 -> 1 -> Blend 2 [ 3 -> 4, 5 -> Always 6 -> 7 -> 8 ]
		Tree.Root = BuildChain(Tree, Context, 0, 2, DefaultConfig);
		FUAFAnimNodePtr Blend;
		Tree.Make(Context, Blend, 2, WeightedBlendConfig({ 0.5f, 0.5f }));
		Tree.Get(1)->TestAddChild(Blend);
		Tree.Get(2)->TestAddChild(BuildChain(Tree, Context, 3, 2, DefaultConfig));
		Tree.Get(2)->TestAddChild(BuildChain(Tree, Context, 5, 1, DefaultConfig));
		FNodeConfig AlwaysConfig;
		AlwaysConfig.bAlways = true;
		FUAFAnimNodePtr Always;
		Tree.Make(Context, Always, 6, AlwaysConfig);
		Tree.Get(5)->TestAddChild(Always);
		Tree.Get(6)->TestAddChild(BuildChain(Tree, Context, 7, 2, DefaultConfig));
	}

	UpdateWithClusters(Tree, 2);

	// One cluster holds 0 to 5 across the blend. The Always node is in no cluster, its child starts one.
	TArray<int32> Roots;
	CHECK(CountClusters(Tree, Roots) == 2);
	CHECK(Roots == TArray<int32>({ 0, 7 }));
	CHECK(FUAFAnimNodeCluster::Find(*Tree.Get(6)) == nullptr);

	const FUAFAnimNodeCluster* Cluster = FUAFAnimNodeCluster::Find(*Tree.Get(0));
	REQUIRE(Cluster != nullptr);
	CHECK(Cluster->GetNumNodes() == 6);
	CHECK(Cluster->GetNumExternals() == 1);
	CHECK(Cluster->DescribeSteps() == TEXT("Pre0 Pre1 Pre2 Pre3 Pre4 Post4 Post3 Pre5 Ext0 Post5 Post2 Post1 Post0"));
	CheckClustersArePreorder(Tree);
#if DO_CHECK
	CHECK(FUAFAnimNodeCluster::GetNumLiveClusters() == LiveBefore + 2);
#endif

	ReleaseTree(Tree);
#if DO_CHECK
	CHECK(FUAFAnimNodeCluster::GetNumLiveClusters() == LiveBefore);
#endif
}

TEST_CASE("UpdateGraphWithClusters.FullClusters", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	for (const FClusterConfig& ClusterConfig : AllClusterConfigs)
	{
		INFO("Cluster configuration: " << ClusterConfig.ToString());
		FScopedClusterConfig ScopedConfig(ClusterConfig);
		FScopedEnsureCounter EnsureCounter;

		constexpr int32 Max = FUAFAnimNodeCluster::MAX_NODES;

		FTreeInstance Tree;
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
			Tree.Root = BuildChain(Tree, Context, 0, 2 * Max + 5, DefaultConfig);
		}

		UpdateWithClusters(Tree, 2);

		// A chain fills clusters of MAX_NODES nodes
		TArray<int32> Roots;
		CHECK(CountClusters(Tree, Roots) == 3);
		CHECK(Roots == TArray<int32>({ 0, Max, 2 * Max }));
		CHECK(RequireCluster(Tree, 0).GetNumNodes() == Max);
		CHECK(RequireCluster(Tree, 2 * Max).GetNumNodes() == 5);
		CheckClustersArePreorder(Tree);

		ReleaseTree(Tree);
	}
}

TEST_CASE("UpdateGraphWithClusters.BlendTreeFormation", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	FScopedClusterConfig ScopedConfig(FClusterConfig{});
	FScopedEnsureCounter EnsureCounter;

	FTreeInstance Tree;
	{
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
		int32 NextId = 0;
		Tree.Root = BuildBlendTree(Tree, Context, NextId, 5);
	}

	UpdateWithClusters(Tree, 2);

	// 63 nodes: every blend is in a cluster, a leaf outside a cluster is visited on its own, the first cluster is
	// full, and no cluster exceeds the External budget
	TArray<int32> Roots;
	CountClusters(Tree, Roots);

	int32 NumClusteredNodes = 0;
	for (const int32 RootId : Roots)
	{
		const FUAFAnimNodeCluster& Cluster = RequireCluster(Tree, RootId);
		NumClusteredNodes += Cluster.GetNumNodes();
		CHECK(Cluster.GetNumExternals() <= int32(FUAFAnimNodeCluster::MAX_FORMATION_EXTERNALS));
	}

	int32 NumSingleLeaves = 0;
	for (const TPair<int32, FClusterTestNodeBase*>& Pair : Tree.Nodes)
	{
		if (FUAFAnimNodeCluster::Find(*Pair.Value) == nullptr)
		{
			CHECK(Pair.Value->GetNumChildren() == 0);
			NumSingleLeaves++;
		}
	}
	CHECK(NumClusteredNodes + NumSingleLeaves == 63);
	CHECK(RequireCluster(Tree, 0).GetNumNodes() == int32(FUAFAnimNodeCluster::MAX_NODES));
	CheckClustersArePreorder(Tree);

	ReleaseTree(Tree);
}

TEST_CASE("UpdateGraphWithClusters.WideNodeUsesChildrenStep", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	FScopedClusterConfig ScopedConfig(FClusterConfig{});
	FScopedEnsureCounter EnsureCounter;

	FTreeInstance Tree;
	{
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);

		// 0 -> Blend 1 with 20 single-node children: more than a cluster lists one by one
		Tree.Root = BuildChain(Tree, Context, 0, 1, DefaultConfig);
		FUAFAnimNodePtr Wide;
		Tree.Make(Context, Wide, 1);
		Tree.Get(0)->TestAddChild(Wide);
		for (int32 ChildIndex = 0; ChildIndex < 20; ++ChildIndex)
		{
			Tree.Get(1)->TestAddChild(BuildChain(Tree, Context, 100 + ChildIndex, 1, DefaultConfig));
		}
	}

	UpdateWithClusters(Tree, 2);

	const FUAFAnimNodeCluster* Cluster = FUAFAnimNodeCluster::Find(*Tree.Get(0));
	REQUIRE(Cluster != nullptr);
	CHECK(Cluster->GetNumNodes() == 2);
	CHECK(Cluster->DescribeSteps() == TEXT("Pre0 Pre1 Children1 Post1 Post0"));

	// The children of the wide blend are leaves, so the traversal visits them on their own
	TArray<int32> Roots;
	CHECK(CountClusters(Tree, Roots) == 1);
	CHECK(FUAFAnimNodeCluster::Find(*Tree.Get(100)) == nullptr);

	ReleaseTree(Tree);
}

TEST_CASE("UpdateGraphWithClusters.PackedLayout", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	FScopedClusterConfig ScopedConfig(FClusterConfig{});
	FScopedEnsureCounter EnsureCounter;

	FTreeInstance Tree;
	{
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);

		// 0 -> 1 -> 2 -> Always 3 -> a chain of 20, which fills one cluster and starts a second
		Tree.Root = BuildChain(Tree, Context, 0, 3, DefaultConfig);
		FNodeConfig AlwaysConfig;
		AlwaysConfig.bAlways = true;
		FUAFAnimNodePtr Always;
		Tree.Make(Context, Always, 3, AlwaysConfig);
		Tree.Get(2)->TestAddChild(Always);
		Tree.Get(3)->TestAddChild(BuildChain(Tree, Context, 10, 20, DefaultConfig));
	}

	UpdateWithClusters(Tree, 2);

	// The traversal reads few cache lines of a small cluster: the counts and the first members, then the packed
	// external children, steps and AnimOps
	// A cluster starts at a cache line, so the bounds below count whole cache lines.
	const FUAFAnimNodeCluster* SmallCluster = FUAFAnimNodeCluster::Find(*Tree.Get(0));
	REQUIRE(SmallCluster != nullptr);
	CHECK(reinterpret_cast<UPTRINT>(SmallCluster) % PLATFORM_CACHE_LINE_SIZE == 0);
	CHECK(SmallCluster->GetNumNodes() == 3);
	CHECK(SmallCluster->GetNumExternals() == 1);
	CHECK(SmallCluster->DescribeSteps() == TEXT("Pre0 Pre1 Pre2 Ext0 Post2 Post1 Post0"));
	CHECK(SmallCluster->GetNumHotBytes() <= 4 * PLATFORM_CACHE_LINE_SIZE);

	const FUAFAnimNodeCluster* FullCluster = FUAFAnimNodeCluster::Find(*Tree.Get(10));
	REQUIRE(FullCluster != nullptr);
	CHECK(FullCluster->GetNumNodes() == int32(FUAFAnimNodeCluster::MAX_NODES));
	// Each member has a PreAnimOp and a PostAnimOp here, so this is the largest AnimOp array
	CHECK(FullCluster->GetNumHotBytes() <= 8 * PLATFORM_CACHE_LINE_SIZE);

	ReleaseTree(Tree);
}

TEST_CASE("UpdateGraphWithClusters.UpdateFlags", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	FScopedClusterConfig ScopedConfig(FClusterConfig{});
	FScopedEnsureCounter EnsureCounter;

	FTreeInstance Tree;
	{
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
		Tree.Root = BuildChain(Tree, Context, 0, 5, DefaultConfig, [](int32 Id)
		{
			const ENodeKind Kinds[] = { ENodeKind::Test, ENodeKind::Derived, ENodeKind::Idle, ENodeKind::PreOnly, ENodeKind::PostOnly };
			return Kinds[Id];
		});
	}

	UpdateWithClusters(Tree, 1);

	// InitializeAs records the overrides: protected, inherited, none, public PreUpdate only, private PostUpdate only
	const FUAFAnimNodeCluster* Cluster = FUAFAnimNodeCluster::Find(*Tree.Get(0));
	REQUIRE(Cluster != nullptr);
	REQUIRE(Cluster->GetNumNodes() == 5);
	CHECK(Cluster->HasPreUpdate(0));
	CHECK(Cluster->HasPostUpdate(0));
	CHECK(Cluster->HasPreUpdate(1));
	CHECK(Cluster->HasPostUpdate(1));
	CHECK_FALSE(Cluster->HasPreUpdate(2));
	CHECK_FALSE(Cluster->HasPostUpdate(2));
	CHECK(Cluster->HasPreUpdate(3));
	CHECK_FALSE(Cluster->HasPostUpdate(3));
	CHECK_FALSE(Cluster->HasPreUpdate(4));
	CHECK(Cluster->HasPostUpdate(4));

	ReleaseTree(Tree);
}

TEST_CASE("UpdateGraphWithClusters.TopologyChangeReforms", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	for (const FClusterConfig& ClusterConfig : AllClusterConfigs)
	{
		INFO("Cluster configuration: " << ClusterConfig.ToString());
		FScopedClusterConfig ScopedConfig(ClusterConfig);
		FScopedEnsureCounter EnsureCounter;
#if DO_CHECK
		const int32 LiveBefore = FUAFAnimNodeCluster::GetNumLiveClusters();
#endif

		FTreeInstance Tree;
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
			Tree.Root = BuildChain(Tree, Context, 0, 6, DefaultConfig);
		}
		UpdateWithClusters(Tree, 1);
		CHECK(RequireCluster(Tree, 0).GetNumNodes() == 6);

		// A second child of node 2 cuts the cluster after node 2. The cluster is stale until the next update.
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
			Tree.Get(2)->TestAddChild(BuildChain(Tree, Context, 10, 2, DefaultConfig));
		}
		CHECK(RequireCluster(Tree, 0).GetNumNodes() == 3);
		CHECK(RequireCluster(Tree, 0).IsStale());
		CHECK(FUAFAnimNodeCluster::Find(*Tree.Get(3)) == nullptr);

		// The next update builds the steps again, and the nodes that left join again where they fit
		UpdateWithClusters(Tree, 1);
		CheckClustersArePreorder(Tree);

		TArray<int32> Roots;
		CHECK(CountClusters(Tree, Roots) == 1);
		CHECK(RequireCluster(Tree, 0).GetNumNodes() == 8);

		// Remove the second child again: its nodes and their clusters go away
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
			Tree.Get(2)->TestRemoveChild(FUAFAnimNodePtr(Tree.Get(10)));
			Tree.Nodes.Remove(10);
			Tree.Nodes.Remove(11);
		}
		UpdateWithClusters(Tree, 1);
		CheckClustersArePreorder(Tree);

		// Turning clusters off releases them
		DestroyClusters(*Tree.Root);
#if DO_CHECK
		CHECK(FUAFAnimNodeCluster::GetNumLiveClusters() == LiveBefore);
#endif
		CHECK(FUAFAnimNodeCluster::Find(*Tree.Get(0)) == nullptr);

		ReleaseTree(Tree);
#if DO_CHECK
		CHECK(FUAFAnimNodeCluster::GetNumLiveClusters() == LiveBefore);
#endif
	}
}

TEST_CASE("UpdateGraphWithClusters.ChildrenChangeInPreUpdateRebuildsOnce", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	for (const FClusterConfig& ClusterConfig : AllClusterConfigs)
	{
		INFO("Cluster configuration: " << ClusterConfig.ToString());
		FScopedClusterConfig ScopedConfig(ClusterConfig);
		FScopedEnsureCounter EnsureCounter;
#if DO_CHECK
		const int32 LiveBefore = FUAFAnimNodeCluster::GetNumLiveClusters();
#endif

		// Root chain 0..1, then blend 10 with four chains of two nodes.
		FTreeInstance Tree;
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, Tree.GCReferences, 0.033f);
			Tree.Root = BuildChain(Tree, Context, 0, 2, DefaultConfig);
			FUAFAnimNodePtr Blend;
			Tree.Make(Context, Blend, 10, WeightedBlendConfig({ 0.1f, 0.2f, 0.3f, 0.4f }));
			for (int32 ChildIndex = 0; ChildIndex < 4; ++ChildIndex)
			{
				Tree.Get(10)->TestAddChild(BuildChain(Tree, Context, 100 + 10 * ChildIndex, 2, DefaultConfig));
			}
			Tree.Get(1)->TestAddChild(Blend);
		}
		UpdateWithClusters(Tree, 1);

		const FUAFAnimNodeCluster* Cluster = &RequireCluster(Tree, 0);
		REQUIRE(Cluster->GetNumNodes() == 11);
		const int32 RebuildsBefore = Cluster->GetNumRebuilds();

		// Blend 10 is the last member that stays when it replaces its children in its PreUpdate.
		// Its new subtree did not run yet, so the cluster takes it in the same rebuild.
		Tree.Get(10)->OnPreUpdate = [&Tree](FClusterTestNodeBase& Node, FUAFAnimGraphUpdateContext& UpdateContext)
		{
			TArray<FUAFAnimNodePtr> NewChildren;
			for (int32 ChildIndex = 0; ChildIndex < 4; ++ChildIndex)
			{
				NewChildren.Add(BuildChain(Tree, UpdateContext, 200 + 10 * ChildIndex, 2, DefaultConfig));
			}
			Node.TestReplaceChildren(NewChildren);
			Node.OnPreUpdate = nullptr;
		};
		UpdateWithClusters(Tree, 1);

		// The update context destroyed the old chains, so the tree forgets their ids.
		for (int32 ChildIndex = 0; ChildIndex < 4; ++ChildIndex)
		{
			Tree.Nodes.Remove(100 + 10 * ChildIndex);
			Tree.Nodes.Remove(101 + 10 * ChildIndex);
		}

		REQUIRE(&RequireCluster(Tree, 0) == Cluster);
		CHECK(Cluster->GetNumRebuilds() == RebuildsBefore + 1);
		CHECK(Cluster->GetNumNodes() == 11);
		for (int32 ChildIndex = 0; ChildIndex < 4; ++ChildIndex)
		{
			CHECK(&RequireCluster(Tree, 200 + 10 * ChildIndex) == Cluster);
			CHECK(&RequireCluster(Tree, 201 + 10 * ChildIndex) == Cluster);
		}
		CheckClustersArePreorder(Tree);

		ReleaseTree(Tree);
#if DO_CHECK
		CHECK(FUAFAnimNodeCluster::GetNumLiveClusters() == LiveBefore);
#endif
	}
}

// ---------------------------------------------------------------------------
// The cluster hysteresis of a graph instance: UpdateGraphOfInstance, which the hosts call, with UAF.AnimNodeClusters.EnableAtNodes, DisableBelowNodes and HysteresisUpdates.
//
// Each test runs the differential test with the clustered copy updated as a host does.
// So the visits and the AnimOps of each frame, before, during and after a change of state, are those of UpdateGraph.
// ---------------------------------------------------------------------------

namespace UE::UAF::ClusterTests
{
	// Sets the hysteresis CVars for the scope of a test and restores them afterward.
	struct FScopedHysteresisConfig
	{
		FScopedHysteresisConfig(int32 EnableAtNodes, int32 DisableBelowNodes, int32 HysteresisUpdates)
			: PreviousEnableAtNodes(AnimNodeClusterEnableAtNodes)
			, PreviousDisableBelowNodes(AnimNodeClusterDisableBelowNodes)
			, PreviousHysteresisUpdates(AnimNodeClusterHysteresisUpdates)
		{
			Set(EnableAtNodes, DisableBelowNodes, HysteresisUpdates);
		}

		~FScopedHysteresisConfig()
		{
			Set(PreviousEnableAtNodes, PreviousDisableBelowNodes, PreviousHysteresisUpdates);
		}

		static void Set(int32 EnableAtNodes, int32 DisableBelowNodes, int32 HysteresisUpdates)
		{
			AnimNodeClusterEnableAtNodes = EnableAtNodes;
			AnimNodeClusterDisableBelowNodes = DisableBelowNodes;
			AnimNodeClusterHysteresisUpdates = HysteresisUpdates;
			UpdateAnimNodeClusterHysteresisSettings();
		}

		int32 PreviousEnableAtNodes;
		int32 PreviousDisableBelowNodes;
		int32 PreviousHysteresisUpdates;
	};

	// What the host update of the clustered copy did in one frame.
	struct FHostFrame
	{
		bool bUsingClusters = false;

		// The live clusters after the update, less those before the test.
		// Always 0 without DO_CHECK, where the clusters are not counted.
		int32 NumNewClusters = 0;

		uint32 NumNodesVisited = 0;

		bool operator==(const FHostFrame& Other) const
		{
			return bUsingClusters == Other.bUsingClusters && NumNewClusters == Other.NumNewClusters && NumNodesVisited == Other.NumNodesVisited;
		}
	};

	using FHostFrameFunction = TFunction<void(int32 Frame)>;

	// The live clusters where the cluster code counts them (DO_CHECK), else 0.
	static int32 GetNumLiveClustersIfCounted()
	{
#if DO_CHECK
		return FUAFAnimNodeCluster::GetNumLiveClusters();
#else
		return 0;
#endif
	}

	// Runs a tree whose node count follows Counts, one entry for each frame.
	// The tree is a chain of NumBase test nodes (ids 0 to NumBase - 1), whose last node holds a chain of Counts[Frame] - NumBase nodes.
	// Before a frame whose count changes, a new chain replaces the children of that node.
	// BeforeFrame runs before each frame, for each copy (it sets CVars).
	// Runs the differential test in every cluster configuration, with the clustered copy updated by UpdateGraphOfInstance.
	// Returns what each frame did, which must be the same in every configuration.
	static TArray<FHostFrame> RunHostSchedule(TConstArrayView<int32> Counts, const FHostFrameFunction& BeforeFrame = FHostFrameFunction(), int32 NumBase = 4)
	{
		const TArray<int32> FrameCounts(Counts);
		TArray<FHostFrame> FirstFrames;
		for (const FClusterConfig& ClusterConfig : AllClusterConfigs)
		{
			const int32 LiveBefore = GetNumLiveClustersIfCounted();
			FUAFAnimNodeClusterInstanceState State;
			TArray<FHostFrame> Frames;

			RunDifferentialWithConfig(ClusterConfig, [&FrameCounts, NumBase](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
			{
				FUAFAnimNodePtr Root = BuildChain(Tree, Context, 0, NumBase, DefaultConfig);
				if (FrameCounts[0] > NumBase)
				{
					Tree.Get(NumBase - 1)->TestAddChild(BuildChain(Tree, Context, 1000, FrameCounts[0] - NumBase, DefaultConfig));
				}
				return Root;
			}, FrameCounts.Num(), [&FrameCounts, &BeforeFrame, NumBase](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context, int32 Frame)
			{
				if (BeforeFrame)
				{
					BeforeFrame(Frame);
				}
				if (Frame > 0 && FrameCounts[Frame] != FrameCounts[Frame - 1])
				{
					TArray<FUAFAnimNodePtr> NewChildren;
					if (FrameCounts[Frame] > NumBase)
					{
						NewChildren.Add(BuildChain(Tree, Context, 1000 * (Frame + 1), FrameCounts[Frame] - NumBase, DefaultConfig));
					}
					Tree.Get(NumBase - 1)->TestReplaceChildren(NewChildren);
				}
			}, 0.033f, [&State, &Frames, LiveBefore](FTreeInstance& Tree, FUAFAnimGraphUpdateContext& Context)
			{
				TArray<FUAFAnimOp*> AnimOps = UpdateGraphOfInstance(Context, *Tree.Root, State);
				Frames.Add({ State.bUsingClusters, GetNumLiveClustersIfCounted() - LiveBefore, Context.GetNumNodesVisited() });
				return AnimOps;
			});

			if (FirstFrames.IsEmpty())
			{
				FirstFrames = Frames;
			}
			else
			{
				INFO("Cluster configuration: " << ClusterConfig.ToString());
				CHECK(Frames == FirstFrames);
			}
		}
		return FirstFrames;
	}

	// Checks the state of each frame: whether the host update used clusters, and that the live clusters match it.
	static void CheckHostFrames(const TArray<FHostFrame>& Frames, TConstArrayView<int32> Counts, TConstArrayView<bool> ExpectedUsingClusters)
	{
		REQUIRE(Frames.Num() == ExpectedUsingClusters.Num());
		for (int32 Frame = 0; Frame < Frames.Num(); ++Frame)
		{
			INFO("Frame " << Frame);
			CHECK(Frames[Frame].bUsingClusters == ExpectedUsingClusters[Frame]);

#if DO_CHECK
			// An instance without clusters has released all of them: the count is back to its value before the test.
			CHECK((Frames[Frame].NumNewClusters > 0) == ExpectedUsingClusters[Frame]);
#endif

			// Both traversals count each node once.
			CHECK(Frames[Frame].NumNodesVisited == uint32(Counts[Frame]));
		}
	}

	// Adds NumFrames copies of Value to the end of Array.
	template<typename ValueType>
	static void AddRepeated(TArray<ValueType>& Array, ValueType Value, int32 NumFrames)
	{
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			Array.Add(Value);
		}
	}
}

TEST_CASE("UpdateGraphWithClusters.Hysteresis.OffByDefault", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// EnableAtNodes 0 is the default: every instance uses clusters from its first update.
	CHECK(AnimNodeClusterEnableAtNodes == 0);
	FScopedHysteresisConfig HysteresisConfig(0, 0, 30);

	// A small tree, with UAF.EnableAnimNodeClusters 0 in frames 3 and 4: the instance releases its clusters, and uses them again at once when the switch turns on.
	TArray<int32> Counts;
	AddRepeated(Counts, 6, 8);
	const TArray<FHostFrame> Frames = RunHostSchedule(Counts, [](int32 Frame)
	{
		bEnableAnimNodeClusters = Frame != 3 && Frame != 4;
	});
	CheckHostFrames(Frames, Counts, { true, true, true, false, false, true, true, true });
}

TEST_CASE("UpdateGraphWithClusters.Hysteresis.TurnsOnAfterUpdates", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;
	FScopedHysteresisConfig HysteresisConfig(8, 4, 3);

	// At EnableAtNodes: the instance starts without clusters, and creates them after 3 updates in a row.
	{
		TArray<int32> Counts;
		AddRepeated(Counts, 8, 8);
		CheckHostFrames(RunHostSchedule(Counts), Counts, { false, false, false, true, true, true, true, true });
	}

	// One node less: never.
	{
		TArray<int32> Counts;
		AddRepeated(Counts, 7, 8);
		TArray<bool> Expected;
		AddRepeated(Expected, false, 8);
		CheckHostFrames(RunHostSchedule(Counts), Counts, Expected);
	}

	// A run that a small update breaks starts again: 2 updates at 12, one at 7, then 3 at 12.
	{
		const TArray<int32> Counts = { 12, 12, 7, 12, 12, 12, 12, 12 };
		CheckHostFrames(RunHostSchedule(Counts), Counts, { false, false, false, false, false, false, true, true });
	}

	// UAF.EnableAnimNodeClusters 0 still wins: the hysteresis wants clusters after frame 2, but they form only when the switch is on again in frame 6.
	{
		TArray<int32> Counts;
		AddRepeated(Counts, 10, 8);
		const TArray<FHostFrame> Frames = RunHostSchedule(Counts, [](int32 Frame)
		{
			bEnableAnimNodeClusters = Frame >= 6;
		});
		CheckHostFrames(Frames, Counts, { false, false, false, false, false, false, true, true });
	}
}

TEST_CASE("UpdateGraphWithClusters.Hysteresis.TurnsOffAfterUpdates", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;
	FScopedHysteresisConfig HysteresisConfig(8, 4, 3);

	// On after 3 updates at 10.
	// Below DisableBelowNodes (3 nodes) for 3 updates: the instance releases its clusters, and the live clusters return to their count before the instance created them.
	// At 10 again: on after 3 updates, with new clusters.
	TArray<int32> Counts;
	AddRepeated(Counts, 10, 6);
	AddRepeated(Counts, 3, 6);
	AddRepeated(Counts, 10, 6);
	TArray<bool> Expected;
	AddRepeated(Expected, false, 3);
	AddRepeated(Expected, true, 6);
	AddRepeated(Expected, false, 6);
	AddRepeated(Expected, true, 3);
	CheckHostFrames(RunHostSchedule(Counts, FHostFrameFunction(), 3), Counts, Expected);
}

TEST_CASE("UpdateGraphWithClusters.Hysteresis.BandKeepsState", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;
	FScopedHysteresisConfig HysteresisConfig(10, 5, 3);

	TArray<int32> Counts;
	TArray<bool> Expected;

	// On after 3 updates at 12.
	AddRepeated(Counts, 12, 4);
	Expected.Append({ false, false, false, true });

	// Counts in the band [5, 10): the instance keeps its clusters.
	Counts.Append({ 9, 5, 7, 9, 6, 5, 8 });
	AddRepeated(Expected, true, 7);

	// Below 5 for fewer than 3 updates in a row, twice: still on.
	Counts.Append({ 4, 4, 9, 4, 4, 12 });
	AddRepeated(Expected, true, 6);

	// Below 5 for 3 updates: off from the next update.
	Counts.Append({ 4, 4, 4, 9 });
	Expected.Append({ true, true, true, false });

	// Counts in the band: the instance stays without clusters.
	Counts.Append({ 5, 9, 6, 9, 7, 5 });
	AddRepeated(Expected, false, 6);

	// At 10 or more for fewer than 3 updates in a row: still off.
	Counts.Append({ 10, 11, 9, 10, 10, 4 });
	AddRepeated(Expected, false, 6);

	CheckHostFrames(RunHostSchedule(Counts), Counts, Expected);
}

TEST_CASE("UpdateGraphWithClusters.Hysteresis.Settings", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// DisableBelowNodes above EnableAtNodes is clamped to EnableAtNodes: no band, and no change on each update.
	// HysteresisUpdates 0 is clamped to 1.
	{
		FScopedHysteresisConfig HysteresisConfig(6, 100, 0);
		const TArray<int32> Counts = { 6, 6, 5, 5, 6, 7, 5 };
		CheckHostFrames(RunHostSchedule(Counts), Counts, { false, true, true, false, false, true, true });
	}

	// A change of a CVar through the console updates the clamped settings that the updates read.
	{
		FScopedHysteresisConfig HysteresisConfig(0, 0, 30);
		IConsoleVariable* EnableAtNodes = IConsoleManager::Get().FindConsoleVariable(TEXT("UAF.AnimNodeClusters.EnableAtNodes"));
		IConsoleVariable* DisableBelowNodes = IConsoleManager::Get().FindConsoleVariable(TEXT("UAF.AnimNodeClusters.DisableBelowNodes"));
		IConsoleVariable* HysteresisUpdates = IConsoleManager::Get().FindConsoleVariable(TEXT("UAF.AnimNodeClusters.HysteresisUpdates"));
		REQUIRE(EnableAtNodes != nullptr);
		REQUIRE(DisableBelowNodes != nullptr);
		REQUIRE(HysteresisUpdates != nullptr);

		EnableAtNodes->Set(10, ECVF_SetByCode);
		DisableBelowNodes->Set(20, ECVF_SetByCode);
		HysteresisUpdates->Set(100000, ECVF_SetByCode);
		CHECK(AnimNodeClusterHysteresisSettings.EnableAtNodes == 10u);
		CHECK(AnimNodeClusterHysteresisSettings.DisableBelowNodes == 10u);
		CHECK(AnimNodeClusterHysteresisSettings.NumUpdates == 65535u);

		EnableAtNodes->Set(-1, ECVF_SetByCode);
		HysteresisUpdates->Set(0, ECVF_SetByCode);
		CHECK(AnimNodeClusterHysteresisSettings.EnableAtNodes == 0u);
		CHECK(AnimNodeClusterHysteresisSettings.DisableBelowNodes == 0u);
		CHECK(AnimNodeClusterHysteresisSettings.NumUpdates == 1u);

		EnableAtNodes->Set(0, ECVF_SetByCode);
		DisableBelowNodes->Set(0, ECVF_SetByCode);
		HysteresisUpdates->Set(30, ECVF_SetByCode);
	}

	// DisableBelowNodes 0: never released.
	{
		FScopedHysteresisConfig HysteresisConfig(6, 0, 1);
		const TArray<int32> Counts = { 6, 4, 4, 4, 4 };
		CheckHostFrames(RunHostSchedule(Counts), Counts, { false, true, true, true, true });
	}

	// The hysteresis turns on during play: an instance keeps the clusters it has while its count does not fall below DisableBelowNodes, and an instance without clusters waits for its updates in a row.
	{
		FScopedHysteresisConfig HysteresisConfig(0, 0, 2);
		TArray<int32> Counts;
		AddRepeated(Counts, 7, 4);
		AddRepeated(Counts, 5, 4);
		const TArray<FHostFrame> Frames = RunHostSchedule(Counts, [](int32 Frame)
		{
			FScopedHysteresisConfig::Set(Frame >= 2 ? 6 : 0, 6, 2);
		});
		CheckHostFrames(Frames, Counts, { true, true, true, true, true, true, false, false });
	}
	{
		FScopedHysteresisConfig HysteresisConfig(0, 0, 2);
		TArray<int32> Counts;
		AddRepeated(Counts, 7, 6);
		const TArray<FHostFrame> Frames = RunHostSchedule(Counts, [](int32 Frame)
		{
			bEnableAnimNodeClusters = Frame >= 2;
			FScopedHysteresisConfig::Set(Frame >= 1 ? 6 : 0, 6, 2);
		});
		CheckHostFrames(Frames, Counts, { false, false, false, true, true, true });
	}
}

// ---------------------------------------------------------------------------
// Benchmarks
// ---------------------------------------------------------------------------

namespace UE::UAF::ClusterTests
{
	// A light node for the benchmarks. Its PreUpdate does a little work, it has a PostAnimOp, and it records nothing.
	class FBenchNode : public FUAFAnimNode
	{
	public:
		explicit FBenchNode(FUAFAnimGraphUpdateContext& Context)
			: FUAFAnimNode(Context)
		{
			InitializeAs<FBenchNode>(Context);
			SetPostAnimOp(&PostOp);
		}

		void BenchAddChild(const FUAFAnimNodePtr& Child)
		{
			AddChild(Child);
			PostOp = Tests::FUAFDummyPostAnimOp(GetNumChildren());
		}

		virtual float GetChildBlendWeight(int32 ChildIndex) const override
		{
			return 1.0f / float(GetNumChildren());
		}

		Tests::FUAFDummyPostAnimOp PostOp;
		float Accumulator = 0.0f;

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			Accumulator += Context.GetDeltaTime() * Context.GetTotalWeight();
		}
	};

	// When set, MakeBenchNode takes its nodes from this pool, from the end
	static TArray<FUAFAnimNodePtr>* GBenchNodePool = nullptr;

	static FUAFAnimNodePtr MakeBenchNode(FUAFAnimGraphUpdateContext& Context)
	{
		if (GBenchNodePool != nullptr && !GBenchNodePool->IsEmpty())
		{
			return GBenchNodePool->Pop(EAllowShrinking::No);
		}
		return MakeAnimNode<FBenchNode>(Context);
	}

	static FBenchNode* AsBench(const FUAFAnimNodePtr& Node)
	{
		return static_cast<FBenchNode*>(Node.GetReference());
	}

	static FUAFAnimNodePtr BuildBenchChain(FUAFAnimGraphUpdateContext& Context, int32 Length, FUAFAnimNodePtr Leaf = FUAFAnimNodePtr())
	{
		FUAFAnimNodePtr Head = Leaf ? Leaf : MakeBenchNode(Context);
		for (int32 Index = 1; Index < Length; ++Index)
		{
			FUAFAnimNodePtr Parent = MakeBenchNode(Context);
			AsBench(Parent)->BenchAddChild(Head);
			Head = Parent;
		}
		return Head;
	}

	static FUAFAnimNodePtr BuildBenchBlend(FUAFAnimGraphUpdateContext& Context, TConstArrayView<FUAFAnimNodePtr> Inputs)
	{
		FUAFAnimNodePtr Blend = MakeBenchNode(Context);
		for (const FUAFAnimNodePtr& Input : Inputs)
		{
			AsBench(Blend)->BenchAddChild(Input);
		}
		return Blend;
	}

	static FUAFAnimNodePtr BuildBenchBlendTree(FUAFAnimGraphUpdateContext& Context, int32 Depth)
	{
		if (Depth == 0)
		{
			return MakeBenchNode(Context);
		}
		return BuildBenchBlend(Context, { BuildBenchBlendTree(Context, Depth - 1), BuildBenchBlendTree(Context, Depth - 1) });
	}

	// A tree shaped like the GASP bots graph: modifiers over a layer stack, a blend stack with a transition between
	// two locomotion branches, each a few modifiers over a blend of players
	static FUAFAnimNodePtr BuildBenchGaspTree(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNodePtr LocoA = BuildBenchChain(Context, 3, BuildBenchBlend(Context, { MakeBenchNode(Context), MakeBenchNode(Context) }));
		FUAFAnimNodePtr LocoB = BuildBenchChain(Context, 2, MakeBenchNode(Context));
		FUAFAnimNodePtr Transition = BuildBenchBlend(Context, { LocoA, LocoB });
		FUAFAnimNodePtr BlendStack = BuildBenchChain(Context, 2, Transition);
		FUAFAnimNodePtr Overlay = BuildBenchChain(Context, 2, MakeBenchNode(Context));
		FUAFAnimNodePtr LayerStack = BuildBenchBlend(Context, { BlendStack, Overlay });
		return BuildBenchChain(Context, 5, LayerStack);
	}

	// The GASP-shaped tree with NumNodes nodes (at least 8), for the break-even of the cluster hysteresis.
	// From 16 nodes, it is the tree of BuildBenchGaspTree with more blend stack layers in the layer stack (9 nodes each), and modifiers on top to reach NumNodes.
	// 16 nodes gives the tree of BuildBenchGaspTree.
	// Below 16 nodes, it is the locomotion transition of one blend stack (8 nodes) under modifiers.
	static FUAFAnimNodePtr BuildBenchScaledGaspTree(FUAFAnimGraphUpdateContext& Context, int32 NumNodes)
	{
		check(NumNodes >= 8);
		const auto BuildTransition = [&Context]()
		{
			FUAFAnimNodePtr LocoA = BuildBenchChain(Context, 3, BuildBenchBlend(Context, { MakeBenchNode(Context), MakeBenchNode(Context) }));
			FUAFAnimNodePtr LocoB = BuildBenchChain(Context, 2, MakeBenchNode(Context));
			return BuildBenchBlend(Context, { LocoA, LocoB });
		};

		if (NumNodes < 16)
		{
			return BuildBenchChain(Context, NumNodes - 8 + 1, BuildTransition());
		}

		const int32 NumBlendStacks = (NumNodes - 4) / 9;
		const int32 NumModifiers = NumNodes - 3 - 9 * NumBlendStacks;
		TArray<FUAFAnimNodePtr> Layers;
		for (int32 Index = 0; Index < NumBlendStacks; ++Index)
		{
			Layers.Add(BuildBenchChain(Context, 2, BuildTransition()));
		}
		Layers.Add(BuildBenchChain(Context, 2, MakeBenchNode(Context)));
		FUAFAnimNodePtr LayerStack = BuildBenchBlend(Context, Layers);
		return BuildBenchChain(Context, NumModifiers + 1, LayerStack);
	}

	// Joins the subtrees with two-input blends, in a balanced tree.
	static FUAFAnimNodePtr BuildBenchBalancedBlends(FUAFAnimGraphUpdateContext& Context, TConstArrayView<FUAFAnimNodePtr> Subtrees)
	{
		if (Subtrees.Num() == 1)
		{
			return Subtrees[0];
		}
		const int32 Half = Subtrees.Num() / 2;
		return BuildBenchBlend(Context, { BuildBenchBalancedBlends(Context, Subtrees.Left(Half)), BuildBenchBalancedBlends(Context, Subtrees.RightChop(Half)) });
	}

	// A tree shaped like the crowd graphs, with NumNodes nodes (at least 2), for the break-even of the cluster hysteresis.
	// The crowd graph is a state tree node with one child above a sequence player: a pair of 2 nodes.
	// A larger tree joins K pairs with K - 1 two-input blends in a balanced tree (several state machines under blends).
	// To reach NumNodes exactly, up to two pairs are a player alone.
	static FUAFAnimNodePtr BuildBenchCrowdTree(FUAFAnimGraphUpdateContext& Context, int32 NumNodes)
	{
		check(NumNodes >= 2);
		const int32 NumPairs = (NumNodes + 3) / 3;
		const int32 NumLonePlayers = 3 * NumPairs - 1 - NumNodes;
		TArray<FUAFAnimNodePtr> Subtrees;
		for (int32 Index = 0; Index < NumPairs; ++Index)
		{
			FUAFAnimNodePtr Player = MakeBenchNode(Context);
			Subtrees.Add(Index < NumLonePlayers ? Player : BuildBenchChain(Context, 2, Player));
		}
		return BuildBenchBalancedBlends(Context, Subtrees);
	}

	static void BenchmarkTree(const char* TreeName, TFunctionRef<FUAFAnimNodePtr(FUAFAnimGraphUpdateContext&)> Build)
	{
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Root;
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.033f);
			Root = Build(Context);
		}

		BENCHMARK(std::string("UpdateGraph, ") + TreeName)
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.033f);
			return UpdateGraph(Context, *Root).Num();
		};

		for (const FClusterConfig& ClusterConfig : AllClusterConfigs)
		{
			FScopedClusterConfig ScopedConfig(ClusterConfig);

			// Form the clusters before we time the updates
			{
				FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.033f);
				UpdateGraphWithClusters(Context, *Root);
			}

			BENCHMARK(std::string("UpdateGraphWithClusters (") + ClusterConfig.ToString() + "), " + TreeName)
			{
				FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.033f);
				return UpdateGraphWithClusters(Context, *Root).Num();
			};
		}

		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
			Root = nullptr;
		}
	}

	// Updates many trees each frame, with their nodes in random places in memory, so that the nodes are not in cache
	// when the traversal reaches them. This is closer to a crowd than one tree that stays in cache.
	static TArray<FUAFAnimNodePtr> BuildManyTrees(FUAFAnimNodeReferenceCollector& GCReferences, int32 NumTrees, int32 NumNodesPerTree,
		TFunctionRef<FUAFAnimNodePtr(FUAFAnimGraphUpdateContext&)> Build)
	{
		TArray<FUAFAnimNodePtr> Roots;
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.033f);

			// Allocate all the nodes, then shuffle them, so the nodes of a tree are not next to each other
			TArray<FUAFAnimNodePtr> NodePool;
			NodePool.Reserve(NumTrees * NumNodesPerTree);
			for (int32 NodeIndex = 0; NodeIndex < NumTrees * NumNodesPerTree; ++NodeIndex)
			{
				NodePool.Add(MakeAnimNode<FBenchNode>(Context));
			}

			FRandomStream RandomStream(1234);
			for (int32 NodeIndex = NodePool.Num() - 1; NodeIndex > 0; --NodeIndex)
			{
				NodePool.Swap(NodeIndex, RandomStream.RandRange(0, NodeIndex));
			}

			GBenchNodePool = &NodePool;
			Roots.Reserve(NumTrees);
			for (int32 TreeIndex = 0; TreeIndex < NumTrees; ++TreeIndex)
			{
				Roots.Add(Build(Context));
			}
			GBenchNodePool = nullptr;

			CHECK(NodePool.IsEmpty());
			NodePool.Empty();
		}
		return Roots;
	}

	static void BenchmarkManyTrees(const char* TreeName, int32 NumTrees, int32 NumNodesPerTree, TFunctionRef<FUAFAnimNodePtr(FUAFAnimGraphUpdateContext&)> Build,
		TConstArrayView<FClusterConfig> ClusterConfigs = MakeArrayView(AllClusterConfigs))
	{
		FUAFAnimNodeReferenceCollector GCReferences;
		TArray<FUAFAnimNodePtr> Roots = BuildManyTrees(GCReferences, NumTrees, NumNodesPerTree, Build);

		const auto UpdateAll = [&GCReferences, &Roots](bool bWithClusters)
		{
			int32 NumAnimOps = 0;
			for (const FUAFAnimNodePtr& Root : Roots)
			{
				FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.033f);
				NumAnimOps += bWithClusters ? UpdateGraphWithClusters(Context, *Root).Num() : UpdateGraph(Context, *Root).Num();
			}
			return NumAnimOps;
		};

		const std::string Suffix = std::string(", ") + std::to_string(NumTrees) + " x " + TreeName;

		BENCHMARK(std::string("UpdateGraph") + Suffix)
		{
			return UpdateAll(false);
		};

		// Form the clusters once before we time the updates. The configurations do not change the clusters, so they
		// all use the same clusters at the same places in memory.
		{
			FScopedClusterConfig ScopedConfig(FClusterConfig{});
			UpdateAll(true);
		}

		for (const FClusterConfig& ClusterConfig : ClusterConfigs)
		{
			FScopedClusterConfig ScopedConfig(ClusterConfig);

			BENCHMARK(std::string("UpdateGraphWithClusters (") + ClusterConfig.ToString() + ")" + Suffix)
			{
				return UpdateAll(true);
			};
		}

		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
			Roots.Empty();
		}
	}

	// How BenchmarkHysteresisHost updates each tree in one frame.
	enum class EHostMode : uint8
	{
		// UpdateGraph, the direct call with clusters off.
		UpdateGraph,
		// UpdateGraphOfInstance with UAF.EnableAnimNodeClusters 0.
		HostClustersOff,
		// UpdateGraphOfInstance with UAF.EnableAnimNodeClusters 1 and the hysteresis on (EnableAtNodes 8, DisableBelowNodes 6).
		HostHysteresis,
		// UpdateGraphOfInstance with UAF.EnableAnimNodeClusters 1 and the hysteresis off.
		HostClustersOn,
		// UpdateGraphWithClusters, the direct call with clusters on.
		UpdateGraphWithClusters,
	};

	static const TCHAR* HostModeToString(EHostMode Mode)
	{
		switch (Mode)
		{
		case EHostMode::UpdateGraph:
			return TEXT("UpdateGraph (direct)");
		case EHostMode::HostClustersOff:
			return TEXT("UpdateGraphOfInstance, clusters off");
		case EHostMode::HostHysteresis:
			return TEXT("UpdateGraphOfInstance, clusters on, hysteresis 8/6");
		case EHostMode::HostClustersOn:
			return TEXT("UpdateGraphOfInstance, clusters on, hysteresis off");
		case EHostMode::UpdateGraphWithClusters:
			return TEXT("UpdateGraphWithClusters (direct)");
		}
		return TEXT("");
	}

	// Sets the cluster and hysteresis CVars of one EHostMode.
	static void SetHostModeConfig(EHostMode Mode)
	{
		bEnableAnimNodeClusters = Mode == EHostMode::HostHysteresis || Mode == EHostMode::HostClustersOn || Mode == EHostMode::UpdateGraphWithClusters;
		bSkipIdleAnimNodeClusterFrames = true;
		bPrefetchAnimNodeClusterMembers = true;
		AnimNodeClusterEnableAtNodes = Mode == EHostMode::HostHysteresis ? 8 : 0;
		AnimNodeClusterDisableBelowNodes = 6;
		AnimNodeClusterHysteresisUpdates = 30;
		UpdateAnimNodeClusterHysteresisSettings();
	}

	static double Percentile(TArray<double> Values, double Fraction)
	{
		Values.Sort();
		return Values[FMath::Clamp(int32(Fraction * double(Values.Num() - 1) + 0.5), 0, Values.Num() - 1)];
	}

	// Times one frame of NumTrees cold cache trees (see BenchmarkManyTrees) in each mode of Modes, on the same trees.
	// Each iteration times every mode once, in an order that rotates, so that a drift of the host or of the caches affects every mode alike.
	// The log gives, for each mode, the median time per tree, and the median and the 10th to 90th percentiles of its ratio to the first mode in the same iteration.
	// The modes must keep the trees in the same cluster state (all of them with clusters, or none), so that no mode changes the clusters of the next.
	static void BenchmarkHysteresisHost(const TCHAR* TreeName, int32 NumTrees, int32 NumNodesPerTree, TConstArrayView<EHostMode> Modes,
		TFunctionRef<FUAFAnimNodePtr(FUAFAnimGraphUpdateContext&)> Build, int32 NumIterations = 200)
	{
		check(Modes.Num() >= 2);

		// Restores the CVars after the benchmark.
		FScopedClusterConfig ScopedConfig(FClusterConfig{});
		FScopedHysteresisConfig ScopedHysteresis(0, 0, 30);

		FUAFAnimNodeReferenceCollector GCReferences;
		TArray<FUAFAnimNodePtr> Roots = BuildManyTrees(GCReferences, NumTrees, NumNodesPerTree, Build);
		TArray<FUAFAnimNodeClusterInstanceState> States;
		States.SetNum(NumTrees);

		const auto UpdateAll = [&GCReferences, &Roots, &States](EHostMode Mode)
		{
			int32 NumAnimOps = 0;
			for (int32 TreeIndex = 0; TreeIndex < Roots.Num(); ++TreeIndex)
			{
				FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.033f);
				FUAFAnimNode& Root = *Roots[TreeIndex];
				switch (Mode)
				{
				case EHostMode::UpdateGraph:
					NumAnimOps += UpdateGraph(Context, Root).Num();
					break;
				case EHostMode::UpdateGraphWithClusters:
					NumAnimOps += UpdateGraphWithClusters(Context, Root).Num();
					break;
				default:
					NumAnimOps += UpdateGraphOfInstance(Context, Root, States[TreeIndex]).Num();
					break;
				}
			}
			return NumAnimOps;
		};

		const auto CountUsingClusters = [&States]()
		{
			int32 NumUsingClusters = 0;
			for (const FUAFAnimNodeClusterInstanceState& State : States)
			{
				NumUsingClusters += State.bUsingClusters ? 1 : 0;
			}
			return NumUsingClusters;
		};

		// Let each mode settle: the hysteresis needs HysteresisUpdates updates to create or release clusters.
		for (const EHostMode Mode : Modes)
		{
			SetHostModeConfig(Mode);
			for (int32 Update = 0; Update < 62; ++Update)
			{
				UpdateAll(Mode);
			}
		}
		const int32 NumUsingClustersBefore = CountUsingClusters();

		TArray<TArray<double>> SecondsPerTree;
		TArray<TArray<double>> Ratios;
		SecondsPerTree.SetNum(Modes.Num());
		Ratios.SetNum(Modes.Num());
		int32 Sink = 0;
		TArray<double> IterationSeconds;
		IterationSeconds.SetNumZeroed(Modes.Num());
		for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			for (int32 Step = 0; Step < Modes.Num(); ++Step)
			{
				const int32 ModeIndex = (Iteration + Step) % Modes.Num();
				SetHostModeConfig(Modes[ModeIndex]);
				const uint64 StartCycles = FPlatformTime::Cycles64();
				Sink += UpdateAll(Modes[ModeIndex]);
				IterationSeconds[ModeIndex] = double(FPlatformTime::Cycles64() - StartCycles) * FPlatformTime::GetSecondsPerCycle64();
			}
			for (int32 ModeIndex = 0; ModeIndex < Modes.Num(); ++ModeIndex)
			{
				SecondsPerTree[ModeIndex].Add(IterationSeconds[ModeIndex] / double(NumTrees));
				Ratios[ModeIndex].Add(IterationSeconds[ModeIndex] / IterationSeconds[0]);
			}
		}

		// No mode changed the clusters of the trees.
		CHECK(CountUsingClusters() == NumUsingClustersBefore);
		CHECK(Sink > 0);

		UE_LOGF(LogTemp, Display, "BenchmarkHysteresisHost: %d x %ls, %d iterations, %d of %d instances use clusters",
			NumTrees, TreeName, NumIterations, NumUsingClustersBefore, NumTrees);
		for (int32 ModeIndex = 0; ModeIndex < Modes.Num(); ++ModeIndex)
		{
			UE_LOGF(LogTemp, Display, "BenchmarkHysteresisHost:   %-52ls median %8.1f ns/tree, ratio to %ls: median %.4f, p10 %.4f, p90 %.4f",
				HostModeToString(Modes[ModeIndex]), Percentile(SecondsPerTree[ModeIndex], 0.5) * 1.0e9, HostModeToString(Modes[0]),
				Percentile(Ratios[ModeIndex], 0.5), Percentile(Ratios[ModeIndex], 0.1), Percentile(Ratios[ModeIndex], 0.9));
		}

		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
			Roots.Empty();
		}
	}
}

TEST_CASE("UpdateGraphWithClusters.Benchmark", "[.][UAF][UAFAnimNode][benchmark]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	BenchmarkTree("chain of 64", [](FUAFAnimGraphUpdateContext& Context) { return BuildBenchChain(Context, 64); });
	BenchmarkTree("blend tree of 63", [](FUAFAnimGraphUpdateContext& Context) { return BuildBenchBlendTree(Context, 5); });
	BenchmarkTree("GASP-shaped tree", [](FUAFAnimGraphUpdateContext& Context) { return BuildBenchGaspTree(Context); });
}

TEST_CASE("UpdateGraphWithClusters.BenchmarkColdCache", "[.][UAF][UAFAnimNode][benchmark]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	// The GASP-shaped tree has 16 nodes
	BenchmarkManyTrees("GASP-shaped tree", 1024, 16, [](FUAFAnimGraphUpdateContext& Context) { return BuildBenchGaspTree(Context); });
	BenchmarkManyTrees("GASP-shaped tree", 16384, 16, [](FUAFAnimGraphUpdateContext& Context) { return BuildBenchGaspTree(Context); });
	BenchmarkManyTrees("blend tree of 63", 4096, 63, [](FUAFAnimGraphUpdateContext& Context) { return BuildBenchBlendTree(Context, 5); });
}

// The break-even of the cluster hysteresis: the cold cache benchmark on trees of 2 to 256 nodes, shaped like the crowd graphs and like the GASP graph.
// It runs in the default cluster configuration only.
// Each set holds about as many nodes as the 16384 GASP-shaped trees of BenchmarkColdCache.
// The ratio of the cluster row to the UpdateGraph row of a set is the cost of the clusters for that size and shape.
TEST_CASE("UpdateGraphWithClusters.BenchmarkBreakEven", "[.][UAF][UAFAnimNode][benchmark]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	constexpr int32 NumNodesPerSet = 16384 * 16;
	const FClusterConfig DefaultClusterConfig;
	for (const int32 NumNodes : { 2, 4, 8, 16, 32, 64, 128, 256 })
	{
		const std::string Name = std::string("crowd-shaped tree of ") + std::to_string(NumNodes);
		BenchmarkManyTrees(Name.c_str(), NumNodesPerSet / NumNodes, NumNodes, [NumNodes](FUAFAnimGraphUpdateContext& Context) { return BuildBenchCrowdTree(Context, NumNodes); },
			MakeArrayView(&DefaultClusterConfig, 1));
	}
	for (const int32 NumNodes : { 8, 16, 32, 64, 128, 256 })
	{
		const std::string Name = std::string("GASP-shaped tree of ") + std::to_string(NumNodes);
		BenchmarkManyTrees(Name.c_str(), NumNodesPerSet / NumNodes, NumNodes, [NumNodes](FUAFAnimGraphUpdateContext& Context) { return BuildBenchScaledGaspTree(Context, NumNodes); },
			MakeArrayView(&DefaultClusterConfig, 1));
	}
}

// The cost of the host path of the cluster hysteresis (UpdateGraphOfInstance), against direct calls of UpdateGraph and UpdateGraphWithClusters, on the cold cache trees.
// - Crowd-shaped trees of 2 nodes never reach EnableAtNodes 8, so the first three modes run the same traversal with no cluster, and their differences are the cost of the host path.
// - With clusters, the modes run the same cluster traversal: the GASP-shaped trees of 16 nodes reach EnableAtNodes, so with the hysteresis on they keep their clusters.
TEST_CASE("UpdateGraphWithClusters.BenchmarkHysteresisHost", "[.][UAF][UAFAnimNode][benchmark]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ClusterTests;

	const EHostMode NoClusterModes[] = { EHostMode::UpdateGraph, EHostMode::HostClustersOff, EHostMode::HostHysteresis };
	const EHostMode ClusterModes[] = { EHostMode::UpdateGraphWithClusters, EHostMode::HostClustersOn, EHostMode::HostHysteresis };
	const EHostMode CrowdClusterModes[] = { EHostMode::UpdateGraphWithClusters, EHostMode::HostClustersOn };

	const auto BuildCrowd = [](FUAFAnimGraphUpdateContext& Context) { return BuildBenchCrowdTree(Context, 2); };
	const auto BuildGasp = [](FUAFAnimGraphUpdateContext& Context) { return BuildBenchGaspTree(Context); };

	BenchmarkHysteresisHost(TEXT("crowd-shaped tree of 2"), 4096, 2, NoClusterModes, BuildCrowd, 2000);
	BenchmarkHysteresisHost(TEXT("crowd-shaped tree of 2"), 65536, 2, NoClusterModes, BuildCrowd);
	BenchmarkHysteresisHost(TEXT("crowd-shaped tree of 2"), 65536, 2, CrowdClusterModes, BuildCrowd);
	const EHostMode GaspNoClusterModes[] = { EHostMode::UpdateGraph, EHostMode::HostClustersOff };
	BenchmarkHysteresisHost(TEXT("GASP-shaped tree"), 16384, 16, GaspNoClusterModes, BuildGasp);
	BenchmarkHysteresisHost(TEXT("GASP-shaped tree"), 16384, 16, ClusterModes, BuildGasp);
}

#endif // UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
