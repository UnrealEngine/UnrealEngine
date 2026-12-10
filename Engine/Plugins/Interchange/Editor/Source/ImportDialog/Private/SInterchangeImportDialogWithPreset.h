// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Future.h"
#include "Async/Mutex.h"
#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportPresetAsset.h"
#include "InterchangePipelineBase.h"
#include "Internationalization/Text.h"
#include "Misc/EnumClassFlags.h"
#include "SInterchangeImportDialogSectionBase.h"
#include "Widgets/Input/SCheckBox.h"

class FEvent;
class IDetailLayoutBuilder;
class UInterchangeBaseNodeContainer;
class UInterchangeSourceData;
class UInterchangeImportDialogPipelines;
class UInterchangeTranslatorSettings;

namespace UE::Interchange
{
	class FImportAsyncHelper;
	class FTaskTranslator;
	class FTaskPipeline;
}

namespace UE::Interchange::ImportDialog
{

	class SInterchangeImportDialogWithPreset : public SCompoundWidget
	{
	public:

		SLATE_BEGIN_ARGS(SInterchangeImportDialogWithPreset)
			: _OwnerWindow()
			{
			}

			SLATE_ARGUMENT(TWeakPtr<SWindow>, OwnerWindow)
			SLATE_ARGUMENT(FImportAsyncHelperWeak, AsyncHelper)
		SLATE_END_ARGS()

		SInterchangeImportDialogWithPreset() = default;
		virtual ~SInterchangeImportDialogWithPreset();

		void Construct(const FArguments& InArgs);

		bool LaunchImport();

		EImportStatus GetImportStatus() const;
		inline const TArray<FAssetData>& GetSavedPresetAssets() const { return SavedPresetAssets; }
		inline bool UseSameSettingsForAll() const { return UseSameSettingsForAllCheckBox->IsChecked(); }

		void OnTranslationSettingsChanged();

		void OnPresetModified();

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

		/** Rerun the pipelines on the translated nodes if settings changed since their last run.*/
		void ApplyPipelineChanges();

		UInterchangeImportDialogPipelines* GetPipelines();
		void GetPipelines(TArray<UInterchangePipelineBase*>& OutArray);

		/** Conflicts the pipelines reported against the last applied run. Empty until a transform completes. */
		inline const TArray<FInterchangeConflictInfo>& GetConflictInfos() const { return ConflictInfos; }

		/** Whether settings were edited since the last applied run. */
		bool HasChanges() const;

		bool IsCancellingTranslation() const;
		bool IsTranslationStoppable() const;

		void OnWindowClosed(const TSharedRef<SWindow>& ClosedWindow);

	protected:
		UInterchangeImportPresetAsset* SetPresetAsset(const UInterchangeImportPresetAsset* NewPreset);

		/** Forgets the settings remembered for the preset being shown, so that it opens on its own values again. */
		void ClearCachedPreset();

		/**
		 * Copies the pipelines shown in the details views back into the preset. Those are duplicates of the preset's own
		 * pipelines and hold the user's edits, so this must run before the preset is saved.
		 * @return false if the preset could not take every pipeline, in which case it should not be saved.
		 */
		bool ApplyPipelinesToPresetAsset();

		/**
		 * Whether opening the dialog applied remembered settings on top of the preset, which leaves what is on
		 * screen differing from the preset on disk.
		 */
		inline bool WasPresetRestoredFromCache() const { return bPresetRestoredFromCache; }

		friend class SInterchangeImportDialogPresetSection;

		FString GetSourceFilename() const;
		bool IsSceneImport() const;
		UInterchangeBaseNodeContainer* GetNodeContainer() const;
		FImportAsyncHelperPtr GetAsyncHelper() const;
		friend class SInterchangeImportDialogPreviewSection;
	
	private:

		enum class EExecutionStatus : uint8
		{
			NothingDone = 0x00,
			TranslationDone = 0x02,
			TransformationDone = 0x04,
			TranslationAndTransformationDone = TranslationDone | TransformationDone,
		};
		FRIEND_ENUM_CLASS_FLAGS(EExecutionStatus)

		enum class ECloseEventType : uint8
		{
			Cancel,
			PrimaryButton,
			WindowClosing
		};

		TSharedRef<SWidget> GetHeaderSection();
		TSharedRef<SWidget> GetFooterSection();
		TSharedRef<SWidget> GetTuningSection();

		/**
		 * The search box shown under the preset row. The translator settings, common and conflict sections have no box of
		 * their own, so this single one filters all of them at once.
		 */
		TSharedRef<SWidget> GetSearchSection();
		void OnSearchTextChanged(const FText& NewText);

		FText GetImportButtonTooltip() const;
		bool IsImportButtonEnabled() const;
		bool IsDialogClosed() const;

		bool IsExecuteButtonEnabled() const;
		FText GetExecuteButtonText() const;
		FText GetExecuteButtonTooltip() const;
		EVisibility GetExecuteButtonVisibility() const;
		FReply ExecuteOperation();

		FReply OnCloseDialog(const ECloseEventType CloseEventType);
		bool ShouldApplyChanges() const;

		void OnProcessCanceled(bool bWait = false);

		void CloseDialogInternal(const ECloseEventType CloseEventType);

		/** Weak handle on this dialog, for the async work that can outlive it. */
		FImportDialogWithPresetWeak AsWeakDialog();

		void SetImportStatus(EImportStatus NewImportStatus);
		void SetImportStatusAsync(EImportStatus NewImportStatus);
		void NotifyImportTask(EImportStatus NewImportStatus);
		void WakeImportTask();

		void UpdatePipelineTasks();

		void StartAsyncImport(TSharedPtr<TPromise<bool>> Promise);
		void LaunchTranslate();
		void LaunchTransform();

