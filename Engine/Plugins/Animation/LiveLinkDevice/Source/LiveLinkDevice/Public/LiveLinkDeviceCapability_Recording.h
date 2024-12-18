// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDeviceCapability.h"
#include "LiveLinkDeviceCapability_Recording.generated.h"


UINTERFACE()
class LIVELINKDEVICE_API ULiveLinkDeviceCapability_Recording : public ULiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	const FName Column_RecordingStatus;

	ULiveLinkDeviceCapability_Recording()
		: Column_RecordingStatus(RegisterTableColumn("RecordingStatus"))
	{
	}

	virtual void OnDeviceSubsystemInitialized() override;
	virtual void OnDeviceSubsystemDeinitializing() override;

	virtual SHeaderRow::FColumn::FArguments& GenerateHeaderForColumn(const FName InColumnId, SHeaderRow::FColumn::FArguments& InArgs) const override;
	virtual TSharedPtr<SWidget> GenerateWidgetForColumn(const FName InColumnId, ULiveLinkDevice* InDevice) const override;

protected:
	void HandleRecordingStarted();
	void HandleRecordingStopped();
};


class LIVELINKDEVICE_API ILiveLinkDeviceCapability_Recording : public ILiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Recording")
	bool StartRecording();
	virtual bool StartRecording_Implementation() PURE_VIRTUAL(ILiveLinkDeviceCapability_Recording::StartRecording_Implementation, return false;);

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Recording")
	bool StopRecording();
	virtual bool StopRecording_Implementation() PURE_VIRTUAL(ILiveLinkDeviceCapability_Recording::StopRecording_Implementation, return false;);

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Recording")
	bool IsRecording() const;
	virtual bool IsRecording_Implementation() const PURE_VIRTUAL(ILiveLinkDeviceCapability_Recording::IsRecording_Implementation, return false;);
};
