// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Vector.h"
#include "MassNavMeshNavigationFragments.h"
#include "Misc/NotNull.h"

class INavLinkCustomInterface;
class UObject;
struct FMassTransformHeightAboveFeetFragment;
struct FNavPathPoint;

/**
 * The calls a custom nav link gets from a Mass agent, as UPathFollowingComponent makes them for an actor. Links are game objects that run
 * game code, so these are for the game thread only, e.g. deferred commands, which resolve the link and the agent first.
 */
namespace UE::MassNavigation
{
	/**
	 * Asks CustomNavLink whether Agent has reached its start, with the agent's feet, as UPathFollowingComponent passes them.
	 * @param TransformLocation The entity's transform location, which HeightAboveFeet puts above its feet. Without HeightAboveFeet, at its feet.
	 * @return NoCustomCondition when the link has no reach condition of its own for Agent, so the usual one applies.
	 */
	MASSNAVMESHNAVIGATION_API FMassNavMeshCustomNavLinkReachCheck::EResult AskCustomNavLinkReach(
		TNotNull<const INavLinkCustomInterface*> CustomNavLink, TNotNull<const UObject*> Agent, const FVector& TransformLocation,
		const FMassTransformHeightAboveFeetFragment* HeightAboveFeet, const FNavPathPoint& LinkStart, const FNavPathPoint& LinkEnd);

	/**
	 * Starts Agent's move on CustomNavLink to DestPoint with OnLinkMoveStarted. Like UPathFollowingComponent, which forgets a link that returns
	 * false, only a link that takes a custom move is sent OnLinkMoveFinished, so only then OutUse records it for FinishUsingCustomNavLink.
	 * @param OutUse Overwritten. It must hold no custom move that hasn't been finished, as that link would never be told it finished;
	 *               an ensure reports one, which is still dropped.
	 * @return Whether the link took a custom move.
	 */
	MASSNAVMESHNAVIGATION_API bool StartUsingCustomNavLink(TNotNull<INavLinkCustomInterface*> CustomNavLink, TNotNull<UObject*> Agent,
		const FVector& DestPoint, FMassNavMeshCustomNavLinkUse& OutUse);

	/** What FinishUsingCustomNavLink does once the link or the agent has been destroyed. */
	enum class EGoneCustomNavLinkUse : uint8
	{
		/** Skip the call: links dereference the mover they are given, and keep only weak references to their movers. */
		Skip,
		/**
		 * Still make the call while both are only marked as garbage, not yet collected, e.g. right after game code that can destroy them ran,
		 * as the link may still hold the mover, e.g. in UNavLinkCustomComponent::MovingAgents.
		 */
		FinishUntilCollected
	};

	/**
	 * Finishes the custom move Use records with OnLinkMoveFinished, and clears Use.
	 * @param GoneUse Whether to skip the call once the link or the agent is gone, see EGoneCustomNavLinkUse.
	 * @return Whether the link was sent OnLinkMoveFinished.
	 */
	MASSNAVMESHNAVIGATION_API bool FinishUsingCustomNavLink(FMassNavMeshCustomNavLinkUse& Use, EGoneCustomNavLinkUse GoneUse);
}
