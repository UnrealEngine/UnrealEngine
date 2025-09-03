// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGBoneReduction.h"
#include "PVPCGData.h"
#include "Data/PCGBasePointData.h"
#include "Facades/PVBoneFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"

FPCGElementPtr UPVPCGBoneReductionSettings::CreateElement() const
{
	return MakeShared<FPVPCGBoneReductionElement>();
}

bool FPVPCGBoneReductionElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPCGBoneReductionElement::ExecuteInternal);

	check(InContext);

	const UPVPCGBoneReductionSettings* InputSettings = InContext->GetInputSettings<UPVPCGBoneReductionSettings>();
	check(InputSettings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVPCGData* InputData = Cast<UPVPCGData>(Input.Data))
		{
			FManagedArrayCollection SourceCollection = InputData->GetCollection();
			PV::Facades::FBoneFacade BoneFacadeConst = PV::Facades::FBoneFacade(SourceCollection);
			if (!BoneFacadeConst.IsValid())
			{
				PCGLog::LogErrorOnGraph(FText::FromString(TEXT("Can not reduce bones. Mesh data not available.")), InContext);
				return true;
			}

			FManagedArrayCollection OutCollection;
			SourceCollection.CopyTo(&OutCollection);

			PV::Facades::FBoneFacade BoneFacade = PV::Facades::FBoneFacade(OutCollection);
			UPVPCGData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVPCGData>(InContext);

			TArray<PV::Facades::FBoneNode> BoneNodes;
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
