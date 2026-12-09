// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "Animation/MirrorDataTable.h"
#include "AnimNodes/UAFMirrorNode.h"
#include "Math/Axis.h"
#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/MemStack.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimNodes/IUAFRootMotionProvider.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"
#include "UAFAssetInstance.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Root motion consumers, such as the steering node, predict a clip's turn through IUAFRootMotionProvider.
// The mirror node mirrors the root motion delta in the pose, so the root motion it gives has to be mirrored the same way.

namespace UE::UAF::MirrorNodeRootMotionTests
{
	inline constexpr float DeltaTime = 1.0f / 30.0f;

	// The clip yaws and rolls while it moves on all three axes, so a reflection across any axis changes it.
	inline const FTransform ClipRootMotion(FRotator(0.0, 30.0, 10.0).Quaternion(), FVector(30.0, 20.0, 5.0));

	// A second clip that a transition below the mirror switches to.
	inline const FTransform SecondClipRootMotion(FRotator(0.0, -45.0, 0.0).Quaternion(), FVector(0.0, 40.0, 0.0));

	// The reflection written out by component, so the expectation doesn't reuse the code under test.
	// A reflection across an axis negates that axis of the translation and the other two axes of the rotation.
	[[nodiscard]] inline FTransform ReflectAcross(const FTransform& Transform, EAxis::Type Axis)
	{
		FVector Translation = Transform.GetTranslation();
		FQuat Rotation = Transform.GetRotation();
		switch (Axis)
		{
		case EAxis::X:
			Translation.X = -Translation.X;
			Rotation.Y = -Rotation.Y;
			Rotation.Z = -Rotation.Z;
			break;
		case EAxis::Y:
			Translation.Y = -Translation.Y;
			Rotation.X = -Rotation.X;
			Rotation.Z = -Rotation.Z;
			break;
		case EAxis::Z:
			Translation.Z = -Translation.Z;
			Rotation.X = -Rotation.X;
			Rotation.Y = -Rotation.Y;
			break;
		default:
			break;
		}
		return FTransform(Rotation, Translation, Transform.GetScale3D());
	}

	// Passes one input through, so a node with a child has a valid AnimOp.
	struct FTestPassThroughAnimOp : public FUAFAnimOp
	{
		UAF_DECLARE_ANIMOP(FTestPassThroughAnimOp)

		FTestPassThroughAnimOp()
			: FUAFAnimOp(1, 1)
		{
			InitializeAs<FTestPassThroughAnimOp>();
		}
	};

	// A leaf that plays a clip with root motion.
	// It records the segment it is asked for and counts the searches for its root motion and its timeline.
	// Clearing bGivesRootMotion stands in for a transition below the mirror to a node that gives no root motion.
	class FTestRootMotionLeafNode : public FUAFAnimNode, public IUAFRootMotionProvider
	{
	public:
		explicit FTestRootMotionLeafNode(FUAFAnimGraphUpdateContext& Context)
			: FUAFAnimNode(Context)
		{
			InitializeAs<FTestRootMotionLeafNode>(Context);
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}

		// IUAFRootMotionProvider impl
		virtual FTransform ExtractRootMotion(float StartTime, float InDeltaTime, bool bAllowLooping) const override
		{
			LastStartTime = StartTime;
			LastDeltaTime = InDeltaTime;
			bLastAllowLooping = bAllowLooping;
			return RootMotion;
		}

		virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override
		{
			if (Id == IUAFRootMotionProvider::InterfaceId)
			{
				++NumRootMotionSearches;
				if (bGivesRootMotion)
				{
					return static_cast<IUAFRootMotionProvider*>(this);
				}
			}
			else if (Id == IUAFAnimNodeTimeline::InterfaceId)
			{
				++NumTimelineSearches;
			}
			return FUAFAnimNode::GetInterface(Id, VisitorStack);
		}

		FTransform RootMotion = ClipRootMotion;
		bool bGivesRootMotion = true;
		int32 NumRootMotionSearches = 0;

		// The leaf gives no timeline, so every timeline search through a mirror misses here.
		int32 NumTimelineSearches = 0;

		mutable float LastStartTime = -1.0f;
		mutable float LastDeltaTime = -1.0f;
		mutable bool bLastAllowLooping = true;
	};

