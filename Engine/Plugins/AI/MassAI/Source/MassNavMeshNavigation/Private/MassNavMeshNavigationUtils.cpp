// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNavMeshNavigationUtils.h"
#include "MassCommonTypes.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::MassNavigation
{
	bool ActivateActionStand(const UObject* Requester,
							 const FMassEntityHandle Entity,
							 const float DesiredSpeed,
							 FMassMoveTargetFragment& InOutMoveTarget,
							 FMassNavMeshShortPathFragment& OutShortPath)
	{
		OutShortPath.Reset();
		InOutMoveTarget.DistanceToGoal = 0.f;
		InOutMoveTarget.EntityDistanceToGoal = FMassMoveTargetFragment::UnsetDistance;
		InOutMoveTarget.DesiredSpeed.Set(0.f);
		
		if (!ensureMsgf(InOutMoveTarget.GetCurrentAction() == EMassMovementAction::Stand,
				TEXT("Expecting action 'Stand': Invalid action %s."), *UEnum::GetDisplayValueAsText(InOutMoveTarget.GetCurrentAction()).ToString()))
		{
			return false;
		}
		
		InOutMoveTarget.IntentAtGoal = EMassMovementAction::Stand;
		InOutMoveTarget.DesiredSpeed.Set(DesiredSpeed);
		
		UE_VLOG(Requester, LogMassNavigation, Log, TEXT("Entity [%s] successfully requested %s."), *Entity.DebugGetDescription(), *InOutMoveTarget.ToString());

		return true;
	}	
}
