// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "UAFAnimNodeDescContainerTestTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescContainer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::AnimNodeDescContainerTests
{
	// Keeps a reference to its desc, as most nodes do, and records whether the desc is alive when it dies
	class FDescContainerTestNode : public FUAFModifierAnimNode
	{
	public:
		FDescContainerTestNode(FUAFAnimGraphUpdateContext& Context, const FUAFDescContainerTestDesc& InDesc)
			: FUAFModifierAnimNode(Context)
			, Desc(InDesc)
		{
			InitializeAs<FDescContainerTestNode>(Context);
			InitializeModifier(Context, InDesc);
			++NumConstructed;
		}

		virtual ~FDescContainerTestNode() override
		{
			bWasDescAliveAtDestruction = FUAFDescContainerTestDesc::GetLiveDescs().Contains(&Desc);
			++NumDestroyed;
		}

		static void ResetCounters()
		{
			NumConstructed = 0;
			NumDestroyed = 0;
			bWasDescAliveAtDestruction = false;
		}

		const FUAFDescContainerTestDesc& Desc;

		inline static int32 NumConstructed = 0;
		inline static int32 NumDestroyed = 0;
		inline static bool bWasDescAliveAtDestruction = false;
	};

	// Returns a desc for the test node, in a FInstancedStruct as a notify spawn request carries it
	FInstancedStruct MakeTestDesc(int32 Tag)
	{
		FInstancedStruct Desc;
		Desc.InitializeAs<FUAFDescContainerTestDesc>();
		Desc.GetMutable<FUAFDescContainerTestDesc>().Tag = Tag;
		return Desc;
	}
}

UE::UAF::FUAFAnimNodePtr FUAFDescContainerTestDesc::CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const
{
	return UE::UAF::MakeAnimNode<UE::UAF::AnimNodeDescContainerTests::FDescContainerTestNode>(Context, *this);
}

TEST_CASE("FUAFAnimNodeDescContainer.HoldsTheNodeMadeFromTheDesc", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::AnimNodeDescContainerTests;

	FDescContainerTestNode::ResetCounters();
	FUAFAnimNodeReferenceCollector GCReferences;
	FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);

	FInstancedStruct Desc = MakeTestDesc(7);
	const FUAFDescContainerTestDesc* DescMemory = Desc.GetPtr<FUAFDescContainerTestDesc>();

	const FUAFAnimNodePtr Container = MakeAnimNodeWithDesc(Context, MoveTemp(Desc));
	REQUIRE(Container.IsValid());
	REQUIRE(FDescContainerTestNode::NumConstructed == 1);

	// The container is a modifier, so it can take the place of the node in a chain of modifiers
	CHECK(Container->IsModifier());

	// The caller gave the desc away. The node reads the desc that the container owns, without a copy
	CHECK_FALSE(Desc.IsValid());
	const FUAFAnimNodePtr& Child = static_cast<const FUAFModifierAnimNode*>(Container.GetReference())->GetChild();
	REQUIRE(Child.IsValid());
	CHECK(Child->GetParent() == Container.GetReference());

	const FDescContainerTestNode* Node = static_cast<const FDescContainerTestNode*>(Child.GetReference());
	CHECK(&Node->Desc == DescMemory);
	CHECK(Node->Desc.Tag == 7);
}

TEST_CASE("FUAFAnimNodeDescContainer.KeepsTheDescUntilTheNodeIsDestroyed", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::AnimNodeDescContainerTests;

	FDescContainerTestNode::ResetCounters();
	FUAFAnimNodeReferenceCollector GCReferences;
	const FUAFDescContainerTestDesc* DescMemory = nullptr;

	{
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);

		FInstancedStruct Desc = MakeTestDesc(3);
		DescMemory = Desc.GetPtr<FUAFDescContainerTestDesc>();

		FUAFAnimNodePtr Container = MakeAnimNodeWithDesc(Context, MoveTemp(Desc));
		REQUIRE(FDescContainerTestNode::NumConstructed == 1);
		CHECK(FUAFDescContainerTestDesc::GetLiveDescs().Contains(DescMemory));

		// The update context destroys the container and its child when it ends
		Container = nullptr;
		CHECK(FDescContainerTestNode::NumDestroyed == 0);
	}

	// The context destroyed the node before the container, so the desc was still alive
	CHECK(FDescContainerTestNode::NumDestroyed == 1);
	CHECK(FDescContainerTestNode::bWasDescAliveAtDestruction);
	CHECK_FALSE(FUAFDescContainerTestDesc::GetLiveDescs().Contains(DescMemory));
}
