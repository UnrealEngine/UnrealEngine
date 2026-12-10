// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BuildSelectionInternal.h"
#include "Experimental/BuildListRetriever.h"
#include "Experimental/BuildServerInterface.h"
#include "Experimental/ZenServerInterface.h"
#include "Framework/Text/SlateHyperlinkRun.h"
#include "HAL/CriticalSection.h"
#include "Internationalization/Regex.h"
#include "SBuildSelection.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

#define UE_API STORAGESERVERWIDGETS_API

class FBuildDownloadSpaceEstimator;
struct FBuildDownloadPreviewRow;
class FUProjectDictionary;
class SBuildGroupBetaTableRow;
class SBox;
class SGridPanel;

class SBuildSelectionBeta : public SCompoundWidget
{
	friend class SBuildGroupBetaTableRow;
public:
	SLATE_BEGIN_ARGS(SBuildSelectionBeta)
		: _ZenServiceInstance(nullptr)
		, _BuildServiceInstance(nullptr)
		, _IsActive(true)
	{ }

	SLATE_ATTRIBUTE(TSharedPtr<UE::Zen::FZenServiceInstance>, ZenServiceInstance)
	SLATE_ATTRIBUTE(TSharedPtr<UE::Zen::Build::FBuildServiceInstance>, BuildServiceInstance)

	SLATE_EVENT(FPreBuildTransfer, PreBuildTransfer)
	SLATE_EVENT(FPreOplogBuildTransfer, PreOplogBuildTransfer)
	SLATE_EVENT(FOnBuildTransferStarted, OnBuildTransferStarted)

	// Optional Slate rich-text markup shown beneath the build list when a
	// namespace/bucket refresh or build-list retrieval fails. May contain an
	// <a id="browser" href="...">...</> hyperlink to a support channel. Empty
	// disables the support line entirely.
	SLATE_ARGUMENT(FText, FailureSupportMessage)

	// Whether the view starts out shown. An inactive view does not query the build service until it is activated.
	SLATE_ARGUMENT(bool, IsActive)
	SLATE_END_ARGS()

	UE_API SBuildSelectionBeta();
	UE_API virtual ~SBuildSelectionBeta();

	UE_API void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	UE_API void ActOnBuildArtifact(SBuildSelection::EBuildArtifactAction Action, const UE::Zen::Build::FBuildReference& BuildReference, bool bRebuildLists = true);

	/**
	 * Trigger a fresh fetch of the build server's namespaces and buckets. The
	 * fetch is asynchronous; the build group / build lists rebuild themselves
	 * via the existing OnRefreshNamespacesAndBucketsComplete subscription set
	 * up in Construct(). Safe to call from the game thread.
	 *
	 * If OnComplete is provided, it is invoked when the asynchronous refresh
	 * finishes (on the build service's notification thread — marshal back to
	 * the game thread inside the callback if needed). When no build service
	 * is attached, OnComplete is invoked synchronously so callers don't get
	 * stuck waiting.
	 */
	UE_API void Refresh(TUniqueFunction<void()> OnComplete = {});

	/**
	 * Returns true while either the initial population of namespaces / buckets
	 * has not yet completed, or while a user-instigated Refresh() is in flight.
	 * Returns false when the initial population cannot run because the build
	 * service connection failed (see HasConnectionFailure()), so that refresh-style
	 * actions become available to retry. Safe to call from any thread.
	 * Callers gating UI on this should disable refresh-style actions while it
	 * returns true.
	 */
	UE_API bool IsRefreshing() const;

	// Drops the current stream/project/build type and rebuilds the lists from the selections persisted by the Basic view
	UE_API void ReloadPersistedSelections();

	// While inactive, RebuildLists() only marks the lists dirty; they are rebuilt when the view is activated
	UE_API void SetActive(bool bInActive);

private:
	using EBuildType = UE::Zen::Build::FBuildListRetriever::EBuildType;
	struct FKnownBuildType
	{
		EBuildType Type;
		FText UserText;
		int DefaultSelectionOrdering;
	};
	struct FTransferFilter
	{
		FString IncludeFilter;
		FString ExcludeFilter;
	};
	static TPair<FRegexPattern, FKnownBuildType> MakeKnownBuildTypePattern(const FStringView InPattern, EBuildType Type, FText&& InText, int InDefaultSelectionOrdering = 0);
	EBuildType GetSelectedBuildType() const;
	FText ConvertBuildTypeToText(const FString& InBuildType);
	int ConvertBuildTypeToDefaultSelectionOrdering(const FString& InBuildType);

	void RebuildLists();
	void RegenerateBuildGroups(TArrayView<UE::BuildSelection::Internal::FBuildStateWithStatus> QueryStates);
	void RefreshPresentedBuildGroups();
	bool DoesPassAllViewFilters(FBuildSelectionBuildGroupPtr InItem) const;
	void PostViewFilterChange();

