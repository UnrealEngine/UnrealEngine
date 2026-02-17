// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrafterSettings.h"
#include "PCGContext.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVGrowthData.h"
#include "ProceduralVegetationPreset.h"
#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"
#include "Implementations/PVCarve.h"

#define LOCTEXT_NAMESPACE "PVGrafterSettings"

#if WITH_EDITOR
FText UPVGrafterSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Grafter (In Development)");
}

FText UPVGrafterSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"This allows the user to distribute a skeleton onto another one. "
		"\n\nPress Ctrl + L to lock/unlock node output"
	);
}
#endif

TArray<FPCGPinProperties> UPVGrafterSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin1 = Properties.Emplace_GetRef(PVGrafterInputPins::Skeleton, GetInputPinTypeIdentifier());
	Pin1.SetRequiredPin();
	Pin1.SetAllowMultipleConnections(false);
	Pin1.bAllowMultipleData = false;

	FPCGPinProperties& Pin2 = Properties.Emplace_GetRef(PVGrafterInputPins::Graft, GetInputPinTypeIdentifier());
	Pin2.SetRequiredPin();
	Pin2.SetAllowMultipleConnections(false);
	Pin2.bAllowMultipleData = false;

	return Properties;
}

FPCGDataTypeIdentifier UPVGrafterSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrowth::AsId()};
}

FPCGElementPtr UPVGrafterSettings::CreateElement() const
{
	return MakeShared<FPVGrafterElement>();
}

bool FPVGrafterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrafterElement::ExecuteInternal);

	check(InContext);

	const UPVGrafterSettings* Settings = InContext->GetInputSettings<UPVGrafterSettings>();
	check(Settings);

	auto SkeletonPinInputs = InContext->InputData.GetInputsByPin(PVGrafterInputPins::Skeleton);
	auto GraftPinInputs = InContext->InputData.GetInputsByPin(PVGrafterInputPins::Graft);

	if (SkeletonPinInputs.IsEmpty() || GraftPinInputs.IsEmpty())
	{
		return true;
	}

	const UPVGrowthData* SkeletonInputData = Cast<UPVGrowthData>(SkeletonPinInputs[0].Data);
	const UPVGrowthData* GraftInputData = Cast<UPVGrowthData>(GraftPinInputs[0].Data);
	if (!SkeletonInputData || !GraftInputData)
	{
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}

	FManagedArrayCollection SourceSkeletonCollection = SkeletonInputData->GetCollection();
	FManagedArrayCollection SourceGraftCollection = GraftInputData->GetCollection();

	FManagedArrayCollection OutCollection;
	SourceSkeletonCollection.CopyTo(&OutCollection);

	UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

	const FPVGrafter::FDistributionSettings DistributionSettings = {
		.EthyleneThreshold = Settings->EthyleneThreshold,
		.InstanceSpacing = Settings->InstanceSpacing,
		.InstanceSpacingRamp = &Settings->InstanceSpacingRamp,
		.InstanceSpacingRampEffect = Settings->InstanceSpacingRampEffect,
		.MaxPerBranch = Settings->MaxPerBranch
	};

	const FPVGrafter::FScaleSettings ScaleSettings = {
		.BaseScale = Settings->BaseScale,
		.BranchScaleImpact = Settings->BranchScaleImpact,
		.MinScale = Settings->MinScale,
		.MaxScale = Settings->MaxScale,
		.RandomScaleMin = Settings->RandomScaleMin,
		.RandomScaleMax = Settings->RandomScaleMax,
		.ScaleRamp = &Settings->ScaleRamp
	};

	const FPVGrafter::FVectorSettings VectorSettings = {
		.OverrideAxilAngle = Settings->OverrideAxilAngle,
		.AxilAngle = Settings->AxilAngle,
		.AxilAngleRamp = &Settings->AxilAngleRamp,
		.AxilAngleRampUpperValue = Settings->AxilAngleRampUpperValue,
		.AxilAngleRampEffect = Settings->AxilAngleRampEffect
	};

	const FPVGrafter::FMiscSettings MiscSettings = {
		.RandomSeed = Settings->RandomSeed
	};

	if (FPVGrafter::RemoveFoliageDataIfPresent(OutCollection))
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("FoliageDataRemovedFromSourceSkeleton", "Foliage data removed from source skeleton"), InContext);
	}

	if (FPVGrafter::RemoveFoliageDataIfPresent(SourceGraftCollection))
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("FoliageDataRemovedFromGraft", "Foliage data removed from source graft"), InContext);
	}

	FPVGrafter::DistributeGraft(OutCollection, SourceSkeletonCollection, SourceGraftCollection,
		DistributionSettings, ScaleSettings, VectorSettings, MiscSettings);

	OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
	InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);

	return true;
}

#undef LOCTEXT_NAMESPACE