	// Holds one clip and switches to a second clip in its own PreUpdate, as a transition does.
	// The first clip is released, so a mirror above that kept it would read a destroyed node.
	class FTestSwitchNode : public FUAFAnimNode
	{
	public:
		explicit FTestSwitchNode(FUAFAnimGraphUpdateContext& Context)
			: FUAFAnimNode(Context)
		{
			InitializeAs<FTestSwitchNode>(Context);
			SetPostAnimOp(&PassThroughOp);
			AddChild(MakeAnimNode<FTestRootMotionLeafNode>(Context));
		}

		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			if (bSwitchToSecondClip && !bSwitched)
			{
				FUAFAnimNodePtr SecondClip = MakeAnimNode<FTestRootMotionLeafNode>(Context);
				static_cast<FTestRootMotionLeafNode*>(SecondClip.GetReference())->RootMotion = SecondClipRootMotion;
				SetChildAt(0, SecondClip);
				bSwitched = true;
			}
			FUAFAnimNode::PreUpdate(Context);
		}

		FTestPassThroughAnimOp PassThroughOp;
		bool bSwitchToSecondClip = false;
		bool bSwitched = false;
	};

	[[nodiscard]] inline TStrongObjectPtr<UMirrorDataTable> MakeMirrorDataTable(EAxis::Type MirrorAxis)
	{
		TStrongObjectPtr<UMirrorDataTable> MirrorDataTable(NewObject<UMirrorDataTable>(GetTransientPackage()));
		MirrorDataTable->RowStruct = FMirrorTableRow::StaticStruct();
		MirrorDataTable->MirrorAxis = MirrorAxis;
		return MirrorDataTable;
	}

	// Owns a mirror node over a child, with the desc and table the mirror reads.
	// BuildStacked puts a second mirror between them.
	// Anim nodes must be created, updated and destroyed inside a live update context, so each step opens one.
	struct FMirrorGraph
	{
		TStrongObjectPtr<UMirrorDataTable> MirrorDataTable;
		FUAFMirrorNodeDesc Desc;
		TStrongObjectPtr<UMirrorDataTable> InnerMirrorDataTable;
		FUAFMirrorNodeDesc InnerDesc;
		FUAFAssetInstance Instance;
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Root;

		// The node at the bottom of the graph, below every mirror.
		FUAFAnimNode* Child = nullptr;

		explicit FMirrorGraph(EAxis::Type MirrorAxis = EAxis::X)
			: MirrorDataTable(MakeMirrorDataTable(MirrorAxis))
		{
			Desc.MirrorDataTable = MirrorDataTable.Get();
		}

		~FMirrorGraph()
		{
			// Releasing the last reference outside a live update context asserts.
			FUAFAnimGraphUpdateContext Context(nullptr, &Instance, GCReferences, 0.0f);
			Child = nullptr;
			Root = nullptr;
		}

		template<typename ChildType = FTestRootMotionLeafNode>
		void Build()
		{
			FUAFAnimGraphUpdateContext Context(nullptr, &Instance, GCReferences, 0.0f);
			FUAFAnimNodePtr ChildNode = MakeAnimNode<ChildType>(Context);
			Child = ChildNode.GetReference();
			Root = MakeAnimNode<FUAFMirrorNode>(Context, Desc, ChildNode);
		}

		// Builds the mirror over a second mirror across InnerMirrorAxis, over a leaf.
		void BuildStacked(EAxis::Type InnerMirrorAxis)
		{
			InnerMirrorDataTable = MakeMirrorDataTable(InnerMirrorAxis);
			InnerDesc.MirrorDataTable = InnerMirrorDataTable.Get();

			FUAFAnimGraphUpdateContext Context(nullptr, &Instance, GCReferences, 0.0f);
			FUAFAnimNodePtr Leaf = MakeAnimNode<FTestRootMotionLeafNode>(Context);
			Child = Leaf.GetReference();
			FUAFAnimNodePtr InnerMirror = MakeAnimNode<FUAFMirrorNode>(Context, InnerDesc, Leaf);
			Root = MakeAnimNode<FUAFMirrorNode>(Context, Desc, InnerMirror);
		}

		void Update()
		{
			FUAFAnimGraphUpdateContext Context(nullptr, &Instance, GCReferences, DeltaTime);
			UpdateGraph(Context, *Root);
		}

		[[nodiscard]] FTestRootMotionLeafNode& GetLeaf()
		{
			return *static_cast<FTestRootMotionLeafNode*>(Child);
		}

		[[nodiscard]] const IUAFRootMotionProvider* FindRootMotionProvider() const
		{
			return Root->FindInterface<IUAFRootMotionProvider>();
		}
	};

	[[nodiscard]] inline FTransform Extract(const IUAFRootMotionProvider& RootMotionProvider)
	{
		return RootMotionProvider.ExtractRootMotion(0.0f, DeltaTime, true);
	}
}

