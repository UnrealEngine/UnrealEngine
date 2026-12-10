// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNavigationUserTrait.h"
#include "Mass/EntityManager.h"
#include "MassCommonFragments.h"
#include "MassEntityTemplateRegistry.h"
#include "MassWorldUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNavigationUserTrait)

void UMassNavigationUserTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	if (!bRequestNavigation)
	{
		return;
	}

	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);

	BuildContext.RequireFragment<FTransformFragment>();

	const FConstSharedStruct NavigationInvokerFragment = EntityManager.GetOrCreateConstSharedFragment(NavigationInvokerParameters);
	BuildContext.AddConstSharedFragment(NavigationInvokerFragment);
}
