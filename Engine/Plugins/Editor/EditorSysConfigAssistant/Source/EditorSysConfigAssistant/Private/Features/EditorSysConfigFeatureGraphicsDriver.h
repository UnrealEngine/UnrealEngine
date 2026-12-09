// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "EditorSysConfigFeatureBase.h"

class IConsoleVariable;

/**
 * Reports the active GPU driver's status from the engine's driver check.
 * The fix opens the vendor's driver download page, or macOS Software Update on Mac, because a driver cannot be updated from within the editor.
 */
class FEditorSysConfigFeatureGraphicsDriver : public FEditorSysConfigFeatureBase
{
public:
	virtual ~FEditorSysConfigFeatureGraphicsDriver();

	virtual FText GetDisplayName() const override;
	virtual FText GetDisplayDescription() const override;
	virtual FGuid GetVersion() const override;
	virtual EEditorSysConfigFeatureRemediationFlags GetRemediationFlags() const override;
	virtual bool IsCurrentStatusFixable() const override;

	virtual void ApplySysConfigChanges(TArray<FString>& OutElevatedCommands) override;

	virtual bool SupportsIgnoring() const override
	{
		// r.WarnOfBadDrivers silences the engine's startup driver warning, but we cannot set it by code in a way
		// that would persist for next launch, so we disable the ignoring from the feature.
		return false;
	}

	virtual bool IsFeatureIgnored() const override;

protected:
	virtual void PerformSystemCheck() override;

private:
	void RunCheck();

	/** Subscribes to r.WarnOfBadDrivers so the card follows a change made from the console or an ini. */
	void SubscribeToWarnOfBadDrivers();

	void HandleWarnOfBadDriversChanged(IConsoleVariable* CVar);

	/** The vendor download page from the last check. Apply has nothing to open while it is empty. */
	FText DriverDownloadUrl;

	FDelegateHandle WarnOfBadDriversChangedHandle;
};
