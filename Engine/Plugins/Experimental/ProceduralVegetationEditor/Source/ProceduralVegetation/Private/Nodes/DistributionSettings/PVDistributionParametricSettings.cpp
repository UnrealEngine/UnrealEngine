// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVDistributionParametricSettings.h"
#include "DataTypes/PVDistributionSettingsData.h"
#include "Helpers/PCGHelpers.h"
#include "PVCommon.h"

#define LOCTEXT_NAMESPACE "PVDistributionParametricSettings"

UPVDistributionParametricSettings::UPVDistributionParametricSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		FRichCurve* RichCurve = Params.SpacingRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle0 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle1 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle0, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle1, RCIM_Linear);

		RichCurve = Params.AxilAngleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle2 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle3 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle2, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle3, RCIM_Linear);

		RichCurve = Params.ScaleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle4 = RichCurve->AddKey(0.0f, 1.0f);
		const FKeyHandle Handle5 = RichCurve->AddKey(1.0f, 0.25f);
		RichCurve->SetKeyInterpMode(Handle4, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle5, RCIM_Linear);
	}
}

#if WITH_EDITOR
FText UPVDistributionParametricSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Distribution Parametric Settings");
}
#endif

FPCGDataTypeIdentifier UPVDistributionParametricSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionParametricSettings::AsId() };
}

FPCGElementPtr UPVDistributionParametricSettings::CreateElement() const
{
	return MakeShared<FPVDistributionParametricElement>();
}

bool FPVDistributionParametricElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVDistributionParametricElement::Execute);

	check(InContext);

	const UPVDistributionParametricSettings* Settings = InContext->GetInputSettings<UPVDistributionParametricSettings>();
	check(Settings);

	UPVDistributionParametricSettingsData* OutData = FPCGContext::NewObject_AnyThread<UPVDistributionParametricSettingsData>(InContext);
	OutData->Params = Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);
	return true;
}

#undef LOCTEXT_NAMESPACE
