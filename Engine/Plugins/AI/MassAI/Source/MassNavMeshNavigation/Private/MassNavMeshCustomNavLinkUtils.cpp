// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNavMeshCustomNavLinkUtils.h"

#include "CoreGlobals.h"
#include "MassNavMeshNavigationUtils.h"
#include "Misc/AssertionMacros.h"
#include "NavLinkCustomInterface.h"
#include "UObject/Object.h"

namespace UE::MassNavigation
{
	FMassNavMeshCustomNavLinkReachCheck::EResult AskCustomNavLinkReach(TNotNull<const INavLinkCustomInterface*> CustomNavLink,
		TNotNull<const UObject*> Agent, const FVector& TransformLocation, const FMassTransformHeightAboveFeetFragment* HeightAboveFeet,
		const FNavPathPoint& LinkStart, const FNavPathPoint& LinkEnd)
	{
		check(IsInGameThread());
		if (!CustomNavLink->IsLinkUsingCustomReachCondition(Agent))
		{
			return FMassNavMeshCustomNavLinkReachCheck::EResult::NoCustomCondition;
		}

		return CustomNavLink->HasReachedLinkStart(Agent, GetAgentFeetLocation(HeightAboveFeet, TransformLocation), LinkStart, LinkEnd)
			? FMassNavMeshCustomNavLinkReachCheck::EResult::Reached
			: FMassNavMeshCustomNavLinkReachCheck::EResult::NotReached;
	}

	bool StartUsingCustomNavLink(TNotNull<INavLinkCustomInterface*> CustomNavLink, TNotNull<UObject*> Agent, const FVector& DestPoint,
		FMassNavMeshCustomNavLinkUse& OutUse)
	{
		check(IsInGameThread());
		ensureMsgf(!OutUse.CustomNavLink.IsValid() || !OutUse.Agent.IsValid(), TEXT("Custom move of %s on %s dropped without being finished"),
			*GetNameSafe(OutUse.Agent.Get()), *GetNameSafe(OutUse.CustomNavLink.Get()));
		OutUse = FMassNavMeshCustomNavLinkUse();
		if (!CustomNavLink->OnLinkMoveStarted(Agent, DestPoint))
		{
			return false;
		}

		OutUse.CustomNavLink = Cast<UObject>(static_cast<INavLinkCustomInterface*>(CustomNavLink));
		OutUse.Agent = static_cast<UObject*>(Agent);
		return true;
	}

	bool FinishUsingCustomNavLink(FMassNavMeshCustomNavLinkUse& Use, EGoneCustomNavLinkUse GoneUse)
	{
		check(IsInGameThread());
		const bool bEvenIfGarbage = GoneUse == EGoneCustomNavLinkUse::FinishUntilCollected;
		INavLinkCustomInterface* CustomNavLink = Cast<INavLinkCustomInterface>(Use.CustomNavLink.Get(bEvenIfGarbage));
		UObject* Agent = Use.Agent.Get(bEvenIfGarbage);
		Use = FMassNavMeshCustomNavLinkUse();
		if (CustomNavLink == nullptr || Agent == nullptr)
		{
			return false;
		}

		CustomNavLink->OnLinkMoveFinished(Agent);
		return true;
	}
}
