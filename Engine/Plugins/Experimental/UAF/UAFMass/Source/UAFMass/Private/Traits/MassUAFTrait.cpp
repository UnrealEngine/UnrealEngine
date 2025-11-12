// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassUAFTrait.h"

#include "Fragments/MassUAFFragment.h"
#include "MassEntityTemplateRegistry.h"
#include "MassEntityView.h"
#include "MassTranslator.h"
#include "Component/AnimNextComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassUAFTrait)

void UMassUAFTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	using namespace UE::UAF;

	FMassUAFFragment& UAFFragment = BuildContext.AddFragment_GetRef<FMassUAFFragment>();
	UAFFragment.Asset = Asset;
}