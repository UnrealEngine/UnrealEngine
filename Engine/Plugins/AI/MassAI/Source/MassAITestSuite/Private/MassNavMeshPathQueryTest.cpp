// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIController.h"
#include "AITestsCommon.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "MassCustomNavLinkTestTypes.h"
#include "MassNavMeshPathQueryTestTypes.h"
#include "MassNavMeshPathQueryUtils.h"
#include "NavMesh/RecastNavMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNavMeshPathQueryTestTypes)

UMassPathQueryTestQuerierFilter::UMassPathQueryTestQuerierFilter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bInstantiateForQuerier = true;
}

void UMassPathQueryTestQuerierFilter::InitializeFilter(const ANavigationData& NavData, const UObject* Querier, FNavigationQueryFilter& Filter) const
{
	Super::InitializeFilter(NavData, Querier, Filter);
	LastQuerier = Querier;
}

#if WITH_RECAST

// The nav meshes and agents are made outside any world, so that nav data doesn't register with the editor world's navigation system.

struct FPathQuery_OwnerIsAgent : FAITestBase
{
	virtual bool InstantTest() override
	{
		ARecastNavMesh* NavMesh = NewAutoDestroyObject<ARecastNavMesh>();
		AActor* Agent = NewAutoDestroyObject<AActor>();
		AITEST_NOT_NULL("Nav mesh", NavMesh);
		AITEST_NOT_NULL("Agent", Agent);
		const UObject* NavigationSystem = NewAutoDestroyObject<UMassNavLinkTestAgent>();

		const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavigationSystem, *NavMesh, Agent, nullptr, FVector(0.),
			FVector(100., 0., 0.));
		AITEST_TRUE("Custom nav links are asked about the agent", Query.Owner.Get() == Agent);
		AITEST_TRUE("The query is on the nav data, from start to end",
			Query.NavData.Get() == NavMesh && Query.StartLocation == FVector(0.) && Query.EndLocation == FVector(100., 0., 0.));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathQuery_OwnerIsAgent, "System.Mass.Navigation.NavMesh.PathQuery.OwnerIsAgent");

struct FPathQuery_OwnerWithoutAgent : FAITestBase
{
	virtual bool InstantTest() override
	{
		ARecastNavMesh* NavMesh = NewAutoDestroyObject<ARecastNavMesh>();
		AITEST_NOT_NULL("Nav mesh", NavMesh);
		const UObject* NavigationSystem = NewAutoDestroyObject<UMassNavLinkTestAgent>();

		const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavigationSystem, *NavMesh, nullptr, nullptr, FVector(0.),
			FVector(100., 0., 0.));
		AITEST_TRUE("Without an agent, the navigation system asks", Query.Owner.Get() == NavigationSystem);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathQuery_OwnerWithoutAgent, "System.Mass.Navigation.NavMesh.PathQuery.OwnerWithoutAgent");

struct FPathQuery_NoFilterUsesDefault : FAITestBase
{
	virtual bool InstantTest() override
	{
		ARecastNavMesh* NavMesh = NewAutoDestroyObject<ARecastNavMesh>();
		AITEST_NOT_NULL("Nav mesh", NavMesh);
		const UObject* NavigationSystem = NewAutoDestroyObject<UMassNavLinkTestAgent>();

		const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavigationSystem, *NavMesh, nullptr, nullptr, FVector(0.),
			FVector(100., 0., 0.));
		AITEST_TRUE("Without a filter class, the query uses the nav data's default filter", Query.QueryFilter == NavMesh->GetDefaultQueryFilter());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathQuery_NoFilterUsesDefault, "System.Mass.Navigation.NavMesh.PathQuery.NoFilterUsesDefault");

struct FPathQuery_FilterClassApplied : FAITestBase
{
	virtual bool InstantTest() override
	{
		ARecastNavMesh* NavMesh = NewAutoDestroyObject<ARecastNavMesh>();
		AITEST_NOT_NULL("Nav mesh", NavMesh);
		const UObject* NavigationSystem = NewAutoDestroyObject<UMassNavLinkTestAgent>();

		const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavigationSystem, *NavMesh, nullptr,
			UMassPathQueryTestFilter::StaticClass(), FVector(0.), FVector(100., 0., 0.));
		AITEST_TRUE("The query has a filter", Query.QueryFilter.IsValid());
		AITEST_TRUE("It is the nav data's filter for the class",
			NavMesh->GetQueryFilter(UMassPathQueryTestFilter::StaticClass()) == Query.QueryFilter);
		AITEST_TRUE("It isn't the nav data's default filter", Query.QueryFilter != NavMesh->GetDefaultQueryFilter());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathQuery_FilterClassApplied, "System.Mass.Navigation.NavMesh.PathQuery.FilterClassApplied");

