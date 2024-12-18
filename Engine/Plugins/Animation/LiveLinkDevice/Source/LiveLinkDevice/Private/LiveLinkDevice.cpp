// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkDevice.h"
#include "Engine/Engine.h"
#include "JsonObjectConverter.h"
#include "LiveLinkDeviceCapability.h"
#include "LiveLinkDeviceModule.h"
#include "LiveLinkDeviceSubsystem.h"
#include "Logging/StructuredLog.h"
#include "Widgets/SNullWidget.h"


TSharedRef<FJsonObject> ULiveLinkDeviceSettings::SaveToJson() const
{
	TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
	FJsonObjectConverter::UStructToJsonObject(GetClass(), this, JsonObject);
	return JsonObject;
}


/** Called to restore device settings from session configuration. */
bool ULiveLinkDeviceSettings::RestoreFromJson(const TSharedRef<FJsonObject>& InJsonObject)
{
	FText FailReason;

	const int64 CheckFlags = 0;
	const int64 SkipFlags = 0;
	const bool bStrictMode_false = false;
	const bool bJsonConverted = FJsonObjectConverter::JsonObjectToUStruct(
		InJsonObject, GetClass(), this, CheckFlags, SkipFlags, bStrictMode_false, &FailReason
	);

	if (bJsonConverted)
	{
		return true;
	}

	UE_LOGFMT(LogLiveLinkDevice, Error,
		"ULiveLinkDeviceSettings::RestoreFromJson: JsonObjectToUStruct failed ({Reason})",
		FailReason.ToString()
	);

	return false;
}


TSharedRef<SWidget> ULiveLinkDevice::GenerateWidgetForColumn(const FName InColumnId)
{
	// Check if the capability provides a default widget implementation.
	ULiveLinkDeviceSubsystem* Subsystem = GEngine->GetEngineSubsystem<ULiveLinkDeviceSubsystem>();
	const TMap<FName, TSubclassOf<ULiveLinkDeviceCapability>>& ColumnIdToCapability = Subsystem->GetTableColumnIdToCapability();
	const TSubclassOf<ULiveLinkDeviceCapability>* MaybeCapabilityClass = ColumnIdToCapability.Find(InColumnId);
	if (ensure(MaybeCapabilityClass))
	{
		const ULiveLinkDeviceCapability* CapabilityCDO = MaybeCapabilityClass->GetDefaultObject();
		if (TSharedPtr<SWidget> CapabilityWidget = CapabilityCDO->GenerateWidgetForColumn(InColumnId, this))
		{
			return CapabilityWidget.ToSharedRef();
		}
	}

	// Neither your device class nor the capability created a widget for this column.
	ensure(false);
	return SNullWidget::NullWidget;
}


void ULiveLinkDevice::OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings)
{
	Settings = InSettings;
}


void ULiveLinkDevice::OnDeviceRemoved()
{

}


void ULiveLinkDevice::OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{

}
