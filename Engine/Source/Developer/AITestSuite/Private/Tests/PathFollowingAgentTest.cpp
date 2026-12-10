// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIController.h"
#include "AITestsCommon.h"
#include "AI/Navigation/PathFollowingAgentInterface.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/ScopeExit.h"
#include "PathFollowingAgentTestTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PathFollowingAgentTestTypes)

bool UPathFollowingAgentTestNavLink::OnLinkMoveStarted(UObject* PathComp, const FVector& DestPoint)
{
	MoveStartedCount++;
	return bCustomMove;
}

void UPathFollowingAgentTestNavLink::OnLinkMoveFinished(UObject* PathComp)
{
	MoveFinishedCount++;
	LastFinishedAgent = PathComp;
	if (OnMoveFinishedForTest)
	{
		OnMoveFinishedForTest();
	}

	// Only from the first call, so an agent that doesn't ignore the second finish fails the test instead of overflowing the stack.
	if (bFinishAgainOnMoveFinished && MoveFinishedCount == 1)
	{
		if (IPathFollowingAgentInterface* Agent = Cast<IPathFollowingAgentInterface>(PathComp))
		{
			Agent->FinishUsingCustomNavLink(this);
		}
	}
}

struct FAITest_PathFollowingAgent_FinishCustomNavLinkThroughInterface : FAITestBase
{
	virtual bool InstantTest() override
	{
		UPathFollowingAgentTestComponent* PathComp = NewAutoDestroyObject<UPathFollowingAgentTestComponent>();
		UPathFollowingAgentTestNavLink* Link = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		UPathFollowingAgentTestNavLink* OtherLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		IPathFollowingAgentInterface& Agent = *PathComp;

		PathComp->StartUsingCustomLinkForTest(*Link, FVector::ZeroVector);
		AITEST_TRUE("The link took over the move", Link->MoveStartedCount == 1);
		AITEST_TRUE("The link is in use", PathComp->GetCurrentCustomLinkOb() == Link);

		Agent.FinishUsingCustomNavLink(OtherLink);
		Agent.FinishUsingCustomNavLink(PathComp);
		Agent.FinishUsingCustomNavLink(nullptr);
		AITEST_TRUE("Another link, an object that isn't a link, or none doesn't finish the link",
			Link->MoveFinishedCount == 0 && OtherLink->MoveFinishedCount == 0);
		AITEST_TRUE("The link is still in use", PathComp->GetCurrentCustomLinkOb() == Link);

		Agent.FinishUsingCustomNavLink(Link);
		AITEST_TRUE("Finishing the link through the interface tells it once", Link->MoveFinishedCount == 1);
		AITEST_TRUE("The link is told by the path following component", Link->LastFinishedAgent.Get() == PathComp);
		AITEST_NULL("No link is in use after it finished", PathComp->GetCurrentCustomLinkOb());

		Agent.FinishUsingCustomNavLink(Link);
		AITEST_TRUE("Finishing a link that isn't in use does nothing", Link->MoveFinishedCount == 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAITest_PathFollowingAgent_FinishCustomNavLinkThroughInterface,
	"System.AI.Path Following Agent.Finish custom nav link through interface");

struct FAITest_PathFollowingAgent_LinkFinishingItselfAgain : FAITestBase
{
	virtual bool InstantTest() override
	{
		UPathFollowingAgentTestComponent* PathComp = NewAutoDestroyObject<UPathFollowingAgentTestComponent>();
		IPathFollowingAgentInterface& Agent = *PathComp;

		UPathFollowingAgentTestNavLink* FinishedLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		FinishedLink->bFinishAgainOnMoveFinished = true;
		PathComp->StartUsingCustomLinkForTest(*FinishedLink, FVector::ZeroVector);
		Agent.FinishUsingCustomNavLink(FinishedLink);
		AITEST_TRUE("A link finished through the interface is told once", FinishedLink->MoveFinishedCount == 1);
		AITEST_NULL("No link is in use after it finished", PathComp->GetCurrentCustomLinkOb());

		UPathFollowingAgentTestNavLink* ReplacedLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		UPathFollowingAgentTestNavLink* NextLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		ReplacedLink->bFinishAgainOnMoveFinished = true;
		PathComp->StartUsingCustomLinkForTest(*ReplacedLink, FVector::ZeroVector);
		PathComp->StartUsingCustomLinkForTest(*NextLink, FVector::ZeroVector);
		AITEST_TRUE("A link replaced by the next one is told once", ReplacedLink->MoveFinishedCount == 1);
		AITEST_TRUE("The next link is in use", PathComp->GetCurrentCustomLinkOb() == NextLink);

		NextLink->bFinishAgainOnMoveFinished = true;
		PathComp->OnPathFinished(EPathFollowingResult::Aborted, FPathFollowingResultFlags::None);
		AITEST_TRUE("A link in use when the path finishes is told once", NextLink->MoveFinishedCount == 1);
		AITEST_NULL("No link is in use after the path finished", PathComp->GetCurrentCustomLinkOb());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAITest_PathFollowingAgent_LinkFinishingItselfAgain, "System.AI.Path Following Agent.Link finishing itself again");

struct FAITest_PathFollowingAgent_LinkStartingAnotherMove : FAITestBase
{
	virtual bool InstantTest() override
	{
		UPathFollowingAgentTestComponent* PathComp = NewAutoDestroyObject<UPathFollowingAgentTestComponent>();
		int32 FinishedMoveCount = 0;
		const FDelegateHandle FinishedMoveHandle = PathComp->OnRequestFinished.AddLambda(
			[&FinishedMoveCount](FAIRequestID RequestId, const FPathFollowingResult& Result)
			{
				FinishedMoveCount++;
			});
		ON_SCOPE_EXIT
		{
			PathComp->OnRequestFinished.Remove(FinishedMoveHandle);
		};

		UPathFollowingAgentTestNavLink* FinishedLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		FAIRequestID LinkRequestId;
		FinishedLink->OnMoveFinishedForTest = [PathComp, &LinkRequestId]()
		{
			PathComp->StoreRequestIdForTest();
			LinkRequestId = PathComp->GetCurrentRequestId();
		};
		PathComp->StoreRequestIdForTest();
		PathComp->StartUsingCustomLinkForTest(*FinishedLink, FVector::ZeroVector);
		PathComp->OnPathFinished(EPathFollowingResult::Aborted, FPathFollowingResultFlags::None);
		AITEST_TRUE("The link in use when the path finishes is told once", FinishedLink->MoveFinishedCount == 1);
		AITEST_TRUE("The move the link started is kept",
			LinkRequestId.IsValid() && PathComp->GetCurrentRequestId().GetID() == LinkRequestId.GetID());
		AITEST_TRUE("The finished move isn't reported again on top of what the new request reported", FinishedMoveCount == 0);

		UPathFollowingAgentTestNavLink* ReplacedLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		UPathFollowingAgentTestNavLink* NextLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		ReplacedLink->OnMoveFinishedForTest = [PathComp]()
		{
			PathComp->StoreRequestIdForTest();
		};
		PathComp->StartUsingCustomLinkForTest(*ReplacedLink, FVector::ZeroVector);
		PathComp->StartUsingCustomLinkForTest(*NextLink, FVector::ZeroVector);
		AITEST_TRUE("A link replaced by the next one is told once", ReplacedLink->MoveFinishedCount == 1);
		AITEST_TRUE("The old move's next link isn't started for the move the link started", NextLink->MoveStartedCount == 0);
		AITEST_NULL("No link is in use", PathComp->GetCurrentCustomLinkOb());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAITest_PathFollowingAgent_LinkStartingAnotherMove, "System.AI.Path Following Agent.Link starting another move");

struct FAITest_PathFollowingAgent_LinkAbortingTheMove : FAITestBase
{
	virtual bool InstantTest() override
	{
		UPathFollowingAgentTestComponent* PathComp = NewAutoDestroyObject<UPathFollowingAgentTestComponent>();
		int32 FinishedMoveCount = 0;
		const FDelegateHandle FinishedMoveHandle = PathComp->OnRequestFinished.AddLambda(
			[&FinishedMoveCount](FAIRequestID RequestId, const FPathFollowingResult& Result)
			{
				FinishedMoveCount++;
			});
		ON_SCOPE_EXIT
		{
			PathComp->OnRequestFinished.Remove(FinishedMoveHandle);
		};
		const auto AbortMove = [PathComp]()
		{
			PathComp->AbortMove(*PathComp, FPathFollowingResultFlags::UserAbort, PathComp->GetCurrentRequestId());
		};

		UPathFollowingAgentTestNavLink* FinishedLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		FinishedLink->OnMoveFinishedForTest = AbortMove;
		PathComp->StoreRequestIdForTest();
		PathComp->SetMovingForTest();
		PathComp->StartUsingCustomLinkForTest(*FinishedLink, FVector::ZeroVector);
		PathComp->OnPathFinished(EPathFollowingResult::Success, FPathFollowingResultFlags::None);
		AITEST_TRUE("The link in use when the path finishes is told once", FinishedLink->MoveFinishedCount == 1);
		AITEST_FALSE("The move the link aborted stays aborted", PathComp->GetCurrentRequestId().IsValid());
		AITEST_TRUE("The move is reported finished once, by the abort", FinishedMoveCount == 1);

		UPathFollowingAgentTestNavLink* ReplacedLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		UPathFollowingAgentTestNavLink* NextLink = NewAutoDestroyObject<UPathFollowingAgentTestNavLink>();
		ReplacedLink->OnMoveFinishedForTest = AbortMove;
		PathComp->StoreRequestIdForTest();
		PathComp->SetMovingForTest();
		PathComp->StartUsingCustomLinkForTest(*ReplacedLink, FVector::ZeroVector);
		PathComp->StartUsingCustomLinkForTest(*NextLink, FVector::ZeroVector);
		AITEST_TRUE("A link replaced by the next one is told once", ReplacedLink->MoveFinishedCount == 1);
		AITEST_TRUE("The aborted move's next link isn't started", NextLink->MoveStartedCount == 0);
		AITEST_NULL("No link is in use", PathComp->GetCurrentCustomLinkOb());
		AITEST_TRUE("The aborted move is reported finished once", FinishedMoveCount == 2);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAITest_PathFollowingAgent_LinkAbortingTheMove, "System.AI.Path Following Agent.Link aborting the move");

struct FAITest_PathFollowingAgent_MovedObject : FAITestBase
{
	virtual bool InstantTest() override
	{
		UWorld& World = GetWorld();
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient;
		AAIController* Controller = World.SpawnActor<AAIController>(SpawnParameters);
		APawn* Pawn = World.SpawnActor<APawn>(SpawnParameters);
		ON_SCOPE_EXIT
		{
			if (Controller)
			{
				Controller->Destroy();
			}
			if (Pawn)
			{
				Pawn->Destroy();
			}
		};
		AITEST_NOT_NULL("Controller", Controller);
		AITEST_NOT_NULL("Pawn", Pawn);
		AITEST_NOT_NULL("Controller's path following component", Controller->GetPathFollowingComponent());

		const IPathFollowingAgentInterface& ControllerAgent = *Controller->GetPathFollowingComponent();
		AITEST_NULL("A controller without a pawn moves nothing", ControllerAgent.GetMovedObject());

		Controller->SetPawn(Pawn);
		AITEST_TRUE("A controller's path following component moves its pawn", ControllerAgent.GetMovedObject() == Pawn);

		// Not an auto destroyed object, which is rooted until teardown, as destroying the pawn marks it as garbage before that.
		const IPathFollowingAgentInterface& PawnAgent = *NewObject<UPathFollowingAgentTestComponent>(Pawn);
		AITEST_TRUE("A path following component owned by something else moves its owner", PawnAgent.GetMovedObject() == Pawn);

		const IPathFollowingAgentInterface& UnownedAgent = *NewAutoDestroyObject<UPathFollowingAgentTestComponent>();
		AITEST_NULL("A path following component without an owner moves nothing", UnownedAgent.GetMovedObject());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAITest_PathFollowingAgent_MovedObject, "System.AI.Path Following Agent.Moved object");
