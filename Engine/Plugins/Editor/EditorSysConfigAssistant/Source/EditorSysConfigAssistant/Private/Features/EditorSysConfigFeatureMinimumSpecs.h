// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "EditorSysConfigFeatureBase.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class IAnalyticsPropertyStore;

/**
 * Reports whether the machine meets the editor's recommended hardware specifications: memory, video memory, CPU
 * cores, and operating system. The thresholds come from BaseHardware.ini.
 * Hardware cannot be changed from within the editor, so the feature offers no remediation.
 */
class FEditorSysConfigFeatureMinimumSpecs : public FEditorSysConfigFeatureBase
{
public:
	FEditorSysConfigFeatureMinimumSpecs();
	virtual ~FEditorSysConfigFeatureMinimumSpecs() override;

	virtual FText GetDisplayName() const override;
	virtual FText GetDisplayDescription() const override;
	virtual FGuid GetVersion() const override;
	virtual EEditorSysConfigFeatureRemediationFlags GetRemediationFlags() const override;

	virtual void ApplySysConfigChanges(TArray<FString>& OutElevatedCommands) override;

protected:
	virtual void PerformSystemCheck() override;

private:
	void RunCheck();

	void OnAnalyticsInitialized();
	void OnAnalyticsShutdown();

	/** Does nothing while editor analytics is off, so callers do not need to check first. */
	void WriteCheckResultToSessionSummary();
	void ReportMinimumSpecsToCrashContext();

private:
	/**
	 * The verdict for each spec from one RunCheck pass, with the thresholds it was judged against.
	 * The measured hardware is not held here, because FEngineAnalytics::AppendMachineStats already reports it.
	 */
	struct FMinimumSpecsCheckResult
	{
		EEditorSysConfigStatus Status = EEditorSysConfigStatus::Unknown;
		int32 MinimumMemoryGB = 0;
		int32 RecommendedMemoryGB = 0;
		int32 RecommendedVideoMemoryGB = 0;
		int32 RecommendedCPUCores = 0;
		bool bMemoryBelowMinimum = false;
		bool bMemoryBelowRecommended = false;
		bool bVideoMemoryBelowRecommended = false;
		bool bVideoMemoryUnknown = false;
		bool bVideoMemorySkippedIntegratedGPU = false;
		bool bCPUCoresBelowRecommended = false;
		bool bOSBelowRecommended = false;
		bool bOSUnknown = false;
	};

	/** The property store this feature contributes to. Null while editor analytics is off. */
	TSharedPtr<IAnalyticsPropertyStore> AnalyticsStore;

	/** The last check result, kept so it can still be reported if analytics starts after the check has run. */
	TOptional<FMinimumSpecsCheckResult> LastCheckResult;

	FDelegateHandle AnalyticsInitializedHandle;
	FDelegateHandle AnalyticsShutdownHandle;
};
