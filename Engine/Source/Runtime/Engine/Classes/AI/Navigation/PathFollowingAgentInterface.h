// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/Interface.h"
#include "PathFollowingAgentInterface.generated.h"

struct FHitResult;

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UPathFollowingAgentInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

class IPathFollowingAgentInterface
{
	GENERATED_IINTERFACE_BODY()

	/** Called when pathfollowing agent is not able to move anymore */
	virtual void OnUnableToMove(const UObject& Instigator) PURE_VIRTUAL(IPathFollowingAgentInterface::OnUnableToMove, );
	
	/** Called when falling movement starts. */
	virtual void OnStartedFalling() {}

	/** Called when falling movement ends. */
	virtual void OnLanded() {}

	/** Called when movement is blocked by a collision with another actor.  */
	virtual void OnMoveBlockedBy(const FHitResult& BlockingImpact) {}

	/** Returns true if the agent is currently following a NavLink on their path */
	virtual bool IsFollowingNavLink() const
	{
		return false;
	}

	/**
	 * Called by a custom nav link the agent is using once the link's own move is done, e.g. after it moved the agent to the link end,
	 * to give control back to path following. CustomNavLink implements INavLinkCustomInterface, which Engine doesn't know.
	 */
	virtual void FinishUsingCustomNavLink(UObject* CustomNavLink) {}

	/** Returns the object this agent moves, e.g. a pawn, for code that only has the agent. Can be nullptr. */
	virtual UObject* GetMovedObject() const
	{
		return nullptr;
	}
};