struct FPathQuery_FilterBuiltForAgent : FAITestBase
{
	virtual bool InstantTest() override
	{
		ARecastNavMesh* NavMesh = NewAutoDestroyObject<ARecastNavMesh>();
		AActor* Agent = NewAutoDestroyObject<AActor>();
		AITEST_NOT_NULL("Nav mesh", NavMesh);
		AITEST_NOT_NULL("Agent", Agent);
		const UObject* NavigationSystem = NewAutoDestroyObject<UMassNavLinkTestAgent>();

		const UMassPathQueryTestQuerierFilter* FilterObject = GetDefault<UMassPathQueryTestQuerierFilter>();
		FilterObject->LastQuerier.Reset();

		const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavigationSystem, *NavMesh, Agent,
			UMassPathQueryTestQuerierFilter::StaticClass(), FVector(0.), FVector(100., 0., 0.));
		AITEST_TRUE("The query has a filter", Query.QueryFilter.IsValid());
		AITEST_TRUE("It was made for the agent", FilterObject->LastQuerier.Get() == Agent);
		AITEST_FALSE("A filter made for each querier isn't kept by the nav data",
			NavMesh->GetQueryFilter(UMassPathQueryTestQuerierFilter::StaticClass()).IsValid());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathQuery_FilterBuiltForAgent, "System.Mass.Navigation.NavMesh.PathQuery.FilterBuiltForAgent");

struct FPathQuery_FilterBuiltWithoutAgent : FAITestBase
{
	virtual bool InstantTest() override
	{
		ARecastNavMesh* NavMesh = NewAutoDestroyObject<ARecastNavMesh>();
		AITEST_NOT_NULL("Nav mesh", NavMesh);
		const UObject* NavigationSystem = NewAutoDestroyObject<UMassNavLinkTestAgent>();

		const UMassPathQueryTestQuerierFilter* FilterObject = GetDefault<UMassPathQueryTestQuerierFilter>();
		FilterObject->LastQuerier.Reset();

		const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavigationSystem, *NavMesh, nullptr,
			UMassPathQueryTestQuerierFilter::StaticClass(), FVector(0.), FVector(100., 0., 0.));
		AITEST_TRUE("The query has a filter", Query.QueryFilter.IsValid());
		AITEST_TRUE("Without an agent, it was made for the navigation system", FilterObject->LastQuerier.Get() == NavigationSystem);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathQuery_FilterBuiltWithoutAgent, "System.Mass.Navigation.NavMesh.PathQuery.FilterBuiltWithoutAgent");

struct FPathQuery_FilterBuiltForPawnController : FAITestBase
{
	virtual bool InstantTest() override
	{
		ARecastNavMesh* NavMesh = NewAutoDestroyObject<ARecastNavMesh>();
		APawn* Pawn = NewAutoDestroyObject<APawn>();
		AAIController* Controller = NewAutoDestroyObject<AAIController>();
		AITEST_NOT_NULL("Nav mesh", NavMesh);
		AITEST_NOT_NULL("Pawn", Pawn);
		AITEST_NOT_NULL("Controller", Controller);
		Pawn->Controller = Controller;
		const UObject* NavigationSystem = NewAutoDestroyObject<UMassNavLinkTestAgent>();

		const UMassPathQueryTestQuerierFilter* FilterObject = GetDefault<UMassPathQueryTestQuerierFilter>();
		FilterObject->LastQuerier.Reset();

		const FPathFindingQuery Query = UE::MassNavigation::MakeAgentPathQuery(*NavigationSystem, *NavMesh, Pawn,
			UMassPathQueryTestQuerierFilter::StaticClass(), FVector(0.), FVector(100., 0., 0.));
		AITEST_TRUE("The filter was made for the pawn's controller, as an AI controller makes it", FilterObject->LastQuerier.Get() == Controller);
		AITEST_TRUE("Custom nav links are still asked about the pawn", Query.Owner.Get() == Pawn);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FPathQuery_FilterBuiltForPawnController, "System.Mass.Navigation.NavMesh.PathQuery.FilterBuiltForPawnController");

#endif // WITH_RECAST
