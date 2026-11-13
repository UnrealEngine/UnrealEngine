// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "AnimGenOfflineCharacterFavorite.h"
#include "AnimGenOfflineCharacterSource.h"
#include "AnimGenOfflineEditorSettings.h"
#include "Delegates/Delegate.h"
#include "EditorUndoClient.h"
#include "Misc/Optional.h"
#include "Styling/SlateTypes.h"
#include "Templates/SubclassOf.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SWindow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STileView.h"

struct FStreamableHandle;
class UAnimGenOfflinePoseGenerator;
struct FAssetData;
class FObjectThumbnail;
struct FSlateBrush;
template<typename OptionType> class SComboBox;
class SSearchBox;
class SBox;
class SSplitter;
class FUICommandList;
class FMenuBuilder;
class ISinglePropertyView;
class UMovieSceneSequence;

namespace UE::AnimGenOffline
{
	struct FAnimGenOfflineFavoriteThumbnailRequest;
	class FAnimGenOfflineCharacterCandidateFilter;
	class FAnimGenOfflineCharacterRigResolver;
	class FAnimGenOfflineControlRigCompatibilityValidator;
	class FAnimGenOfflineCharacterFavoriteStore;
	class FAnimGenOfflineCharacterFavoriteUsageStore;
	struct FAnimGenOfflineCharacterFavoriteSaveResult;
	struct FAnimGenOfflineCharacterFavoriteEnvironment;

	struct FAnimGenOfflineGeneratorPickerItem
	{
		TWeakObjectPtr<UClass> GeneratorClass;
		FString DisplayName;
		int32 Priority = 0;
		// Read off the CDO while building the list, so selecting a row needs no further class lookups.
		FSoftObjectPath ControlRigAssetPath;
		FSoftObjectPath SkeletalMeshPath;
	};

	// The generator and features passed to the Add Character handler on confirmation.
	// The character must have a valid animation target. The pose generator is optional.
	struct FAnimGenOfflineAddCharacterOptions
	{
		EAnimGenOfflineCharacterSource Source = EAnimGenOfflineCharacterSource::SkeletalMesh;
		FSoftClassPath ActorClassPath;
		FAnimGenOfflineComponentLocator MainMesh;
		EAnimGenOfflineRigSelection RigSelection = EAnimGenOfflineRigSelection::Legacy;
		TSharedPtr<FAnimGenOfflinePreparedCharacter> PreparedCharacter;
		TSubclassOf<UAnimGenOfflinePoseGenerator> PoseGeneratorClass;
		FName CharacterFavoriteId;
		bool bCreateSpline = true;
		bool bAddTransformTrack = true;
		bool bSetupLayeredControlRig = false;
		// Defers rig discovery and setup until the character has been added.
		bool bDeferControlRigSetup = false;
		// Accepts the request before loading or preparing its source.
		bool bDeferCharacterCreation = false;
		TOptional<FSoftObjectPath> ResolvedControlRigAssetPath;
		// Keeps the resolved rig loaded until deferred setup installs its track.
		TStrongObjectPtr<UObject> PreparedControlRigAsset;
		// Continues the selected rig preparation after the dialog closes.
		TSharedPtr<FAnimGenOfflineCharacterRigResolver> ControlRigResolver;
		// Legacy empty paths use FK. New characters also support automatic rig selection.
		FSoftObjectPath ControlRigAssetPath;

		// Empty retargeter paths use retargeters generated from the selected generator and character meshes.
		FSoftObjectPath ForwardRetargeterPath;
		FSoftObjectPath ReverseRetargeterPath;

		// The mesh selected for the character.
		FSoftObjectPath SkeletalMeshPath;

		// Defined out of line because testing a TSubclassOf needs the complete generator type, which this
		// header only forward declares.
		bool IsValid() const;
	};

	struct FAnimGenOfflineCharacterFavoriteItem
	{
		FAnimGenOfflineCharacterFavorite Favorite;
		FString GeneratorDisplayName;
		FSoftObjectPath ThumbnailMeshPath;
		FSoftObjectPath ThumbnailAssetPath;
		FSoftObjectPath FavoriteAssetPath;
		TSharedPtr<FStreamableHandle> ThumbnailLoadHandle;
		TSharedPtr<FAnimGenOfflineFavoriteThumbnailRequest, ESPMode::ThreadSafe> ThumbnailRequest;
		FSoftObjectPath ThumbnailTexturePath;
		bool bHasFavoriteThumbnailSource = false;
		bool bThumbnailLoadRequested = false;
		FString SearchText;

