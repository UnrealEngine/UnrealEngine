// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "PVFoliageDistributorSettings.h"
#include "PVCommon.h"
#include "DataTypes/PVDistributionSettingsData.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVMeshData.h"
#include "DataTypes/PVFoliageMeshData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVFoliageData.h"
#include "Facades/PVFoliageConditionFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Helpers/PVHormoneDistributionHelper.h"
 
#define LOCTEXT_NAMESPACE "PVFoliageDistributorSettings"
 
#if WITH_EDITOR
FText UPVFoliageDistributorSettings::GetDefaultNodeTitle() const 
{ 
	return LOCTEXT("NodeTitle", "Foliage Distributor"); 
}
 
FText UPVFoliageDistributorSettings::GetNodeTooltipText() const 
{ 
	return LOCTEXT("NodeTooltip", 
		"Allows the user to customize the distribution of the foliage. \n"
		"Ethylene plays a key role in plant aging and leaf abscission (falling).\n"
		"EthyleneThreshold: Defines how sensitive the procedural system is to \"ethylene levels.\"\n"
		"\tHigher Threshold = more buds/branches retained, making the plant denser and bushier.\n"
		"\tLower Threshold = fewer buds/branches retained, resulting in a sparser, pruned structure."
		"\n\nPress Ctrl + L to lock/unlock node output"
	); 
}
#endif
 
UPVFoliageDistributorSettings::UPVFoliageDistributorSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		FRichCurve* RichCurve = HormoneBasedSettings.InstanceSpacingRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle0 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle1 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle0, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle1, RCIM_Linear);
 
		RichCurve = HormoneBasedSettings.ScaleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle2 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle3 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle2, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle3, RCIM_Linear);
 
		RichCurve = HormoneBasedSettings.AxilAngleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle4 = RichCurve->AddKey(0.0f, 1.0f);
		const FKeyHandle Handle5 = RichCurve->AddKey(1.0f, 0.5f);
		RichCurve->SetKeyInterpMode(Handle4, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle5, RCIM_Linear);
		
		RichCurve = ParametricSettings.SpacingRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle6 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle7 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle6, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle7, RCIM_Linear);

		RichCurve = ParametricSettings.AxilAngleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle8 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle9 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle8, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle9, RCIM_Linear);

		RichCurve = ParametricSettings.ScaleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle10 = RichCurve->AddKey(0.0f, 1.0f);
		const FKeyHandle Handle11 = RichCurve->AddKey(1.0f, 0.25f);
		RichCurve->SetKeyInterpMode(Handle10, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle11, RCIM_Linear);
	}
}
 
TArray<FPCGPinProperties> UPVFoliageDistributorSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties = Super::InputPinProperties();
	
	FPCGPinProperties& PhyllotaxyPin = Properties.Emplace_GetRef(PV::Pins::FoliageDistributorFoliageInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoFoliage::AsId()});
	PhyllotaxyPin.SetAllowMultipleConnections(false);
	PhyllotaxyPin.SetRequiredPin();

	FPCGPinProperties& ParametricPin = Properties.Emplace_GetRef(PV::Pins::DistributionParametricSettingsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionParametricSettings::AsId() });
	ParametricPin.SetAllowMultipleConnections(false);
	ParametricPin.SetAdvancedPin();

	FPCGPinProperties& HormoneBasedPin = Properties.Emplace_GetRef(PV::Pins::DistributionHormoneBasedSettingsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionHormoneBasedSettings::AsId() });
	HormoneBasedPin.SetAllowMultipleConnections(false);
	HormoneBasedPin.SetAdvancedPin();

	FPCGPinProperties& VectorPin = Properties.Emplace_GetRef(PV::Pins::DistributionVectorSettingsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionVectorSettings::AsId() });
	VectorPin.SetAllowMultipleConnections(false);
	VectorPin.SetAdvancedPin();

	FPCGPinProperties& ConditionsPin = Properties.Emplace_GetRef(PV::Pins::DistributionConditionSettingsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionConditionSettings::AsId() });
	ConditionsPin.SetAllowMultipleConnections(false);
	ConditionsPin.SetAdvancedPin();

	return Properties;
}
 
FPCGDataTypeIdentifier UPVFoliageDistributorSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}
 
FPCGDataTypeIdentifier UPVFoliageDistributorSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoFoliageMesh::AsId() };
}
 