TEST_CASE("UAFMirroring.MirrorNode.MirrorsPredictedRootMotion", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	// The mirror gives root motion whether or not it mirrors phase.
	const bool bShouldMirrorPhase = GENERATE(true, false);
	CAPTURE(bShouldMirrorPhase);

	FMirrorGraph Graph;
	Graph.Desc.bShouldMirrorPhase = bShouldMirrorPhase;
	Graph.Build();
	Graph.Update();

	const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
	REQUIRE(RootMotionProvider != nullptr);
	CHECK(Extract(*RootMotionProvider).Equals(ReflectAcross(ClipRootMotion, EAxis::X), 1.e-4));
}

TEST_CASE("UAFMirroring.MirrorNode.MirrorsPredictedRootMotionAcrossTheTablesAxis", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	const EAxis::Type MirrorAxis = GENERATE(EAxis::X, EAxis::Y, EAxis::Z);
	CAPTURE(static_cast<int32>(MirrorAxis));

	FMirrorGraph Graph(MirrorAxis);
	Graph.Build();
	Graph.Update();

	const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
	REQUIRE(RootMotionProvider != nullptr);
	CHECK(Extract(*RootMotionProvider).Equals(ReflectAcross(ClipRootMotion, MirrorAxis), 1.e-4));
}

TEST_CASE("UAFMirroring.MirrorNode.PassesTheRequestedSegmentToTheProvider", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	FMirrorGraph Graph;
	Graph.Build();
	Graph.Update();

	const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
	REQUIRE(RootMotionProvider != nullptr);
	static_cast<void>(RootMotionProvider->ExtractRootMotion(0.25f, 0.5f, false));

	const FTestRootMotionLeafNode& Leaf = Graph.GetLeaf();
	CHECK(Leaf.LastStartTime == 0.25f);
	CHECK(Leaf.LastDeltaTime == 0.5f);
	CHECK_FALSE(Leaf.bLastAllowLooping);
}

TEST_CASE("UAFMirroring.MirrorNode.PredictedRootMotionFollowsTheMirrorToggle", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	FMirrorGraph Graph;
	Graph.Build();
	Graph.Update();

	const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
	REQUIRE(RootMotionProvider != nullptr);

	// The mirror reads its toggle each update, and the pose stops mirroring with it.
	Graph.Desc.bShouldMirror.SetConstantValue(false);
	Graph.Update();
	CHECK(Extract(*RootMotionProvider).Equals(ClipRootMotion, 1.e-4));

	Graph.Desc.bShouldMirror.SetConstantValue(true);
	Graph.Update();
	CHECK(Extract(*RootMotionProvider).Equals(ReflectAcross(ClipRootMotion, EAxis::X), 1.e-4));
}

TEST_CASE("UAFMirroring.MirrorNode.PredictedRootMotionIsUnmirroredWhenThePoseKeepsIt", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	SECTION("Attributes off")
	{
		FMirrorGraph Graph;
		Graph.Desc.bShouldMirrorAttributes = false;
		Graph.Build();
		Graph.Update();

		const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
		REQUIRE(RootMotionProvider != nullptr);
		CHECK(Extract(*RootMotionProvider).Equals(ClipRootMotion, 1.e-4));
	}

	SECTION("No mirror data table")
	{
		FMirrorGraph Graph;
		Graph.Desc.MirrorDataTable = nullptr;
		Graph.Build();
		Graph.Update();

		const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
		REQUIRE(RootMotionProvider != nullptr);
		CHECK(Extract(*RootMotionProvider).Equals(ClipRootMotion, 1.e-4));
	}

	SECTION("Table added after the node was made without one")
	{
		// The node installed no AnimOp, so it mirrors no pose even once the desc has a table.
		FMirrorGraph Graph;
		Graph.Desc.MirrorDataTable = nullptr;
		Graph.Build();
		Graph.Desc.MirrorDataTable = Graph.MirrorDataTable.Get();
		Graph.Update();

		const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
		REQUIRE(RootMotionProvider != nullptr);
		CHECK(Extract(*RootMotionProvider).Equals(ClipRootMotion, 1.e-4));
	}
}

TEST_CASE("UAFMirroring.MirrorNode.GivesNoRootMotionWithoutAProviderBelow", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	FMirrorGraph Graph;
	Graph.Build();
	Graph.GetLeaf().bGivesRootMotion = false;
	Graph.Update();

	CHECK(Graph.FindRootMotionProvider() == nullptr);
}

