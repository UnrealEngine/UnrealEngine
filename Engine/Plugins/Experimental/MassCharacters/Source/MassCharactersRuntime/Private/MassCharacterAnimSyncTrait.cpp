// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCharacterAnimSyncTrait.h"

#include "MassEntityTemplateRegistry.h"
#include "MassEntityUtils.h"
#include "MassEntityWorldUtils.h"
#include "MassRepresentationFragments.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterAnimSyncTrait)

void UMassCharacterAnimSyncTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	FMassCharacterAnimSyncParameters Params;
	Params.AnimSequenceToIndexOverrides = AnimSequenceToIndexOverrides;

	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);
	const FConstSharedStruct ParamsFragment = EntityManager.GetOrCreateConstSharedFragment(Params);
	BuildContext.AddConstSharedFragment(ParamsFragment);

	BuildContext.RequireFragment<FMassRepresentationAnimationFragment>();
}
