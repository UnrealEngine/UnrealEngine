// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Avoidance/MassAvoidanceTrait.h"
#include "Avoidance/MassAvoidanceFragments.h"
#include "MassEntityTemplateRegistry.h"
#include "MassMovementFragments.h"
#include "MassCommonFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationTypes.h"
#include "Engine/World.h"
#include "Mass/EntityUtils.h"
#include "MassWorldUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassAvoidanceTrait)


void UMassObstacleAvoidanceTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);

	BuildContext.RequireFragment<FAgentRadiusFragment>();
	BuildContext.AddFragment<FMassNavigationEdgesFragment>();
	BuildContext.RequireFragment<FTransformFragment>();
	BuildContext.RequireFragment<FMassVelocityFragment>();
	BuildContext.RequireFragment<FMassForceFragment>();
	BuildContext.RequireFragment<FMassMoveTargetFragment>();

	// GetValidated() clamps the two detection distances without a log. Report a clamped value here, where the path of the trait is known.
	UE_CLOGF(MovingParameters.ObstacleDetectionDistance > UE::MassAvoidance::MaxObstacleDetectionDistanceCm, LogMassNavigation, Warning
		, "%ls: ObstacleDetectionDistance (%.1f cm) is above the maximum. Using %.1f cm."
		, *GetPathName(), MovingParameters.ObstacleDetectionDistance, UE::MassAvoidance::MaxObstacleDetectionDistanceCm);
	UE_CLOGF(StandingParameters.GhostObstacleDetectionDistance > UE::MassAvoidance::MaxObstacleDetectionDistanceCm, LogMassNavigation, Warning
		, "%ls: GhostObstacleDetectionDistance (%.1f cm) is above the maximum. Using %.1f cm."
		, *GetPathName(), StandingParameters.GhostObstacleDetectionDistance, UE::MassAvoidance::MaxObstacleDetectionDistanceCm);

	const FMassMovingAvoidanceParameters MovingValidated = MovingParameters.GetValidated();
	const FConstSharedStruct MovingFragment = EntityManager.GetOrCreateConstSharedFragment(MovingValidated);
	BuildContext.AddConstSharedFragment(MovingFragment);

	const FMassStandingAvoidanceParameters StandingValidated = StandingParameters.GetValidated();
	const FConstSharedStruct StandingFragment = EntityManager.GetOrCreateConstSharedFragment(StandingValidated);
	BuildContext.AddConstSharedFragment(StandingFragment);
}