		// Empty until the card is hovered for the first time.
		FText ToolTipText;
		FText IncompleteReason;
		bool bIsComplete = true;
		bool bIsLocalOnly = false;
		bool bIsPluginDefault = false;
		bool bUseCachedThumbnailsOnly = false;
		TStrongObjectPtr<UObject> CapturedThumbnailTexture;
		TSharedPtr<FSlateBrush> CapturedThumbnailBrush;
	};

	class ANIMGENOFFLINE_API SAnimGenOfflineAddCharacterDialog : public SWindow, public FSelfRegisteringEditorUndoClient
	{
	public:
		DECLARE_DELEGATE_RetVal_OneParam(bool, FOnAddCharacter, const FAnimGenOfflineAddCharacterOptions&);

		SLATE_BEGIN_ARGS(SAnimGenOfflineAddCharacterDialog)
			: _InitialFavoriteId(NAME_None)
			, _AsyncInitialize(false)
			{
			}

			SLATE_ARGUMENT(FName, InitialFavoriteId)
			SLATE_ARGUMENT(bool, AsyncInitialize)
			SLATE_ARGUMENT(TSharedPtr<FAnimGenOfflineCharacterFavoriteUsageStore>, FavoriteUsageStore)
			SLATE_EVENT(FOnAddCharacter, OnAddCharacter)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		SAnimGenOfflineAddCharacterDialog();
		virtual ~SAnimGenOfflineAddCharacterDialog() override;

		// Open or focus the non-modal dialog. The handler runs on confirmation and returns whether the request was accepted.
		// Rejected requests leave the dialog open. Canceling or closing never invokes the handler.
		static TSharedRef<SAnimGenOfflineAddCharacterDialog> ShowAddCharacterDialog(FOnAddCharacter OnAddCharacter, FName InitialFavoriteId = NAME_None);

		TSubclassOf<UAnimGenOfflinePoseGenerator> GetSelectedClass() const;

