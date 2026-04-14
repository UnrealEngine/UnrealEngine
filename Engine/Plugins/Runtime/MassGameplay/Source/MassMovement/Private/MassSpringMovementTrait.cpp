// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassSpringMovementTrait.h"

#include "MassEntityTemplateRegistry.h"
#include "MassMovementFragments.h"
#include "MassSpringMovementFragments.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassSpringMovementTrait)

void USpringMovementTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	BuildContext.AddFragment<FSpringMovementRuntime>();

	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);
	const FConstSharedStruct SpringSettingsFragment = EntityManager.GetOrCreateConstSharedFragment(SpringSettings);
	BuildContext.AddConstSharedFragment(SpringSettingsFragment);
}

bool USpringMovementTrait::ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World, FAdditionalTraitRequirements& OutTraitRequirements) const
{
	if (BuildContext.HasTag<FMassCustomMovementTag>())
	{
		UE_LOG(LogMass, Warning, TEXT("%s: Spring movement apply will be skipped because a custom movement processor is active (FMassCustomMovementTag present). Spring update will still run for trajectory prediction."), *GetName());
	}

	return Super::ValidateTemplate(BuildContext, World, OutTraitRequirements);
}
