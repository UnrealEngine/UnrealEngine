// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkDeviceCapability_Recording.h"
#include "Engine/Engine.h"
#include "ILiveLinkRecordingSessionInfo.h"
#include "LiveLinkDevice.h"
#include "LiveLinkDeviceSubsystem.h"
#include "Widgets/Text/STextBlock.h"


void ULiveLinkDeviceCapability_Recording::OnDeviceSubsystemInitialized()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.IsModularFeatureAvailable(ILiveLinkRecordingSessionInfo::GetModularFeatureName()))
	{
		ILiveLinkRecordingSessionInfo::Get().OnRecordingStarted().AddUObject(
			this, &ULiveLinkDeviceCapability_Recording::HandleRecordingStarted
		);

		ILiveLinkRecordingSessionInfo::Get().OnRecordingStopped().AddUObject(
			this, &ULiveLinkDeviceCapability_Recording::HandleRecordingStopped
		);
	}
}


void ULiveLinkDeviceCapability_Recording::OnDeviceSubsystemDeinitializing()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.IsModularFeatureAvailable(ILiveLinkRecordingSessionInfo::GetModularFeatureName()))
	{
		ILiveLinkRecordingSessionInfo::Get().OnRecordingStarted().RemoveAll(this);
		ILiveLinkRecordingSessionInfo::Get().OnRecordingStopped().RemoveAll(this);
	}
}


SHeaderRow::FColumn::FArguments& ULiveLinkDeviceCapability_Recording::GenerateHeaderForColumn(
	const FName InColumnId,
	SHeaderRow::FColumn::FArguments& InArgs
) const
{
	if (InColumnId == Column_RecordingStatus)
	{
		return InArgs.DefaultLabel(FText::FromString("Rec"))
			.DefaultTooltip(FText::FromString("Device recording status"))
			.FillSized(30.0f);
	}

	return Super::GenerateHeaderForColumn(InColumnId, InArgs);
}


TSharedPtr<SWidget> ULiveLinkDeviceCapability_Recording::GenerateWidgetForColumn(
	const FName InColumnId,
	ULiveLinkDevice* InDevice
) const
{
	return SNew(STextBlock)
		.Text_Lambda(
			[WeakDevice = TWeakObjectPtr<ULiveLinkDevice>(InDevice)]
			()
			{
				if (ULiveLinkDevice* Device = WeakDevice.Get())
				{
					const bool bRecording = ILiveLinkDeviceCapability_Recording::Execute_IsRecording(Device);
					return bRecording ? FText::FromString(TEXT("R")) : FText::FromString(TEXT("-"));
				}
				else
				{
					return FText();
				}
			}
		);
}


void ULiveLinkDeviceCapability_Recording::HandleRecordingStarted()
{
	ULiveLinkDeviceSubsystem* Subsystem = GEngine->GetEngineSubsystem<ULiveLinkDeviceSubsystem>();

	TArray<ULiveLinkDevice*> RecordingDevices;
	Subsystem->GetDevicesByCapability(ULiveLinkDeviceCapability_Recording::StaticClass(), RecordingDevices);

	for (ULiveLinkDevice* Device : RecordingDevices)
	{
		ILiveLinkDeviceCapability_Recording::Execute_StartRecording(Device);
	}
}


void ULiveLinkDeviceCapability_Recording::HandleRecordingStopped()
{
	ULiveLinkDeviceSubsystem* Subsystem = GEngine->GetEngineSubsystem<ULiveLinkDeviceSubsystem>();

	TArray<ULiveLinkDevice*> RecordingDevices;
	Subsystem->GetDevicesByCapability(ULiveLinkDeviceCapability_Recording::StaticClass(), RecordingDevices);

	for (ULiveLinkDevice* Device : RecordingDevices)
	{
		ILiveLinkDeviceCapability_Recording::Execute_StopRecording(Device);
	}
}