	// Unchecks and deselects all builds, build parts and build groups; used when the stream, project or build type changes
	void ClearSelectedBuilds();
	void SetSelectedStream(const TSharedPtr<FString> InSelectedStream);
	void SetSelectedProject(const TSharedPtr<FString> InSelectedProject);
	void SetSelectedBuildType(const TSharedPtr<FString> InBuildType);
	void SetIncludePreflights(bool bInIncludePreflights);

	TSharedRef<SWidget> MakeFilterBar();
	TSharedRef<SWidget> MakeStreamMenu();
	TSharedRef<SWidget> MakeProjectMenu();
	TSharedRef<SWidget> MakeBuildTypeMenu();
	TSharedRef<SWidget> MakePlatformMenu();
	TSharedRef<ITableRow> GenerateBuildGroupRow(FBuildSelectionBuildGroupPtr InItem, const TSharedRef<STableViewBase>& InOwningTable);

	TSharedPtr<SWidget> OnGetBuildGroupContextMenuContent() const;

	void OnBuildGroupCheckStateChanged(ECheckBoxState NewState, FBuildSelectionBuildGroupPtr BuildGroup);
	void BuildGroupSelectionChanged(FBuildSelectionBuildGroupPtr Item, ESelectInfo::Type SelectInfo);

	TArray<FBuildSelectionBuildGroupPtr> GetActiveBuildGroups() const;
	void RefreshMergedArtifactPanel();
	void RefreshBuildPartList();
	void LayoutBuildPartGrid();
	void OnBuildPartsRetrieved(const FCbObjectId& BuildId, TArray<FString>&& PartNames);

	struct FPlannedDownload
	{
		FBuildSelectionBuildGroupPtr Group;
		FString ArtifactName;
		const UE::BuildSelection::Internal::FArtifact* Artifact = nullptr;
		TArray<FString> PartNames; // Empty for cook snapshots, which have no parts
	};
	TArray<FPlannedDownload> GatherPlannedDownloads() const;

	// A download the user queued with 'Add to Queue'. Holds the group by shared pointer so it survives
	// build list regeneration and stream/project/build type changes; the artifact is looked up by name
	// in the group when needed.
	struct FQueuedDownload
	{
		FBuildSelectionBuildGroupPtr Group;
		FString ArtifactName;
		FCbObjectId BuildId;
		TArray<FString> PartNames;
		EBuildType BuildType = EBuildType::Count;
		FString Stream;
		FString Project;
	};
	// Appends the currently planned downloads to DownloadQueue, skipping ones already queued. Returns the number added.
	int32 AddPlannedDownloadsToQueue();
	bool IsAlreadyQueued(const FQueuedDownload& Candidate) const;
	FQueuedDownload MakeQueuedDownload(FPlannedDownload&& Planned) const;
	// Lists the queue plus selected builds that are not queued, with sizes against free disk space
	void ShowDownloadPreview();
	// Rows for the preview: the queue first, then selected builds that are not queued
	TArray<FBuildDownloadPreviewRow> GatherDownloadPreviewRows();
	// True when the current selection yields something to download or queue
	bool HasPlannedDownloads() const;
	// True when there is a selection to download or a non-empty queue
	bool CanDownloadCheckedArtifacts() const;
	// BuildType and Project are those of the entry being downloaded, not the current selection. bSeparateGroups
	// keeps builds from different groups apart (set when the download spans more than one group).
	void GetDownloadDestination(const SBuildSelection::FBuildGroup& Group, const FString& ArtifactName, const UE::BuildSelection::Internal::FArtifact& Artifact, EBuildType BuildType, const FString& Project, bool bSeparateGroups, FString& OutDestination, FString& OutOplogId) const;
	void SetSelectedConfiguration(const TSharedPtr<FString> InSelectedConfiguration);
	// Downloads the queue. Offers to add selected builds that are not queued yet, then checks free disk space.
	void DownloadCheckedArtifacts();
	void CheckSpaceAndDownloadQueue(TArray<FQueuedDownload>&& Entries);
	// Returns the entries whose download was started; the rest are added to OutFailed
	TArray<FQueuedDownload> StartQueuedDownloads(const TArray<FQueuedDownload>& Entries, TArray<FQueuedDownload>& OutFailed);
	// Queued count and the Add to Queue, Preview and Download buttons
	TSharedRef<SWidget> MakeDownloadQueueBar();
	// True from clicking Download until the queued downloads have been started or cancelled
	bool bDownloadPreparing = false;
	bool DownloadItem(const SBuildSelection::FBuildGroup& Group, const FString& ArtifactName, const UE::BuildSelection::Internal::FArtifact& Artifact, EBuildType BuildType, const FString& Project, bool bSeparateGroups, FString&& DownloadSpecJSONContents = FString(), TArray<FString>&& PartNames = TArray<FString>());

