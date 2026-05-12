// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "PVFoliageDistributorSettings.h"
#include "PVCommon.h"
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
			
			if (Settings->Mode == EPVFoliageDistributionSettingsMode::HormoneBasedSettings)
			{
				const FHormoneSettings::FDistributionSettings DistributionSettings = {
					.EthyleneThreshold = Settings->HormoneBasedSettings.EthyleneThreshold,
					.InstanceSpacing = Settings->HormoneBasedSettings.InstanceSpacing,
					.InstanceSpacingRamp = &Settings->HormoneBasedSettings.InstanceSpacingRamp,
					.InstanceSpacingRampEffect = Settings->HormoneBasedSettings.InstanceSpacingRampEffect,
					.MaxPerBranch = Settings->HormoneBasedSettings.MaxPerBranch
				};
 
				const FHormoneSettings::FScaleSettings ScaleSettings = {
					.BaseScale = Settings->HormoneBasedSettings.BaseScale,
					.BranchScaleImpact = Settings->HormoneBasedSettings.BranchScaleImpact,
					.MinScale = Settings->HormoneBasedSettings.MinScale,
					.MaxScale = Settings->HormoneBasedSettings.MaxScale,
					.RandomScaleMin = Settings->HormoneBasedSettings.RandomScaleMin,
					.RandomScaleMax = Settings->HormoneBasedSettings.RandomScaleMax,
					.ScaleRamp = &Settings->HormoneBasedSettings.ScaleRamp
				};
 
				const FHormoneSettings::FAxilSettings AxilSettings = {
					.OverrideAxilAngle = Settings->HormoneBasedSettings.OverrideAxilAngle,
					.AxilAngle = Settings->HormoneBasedSettings.AxilAngle,
					.AxilAngleRamp = &Settings->HormoneBasedSettings.AxilAngleRamp,
					.AxilAngleRampUpperValue = Settings->HormoneBasedSettings.AxilAngleRampUpperValue,
					.AxilAngleRampEffect = Settings->HormoneBasedSettings.AxilAngleRampEffect
				};
 
				const FHormoneSettings::FPhyllotaxySettings PhyllotaxySettings = {
					.PhyllotaxyType = Settings->HormoneBasedSettings.PhyllotaxyType,
					.PhyllotaxyFormation = Settings->HormoneBasedSettings.PhyllotaxyFormation,
					.MinimumNodeBuds = Settings->HormoneBasedSettings.MinimumNodeBuds,
					.MaximumNodeBuds = Settings->HormoneBasedSettings.MaximumNodeBuds,
					.PhyllotaxyAdditionalAngle = Settings->HormoneBasedSettings.PhyllotaxyAdditionalAngle,
					.ResetPhyllotaxy = Settings->HormoneBasedSettings.ResetPhyllotaxy,
					.PhyllotaxyOffset = Settings->HormoneBasedSettings.PhyllotaxyOffset
				};

				PVE_PARAM_DEBUG_INIT(Settings, OutManagedArrayCollectionData);
	
				FPVFoliage::DistributeFoliageWithHormoneBasedSettings(
					Collection, 
					FoliageCollection, 
					DistributionSettings, 
					ScaleSettings, 
					AxilSettings,
					PhyllotaxySettings,
					Settings->VectorSettings,
					Settings->RandomSeed, 
					Settings->Conditions);
				
				PVE_PARAM_DEBUG_END()
			}
			else
			{
				const FParametricSettings::FSpacingSettings SpacingSettings = {
					.BranchDensity = Settings->ParametricSettings.BranchDensity,
					.RelativeStart = Settings->ParametricSettings.RelativeStart,
					.RelativeEnd = Settings->ParametricSettings.RelativeEnd,
					.LimitStartGeneration = Settings->ParametricSettings.LimitStartGeneration,
					.StartGeneration = Settings->ParametricSettings.StartGeneration,
					.LimitEndGeneration = Settings->ParametricSettings.LimitEndGeneration,
					.EndGeneration = Settings->ParametricSettings.EndGeneration,
					.SpacingBasis = Settings->ParametricSettings.SpacingBasis == EPVFoliageDistributionBasis::Plant
					? FParametricSettings::EDistributionBasis::Plant
					: FParametricSettings::EDistributionBasis::Branch,
					.SpacingRamp = &Settings->ParametricSettings.SpacingRamp
				};
				
				const FParametricSettings::FPhyllotaxySettings PhyllotaxySettings = {
					.PhyllotaxyType = Settings->ParametricSettings.PhyllotaxyType,
					.PhyllotaxyFormation = Settings->ParametricSettings.PhyllotaxyFormation,
					.MinimumNodeBuds = Settings->ParametricSettings.MinimumNodeBuds,
					.MaximumNodeBuds = Settings->ParametricSettings.MaximumNodeBuds,
					.PhyllotaxyAdditionalAngle = Settings->ParametricSettings.PhyllotaxyAdditionalAngle,
					.ResetPhyllotaxy = Settings->ParametricSettings.ResetPhyllotaxy,
					.PhyllotaxyOffset = Settings->ParametricSettings.PhyllotaxyOffset
				};

				const FParametricSettings::FAngleSettings AngleSettings = {
					.Rotation = Settings->ParametricSettings.Rotation,
					.AxilAngle = Settings->ParametricSettings.AxilAngle,
					.RandomizeAxilAngleMinimum = Settings->ParametricSettings.RandomizeAxilAngleMinimum,
					.RandomizeAxilAngleMaximum = Settings->ParametricSettings.RandomizeAxilAngleMaximum,
					.AxilAngleRampBasis = Settings->ParametricSettings.AxilAngleRampBasis == EPVFoliageDistributionBasis::Plant
					? FParametricSettings::EDistributionBasis::Plant
					: FParametricSettings::EDistributionBasis::Branch,
					.AxilAngleRamp = &Settings->ParametricSettings.AxilAngleRamp
				};

				const FParametricSettings::FScaleSettings ScaleSettings = {
					.ScaleRampBasis = Settings->ParametricSettings.ScaleRampBasis == EPVFoliageDistributionBasis::Plant
					? FParametricSettings::EDistributionBasis::Plant
					: FParametricSettings::EDistributionBasis::Branch,
					.BaseScale = Settings->ParametricSettings.BaseScale,
					.RandomizeScaleAngleMinimum = Settings->ParametricSettings.RandomizeScaleAngleMinimum,
					.RandomizeScaleAngleMaximum = Settings->ParametricSettings.RandomizeScaleAngleMaximum,
					.ScaleRamp = &Settings->ParametricSettings.ScaleRamp
				};
				
				FPVFoliage::DistributeFoliageWithParametricSettings(
					Collection,
					FoliageCollection,
					SpacingSettings,
					PhyllotaxySettings,
					AngleSettings,
					ScaleSettings,
					Settings->VectorSettings,
					Settings->RandomSeed,
					Settings->Conditions);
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