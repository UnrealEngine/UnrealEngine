// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Containers/Ticker.h"
#include "Insights/IUnrealInsightsModule.h"
#include "Framework/Docking/TabManager.h"

// TraceInsightsCore
#include "InsightsCore/Common/MiscUtils.h"

// TraceInsights
#include "Insights/TimingProfiler/UserAnnotationsTimingViewExtender.h"

namespace Insights
{
	class IInsightsManager;
}

namespace TraceServices
{
	class IAnalysisService;
	class IModuleService;
}

class SDockTab;
class FSpawnTabArgs;
class SWindow;

namespace UE::Insights
{

/**
 * Implements the Trace Insights module.
 */
class FTraceInsightsModule : public IUnrealInsightsModule
{
public:
	FTraceInsightsModule()
		: VersionWidgetVM(MakeShared<FVersionWidget>())
	{
	}
	virtual ~FTraceInsightsModule() = default;

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

	virtual void CreateDefaultStore() override;
	FString GetDefaultStoreDir() override;

	virtual UE::Trace::FStoreClient* GetStoreClient() override;
	virtual bool ConnectToStore(const TCHAR* InStoreHost, uint32 InStorePort=0) override;

	virtual void CreateSessionViewer(bool bAllowDebugTools = false) override;

	virtual TSharedPtr<::Insights::IInsightsManager> GetInsightsManager() override;
	virtual TSharedPtr<const TraceServices::IAnalysisSession> GetAnalysisSession() const override;
	virtual FGuid GetCurrentAnalysisSessionGuid() const override;

	virtual void SetAutoQuit(bool bInAutoQuit, bool bInWaitForSymbolResolver = false) override;

	virtual void StartAnalysisForTrace(uint32 InTraceId) override;
	virtual void StartAnalysisForLastLiveSession(float InRetryTime = 1.0f) override;
	virtual void StartAnalysisForTraceFile(const TCHAR* InTraceFile) override;
	virtual uint16 StartAnalysisWithDirectTrace(const TCHAR* InStreamName = nullptr, uint16 InPort = 0) override;
	virtual void StartAnalysisWithSecureTrace(FStringView Host, uint16 Port, TConstArrayView<uint8> AuthorizationToken, FStringView CertificateFile = FStringView(), TConstArrayView<uint8> CertificateAuthority = TConstArrayView<uint8>(), FAnsiStringView Identity = FAnsiStringView()) override;
	virtual void StartAnalysisWithStream(TUniquePtr<UE::Trace::IInDataStream>&& InStream, const TCHAR* InStreamName = nullptr) override;

	virtual void ShutdownUserInterface() override;

	virtual void RegisterComponent(TSharedPtr<IInsightsComponent> Component) override;
	virtual void UnregisterComponent(TSharedPtr<IInsightsComponent> Component) override;

	virtual void RegisterMajorTabConfig(const FName& InMajorTabId, const FInsightsMajorTabConfig& InConfig) override;
	virtual void UnregisterMajorTabConfig(const FName& InMajorTabId) override;
	virtual void AddMajorTabToDefaultLayout(const FName& InMajorTabId, ETabState::Type InTabState = ETabState::ClosedTab, EMajorTabLocation InLocation = EMajorTabLocation::Anywhere, const FName& InReferenceMajorTabId = NAME_None) override;
	virtual FOnInsightsMajorTabCreated& OnMajorTabCreated() override { return OnInsightsMajorTabCreatedDelegate; }
	virtual FOnRegisterMajorTabExtensions& OnRegisterMajorTabExtension(const FName& InMajorTabId) override;

	virtual const FInsightsMajorTabConfig& FindMajorTabConfig(const FName& InMajorTabId) const override;

	FOnRegisterMajorTabExtensions* FindMajorTabLayoutExtension(const FName& InMajorTabId) override;

	/** Retrieve ini path for saving persistent layout data. */
	static const FString& GetUnrealInsightsLayoutIni();

	/** Set the ini path for saving persistent layout data. */
	virtual void SetUnrealInsightsLayoutIni(const FString& InIniPath) override;

	virtual void InitializeTesting(bool InInitAutomationModules, bool InAutoQuit) override;
	virtual void ScheduleCommand(const FString& InCmd) override;
	virtual bool Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;

