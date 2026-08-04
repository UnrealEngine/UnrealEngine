// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutomationState.h"
#include "CoreMinimal.h"
#include "E2E/MTFEnv.h"
#include "ModularTestConfig.h"
#include "ModularTestRunnerUICore.h"
#include "Widgets/Input/SCheckBox.h"

#if WITH_MODULAR_TEST_RUNNER

class UModularTestSuite;
class UModularTest;
class FTestItemBase;
struct FItemDetailsVisitor;
struct FModularTestPhaseEvent;
struct FModularTestUnmountParentResult;

class FModularTestViewModel : public TSharedFromThis<FModularTestViewModel>
{
public:
	MODULARTESTRUNNERUI_API FModularTestViewModel();
	MODULARTESTRUNNERUI_API ~FModularTestViewModel();

	// Owns delegate registrations released in the destructor.
	FModularTestViewModel(const FModularTestViewModel&) = delete;
	FModularTestViewModel& operator=(const FModularTestViewModel&) = delete;
	FModularTestViewModel(FModularTestViewModel&&) = delete;
	FModularTestViewModel& operator=(FModularTestViewModel&&) = delete;

	MODULARTESTRUNNERUI_API void Initialize();
	MODULARTESTRUNNERUI_API void Refresh();
	void Refresh(bool bResetCheckDefaults);
	const TArray<TSharedPtr<FTestItemBase>>& GetRootItems() const { return RootItems; }
	MODULARTESTRUNNERUI_API int GetCheckedTestItemsCount() const;
	void SetVisibilityFilter(TFunction<bool(const TSharedPtr<FTestItemBase>&)> InVisibilityFilter);
	MODULARTESTRUNNERUI_API UObject* GetDetailsObject(const TSharedPtr<FTestItemBase>& Item) const;

	void RunCheckedTests();
	void RerunManifest(const ModularTestRunnerUICore::FRunManifest& Manifest, int32 InRunCount);
	MODULARTESTRUNNERUI_API bool IsRunning() const;
	void CancelTests();
	MODULARTESTRUNNERUI_API bool CanRun() const;
	void ClearResults();

	EMTFBackend GetBackend() const { return SelectedBackend; }
	void SetBackend(EMTFBackend NewBackend);

	int32 GetRunCount() const { return RunCount; }
	MODULARTESTRUNNERUI_API void SetRunCount(int32 NewRunCount);

	void PersistRunCount() const;

	MODULARTESTRUNNERUI_API void SetPendingCheckedTestKeys(TSet<FName> CheckedKeys);

	void MountPlugin(const TSharedPtr<FTestItemBase>& PluginItem);
	void MountPlugins(const TArray<TSharedPtr<FTestItemBase>>& PluginItems);
	void MountAll();
	void UnmountPlugin(const TSharedPtr<FTestItemBase>& PluginItem);
	void UnmountPlugins(const TArray<TSharedPtr<FTestItemBase>>& PluginItems);
	bool IsMountInFlight() const;
	bool IsDispatchBusy() const;

	DECLARE_MULTICAST_DELEGATE(FOnDataChanged);
	FOnDataChanged OnDataChanged;

	DECLARE_MULTICAST_DELEGATE(FOnRunStateChanged);
	FOnRunStateChanged OnRunStateChanged;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRunDispatched, const ModularTestRunnerUICore::FRunManifest&);
	FOnRunDispatched OnRunDispatched;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRunTestStateChanged, const ModularTestRunnerUICore::FRunTestState&);
	FOnRunTestStateChanged OnRunTestStateChanged;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRunPhaseEvent, const FModularTestPhaseEvent&);
	FOnRunPhaseEvent OnRunPhaseEvent;

private:
	// The editor-context test companion seeds the tree and drives the live-event handler directly.
	friend class FModularTestViewModelTestAccessor;

	// The window spec stages the run flag here; no other path sets it without dispatching a real run.
	friend class FModularTestRunnerWindowTestAccessor;

	void OnBeforeAllTests();
	void OnAfterAllTests();
	void DispatchRun(struct FModularTestRunParams&& Params, ModularTestRunnerUICore::FRunManifest&& Manifest);
	MODULARTESTRUNNERUI_API void OnTestStart(FAutomationTestBase* StartedTest) const;
	MODULARTESTRUNNERUI_API void OnTestEnd(FAutomationTestBase* CompletedTest) const;
	MODULARTESTRUNNERUI_API void HandlePhaseEvent(const FModularTestPhaseEvent& Event) const;
	TSharedPtr<FTestItemBase> GetTestByFullName(const FString& TestFullName) const;

	void RegisterMountedUnion(const FText& SlowTaskLabel);
	void RebuildTree(const TArray<FString>& RegisteredParents, const TMap<FString, FString>& CompanionSkipReasons);
	void ResetMountingItems();
	void ApplyUnmountFailures(const TMap<FString, FModularTestUnmountParentResult>& FailuresByRefString);

	bool IsBeforeAllTestsCalled = false;
	bool Running = false;
	bool bResetCheckDefaultsOnRebuild = false;
	EMTFBackend SelectedBackend = EMTFBackend::InProcess;
	int32 RunCount = 1;

	// Unset separates "no selection to restore" from "restore an empty selection" once the rebuild lands.
	TOptional<TSet<FName>> PendingCheckedTestKeys;
	mutable ModularTestRunnerUICore::FRunTally RunTally;
	TArray<TSharedPtr<FTestItemBase>> RootItems;
	TMap<FString, TSharedPtr<FTestItemBase>> TestItems;
	TSharedRef<FItemDetailsVisitor> ItemDetailsVisitor;

	TArray<FModularTestUnresolvedPluginRef> MountedRefs;
	TMap<FString, FModularTestConfig> ConfigsByParent;

	TFunction<bool(const TSharedPtr<FTestItemBase>&)> VisibilityFilter;
};

#endif // WITH_MODULAR_TEST_RUNNER