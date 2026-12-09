// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "InputDebugUIExtensions.h"
#include "PlayerInputDebuggerRecords.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/ITableRow.h"
#include "Widgets/Views/SListView.h"

class IInputDebugSession;
class SBox;

// A single item in the device list view — either a platform-user group header or a device row.
struct FDeviceListItem
{
	bool bIsUserHeader = false;
	int32 PlatformUserId = INDEX_NONE;
	int32 InputDeviceId = INDEX_NONE;
	bool bAnyConnected = false;  // header tint: green if any device still connected
	int32 DeviceCount = 0;       // only meaningful for header items
	FInputDebugDeviceRecord Device;
};

/**
 * Tab that shows input hardware devices per platform user on the attached
 * instance. The capture side retains devices after disconnection so they stay
 * visible with a "Disconnected" state.
 */
class SInputDevicesTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SInputDevicesTab) {}
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SInputDevicesTab() override;

	/** Switches the data source; null detaches. */
	void SetSession(TSharedPtr<IInputDebugSession> InSession);

private:
	void OnDevicesChanged();
	void RebuildDeviceList();
	void RebuildDetails();
	TSharedRef<ITableRow> OnGenerateDeviceRow(TSharedPtr<FDeviceListItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
	const FInputDebugDeviceRecord* FindDeviceRecord(int32 InputDeviceId) const;

	FInputDebugUIExtensions Extensions;
	TSharedPtr<IInputDebugSession> Session;
	FDelegateHandle DevicesChangedHandle;

	TArray<TSharedPtr<FDeviceListItem>> DeviceDisplayItems;
	TSharedPtr<SListView<TSharedPtr<FDeviceListItem>>> DeviceListView;
	TSharedPtr<SBox> DetailsBox;
	TOptional<int32> SelectedDeviceId;

	// Simulated descriptor picker options, rebuilt from each device snapshot.
	TArray<TSharedPtr<FInputDebugHardwareDeviceOption>> AvailableHardwareDevices;
	// Per-device pending selection in the inline sim descriptor combo box.
	TMap<int32, TSharedPtr<FInputDebugHardwareDeviceOption>> PendingSimDescriptors;
};