TEST_CASE("UAFMirroring.MirrorNode.SkipsTheRootMotionSearchUntilAsked", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	FMirrorGraph Graph;
	Graph.Build();
	Graph.Update();
	Graph.Update();
	CHECK(Graph.GetLeaf().NumRootMotionSearches == 0);

	REQUIRE(Graph.FindRootMotionProvider() != nullptr);
	const int32 NumSearchesAfterQuery = Graph.GetLeaf().NumRootMotionSearches;

	Graph.Update();
	CHECK(Graph.GetLeaf().NumRootMotionSearches == NumSearchesAfterQuery + 1);
}

TEST_CASE("UAFMirroring.MirrorNode.FindsTheRootMotionProviderAgainEachUpdate", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	FMirrorGraph Graph;
	Graph.Build();
	Graph.Update();

	// A consumer keeps the provider it found, so the mirror must not keep a provider that is no longer below it.
	const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
	REQUIRE(RootMotionProvider != nullptr);

	Graph.GetLeaf().bGivesRootMotion = false;
	Graph.Update();
	CHECK(Extract(*RootMotionProvider).Equals(FTransform::Identity));

	Graph.GetLeaf().bGivesRootMotion = true;
	Graph.Update();
	CHECK(Extract(*RootMotionProvider).Equals(ReflectAcross(ClipRootMotion, EAxis::X), 1.e-4));
}

TEST_CASE("UAFMirroring.MirrorNode.FollowsATransitionBelowToTheNewProvider", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	FMirrorGraph Graph;
	Graph.Build<FTestSwitchNode>();
	Graph.Update();

	const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
	REQUIRE(RootMotionProvider != nullptr);
	CHECK(Extract(*RootMotionProvider).Equals(ReflectAcross(ClipRootMotion, EAxis::X), 1.e-4));

	// The switch replaces and releases the first clip after the mirror's PreUpdate, so only the mirror's PostUpdate sees the second clip.
	static_cast<FTestSwitchNode*>(Graph.Child)->bSwitchToSecondClip = true;
	Graph.Update();
	CHECK(Extract(*RootMotionProvider).Equals(ReflectAcross(SecondClipRootMotion, EAxis::X), 1.e-4));
}

TEST_CASE("UAFMirroring.MirrorNode.StackedMirrorsAcrossOneAxisCancel", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	FMirrorGraph Graph(EAxis::X);
	Graph.BuildStacked(EAxis::X);
	Graph.Update();

	const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
	REQUIRE(RootMotionProvider != nullptr);
	CHECK(Extract(*RootMotionProvider).Equals(ClipRootMotion, 1.e-4));
}

TEST_CASE("UAFMirroring.MirrorNode.StackedMirrorsCombineTheirReflections", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	FMirrorGraph Graph(EAxis::X);
	Graph.BuildStacked(EAxis::Y);
	Graph.Update();

	const IUAFRootMotionProvider* RootMotionProvider = Graph.FindRootMotionProvider();
	REQUIRE(RootMotionProvider != nullptr);
	CHECK(Extract(*RootMotionProvider).Equals(ReflectAcross(ReflectAcross(ClipRootMotion, EAxis::Y), EAxis::X), 1.e-4));
}

TEST_CASE("UAFMirroring.MirrorNode.StackedMirrorsSearchTheSubtreeOnceOnAMiss", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::MirrorNodeRootMotionTests;

	FMemMark MemMark(FMemStack::Get());

	// A mirror that falls through on a miss searches its subtree again, and each stacked mirror doubles that.
	FMirrorGraph Graph(EAxis::X);
	Graph.BuildStacked(EAxis::X);
	Graph.GetLeaf().bGivesRootMotion = false;
	Graph.Update();

	SECTION("Root motion")
	{
		const int32 NumSearchesBeforeQuery = Graph.GetLeaf().NumRootMotionSearches;
		CHECK(Graph.FindRootMotionProvider() == nullptr);
		CHECK(Graph.GetLeaf().NumRootMotionSearches == NumSearchesBeforeQuery + 1);
	}

	SECTION("Timeline")
	{
		// Both mirrors mirror phase, so both answer timeline searches when a timeline is below.
		REQUIRE(Graph.Desc.bShouldMirrorPhase);
		REQUIRE(Graph.InnerDesc.bShouldMirrorPhase);

		const int32 NumSearchesBeforeQuery = Graph.GetLeaf().NumTimelineSearches;
		CHECK(Graph.Root->FindInterface<IUAFAnimNodeTimeline>() == nullptr);
		CHECK(Graph.GetLeaf().NumTimelineSearches == NumSearchesBeforeQuery + 1);
	}
}