	virtual void SetAssetInfoProvider(TSharedPtr<UE::Insights::ObjectProfiler::IAssetInfoProvider> InProvider) override;
	virtual TSharedPtr<UE::Insights::ObjectProfiler::IAssetInfoProvider> GetAssetInfoProvider() const override;

	virtual void OpenMemoryAllocationsView(double InTimeA, const FText& InTabDisplayName, const TSet<FString>& InPackageFilter) override;

	/** Returns the user annotations extender (for accessing annotation stores). */
	UE::Insights::TimingProfiler::FUserAnnotationsTimingViewExtender& GetUserAnnotationsExtender() { return UserAnnotationsExtender; }

	/**
	 * Discards the persisted layout and rebuilds the user interface from the code provided default layout.
	 * Does nothing in editor builds, where Insights does not own the root window.
	 */
	void ResetLayoutToDefault();

private:
	void RegisterTabSpawners();
	void UnregisterTabSpawners();

	void AddAreaForSessionViewer(TSharedRef<FTabManager::FLayout> Layout);
	void AddAreaForWidgetReflector(TSharedRef<FTabManager::FLayout> Layout, bool bAllowDebugTools);

#if !WITH_EDITOR || defined(__INTELLISENSE__)
	/** Returns true on the platforms where the window content is embedded into the title area. */
	static bool ShouldEmbedTitleAreaContent();

	/** Creates the application's root window and registers it with Slate, the global tab manager and the notification manager. */
	TSharedRef<SWindow> CreateRootWindow();

	/** Builds the code provided default layout for the application's root window. */
	TSharedRef<FTabManager::FLayout> CreateDefaultLayout();

	/** Restores InLayout into InRootWindow, sets the window's content and binds the window closed handler. */
	void SetupRootWindowContent(const TSharedRef<SWindow>& InRootWindow, const TSharedRef<FTabManager::FLayout>& InLayout);

	/** Deferred worker for ResetLayoutToDefault(). */
	bool OnResetLayoutTick(float DeltaTime);

	/** Swaps in a new root window restored from the default layout. Must not be called re-entrantly. */
	void RebuildDefaultLayout();
#endif // !WITH_EDITOR || defined(__INTELLISENSE__)

	/** Session Info */
	TSharedRef<SDockTab> SpawnSessionInfoTab(const FSpawnTabArgs& Args);

	void OnWindowClosedEvent(const TSharedRef<SWindow>&);

	void UpdateAppTitle();

	void HandleCodeAccessorOpenFileFailed(const FString& Filename);

private:
	TSharedPtr<TraceServices::IAnalysisService> TraceAnalysisService;
	TSharedPtr<TraceServices::IModuleService> TraceModuleService;

	TMap<FName, FInsightsMajorTabConfig> TabConfigs;
	TMap<FName, FOnRegisterMajorTabExtensions> MajorTabExtensionDelegates;

	// Major tabs of the main tab well in the default layout, in display order
	TArray<FTabManager::FTab> DefaultLayoutMajorTabs;

	FOnInsightsMajorTabCreated OnInsightsMajorTabCreatedDelegate;

	TSharedPtr<FTabManager::FLayout> PersistentLayout;
	static FString UnrealInsightsLayoutIni;

	TArray<TSharedRef<IInsightsComponent>> Components;

	TSharedPtr<UE::Insights::ObjectProfiler::IAssetInfoProvider> AssetInfoProvider;

	TSharedRef<FVersionWidget> VersionWidgetVM;

	/** User Annotations extender registered as a modular feature. */
	UE::Insights::TimingProfiler::FUserAnnotationsTimingViewExtender UserAnnotationsExtender;

#if !WITH_EDITOR || defined(__INTELLISENSE__)
	/** The root window created by CreateSessionViewer. */
	TWeakPtr<SWindow> RootWindowWeak;

	/** Handle to the closed event registered on the root window. */
	FDelegateHandle OnWindowClosedDelegateHandle;

	/** Valid while a layout reset is queued on the core ticker. */
	FTSTicker::FDelegateHandle ResetLayoutTickerHandle;
#endif // !WITH_EDITOR || defined(__INTELLISENSE__)
};

} // namespace UE::Insights