		bool WasConfirmed() const
		{
			return bConfirmed;
		}

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class FAnimGenOfflinePluginDefaultFavoriteUpdateTest;
		friend class FAnimGenOfflineCharacterFavoriteDialogTest;
		friend class FAnimGenOfflinePoseGeneratorSelectionTest;
		friend class FAnimGenOfflineAsyncCharacterDialogTest;
		friend class FAnimGenOfflineCharacterRefreshIsolationTest;
		friend class FAnimGenOfflineAsyncBlueprintDialogTest;
		friend class FAnimGenOfflineCharacterLoadingProgressTest;
		friend class FAnimGenOfflineAsyncFavoriteSwitchTest;
		friend class FAnimGenOfflineRuntimeRigFavoriteCreationTest;
		friend class FAnimGenOfflineCharacterFavoriteBrowserTest;
		friend class FAnimGenOfflineControlRigPickerContentTest;
		friend class FAnimGenOfflineControlRigReferenceRulesTest;
		friend class FAnimGenOfflineCharacterFavoriteOutlineTest;
		friend class FAnimGenOfflineNonModalCharacterDialogTest;
		friend class FAnimGenOfflineCharacterRigHandoffTest;
		friend class FAnimGenOfflineImmediateFavoriteRequestTest;
		friend class FAnimGenOfflineAddCharacterWindowPlacementTest;
		friend class FAnimGenOfflineCharacterFavoriteThumbnailRefreshTest;
		friend class FAnimGenOfflineFavoriteThumbnailProgressTest;
		friend class FAnimGenOfflineAssembledSourceIntentTest;
		friend class FAnimGenOfflineSelectedActorTickAdoptionTest;
		friend class FAnimGenOfflineMissingPresetTargetTest;
		friend class FAnimGenOfflineAnimationTargetSelectionTest;
		friend class FAnimGenOfflineLeaderFollowerBlueprintTargetSelectionTest;
		friend class FAnimGenOfflineCharacterSourceUiTest;
		friend class FAnimGenOfflineCharacterValidationChecklistTest;
		friend class FAnimGenOfflineRetargeterValidationChecklistTest;
		friend class FAnimGenOfflineBlueprintCompilationDialogTest;
		friend class FAnimGenOfflineCharacterSourcePerformanceTest;
		friend class FAnimGenOfflineAutomaticRigSelectionTest;
		friend class FAnimGenOfflineCharacterFavoriteInitialSelectionTest;
		friend class FAnimGenOfflineCharacterFavoriteThumbnailUndoTest;
#endif
		virtual bool MatchesContext(const FTransactionContext& Context, const TArray<TPair<UObject*, FTransactionObjectEvent>>& ObjectContexts) const override;
		virtual void PostUndo(bool bSuccess) override;
		virtual void PostRedo(bool bSuccess) override;
		bool SelectInitialFavorite(FName FavoriteId);
		virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent) override;
		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent) override;
		enum class EInitializationStage : uint8
		{
			DiscoverFavorites,
			BuildFavorites,
			LoadCharacter,
			ApplyCharacter,
			LoadMeshRecommendation,
			RecommendMainMesh,
			LoadRigs,
			LoadRetargeters,
			ValidateRetargeters,
			Finish
		};
		void StartInitialization();
		void RestartCharacterInitialization(const FAnimGenOfflineCharacterSettings& Settings, FName FavoriteId);
		void QueueCharacterInitialization(EInitializationStage Stage);
		void ApplyQueuedInitialization();
		bool TickInitialization(float DeltaTime);
		void RecordInitializationStageTiming(bool bFinished = false);
		bool AreInitializationMeshesCompiling() const;
		FText GetInitializationStageText() const;
		void CancelInitialization();
		bool RequestInitializationAssets(TArray<FSoftObjectPath> Paths);
		EActiveTimerReturnType InitializeOnTick(double CurrentTime, float DeltaTime);
		EVisibility GetInitializationProgressVisibility() const;
		void RefreshFavoriteSourceControlStatus();
		void QueueFavoriteThumbnail(const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>& Item);
		EActiveTimerReturnType LoadFavoriteThumbnailOnTick(double CurrentTime, float DeltaTime);
		void CancelFavoriteThumbnails();
		void RequestFavoriteThumbnailTexture(const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>& Item);
		EVisibility GetFavoriteProgressVisibility() const;
		TArray<TWeakPtr<FAnimGenOfflineCharacterFavoriteItem>> PendingThumbnailItems;
		TArray<TWeakPtr<FAnimGenOfflineCharacterFavoriteItem>> ActiveThumbnailItems;
		TSharedPtr<FActiveTimerHandle> ThumbnailTimer;
		FTSTicker::FDelegateHandle InitializationTimer;
		TWeakPtr<FAnimGenOfflinePreparedCharacter> RigPreparedCharacter;
		uint64 RigPreparationRevision = 0;
		uint64 InitializationRevision = 0;
		EInitializationStage QueuedInitializationStage = EInitializationStage::LoadCharacter;
		bool bInitializationRestartQueued = false;
		bool bUserRequestedInitialization = false;
		bool bApplyingCharacterSettings = false;
		TSharedPtr<FAnimGenOfflineCharacterRigResolver> InitializationRigResolver;
		TArray<FSoftObjectPath> PendingInitializationPaths;
		bool bAdvancingInitialization = false;
		bool bInitializationCancelRequested = false;
		TArray<TSharedPtr<FStreamableHandle>> InitializationLoadHandles;
		FAnimGenOfflineCharacterSettings InitialCharacterSettings;
		FAnimGenOfflineCharacterSettings RememberedCharacterSettings;
		FName RememberedFavoriteId;
		EAnimGenOfflineCharacterSourceMode RememberedCharacterSourceMode = EAnimGenOfflineCharacterSourceMode::SkeletalMesh;
		FName PendingInitialFavoriteId;
		TArray<FSoftObjectPath> RequiredInitializationPaths;
		FName InitialSettingsFavoriteId;
		EAnimGenOfflineCharacterSourceMode InitialSourceMode = EAnimGenOfflineCharacterSourceMode::SkeletalMesh;
		EInitializationStage InitializationStage = EInitializationStage::DiscoverFavorites;
		double InitializationStartTime = 0.0;
		uint64 TimedInitializationRevision = MAX_uint64;
		EInitializationStage TimedInitializationStage = EInitializationStage::DiscoverFavorites;
		FText TimedInitializationStageText;
		double InitializationStageStartTime = 0.0;
		double InitializationStageActiveSeconds = 0.0;
		double InitializationLoadStartTime = 0.0;
		int32 NumInitializationLoadingAssets = 0;
		bool bAsyncInitialization = false;
		bool bInitializing = false;
		bool bClosing = false;
		void BuildItems();
		void LoadFavoriteStore();
		void BuildFavoriteEnvironment();
		void BuildFavoriteItems();
		void OnAssetAvailabilityChanged(const FAssetData& AssetData);

		// Coalesces a burst of asset registry events into a single rebuild on the next tick.
		EActiveTimerReturnType RefreshFavoritesOnTick(double CurrentTime, float DeltaTime);
		static void CreateCapturedThumbnailBrush(
			FAnimGenOfflineCharacterFavoriteItem& Item,
			const FObjectThumbnail& Thumbnail);
		void RequestFavoriteThumbnail(const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>& Item);
		static bool CreateThumbnailBrushFromAsset(
			FAnimGenOfflineCharacterFavoriteItem& Item,
			const FSoftObjectPath& AssetPath,
			bool bLoadTexture = true);
		TSharedRef<SWidget> MakeFavoriteFilterMenu();
		void PopulateFavoriteSortMenu(FMenuBuilder& MenuBuilder);
		void SetFavoriteSortMode(EAnimGenOfflineCharacterFavoriteSortMode SortMode);
		void SortFavorites();
		void ToggleIncompleteFavorites();
		bool CanModifyFavorites() const;
		bool CanSaveNewFavorite() const;
		bool HandleFavoriteSaveResult(const FAnimGenOfflineCharacterFavoriteSaveResult& Result);
		void FilterFavorites(const FText& SearchText);
		void SelectFavorite(TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> Item, ESelectInfo::Type SelectInfo);
		void OnFavoriteDoubleClicked(TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> Item);
		TSharedRef<ITableRow> OnGenerateFavoriteTile(TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
		TSharedRef<SWidget> MakeConfigurationPanel();
		TSharedRef<SWidget> MakeDetailsRow(const FText& Label, const TSharedRef<SWidget>& Value);
		TSharedRef<SWidget> MakeDetailsCategory(const FText& Label, const TSharedRef<SWidget>& Content, bool bCollapsed = false);
		TSharedRef<SWidget> MakeCharacterIssuesPanel();
		enum class ECharacterValidationCheck : uint8
		{
			SkeletalMesh,
			Skeleton,
			AnimationTarget,
			BackwardsSolve,
			RigCompatibility,
			Retargeters
		};
		enum class ECharacterValidationState : uint8
		{
			Checking,
			Passed,
			Failed,
			Unverified,
			NotApplicable
		};
		struct FCharacterValidationResult
		{
			ECharacterValidationState State = ECharacterValidationState::Unverified;
			FText Detail;
		};
		TSharedRef<SWidget> MakeCharacterValidationChecklist();
		FCharacterValidationResult GetCharacterValidationResult(ECharacterValidationCheck Check) const;
		USkeletalMesh* GetCharacterValidationMesh() const;
		void StartCharacterValidation();
		void StopCharacterValidation();
		bool TickCharacterValidation(float DeltaTime);
		bool IsCharacterValidationObject(const UObject* Object) const;
		bool IsCharacterRetargetObject(const UObject* Object) const;
		bool IsCharacterSourceObject(const UObject* Object) const;
		void QueueCharacterValidationRefresh(UObject* Object);
		TSharedPtr<FAnimGenOfflineControlRigCompatibilityValidator> CharacterValidationRig;
		TWeakObjectPtr<USkeletalMesh> ValidationMesh;
		TWeakObjectPtr<UObject> ValidationRigAsset;
		FSoftObjectPath ValidationRigPath;
		uint64 ValidationRevision = MAX_uint64;
		bool bRetargetCacheInvalidationQueued = false;
		bool bValidationRefreshQueued = false;
		bool bValidationSourceRefreshQueued = false;
		FTSTicker::FDelegateHandle ValidationTimer;
		FDelegateHandle ValidationPropertyChangedHandle;
		FDelegateHandle ValidationTransactedHandle;
		FDelegateHandle ValidationObjectsReplacedHandle;
		FDelegateHandle ValidationBlueprintCompileHandle;
		enum class ECharacterRigStatusSeverity : uint8
		{
			Information,
			Warning,
			Error
		};
		ECharacterRigStatusSeverity GetCharacterRigStatusSeverity() const;
		FText GetCharacterValidationError() const;
		FText GetCharacterWarningText() const;
		EVisibility GetValidationSuccessVisibility() const;
		void RefreshRetargeterValidation();
		void ValidateSelectedRetargeters();
		bool TickRetargeterValidation();
		struct FRetargeterValidationTask;
		TUniquePtr<FRetargeterValidationTask> RetargeterValidationTask;
		TArray<TSharedPtr<FStreamableHandle>> RetargeterAuxiliaryLoadHandles;
		bool bRetargeterPreviewsRequested = false;
		ECharacterValidationState RetargeterValidationState = ECharacterValidationState::Unverified;
		FText RetargeterValidationDetail;
		TSharedPtr<FStreamableHandle> RetargeterLoadHandle;
		TArray<FSoftObjectPath> RetargeterRequiredPaths;
		bool bRetargeterLoadRequested = false;
		FText RetargeterValidationError;
		bool bRetargetersValidated = false;
		TSharedRef<SWidget> MakeFavoritePanel();
		FAnimGenOfflineCharacterSettings CaptureCharacterSettings() const;
		TSharedPtr<FAnimGenOfflineGeneratorPickerItem> NormalizePoseGeneratorSettings(FAnimGenOfflineCharacterSettings& Settings) const;
		void ApplyCharacterSettings(const FAnimGenOfflineCharacterSettings& Settings);
		bool CanUpdateFavorite() const;
		FReply OnUpdateFavoriteClicked();
		FReply OnSaveFavoriteClicked();
		TOptional<FString> ShowFavoriteNameDialog(
			const FText& DialogTitle,
			const FString& InitialName,
			bool bOfferAddToSourceControl,
			bool& bOutAddToSourceControl,
			FName FavoriteIdToIgnore = NAME_None);
		void SaveNewFavorite(
			const FAnimGenOfflineCharacterSettings& Settings,
			const FString& InitialName,
			const FText& DialogTitle,
			FName ThumbnailSourceFavoriteId = NAME_None);
		void RefreshFavoriteSelection(FName FavoriteId, bool bApplySettings, bool bClearSearch = true);
		TSharedPtr<SWidget> MakeFavoriteContextMenu();
		bool HasSelectedFavorite() const;
		void OnRenameFavorite();
		void OnDuplicateFavorite();
		void OnAddFavoriteToSourceControl();
		void OnCaptureThumbnail();
		bool CanCaptureThumbnail() const;
		void OnDeleteFavorite();
		bool CanDeleteFavorite() const;
		FReply OnDeleteFavoriteClicked();
		TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FAnimGenOfflineGeneratorPickerItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
		void OnSelectionChanged(TSharedPtr<FAnimGenOfflineGeneratorPickerItem> Item, ESelectInfo::Type SelectInfo);
		void OnItemDoubleClicked(TSharedPtr<FAnimGenOfflineGeneratorPickerItem> Item);

		// The list item matching the currently selected generator class, or null when nothing is selected.
		TSharedPtr<FAnimGenOfflineGeneratorPickerItem> GetSelectedItem() const;

		// Seeds an unsaved character from project and generator defaults.
		void ApplySettingsForItem(const TSharedPtr<FAnimGenOfflineGeneratorPickerItem>& Item);

		// A labeled check box row bound to one of the feature flags on Options. The flag outlives the
		// row because both live on this window.
		TSharedRef<SWidget> MakeFeatureCheckBox(const FText& Label, const FText& ToolTipText, bool& FeatureFlag);

		// The control rig asset row, enabled only while the Control Rig option is checked.
		TSharedRef<SWidget> MakeControlRigPicker();
		TSharedRef<SWidget> MakeRigSelectionMenu();

		// Backs the Control Rig asset picker with a property whose metadata shows engine and plugin content.
		TStrongObjectPtr<UObject> ControlRigPickerProperty;
		TSharedPtr<ISinglePropertyView> ControlRigPickerPropertyView;
		void RefreshCharacterRigSelection(bool bAllowSynchronousLoads = true);

		// Runs after a rig resolves. A rig the sequence may not reference makes Auto fall back to FK bone controls
		// and leaves a manual choice unresolved, with the reason as the rig status.
		void ApplyControlRigReferenceRules(const UMovieSceneSequence* Sequence);
		FText RefusedControlRigWarning;
		FSoftObjectPath ResolvedControlRigAssetPath;
		TArray<FSoftObjectPath> CompatibleControlRigAssets;
		FText CharacterRigStatus;
		bool bCharacterRigResolved = false;

		// The skeletal mesh row. Always enabled, since every character needs a mesh.
		TSharedRef<SWidget> MakeSkeletalMeshPicker();
		TSharedRef<SWidget> MakeCharacterSourcePicker();
		TSharedRef<SWidget> MakeBlueprintSourcePicker();
		void EnsureBlueprintSourcePicker();
		void SetCharacterSourceMode(EAnimGenOfflineCharacterSourceMode SourceMode);
		void SynchronizeCharacterSourceMode();
		FText GetCharacterSourceModeText() const;
		TSharedRef<SWidget> MakeCharacterSourceMenu();
		void SelectCharacterAsset(const FAssetData& Asset);
		FText GetAnimationTargetText() const;
		FText GetCharacterSourceStatusText() const;
		EVisibility GetAnimationTargetPickerVisibility() const;
		EAnimGenOfflineCharacterSourceMode CharacterSourceMode = EAnimGenOfflineCharacterSourceMode::SkeletalMesh;
		TSharedPtr<FAnimGenOfflineCharacterCandidateFilter> CharacterCandidateFilter;
		TSharedPtr<SBox> BlueprintSourceContainer;
		TSharedPtr<SWidget> BlueprintSourcePicker;
		bool bShowAllCharacterBlueprints = false;
		void PrepareCharacterSource();
		void ApplyPreparedCharacterSource();
		void RefreshCharacterMeshChoices();
		EActiveTimerReturnType PollCharacterPreparation(double CurrentTime, float DeltaTime);
		bool HasCharacterSourceSelection() const;
		bool IsCharacterSourceReady() const;
		bool HasMissingAnimationTarget() const;
		AActor* GetPreparedCharacterActor() const;
		void SynchronizeSavedFavoriteSettings(FName FavoriteId);
		FText CharacterSourceError;
		TArray<TSharedPtr<FAnimGenOfflineCharacterMeshChoice>> CharacterMeshChoices;
		FAnimGenOfflineComponentLocator AutomaticallySelectedMainMesh;
		TSharedPtr<SComboBox<TSharedPtr<FAnimGenOfflineCharacterMeshChoice>>> MainMeshCombo;
		TSharedPtr<FActiveTimerHandle> CharacterPreparationTimer;

		TSharedRef<SWidget> MakeRetargeterPicker(
			const FText& Label,
			const FText& ToolTipText,
			FSoftObjectPath FAnimGenOfflineAddCharacterOptions::* RetargeterPathMember);

		bool IsOkEnabled() const;
		FReply OnOkClicked();
		FReply OnCancelClicked();
		void CloseWindow();
		void SaveWindowPlacement();

		// Reset each asset to the selected generator's default.
		bool IsResetSkeletalMeshEnabled() const;
		FReply OnResetSkeletalMeshClicked();
		bool IsResetControlRigEnabled() const;
		FReply OnResetControlRigClicked();

		TArray<TSharedPtr<FAnimGenOfflineGeneratorPickerItem>> Items;
		TSharedPtr<SListView<TSharedPtr<FAnimGenOfflineGeneratorPickerItem>>> ListView;
		TSharedPtr<FAnimGenOfflineCharacterFavoriteStore> FavoriteStore;
		TSharedPtr<FAnimGenOfflineCharacterFavoriteUsageStore> FavoriteUsageStore;
		TSharedPtr<SSplitter> CharacterPanelSplitter;
		TSharedPtr<FAnimGenOfflineCharacterFavoriteEnvironment> FavoriteEnvironment;
		FText FavoriteLoadError;
		TArray<TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>> FavoriteItems;
		TArray<TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>> FilteredFavoriteItems;
		TSharedPtr<STileView<TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>>> FavoriteTileView;
		TSharedPtr<SSearchBox> FavoriteSearchBox;
		TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> SelectedFavorite;
		TSharedPtr<FActiveTimerHandle> FavoriteRefreshTimer;
		FSoftClassPath ConfiguredGeneratorClass;
		TWeakObjectPtr<UClass> SelectedClass;
		FAnimGenOfflineAddCharacterOptions Options;
		bool bHideIncompleteFavorites = false;
		EAnimGenOfflineCharacterFavoriteSortMode FavoriteSortMode = EAnimGenOfflineCharacterFavoriteSortMode::Name;
		TSharedPtr<FUICommandList> UndoCommands;
		FOnAddCharacter OnAddCharacter;
		bool bAddingCharacter = false;
		bool bConfirmed = false;
	};
} // namespace UE::AnimGenOffline
