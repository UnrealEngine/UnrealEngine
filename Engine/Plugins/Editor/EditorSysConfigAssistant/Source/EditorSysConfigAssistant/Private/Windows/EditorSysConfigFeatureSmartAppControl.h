// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if PLATFORM_WINDOWS

#include "EditorSysConfigFeatureBase.h"
#include "Templates/SharedPointer.h"

class FEditorSysConfigFeatureSmartAppControl : public FEditorSysConfigFeatureBase
{
public:
	virtual ~FEditorSysConfigFeatureSmartAppControl() = default;

	virtual FText GetDisplayName() const override;
	virtual FText GetDisplayDescription() const override;
	virtual FGuid GetVersion() const override;
	virtual EEditorSysConfigFeatureRemediationFlags GetRemediationFlags() const override;

	virtual void ApplySysConfigChanges(TArray<FString>& OutElevatedCommands) override;

protected:
	virtual void PerformSystemCheck() override;
};

#endif // PLATFORM_WINDOWS