	void SetUserSelectedDestination(const FStringView InDestination);
	FString GetUserSelectedDestination() const;
	FString GetUserSelectedDestination(EBuildType BuildType) const;
	FString GetDefaultDestination() const;
	FString GetDefaultDestination(EBuildType BuildType, const FString& Project) const;
	FString GetEffectiveDestination() const;
	FString GetEffectiveDestination(EBuildType BuildType, const FString& Project) const;
	static FString ComputeDestinationForProjectFile(EBuildType BuildType, const FString& ProjectFilename);
	TArray<TPair<FString, FString>> GetOplogDestinationPresets() const;
	TArray<TPair<FString, FString>> GetNonOplogDestinationPresets() const;

	// Scans the known project roots (engine installations + user-selected/fallback dictionary roots)
	// for a .uproject matching the currently selected project and appends a preset per root:
	// value = ComputeDestinationForProjectFile(BuildType, uproject), path = the root.
	// Dedupes by value via SeenValues. For oplogs this yields the potential oplog
	// project ids even when no oplog exists yet.
	void CollectWorkspaceProjectPresets(EBuildType BuildType, TSet<FString>& SeenValues, TArray<TPair<FString, FString>>& OutPresets) const;
	TSharedRef<SWidget> MakeDestinationPresetMenu();
	TSharedRef<SWidget> CreateArtifactContextMenu(const FString& ArtifactName, const TArray<FBuildSelectionBuildGroupPtr>& ActiveGroups);

	void SetUserSelectedAppendBuildNameToDestination(bool bAppendBuildNameToDestination);

	void SetUserSelectedTransferFilter(const FStringView InIncludeFilter, const FStringView InExcludeFilter);
	void OnChooseTransferFilterClicked();

	FReply ExploreDestination_OnClicked();

	void SetUserSelectedProjectDictionaryRoot(FStringView InRoot);
	void SetFallbackProjectDictionaryRoot(FStringView InRoot);

	static FString SanitizeForPath(const FString& InString);
	static FString SanitizeForZenId(const FString& InString);
	static FString SanitizeBranch(const FString& InString);
	static FString SanitizeBucket(const FString& InString);

	static const TCHAR* LexToString(EBuildType BuildType);

