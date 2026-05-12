// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVDistributionHormoneBasedSettings.h"
#include "DataTypes/PVDistributionSettingsData.h"
#include "Helpers/PCGHelpers.h"
#include "PVCommon.h"

#define LOCTEXT_NAMESPACE "PVDistributionHormoneBasedSettings"

UPVDistributionHormoneBasedSettings::UPVDistributionHormoneBasedSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		FRichCurve* RichCurve = Params.InstanceSpacingRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle0 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle1 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle0, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle1, RCIM_Linear);

		RichCurve = Params.ScaleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle2 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle3 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle2, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle3, RCIM_Linear);

		RichCurve = Params.AxilAngleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle4 = RichCurve->AddKey(0.0f, 1.0f);
		const FKeyHandle Handle5 = RichCurve->AddKey(1.0f, 0.5f);
		RichCurve->SetKeyInterpMode(Handle4, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle5, RCIM_Linear);
	}
}

#if WITH_EDITOR
FText UPVDistributionHormoneBasedSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Distribution Hormone Based Settings");
}
#endif

FPCGDataTypeIdentifier UPVDistributionHormoneBasedSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionHormoneBasedSettings::AsId() };
}

FPCGElementPtr UPVDistributionHormoneBasedSettings::CreateElement() const
{
	return MakeShared<FPVDistributionHormoneBasedElement>();
}

bool FPVDistributionHormoneBasedElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVDistributionHormoneBasedElement::Execute);

	check(InContext);

	const UPVDistributionHormoneBasedSettings* Settings = InContext->GetInputSettings<UPVDistributionHormoneBasedSettings>();
	check(Settings);

	UPVDistributionHormoneBasedSettingsData* OutData = FPCGContext::NewObject_AnyThread<UPVDistributionHormoneBasedSettingsData>(InContext);
	OutData->Params = Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);
	return true;
}

#undef LOCTEXT_NAMESPACE
