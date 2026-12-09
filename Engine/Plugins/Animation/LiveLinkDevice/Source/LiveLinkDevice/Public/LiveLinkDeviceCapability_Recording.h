// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LiveLinkDeviceCapability.h"
#include "LiveLinkDeviceCapability_Recording.generated.h"

#define UE_API LIVELINKDEVICE_API


UINTERFACE(MinimalAPI)
class ULiveLinkDeviceCapability_Recording : public ULiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	const FName Column_RecordingStatus;

	UE_API ULiveLinkDeviceCapability_Recording();

	UE_API virtual void OnDeviceSubsystemInitialized() override;
	UE_API virtual void OnDeviceSubsystemDeinitializing() override;

	UE_API virtual SHeaderRow::FColumn::FArguments& GenerateHeaderForColumn(
		const FName InColumnId,
		SHeaderRow::FColumn::FArguments& InArgs
	) override;
	UE_API virtual TSharedPtr<SWidget> GenerateWidgetForColumn(
		const FName InColumnId,
		const FLiveLinkDeviceWidgetArguments& InArgs,
		ULiveLinkDevice* InDevice
	) override;

protected:
	UE_API void HandleRecordingStarted();
	UE_API void HandleRecordingStopped();
};


class ILiveLinkDeviceCapability_Recording : public ILiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Recording")
	UE_API bool StartRecording();
	virtual bool StartRecording_Implementation() = 0;

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Recording")
	UE_API bool StopRecording();
	virtual bool StopRecording_Implementation() = 0;

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Recording")
	UE_API bool IsRecording() const;
	virtual bool IsRecording_Implementation() const = 0;
};

#undef UE_API