// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavLinkCustomInterface.h"
#include "Navigation/PathFollowingComponent.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "PathFollowingAgentTestTypes.generated.h"

/**
 * Custom nav link for tests: counts the move calls it gets, and takes over the move when bCustomMove is set.
 * With bFinishAgainOnMoveFinished set, it finishes itself again through the agent interface from OnLinkMoveFinished.
 */
UCLASS()
class UPathFollowingAgentTestNavLink : public UObject, public INavLinkCustomInterface
{
	GENERATED_BODY()

public:
	virtual bool OnLinkMoveStarted(UObject* PathComp, const FVector& DestPoint) override;
	virtual void OnLinkMoveFinished(UObject* PathComp) override;

	bool bCustomMove = true;
	bool bFinishAgainOnMoveFinished = false;

	/** Called from OnLinkMoveFinished, e.g. to start or abort a move from there. */
	TFunction<void()> OnMoveFinishedForTest;
	int32 MoveStartedCount = 0;
	int32 MoveFinishedCount = 0;
	TWeakObjectPtr<UObject> LastFinishedAgent;
};

/** Path following component for tests that start using a custom nav link without following a path. */
UCLASS()
class UPathFollowingAgentTestComponent : public UPathFollowingComponent
{
	GENERATED_BODY()

public:
	void StartUsingCustomLinkForTest(INavLinkCustomInterface& CustomNavLink, const FVector& DestPoint)
	{
		StartUsingCustomLink(&CustomNavLink, DestPoint);
	}

	/** Stands in for a move request, which gives the component a new request id. */
	void StoreRequestIdForTest()
	{
		StoreRequestId();
	}

	/** Stands in for a move request that is being followed, which AbortMove needs. */
	void SetMovingForTest()
	{
		SetStatus(EPathFollowingStatus::Moving);
	}
};