		/**
		 * Flag updates on ExecutionStatus. 
		 * The game thread and the translate/transform tasks both write it, so these must be used rather than a
		 * plain store whenever a concurrent update must not be lost.
		 */
		void AddExecutionStatus(EExecutionStatus FlagsToAdd);
		void RemoveExecutionStatus(EExecutionStatus FlagsToRemove);

		/**
		 * Caches the settings between dialog sessions.
		 * @param bCachePendingChanges Cache the settings on screen, including the changes that were not applied.
		 *                             Otherwise the settings of the last applied run are cached.
		 */
		void CachePreset(bool bCachePendingChanges);

		void RestoreNodeContainer();

		/**
		 * Records the settings the last transform ran with.
		 * 'Import' uses those until 'Apply Changes' is hit.
		 * Edits in-between are dropped and won't be applied during the Import until the users say so.
		 */
		void SnapshotAppliedSettings();
		void ClearAppliedSettings();
		void RestoreAppliedSettings();

		/**
		 * Points the translator at the translator settings of the preset. Duplicates a UObject, so it must run on the game thread.
		 * A cancelled translation releases the translator's settings, this is what puts them back.
		 */
		void SetTranslatorSettingsFromPreset();

		TSharedFuture<void> GetPromiseFuture() const;
		void SetPromiseFuture(const TSharedFuture<void>& InPromiseFuture);

		/** Asks every pipeline for its conflicts against the translated nodes. Game thread only, before the pipeline tasks run since it re-runs the pipelines. */
		void RefreshConflicts();
		/** Resets the conflicts. Must run before the pipelines that produced them are re-run or replaced. */
		void ResetConflicts();
		void NotifyConflictsChanged();

	private:
		TWeakPtr<SWindow> OwnerWindowWeakPtr;
		TSharedPtr<SCheckBox> UseSameSettingsForAllCheckBox;
		TSharedPtr<SImportDialogSectionBase> CommonSection;
		TSharedPtr<SImportDialogSectionBase> PresetSection;
		TSharedPtr<SImportDialogSectionBase> PreviewSection;
		TSharedPtr<SImportDialogSectionBase> TranslatorSection;
		TSharedPtr<SImportDialogSectionBase> ConflictSection;

		TWeakPtr<UE::Interchange::FImportAsyncHelper> AsyncHelperWeakPtr;
		TStrongObjectPtr<UInterchangeImportPresetAsset> PresetAsset;
		FSoftObjectPath SourcePresetPath;
		TArray<FAssetData> SavedPresetAssets;
		TStrongObjectPtr<UInterchangeImportDialogPipelines> PipelineContainer;
		TStrongObjectPtr<UInterchangeBaseNodeContainer> CachedContainer;

		/** Serialized state of each pipeline object, including its instanced sub-objects, as of the last applied run. */
		TArray<TPair<TWeakObjectPtr<UObject>, TArray<uint8>>> AppliedPipelineStates;
		TStrongObjectPtr<UInterchangeTranslatorSettings> AppliedTranslatorSettings;
		/** Holds the build settings of the last applied run, handed over to the import instead of PresetAsset when edits were not applied. */
		TStrongObjectPtr<UInterchangeImportPresetAsset> AppliedPresetAsset;
		/** Pipeline is not reported to the GC here, the pipelines are kept alive by the async helper and the PipelineContainer. */
		TArray<FInterchangeConflictInfo> ConflictInfos;

		TSharedFuture<void> PromiseFuture;

		TSharedPtr<UE::Interchange::FTaskTranslator, ESPMode::ThreadSafe> TranslatorTask;
		TArray<TSharedPtr<UE::Interchange::FTaskPipeline, ESPMode::ThreadSafe>> PipelineTasks;

		TWeakObjectPtr<UInterchangeSourceData> SourceData;

		mutable std::atomic<FEvent*> ProceedEvent = nullptr;

		/**
		 * Share of the tuning area given to the scrolling area holding the translator settings and common
		 * sections, while at least one of their categories is expanded.
		 */
		float SettingsSectionFillValue = 0.5f;

		/**
		 * Share of the tuning area given to the preview section while its category is expanded.
		 * Same behavior as SettingsSectionFillValue.
		 */
		float PreviewSectionFillValue = 0.7f;

		/**
		 * What the import task waits on: the status in the low byte and the change count above it
		 * Written together so the task always reads the status that goes with the change that woke it up.
		 * 
		 * Status: EImportStatus is declared as a uint8
		 * Change Count: Goes up by one on every status change (~16M changes before it wraps)
		 * 
		 * Layout:
		 * 31                                       8 7               0
         * ┌─────────────────────────────────────────┬────────────────┐
		 * │          change count (24 bits)         │ status (8 bits)│
		 * └─────────────────────────────────────────┴────────────────┘
		 * 
		 * Packing both of them in a single atomic ensures that both values always match and come from the same write, unlike 2 separate atomics
		 * The game thread would otherwise do 2 writes, and the worker 2 reads which can interleave (leading to a race)
		 */
		std::atomic<uint32> ImportStatus = static_cast<uint8>(EImportStatus::DialogOpen);
		std::atomic<EExecutionStatus> ExecutionStatus = EExecutionStatus::NothingDone;
		std::atomic<bool> bImportTaskIsRunning = false;
		std::atomic<bool> bOperationCanceled = false;

		/** Set while the dialog opens, and read back by the preset section once it can act on it. */
		bool bPresetRestoredFromCache = false;

		/** Set when Import was asked to apply the pending changes first, the import then starts once the transform is done. */
		bool bImportAfterApply = false;

		mutable UE::FMutex PromiseFutureMutex;
	};
}
