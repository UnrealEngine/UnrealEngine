// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CommonButtonBase.h"

#include "UMGScannerCommonUITestWidgets.generated.h"

/** CommonUI's buttons are abstract, so the spec needs a concrete one. Not inside WITH_DEV_AUTOMATION_TESTS: UHT ignores that condition. */
UCLASS(Hidden)
class UUMGScannerCommonUITestButton : public UCommonButtonBase
{
	GENERATED_BODY()

public:
	/** Binds Listener to this button's hover, click and lock-click delegates, which UCommonButtonBase keeps protected. */
	void AddListener(UUMGScannerCommonUITestButton* Listener)
	{
		OnButtonBaseHovered.AddDynamic(Listener, &UUMGScannerCommonUITestButton::HandleHovered);
		OnButtonBaseClicked.AddDynamic(Listener, &UUMGScannerCommonUITestButton::HandleClicked);
		OnButtonBaseLockClicked.AddDynamic(Listener, &UUMGScannerCommonUITestButton::HandleLockClicked);
	}

	UFUNCTION()
	void HandleClicked(UCommonButtonBase* Button)
	{
	}

	UFUNCTION()
	void HandleHovered(UCommonButtonBase* Button)
	{
	}

	UFUNCTION()
	void HandleLockClicked(UCommonButtonBase* Button)
	{
	}
};
