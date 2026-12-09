// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Engine/EngineTypes.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "KPIValue.h"

#define UE_API EDITORPERFORMANCE_API

class FEditorMemorySampler;
class FRunnableThread;
class FSpawnTabArgs;
class SDockTab;
class SWidget;
struct FTimerHandle;

enum class EEditorDiagnosticsPage : uint8
{
	ActivityMonitor,
	Stalls,
	Crashes,
	SystemConfig,
};

/**
 * The module holding all of the UI related pieces for EditorPerformance
 */
class FEditorPerformanceModule : public IModuleInterface
{
public:

	enum EEditorState : uint8
	{
		Editor_Boot,
		Editor_Initialize,
		Editor_Interact,
		PIE_Startup,
		PIE_Interact,
		PIE_Shutdown,
	};

	/**
	 * Called right after the module DLL has been loaded and the module object has been created
	 */
	UE_API virtual void StartupModule() override;

	/**
	 * Called before the module is unloaded, right before the module object is destroyed.
	 */
	UE_API virtual void ShutdownModule() override;

	virtual ~FEditorPerformanceModule() override;

	UE_API TSharedRef<SWidget> CreateStatusBarWidget();
	UE_API void ShowPerformanceReportTab();

	UE_API void OpenDiagnostics(EEditorDiagnosticsPage Page);

	UE_API const FKPIRegistry& GetKPIRegistry() const;
	UE_API const FString& GetKPIProfileName() const;

	UE_API bool RecordInsightsSnapshot(const FKPIValue& Value);
	UE_API bool RecordTelemetryEvent(const FKPIValue& Value);
	UE_API bool IsHotLocalCacheCase() const;
	UE_API FEditorPerformanceModule::EEditorState GetEditorState() const;

	DECLARE_EVENT(FEditorPerformanceModule, FPerformanceStateChangedEvent);
	FPerformanceStateChangedEvent& GetOnPerformanceStateChanged() { return OnPerformanceStateChanged; }

public:
	/** Refresh the enabled state based on the Enable CVar value */
	void RefreshIdleMemoryGrowthKPIEnabled();
	/** Refresh the threshold based on the Limit CVar value */
	void RefreshIdleMemoryGrowthKPILimit();
	void ResetIdleMemoryGrowthKPI();

private:
	TSharedRef<SDockTab> CreatePerformanceReportTab(const FSpawnTabArgs& Args);	
	TWeakPtr<SDockTab> PerformanceReportTab;

	void InitializeEditor();
	void TerminateEditor();

	void InitializeKPIs();
	void TerminateKPIs();

	void UpdateKPIsHighFrequency();
	void UpdateKPIsLowFrequency();
	void HitchSamplerCallback();
	void StartMemorySampler();
	void StopMemorySampler();
	void WriteMemorySamples();

	void UseKPIHistory(FGuid KPIId);

	bool UpdateIsEditorIdle();
	void UpdateIdleMemoryKPI(const FPlatformMemoryStats& MemoryStats, bool bIsEditorIdle);
	bool IsEditorBusy() const;

	void DebugForceKPIIntoBadStateIfNeeded();
	void DebugForceKPIValuesIfNeeded();

	FText GetMemoryPressureDisplayValue(const float) const;
	FText GetDynamicInvalidationDisplayValue(const float) const;

	FKPIRegistry					KPIRegistry;
	TMap<FString,FKPIProfile>		KPIProfiles;
	FString							KPIProfileName=TEXT("Default");

	FPerformanceStateChangedEvent	OnPerformanceStateChanged;

	FDateTime						LoadMapStartTime;
	FDateTime						PIEStartTime;
	FDateTime						PIEEndTime;
	FDateTime						AssetRegistryScanStartTime; 
	bool							IsFirstTimeToPIE = true;
	bool							IsLoadingMap = false;
	EEditorState					EditorState = EEditorState::Editor_Boot;
	float							BootToPIETime=0;
	float							EditorBootTime = 0;
	float							EditorStartUpTime = 0;
	float							EditorLoadMapTime = 0;
	float							EditorAssetRegistryScanTime = 0;
	volatile int32					EditorAssetRegistryScanCount = 0;
	FString							EditorMapName=TEXT("Boot");

	FTimerHandle					HighFrequencyUpdateTimerHandle;
	const float						HighFrequencyUpdateIntervalSeconds = 1.0f;
	FTimerHandle					LowFrequencyUpdateTimerHandle;
	const float						LowFrequencyUpdateIntervalSeconds = 60.0f;

	/** Seconds to wait after the last user input or editor activity before the memory growth is recorded */
	const float						IdleSettleSeconds = 5.0f;
	/** Number of memory readings averaged to set the growth baseline */
	const int32						IdleBaselineSampleTarget = 5;
	int32							IdleBaselineSampleCount = 0;
	uint64							IdleBaselineSampleTotal = 0;
	double							LastEditorBusySeconds = 0;
	/** The growth of every measurement that has finished */
	int64							TotalIdleGrowthBytes = 0;
	/** The growth of the measurement in progress */
	int64							LastIdleGrowthBytes = 0;

	FTimerHandle					HitchSamplerTimerHandle;
	const float						HitchSamplerIntervalSeconds = 0.1f;
	const float						MinFPSForHitching = 15.0f;
	const uint32					MinSamplesForHitching = 10;
	volatile int32					StallDetectedCount = 0;
	float							HitchRate = 0;
	float							StallRate = 0;
	uint32							TotalPluginCount = 0;

	FGuid							EditorBootKPI;
	FGuid							EditorInitializeKPI;
	FGuid							EditorLoadMapKPI;
	FGuid							EditorHitchRateKPI;
	FGuid							EditorStallRateKPI;
	FGuid							EditorAssetRegistryScanKPI;
	FGuid							EditorPluginCountKPI;
	FGuid							TotalTimeToEditorKPI;
	FGuid							TotalTimeToPIEKPI;
	FGuid							PIEFirstTransitionKPI;
	FGuid							PIETransitionKPI;
	FGuid							PIEShutdownKPI;
	FGuid							PIEHitchRateKPI;
	FGuid							PIEStallRateKPI;
	FGuid							CloudDDCLatencyKPI;
	FGuid							CloudDDCReadSpeedKPI;
	FGuid							TotalDDCEfficiencyKPI;
	FGuid							LocalDDCEfficiencyKPI;
	FGuid							VirtualAssetEfficiencyKPI;
	FGuid							AvailableMemoryKPI;
	FGuid							MemoryPressureKPI;
	FGuid							EditorMemoryKPI;
	FGuid							EditorCommittedMemoryKPI;
	FGuid							EditorIdleKPI;
	FGuid							IdleMemoryGrowthKPI;
	FGuid							DynamicInvalidationKPI;

	FGuid							EngineDirFreeSpaceKPI;
	FGuid							ProjectDirFreeSpaceKPI;
	FGuid							UserDirFreeSpaceKPI;

	/** Editor.PerformanceKPI.ForceValue as last applied, and the KPIs it overrides. */
	FString							AppliedForceKPIValue;
	TArray<FGuid>					ForcedValueKPIs;

	/** Samples the memory on its own thread, so the memory KPIs keep sampling while the game thread is busy. */
	TUniquePtr<FEditorMemorySampler>	MemorySampler;
	TUniquePtr<FRunnableThread>		MemorySamplerThread;
	/** The newest sample, as FPlatformMemory::GetStats is not thread safe on Mac. */
	TOptional<FPlatformMemoryStats>	LatestMemoryStats;

	const float						KPIHistorySeconds = 4.0f * 3600.0f;
};


#undef UE_API
