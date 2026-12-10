// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavigationData.h"
#include "Templates/SubclassOf.h"

class AActor;
class UNavigationQueryFilter;
class UObject;

namespace UE::MassNavigation
{
	/**
	 * Makes the navmesh path query of a Mass agent from Start to End, as an AI controller makes its own.
	 * The querier, which custom nav links are asked about (IsLinkPathfindingAllowed) and a filter can depend on, is Agent, the entity's
	 * actor, rather than its controller: links that accept a controller can hand the move to a path following component, which Mass
	 * agents don't have. Without an actor, it is NavigationSystem.
	 * @param FilterClass Filter to use, built for Agent's controller when it is a pawn with one, as an AI controller builds it for itself,
	 *	otherwise for the querier. Without one, the nav data's default filter applies. Game thread only with one, as
	 *	building a filter can write the nav data's filter cache and run Blueprint.
	 */
	MASSNAVMESHNAVIGATION_API FPathFindingQuery MakeAgentPathQuery(const UObject& NavigationSystem, const ANavigationData& NavData,
		const AActor* Agent, TSubclassOf<UNavigationQueryFilter> FilterClass, const FVector& Start, const FVector& End);
} // UE::MassNavigation