	// HyperlinkDecorator click handler for the config-driven support message; launches
	// the href URL from the rich-text <a> run's metadata.
	static void OnSupportLinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata);

	// True when the build service connection failed before the initial population could run and
	// no user-instigated Refresh() is in flight. The namespace refresh is only started after a
	// successful connection, so without this the footer would report "Loading..." forever while
	// the login panel says "Not Connected". Reads only atomics and ConnectionStateSource, so it is
	// safe from any thread, which keeps IsRefreshing() safe from any thread too.
	bool HasConnectionFailure() const;

	void EnforceTargetedBuildActionOnGroup();

	EColumnSortMode::Type GetColumnSortMode(const FName ColumnId) const;
	void OnColumnSortModeChanged(const EColumnSortPriority::Type SortPriority, const FName& ColumnId, const EColumnSortMode::Type InSortMode);

	TSet<FBuildSelectionBuildGroupPtr> CheckedBuildGroups;
	TSet<FString> SelectedArtifacts; // Checked artifact names in the bottom left panel
	TSet<FString> SelectedBuildParts; // Checked build part names in the bottom right panel

	// Persistent across stream/project/build type changes and build list regeneration; only the user removes entries
	TArray<FQueuedDownload> DownloadQueue;

	// Sizes the queue before downloading; created on first use
	TSharedPtr<FBuildDownloadSpaceEstimator> SpaceEstimator;

	TSharedPtr<FString> SelectedStream;
	TSharedPtr<FString> SelectedProject;
	TSharedPtr<FString> SelectedBuildType;
	FString SelectedTextFilter;
	bool bIncludePreflights = true;
	TArray<FString> ActivePlatformFilters;

	// Branch filtering
	FString BranchName;
	// Branch this tool was built from (from Build.version), used as the fallback stream when the
	// saved or requested BranchName is not offered by the build service.
	FString BuiltFromBranch;

	TArray<TSharedPtr<FString>> StreamList;
	TArray<TSharedPtr<FString>> ProjectList;
	TArray<TSharedPtr<FString>> BuildTypeList;
	TArray<TSharedPtr<FString>> PlatformList;

	TArray<FBuildSelectionBuildGroupPtr> BuildGroups;
	TArray<FBuildSelectionBuildGroupPtr> PresentedBuildGroups;
	TSharedPtr<SListView<FBuildSelectionBuildGroupPtr>> BuildGroupListView;

	FName BuildGroupSortByColumn;
	EColumnSortMode::Type BuildGroupSortMode = EColumnSortMode::Descending;

	TSharedPtr<SHorizontalBox> MergedArtifactPanel;
	FString ArtifactTextFilter;

	// Build part checkboxes are laid out in balanced columns sized to fit BuildPartListBox
	TSharedPtr<SBox> BuildPartListBox;
	TSharedPtr<SGridPanel> BuildPartGrid;
	TArray<TSharedRef<SWidget>> BuildPartRows;
	FVector2f BuildPartGridLayoutSize = FVector2f::ZeroVector;

	// Build part names per build id, populated asynchronously via ListBuildContents
	TMap<FCbObjectId, TArray<FString>> BuildPartNamesCache;
	TSet<FCbObjectId> PendingBuildPartQueries;
	bool bBuildPartsLoading = false;

	bool bIsActive = true;
	bool bListsDirty = false;

	TArray<TPair<FRegexPattern, FKnownBuildType>> KnownBuildTypePatterns;

	TSet<FString> ArtifactConfigurationSet;
	TMultiMap<FString, FString> ArtifactNameMap;
	TArray<TSharedPtr<FString>> ArtifactConfigurationList;
	TSharedPtr<FString> SelectedConfiguration;

	FString UserSelectedDestinations[(int)EBuildType::Count];
	FTransferFilter UserSelectedTransferFilters[(int)EBuildType::Count];
	bool bAppendBuildNameToDestinations[(int)EBuildType::Count];
	bool bCleanDestinations[(int)EBuildType::Count];

	TMap<FString, FString> EngineInstallations;
	FString FallbackProjectDictionaryRootDir;
	TUniquePtr<FUProjectDictionary> FallbackProjectDictionary;
	FString UserSelectedProjectDictionaryRootDir;
	TUniquePtr<FUProjectDictionary> UserSelectedProjectDictionary;

	mutable FRWLock TargetedBuildIdLock;
	SBuildSelection::EBuildArtifactAction TargetedBuildIdAction = SBuildSelection::EBuildArtifactAction::None;
	FCbObjectId TargetedBuildId;

	std::atomic<uint32> BuildListRefreshesInProgress = 0;
	std::atomic<uint32> BuildRefreshGeneration = 0;

	// Flips true the first time OnRefreshNamespacesAndBucketsComplete fires —
	// i.e., once the initial population finishes. Atomic so IsRefreshing() is
	// safe to query from any thread; relaxed ordering is sufficient because
	// the flag isn't gating any data dependencies.
	std::atomic<bool> bHasCompletedInitialRefresh = false;
	// Set true while a Refresh() call is awaiting completion. Cleared from the
	// callback we pass to RefreshNamespacesAndBuckets. Atomic for the same
	// reason as the flag above.
	std::atomic<bool> bUserRefreshInFlight = false;

	// The service instance whose connection state HasConnectionFailure() reads. Captured once in
	// Construct() rather than re-evaluating the BuildServiceInstance attribute, whose getter is
	// not thread-safe; the instance's own connection state is atomic.
	TWeakPtr<UE::Zen::Build::FBuildServiceInstance> ConnectionStateSource;

	// Current failure messages shown in the build-list footer. Empty when there is
	// no current failure. Written only on the game thread (inside ExecuteOnGameThread
	// blocks of the refresh / list completions) and read only by footer attribute
	// lambdas (also game thread), so plain FText is sufficient — no atomics needed.
	FText NamespacesRefreshFailureMessage;
	// Optional config-driven support message (rich-text markup, may contain a
	// hyperlink). Set once from the FailureSupportMessage Slate arg in Construct.
	FText FailureSupportMessage;
	FText BuildListFailureMessage;

	TAttribute<TSharedPtr<UE::Zen::FZenServiceInstance>> ZenServiceInstance;
	TAttribute<TSharedPtr<UE::Zen::Build::FBuildServiceInstance>> BuildServiceInstance;
	FPreBuildTransfer PreBuildTransfer;
	FPreOplogBuildTransfer PreOplogBuildTransfer;
	FOnBuildTransferStarted OnBuildTransferStarted;

	// Shared state for one fan-out of per-namespace build-list queries: a results-plus-status
	// entry per namespace, plus the outstanding-query countdown. Lives here (in the consumer)
	// so the per-query FIoStatus stays out of the shared Zen FBuildState.
	struct FBuildListQueryState
	{
		std::atomic<uint32> PendingQueries;
		TArray<UE::BuildSelection::Internal::FBuildStateWithStatus> QueryState;
	};
};

#undef UE_API
