// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowEditorOptions.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowEditorOptions)

UDataflowEditorOptions::UDataflowEditorOptions(class FObjectInitializer const& ObjectInitializer)
{
	ConstructionViewFOV = 75.0f;
	SimulationViewFOV = 75.0f;
	
	// The construction viewport often becomes overexposed in 2D with auto exposure turned on, so we default to fixed.
	// In the future we will add the ability to tweak the construction viewport profile and materials (UE-231612)
	bConstructionViewFixedExposure = true;

	bSimulationViewFixedExposure = false;
}

FName UDataflowEditorOptions::GetCategoryName() const
{
	return TEXT("Plugins");
}

#if WITH_EDITOR

FText UDataflowEditorOptions::GetSectionText() const
{
	return NSLOCTEXT("DataflowEditorPlugin", "DataflowEditorSettingsSection", "Dataflow Editor");
}

#endif
