// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantFoliage.h"

#include "MegaPlantsModule.h"
#include "PCGMegaPlantData.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGStaticMeshResourceData.h"
#include "Facades/MegaPlantFoliageFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"

#if WITH_EDITOR
void UPCGMegaPlantFoliageSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPCGMegaPlantFoliageSettings, bOverrideFoliage))
	{
		DirtyCache();
	}
}
#endif

FPCGElementPtr UPCGMegaPlantFoliageSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantFoliageElement>();
}

bool FPCGMegaPlantFoliageElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantFoliageElement::Execute);

	check(InContext);

	const UPCGMegaPlantFoliageSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantFoliageSettings>();
	check(Settings);

	UPCGMegaPlantFoliageSettings* const MutableSettings = const_cast<UPCGMegaPlantFoliageSettings*>(Settings);
	check(MutableSettings);

	const TArray<FPCGTaggedData>& MegaPlantInputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	if (!MegaPlantInputs.IsEmpty())
	{
		if (const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(MegaPlantInputs[0].Data))
		{
			FManagedArrayCollection Collection = InputData->GetCollection();

			UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);

			MegaPlants::Facades::FFoliageFacade Facade(Collection);

			if (!Settings->bOverrideFoliage)
			{
				MutableSettings->FoliageMeshes.Empty();
				MutableSettings->bOverrideFoliage = false;
				for (int32 FoliageIndex = 0; FoliageIndex < Facade.NumFoliageNames(); ++FoliageIndex)
				{
					MutableSettings->FoliageMeshes.Emplace(FSoftObjectPath(Facade.GetFoliageName(FoliageIndex)));
				}
#if WITH_EDITOR
				MutableSettings->PostEditChange();
#endif
			}

			const int32 IterationLimit = FMath::Min(Settings->FoliageMeshes.Num(), Facade.NumFoliageNames());
			TArray<FString> FoliageNames;
			for (int32 i = 0; i < IterationLimit; ++i)
			{
				FoliageNames.Emplace(Settings->FoliageMeshes[i].ToString());
			}

			if (Settings->FoliageMeshes.Num() > Facade.NumFoliageNames())
			{
				UE_LOG(LogMegaPlants, Warning,
				       TEXT("Num of Foliage meshes specified is greater than the number of available entries, ignoring the last %d entries"),
				       Settings->FoliageMeshes.Num() - Facade.NumFoliageNames());
			}
			else if (Settings->FoliageMeshes.Num() < Facade.NumFoliageNames())
			{
				if (Settings->FoliageMeshes.Num() > 0)
				{
					UE_LOG(LogMegaPlants, Warning,
					       TEXT("Num of Foliage meshes specified is less than the number of available entries, repeating the last entry"));

					for (int32 i = Settings->FoliageMeshes.Num(); i < Facade.NumFoliageNames(); ++i)
					{
						FoliageNames.Emplace(Settings->FoliageMeshes.Last().ToString());
					}
				}
			}

			Facade.SetFoliageNames(FoliageNames);

			OutManagedArrayCollectionData->Initialize(MoveTemp(Collection));
			InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
		}
		else
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}
	}

	return true;
}
