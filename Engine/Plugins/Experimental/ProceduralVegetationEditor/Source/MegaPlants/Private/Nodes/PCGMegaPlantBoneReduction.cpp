// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantBoneReduction.h"
#include "PCGMegaPlantData.h"
#include "Data/PCGBasePointData.h"
#include "Facades/MegaPlantBoneFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"

FPCGElementPtr UPCGMegaPlantBoneReductionSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantBoneReductionElement>();
}

bool FPCGMegaPlantBoneReductionElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantBoneReductionElement::ExecuteInternal);

	check(InContext);

	const UPCGMegaPlantBoneReductionSettings* InputSettings = InContext->GetInputSettings<UPCGMegaPlantBoneReductionSettings>();
	check(InputSettings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(Input.Data))
		{
			FManagedArrayCollection SourceCollection = InputData->GetCollection();
			MegaPlants::Facades::FBoneFacade BoneFacadeConst = MegaPlants::Facades::FBoneFacade(SourceCollection);
			if (!BoneFacadeConst.IsValid())
			{
				PCGLog::LogErrorOnGraph(FText::FromString(TEXT("Can not reduce bones. Mesh data not available.")), InContext);
				return true;
			}

			FManagedArrayCollection OutCollection;
			SourceCollection.CopyTo(&OutCollection);

			MegaPlants::Facades::FBoneFacade BoneFacade = MegaPlants::Facades::FBoneFacade(OutCollection);
			UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);

			TArray<MegaPlants::Facades::FBoneNode> BoneNodes;
			float ReductionStrength = InputSettings->Strength;
			BoneFacade.CreateBoneData(BoneNodes, ReductionStrength);
			BoneFacade.SetBoneDataToCollection(BoneNodes);
			
			OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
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
