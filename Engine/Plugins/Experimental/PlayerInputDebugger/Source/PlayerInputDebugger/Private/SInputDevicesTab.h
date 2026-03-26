// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

// Cached record for a device that has been seen at least once.
// Retained even after disconnection so it stays visible in the list.
struct FKnownDevice
{
	FPlatformUserId UserId;
	FHardwareDeviceIdentifier HardwareId;
	EInputDeviceConnectionState LastState = EInputDeviceConnectionState::Unknown;
};

// Tab that shows input hardware devices per platform user.
// Devices remain visible after disconnecting, shown with a "Disconnected" state.
class SInputDevicesTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SInputDevicesTab) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SInputDevicesTab();

	void SetPlayerController(APlayerController* PC) { WeakPC = PC; RebuildDeviceList(); }

private:
	void RebuildDeviceList();
	void OnDeviceConnectionChanged(EInputDeviceConnectionState NewState, FPlatformUserId UserId, FInputDeviceId DeviceId);
	void OnHardwareDeviceChanged(FPlatformUserId UserId, FInputDeviceId DeviceId);
	void OnDevicePairingChanged(FInputDeviceId DeviceId, FPlatformUserId NewUserId, FPlatformUserId OldUserId);
	FText GetConnectionStateText(EInputDeviceConnectionState State) const;
	FSlateColor GetConnectionStateColor(EInputDeviceConnectionState State) const;
	FText GetDeviceTypeText(const FHardwareDeviceIdentifier& HardwareId) const;

	TSharedPtr<SVerticalBox> DeviceListContainer;
	FDelegateHandle ConnectionChangedHandle;
	FDelegateHandle HardwareDeviceChangedHandle;
	FDelegateHandle PairingChangeHandle;
	TMap<FInputDeviceId, TSharedPtr<FKnownDevice>> KnownDevices;
	TWeakObjectPtr<APlayerController> WeakPC;
};
