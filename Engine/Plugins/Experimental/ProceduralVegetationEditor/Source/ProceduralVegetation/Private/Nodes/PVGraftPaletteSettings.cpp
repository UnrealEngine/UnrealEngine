// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGraftPaletteSettings.h"

#include "ProceduralVegetationModule.h"
#include "DataTypes/PVGrafterPaletteData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVFoliageData.h"
#include "DataTypes/PVGrowthData.h"
#include "Facades/PVMetaInfoFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Helpers/PVDistributionHelper.h"
#include "PVCommon.h"

#define LOCTEXT_NAMESPACE "PVGraftPaletteSettings"

UPVGraftPaletteSettings::UPVGraftPaletteSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		GrafterInfos = { FPVFoliageAttributes{} };
	}
}

#if WITH_EDITOR
FLinearColor UPVGraftPaletteSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Growth;
}

FText UPVGraftPaletteSettings::GetCategoryOverride() const
{
	return PV::Categories::Growth;
}


FText UPVGraftPaletteSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Graft Palette");
}

FText UPVGraftPaletteSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Allows the user to visualize and graft skeletons. "
		"The user can add or remove graft skeletons."
		"\n\nPress Ctrl + L to lock/unlock node output"
	);
}
#endif

TArray<FPCGPinProperties> UPVGraftPaletteSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	if (GrafterInfos.Num() > 0)
	{
		for (int32 i = 0; i < GrafterInfos.Num(); i++)
		{
			FName PinName = FName(*FString::Printf(TEXT("Graft %d"), i + 1));
			FPCGPinProperties& Pin = Properties.Emplace_GetRef(PinName, GetInputPinTypeIdentifier());
			Pin.bAllowMultipleData = false;
		}
	}

	return Properties;
}

FPCGDataTypeIdentifier UPVGraftPaletteSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrafterPalette::AsId()};
}

FPCGDataTypeIdentifier UPVGraftPaletteSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrowth::AsId()};;
}

FPCGElementPtr UPVGraftPaletteSettings::CreateElement() const
{
	return MakeShared<FPVGraftPaletteElement>();
}

bool FPVGraftPaletteElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGraftPaletteElement::Execute);

	check(InContext);

	const UPVGraftPaletteSettings* Settings = InContext->GetInputSettings<UPVGraftPaletteSettings>();
	check(Settings);

	TArray<TObjectPtr<UPVGrowthData>> GrowthDataElements;

	const TArray<FPCGPinProperties> InputPins = Settings->AllInputPinProperties();
	const int32 NumOfInputPins = InputPins.Num();
	for (int32 PinIndex = 0; PinIndex < NumOfInputPins; PinIndex++)
	{
		const FName PinName = InputPins[PinIndex].Label;
		const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PinName);

		if (Inputs.IsEmpty())
		{
			continue;
		}

		const UPVGrowthData* InGrowthData = Cast<UPVGrowthData>(Inputs[0].Data);
		if (!InGrowthData)
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}

		UPVGrowthData* NewGrowthDataElement = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

		FManagedArrayCollection OutCopy;
		InGrowthData->GetCollection().CopyTo(&OutCopy);

		if (Settings->GrafterInfos.IsValidIndex(PinIndex))
		{
			PV::Facades::FMetaInfoFacade Facade(OutCopy);
			const auto& Attributes = Settings->GrafterInfos[PinIndex];
			Facade.SetGraftAttributes({
				.Light = Attributes.Light,
				.UpAlignment = Attributes.UpAlignment,
				.Health = Attributes.Health,
				.Tip = Attributes.Tip
			});
		}

		NewGrowthDataElement->Initialize(MoveTemp(OutCopy));
		GrowthDataElements.Add(NewGrowthDataElement);
	}

	UPVGrafterPaletteData* OutPalette = FPCGContext::NewObject_AnyThread<UPVGrafterPaletteData>(InContext);
	OutPalette->Initialize(MoveTemp(GrowthDataElements));

	InContext->OutputData.TaggedData.Emplace(OutPalette);

	return true;
}

#undef LOCTEXT_NAMESPACE
