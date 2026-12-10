// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AI/Navigation/NavigationTypes.h"
#include "AITestsCommon.h"
#include "MassCustomNavLinkTestTypes.h"
#include "MassNavMeshCustomNavLinkUtils.h"
#include "Translators/MassTransformHeightAboveFeetFragment.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCustomNavLinkTestTypes)

bool UMassNavLinkTestLink::OnLinkMoveStarted(UObject* PathComp, const FVector& DestPoint)
{
	MoveStartedCount++;
	return bCustomMove;
}

void UMassNavLinkTestLink::OnLinkMoveFinished(UObject* PathComp)
{
	MoveFinishedCount++;
	LastFinishedAgent = PathComp;
}

bool UMassNavLinkTestLink::IsLinkUsingCustomReachCondition(const UObject* PathComp) const
{
	return bUseCustomReachCondition;
}

bool UMassNavLinkTestLink::HasReachedLinkStart(const UObject* PathComp, const FVector& CurrentLocation, const FNavPathPoint& LinkStart,
	const FNavPathPoint& LinkEnd) const
{
	ReachAskedCount++;
	LastReachLocation = CurrentLocation;
	LastReachAgent = PathComp;
	return bReachedLinkStart;
}

struct FCustomLink_StartThenFinish : FAITestBase
{
	virtual bool InstantTest() override
	{
		UMassNavLinkTestLink* Link = NewAutoDestroyObject<UMassNavLinkTestLink>();
		UObject* Agent = NewAutoDestroyObject<UMassNavLinkTestAgent>();
		FMassNavMeshCustomNavLinkUse Use;

		AITEST_TRUE("A link that takes a custom move reports it", UE::MassNavigation::StartUsingCustomNavLink(Link, Agent, FVector(100.), Use));
		AITEST_TRUE("The link was told once", Link->MoveStartedCount == 1);
		AITEST_TRUE("The use records the link and the agent", Use.CustomNavLink.Get() == Link && Use.Agent.Get() == Agent);

		AITEST_TRUE("Finishing tells the link",
			UE::MassNavigation::FinishUsingCustomNavLink(Use, UE::MassNavigation::EGoneCustomNavLinkUse::Skip));
		AITEST_TRUE("The link is told once, with the agent that started", Link->MoveFinishedCount == 1 && Link->LastFinishedAgent.Get() == Agent);
		AITEST_TRUE("Finishing clears the use", Use.CustomNavLink.IsExplicitlyNull() && Use.Agent.IsExplicitlyNull());

		AITEST_FALSE("Finishing again tells nothing", UE::MassNavigation::FinishUsingCustomNavLink(Use, UE::MassNavigation::EGoneCustomNavLinkUse::Skip));
		AITEST_TRUE("The link is still told only once", Link->MoveFinishedCount == 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_StartThenFinish, "System.Mass.Navigation.NavMesh.CustomLink.StartThenFinish");

struct FCustomLink_RefusedMoveNotFinished : FAITestBase
{
	virtual bool InstantTest() override
	{
		UMassNavLinkTestLink* Link = NewAutoDestroyObject<UMassNavLinkTestLink>();
		Link->bCustomMove = false;
		UObject* Agent = NewAutoDestroyObject<UMassNavLinkTestAgent>();
		FMassNavMeshCustomNavLinkUse Use;

		AITEST_FALSE("A link that takes no custom move reports it", UE::MassNavigation::StartUsingCustomNavLink(Link, Agent, FVector(100.), Use));
		AITEST_TRUE("The link was still told", Link->MoveStartedCount == 1);
		AITEST_TRUE("Nothing is recorded to finish", Use.CustomNavLink.IsExplicitlyNull() && Use.Agent.IsExplicitlyNull());

		AITEST_FALSE("Finishing tells nothing", UE::MassNavigation::FinishUsingCustomNavLink(Use, UE::MassNavigation::EGoneCustomNavLinkUse::Skip));
		AITEST_TRUE("The link is never told it finished", Link->MoveFinishedCount == 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_RefusedMoveNotFinished, "System.Mass.Navigation.NavMesh.CustomLink.RefusedMoveNotFinished");

struct FCustomLink_FinishSkippedWhenGone : FAITestBase
{
	virtual bool InstantTest() override
	{
		// The objects to be gone aren't auto destroyed ones, as those are rooted, which objects marked as garbage can't be.
		UMassNavLinkTestLink* Link = NewAutoDestroyObject<UMassNavLinkTestLink>();
		UObject* GoneAgent = NewObject<UMassNavLinkTestAgent>();
		FMassNavMeshCustomNavLinkUse Use;
		AITEST_TRUE("The link took a custom move", UE::MassNavigation::StartUsingCustomNavLink(Link, GoneAgent, FVector(100.), Use));
		GoneAgent->MarkAsGarbage();
		AITEST_FALSE("A link isn't told once the agent is gone",
			UE::MassNavigation::FinishUsingCustomNavLink(Use, UE::MassNavigation::EGoneCustomNavLinkUse::Skip));
		AITEST_TRUE("The link was never told it finished", Link->MoveFinishedCount == 0);
		AITEST_TRUE("The use is cleared all the same", Use.CustomNavLink.IsExplicitlyNull() && Use.Agent.IsExplicitlyNull());

		UMassNavLinkTestLink* GoneLink = NewObject<UMassNavLinkTestLink>();
		UObject* Agent = NewAutoDestroyObject<UMassNavLinkTestAgent>();
		AITEST_TRUE("The other link took a custom move", UE::MassNavigation::StartUsingCustomNavLink(GoneLink, Agent, FVector(100.), Use));
		GoneLink->MarkAsGarbage();
		AITEST_FALSE("Nothing is told once the link is gone",
			UE::MassNavigation::FinishUsingCustomNavLink(Use, UE::MassNavigation::EGoneCustomNavLinkUse::Skip));
		AITEST_TRUE("The gone link was never told it finished", GoneLink->MoveFinishedCount == 0);
		AITEST_TRUE("The use is cleared", Use.CustomNavLink.IsExplicitlyNull() && Use.Agent.IsExplicitlyNull());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_FinishSkippedWhenGone, "System.Mass.Navigation.NavMesh.CustomLink.FinishSkippedWhenGone");

struct FCustomLink_FinishUntilCollected : FAITestBase
{
	virtual bool InstantTest() override
	{
		// The objects to be gone aren't auto destroyed ones, as those are rooted, which objects marked as garbage can't be.
		UMassNavLinkTestLink* Link = NewAutoDestroyObject<UMassNavLinkTestLink>();
		UObject* GoneAgent = NewObject<UMassNavLinkTestAgent>();
		FMassNavMeshCustomNavLinkUse Use;
		AITEST_TRUE("The link took a custom move", UE::MassNavigation::StartUsingCustomNavLink(Link, GoneAgent, FVector(100.), Use));
		GoneAgent->MarkAsGarbage();
		AITEST_TRUE("A link is still told while the agent is only marked as garbage",
			UE::MassNavigation::FinishUsingCustomNavLink(Use, UE::MassNavigation::EGoneCustomNavLinkUse::FinishUntilCollected));
		AITEST_TRUE("The link is told once, with that agent",
			Link->MoveFinishedCount == 1 && Link->LastFinishedAgent.Get(/*bEvenIfPendingKill*/true) == GoneAgent);
		AITEST_TRUE("The use is cleared", Use.CustomNavLink.IsExplicitlyNull() && Use.Agent.IsExplicitlyNull());

		UMassNavLinkTestLink* GoneLink = NewObject<UMassNavLinkTestLink>();
		UObject* Agent = NewAutoDestroyObject<UMassNavLinkTestAgent>();
		AITEST_TRUE("The other link took a custom move", UE::MassNavigation::StartUsingCustomNavLink(GoneLink, Agent, FVector(100.), Use));
		GoneLink->MarkAsGarbage();
		AITEST_TRUE("A link is still told while it is only marked as garbage",
			UE::MassNavigation::FinishUsingCustomNavLink(Use, UE::MassNavigation::EGoneCustomNavLinkUse::FinishUntilCollected));
		AITEST_TRUE("That link is told once", GoneLink->MoveFinishedCount == 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_FinishUntilCollected, "System.Mass.Navigation.NavMesh.CustomLink.FinishUntilCollected");

struct FCustomLink_ReachConditionAskedWithFeet : FAITestBase
{
	virtual bool InstantTest() override
	{
		UMassNavLinkTestLink* Link = NewAutoDestroyObject<UMassNavLinkTestLink>();
		UObject* Agent = NewAutoDestroyObject<UMassNavLinkTestAgent>();
		const FNavPathPoint LinkStart(FVector(100., 0., 0.));
		const FNavPathPoint LinkEnd(FVector(300., 0., 0.));
		const FVector TransformLocation(100., 0., 190.);
		FMassTransformHeightAboveFeetFragment HeightAboveFeet;
		HeightAboveFeet.Height = 90.f;

		AITEST_TRUE("A link that takes the agent as at its start says so",
			UE::MassNavigation::AskCustomNavLinkReach(Link, Agent, TransformLocation, &HeightAboveFeet, LinkStart, LinkEnd)
			== FMassNavMeshCustomNavLinkReachCheck::EResult::Reached);
		AITEST_TRUE("The link is asked with the agent", Link->ReachAskedCount == 1 && Link->LastReachAgent.Get() == Agent);
		AITEST_TRUE("The link is asked with the agent's feet", Link->LastReachLocation.Equals(FVector(100., 0., 100.)));

		Link->bReachedLinkStart = false;
		AITEST_TRUE("A link that doesn't take the agent as at its start says so",
			UE::MassNavigation::AskCustomNavLinkReach(Link, Agent, TransformLocation, &HeightAboveFeet, LinkStart, LinkEnd)
			== FMassNavMeshCustomNavLinkReachCheck::EResult::NotReached);

		UE::MassNavigation::AskCustomNavLinkReach(Link, Agent, TransformLocation, nullptr, LinkStart, LinkEnd);
		AITEST_TRUE("Without a height above feet, the transform is at the feet", Link->LastReachLocation.Equals(TransformLocation));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_ReachConditionAskedWithFeet, "System.Mass.Navigation.NavMesh.CustomLink.ReachConditionAskedWithFeet");

struct FCustomLink_NoCustomReachCondition : FAITestBase
{
	virtual bool InstantTest() override
	{
		UMassNavLinkTestLink* Link = NewAutoDestroyObject<UMassNavLinkTestLink>();
		Link->bUseCustomReachCondition = false;
		UObject* Agent = NewAutoDestroyObject<UMassNavLinkTestAgent>();

		AITEST_TRUE("A link without its own reach condition leaves the usual one",
			UE::MassNavigation::AskCustomNavLinkReach(Link, Agent, FVector::ZeroVector, nullptr, FNavPathPoint(), FNavPathPoint())
			== FMassNavMeshCustomNavLinkReachCheck::EResult::NoCustomCondition);
		AITEST_TRUE("Its reach condition isn't asked", Link->ReachAskedCount == 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCustomLink_NoCustomReachCondition, "System.Mass.Navigation.NavMesh.CustomLink.NoCustomReachCondition");