FPCGElementPtr UPVFoliageDistributorSettings::CreateElement() const
{
	return MakeShared<FPVFoliageDistributorElement>();
}
 
bool FPVFoliageDistributorElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVFoliageDistributorElement::Execute);
 
	check(InContext);
 
	const UPVFoliageDistributorSettings* Settings = InContext->GetInputSettings<UPVFoliageDistributorSettings>();
	check(Settings);

	FPVDistributionParametricParams   ParametricSettings   = Settings->ParametricSettings;
	FPVDistributionHormoneBasedParams HormoneBasedSettings = Settings->HormoneBasedSettings;
	FPVDistributionVectorParams       VectorSettings       = Settings->VectorSettings;
	FPVDistributionConditionParams    ConditionSettings    = Settings->ConditionSettings;

	for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::DistributionParametricSettingsInputLabel))
	{
		if (const UPVDistributionParametricSettingsData* Data = Cast<UPVDistributionParametricSettingsData>(TaggedData.Data))
		{
			ParametricSettings = Data->Params;
		}
	}

	for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::DistributionHormoneBasedSettingsInputLabel))
	{
		if (const UPVDistributionHormoneBasedSettingsData* Data = Cast<UPVDistributionHormoneBasedSettingsData>(TaggedData.Data))
		{
			HormoneBasedSettings = Data->Params;
		}
	}

	for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::DistributionVectorSettingsInputLabel))
	{
		if (const UPVDistributionVectorSettingsData* Data = Cast<UPVDistributionVectorSettingsData>(TaggedData.Data))
		{
			VectorSettings = Data->Params;
		}
	}

	for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::DistributionConditionSettingsInputLabel))
	{
		if (const UPVDistributionConditionSettingsData* Data = Cast<UPVDistributionConditionSettingsData>(TaggedData.Data))
		{
			ConditionSettings = Data->Params;
		}
	}

	FManagedArrayCollection FoliageCollection;
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PV::Pins::FoliageDistributorFoliageInputLabel))
	{
		if(const UPVFoliageData* FoliageData = Cast<UPVFoliageData>(Input.Data))
		{
			FoliageCollection = FoliageData->GetCollection();
		}		
	}
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPVMeshData* InputData = Cast<UPVMeshData>(Input.Data))
		{
			FManagedArrayCollection Collection = InputData->GetCollection();
			
			UPVFoliageMeshData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVFoliageMeshData>(InContext);
			
			if (Settings->Mode == EPVDistributionSettingsMode::HormoneBasedSettings)
			{
				const FHormoneSettings::FDistributionSettings DistributionSettings = {
					.EthyleneThreshold = HormoneBasedSettings.EthyleneThreshold,
					.InstanceSpacing = HormoneBasedSettings.InstanceSpacing,
					.InstanceSpacingRamp = &HormoneBasedSettings.InstanceSpacingRamp,
					.InstanceSpacingRampEffect = HormoneBasedSettings.InstanceSpacingRampEffect,
					.MaxPerBranch = HormoneBasedSettings.MaxPerBranch
				};
 
				const FHormoneSettings::FScaleSettings ScaleSettings = {
					.BaseScale = HormoneBasedSettings.BaseScale,
					.BranchScaleImpact = HormoneBasedSettings.BranchScaleImpact,
					.MinScale = HormoneBasedSettings.MinScale,
					.MaxScale = HormoneBasedSettings.MaxScale,
					.RandomScaleMin = HormoneBasedSettings.RandomScaleMin,
					.RandomScaleMax = HormoneBasedSettings.RandomScaleMax,
					.ScaleRamp = &HormoneBasedSettings.ScaleRamp
				};
 
				const FHormoneSettings::FAxilSettings AxilSettings = {
					.OverrideAxilAngle = HormoneBasedSettings.OverrideAxilAngle,
					.AxilAngle = HormoneBasedSettings.AxilAngle,
					.AxilAngleRamp = &HormoneBasedSettings.AxilAngleRamp,
					.AxilAngleRampUpperValue = HormoneBasedSettings.AxilAngleRampUpperValue,
					.AxilAngleRampEffect = HormoneBasedSettings.AxilAngleRampEffect
				};
 
				const FHormoneSettings::FPhyllotaxySettings PhyllotaxySettings = {
					.PhyllotaxyType = HormoneBasedSettings.PhyllotaxyType,
					.PhyllotaxyFormation = HormoneBasedSettings.PhyllotaxyFormation,
					.MinimumNodeBuds = HormoneBasedSettings.MinimumNodeBuds,
					.MaximumNodeBuds = HormoneBasedSettings.MaximumNodeBuds,
					.PhyllotaxyAdditionalAngle = HormoneBasedSettings.PhyllotaxyAdditionalAngle,
					.ResetPhyllotaxy = HormoneBasedSettings.ResetPhyllotaxy,
					.PhyllotaxyOffset = HormoneBasedSettings.PhyllotaxyOffset
				};

				PVE_PARAM_DEBUG_INIT(Settings, OutManagedArrayCollectionData);
	
				FPVFoliage::DistributeFoliageWithHormoneBasedSettings(
					Collection, 
					FoliageCollection, 
					DistributionSettings, 
					ScaleSettings, 
					AxilSettings,
					PhyllotaxySettings,
					VectorSettings,
					Settings->RandomSeed, 
					ConditionSettings);
				
				PVE_PARAM_DEBUG_END()
			}
			else
			{
				const FParametricSettings::FSpacingSettings SpacingSettings = {
					.BranchDensity = ParametricSettings.BranchDensity,
					.RelativeStart = ParametricSettings.RelativeStart,
					.RelativeEnd = ParametricSettings.RelativeEnd,
					.LimitStartGeneration = ParametricSettings.LimitStartGeneration,
					.StartGeneration = ParametricSettings.StartGeneration,
					.LimitEndGeneration = ParametricSettings.LimitEndGeneration,
					.EndGeneration = ParametricSettings.EndGeneration,
					.SpacingBasis = ParametricSettings.SpacingBasis == EPVDistributionBasis::Plant
					? FParametricSettings::EDistributionBasis::Plant
					: FParametricSettings::EDistributionBasis::Branch,
					.SpacingRamp = &ParametricSettings.SpacingRamp
				};
				
				const FParametricSettings::FPhyllotaxySettings PhyllotaxySettings = {
					.PhyllotaxyType = ParametricSettings.PhyllotaxyType,
					.PhyllotaxyFormation = ParametricSettings.PhyllotaxyFormation,
					.MinimumNodeBuds = ParametricSettings.MinimumNodeBuds,
					.MaximumNodeBuds = ParametricSettings.MaximumNodeBuds,
					.PhyllotaxyAdditionalAngle = ParametricSettings.PhyllotaxyAdditionalAngle,
					.ResetPhyllotaxy = ParametricSettings.ResetPhyllotaxy,
					.PhyllotaxyOffset = ParametricSettings.PhyllotaxyOffset
				};

				const FParametricSettings::FAngleSettings AngleSettings = {
					.Rotation = ParametricSettings.Rotation,
					.AxilAngle = ParametricSettings.AxilAngle,
					.RandomizeAxilAngleMinimum = ParametricSettings.RandomizeAxilAngleMinimum,
					.RandomizeAxilAngleMaximum = ParametricSettings.RandomizeAxilAngleMaximum,
					.AxilAngleRampBasis = ParametricSettings.AxilAngleRampBasis == EPVDistributionBasis::Plant
					? FParametricSettings::EDistributionBasis::Plant
					: FParametricSettings::EDistributionBasis::Branch,
					.AxilAngleRamp = &ParametricSettings.AxilAngleRamp
				};

				const FParametricSettings::FScaleSettings ScaleSettings = {
					.ScaleRampBasis = ParametricSettings.ScaleRampBasis == EPVDistributionBasis::Plant
					? FParametricSettings::EDistributionBasis::Plant
					: FParametricSettings::EDistributionBasis::Branch,
					.BaseScale = ParametricSettings.BaseScale,
					.RandomizeScaleAngleMinimum = ParametricSettings.RandomizeScaleAngleMinimum,
					.RandomizeScaleAngleMaximum = ParametricSettings.RandomizeScaleAngleMaximum,
					.ScaleRamp = &ParametricSettings.ScaleRamp
				};
				
				FPVFoliage::DistributeFoliageWithParametricSettings(
					Collection,
					FoliageCollection,
					SpacingSettings,
					PhyllotaxySettings,
					AngleSettings,
					ScaleSettings,
					VectorSettings,
					Settings->RandomSeed,
					ConditionSettings);
			}
 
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
 
#undef LOCTEXT_NAMESPACE