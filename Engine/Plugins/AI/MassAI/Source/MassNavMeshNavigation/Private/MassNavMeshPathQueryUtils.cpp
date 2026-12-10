// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNavMeshPathQueryUtils.h"

#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "NavFilters/NavigationQueryFilter.h"

namespace UE::MassNavigation
{
	FPathFindingQuery MakeAgentPathQuery(const UObject& NavigationSystem, const ANavigationData& NavData, const AActor* Agent,
		TSubclassOf<UNavigationQueryFilter> FilterClass, const FVector& Start, const FVector& End)
	{
		const UObject* Querier = Agent ? static_cast<const UObject*>(Agent) : &NavigationSystem;

		// Built for whom an AI controller builds it, itself, as filters such as UFortNavigationFilter_Leash read the controller; otherwise
		// for the querier, as filters such as UFortNavigationFilter only add their costs when it has a world.
		FSharedConstNavQueryFilter QueryFilter;
		if (FilterClass)
		{
			check(IsInGameThread());
			const APawn* Pawn = Cast<const APawn>(Agent);
			const AController* Controller = Pawn ? Pawn->GetController() : nullptr;
			const UObject* FilterQuerier = Controller ? static_cast<const UObject*>(Controller) : Querier;
			QueryFilter = UNavigationQueryFilter::GetQueryFilter(NavData, FilterQuerier, FilterClass);
		}

		return FPathFindingQuery(Querier, NavData, Start, End, QueryFilter);
	}
} // UE::MassNavigation
