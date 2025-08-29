// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantFactory.h"
#include "Widgets/SMegaPlantCreateDialog.h"
#include "MegaPlant.h"

#define LOCTEXT_NAMESPACE "MegaPlantFactory"

UMegaPlantFactory::UMegaPlantFactory(const FObjectInitializer& ObjectInitializer)
: Super(ObjectInitializer)
{
	SupportedClass = UMegaPlant::StaticClass();
	bCreateNew = true;
	bEditAfterNew = false;
}

UObject* UMegaPlantFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* InContext,
	FFeedbackContext* Warn)
{
	UMegaPlant* NewMegaPlant;
	if (SampleMegaPlant)
	{
		NewMegaPlant = NewObject<UMegaPlant>(InParent, InClass, InName, InFlags, SampleMegaPlant);

		TObjectPtr<UMegaPlantGraph> SampleGraph = SampleMegaPlant->GetGraph();
		NewMegaPlant->CreateGraph(SampleGraph);
		
	}
	else
	{
		NewMegaPlant = NewObject<UMegaPlant>(InParent, InClass, InName, InFlags, InContext);
		NewMegaPlant->CreateGraph();	
	}
		
	return NewMegaPlant;
}

bool UMegaPlantFactory::ConfigureProperties()
{
	SampleMegaPlant = nullptr;
	
	const bool bPressedOk = SMegaPlantCreateDialog::OpenCreateModal(
		LOCTEXT("MegaPlantFactoryConfigureProperties", "Create MegaPlant"),
		SampleMegaPlant
	);
	return bPressedOk;
}

#undef LOCTEXT_NAMESPACE
