// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SInterchangeImportDialogPreviewOutliner.h"
#include "SInterchangeImportDialogSectionBase.h"
#include "SInterchangeImportDialogWithPreset.h"

#include "StructUtils/InstancedStruct.h"
#include "UObject/StructOnScope.h"
#include "Widgets/SCompoundWidget.h"

class IDetailCustomization;
class IDetailsView;
class IStructureDetailsView;
class SSceneOutliner;
class SScrollBox;
class SWidgetSwitcher;
class UInterchangeBaseNodeContainer;
class UInterchangePipelineBase;

namespace UE::Interchange::ImportDialog
{
	class SInterchangeImportDialogPreviewSection;

	namespace PreviewSection
	{
		class SPreviewOutliners : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SPreviewOutliners) {}
			SLATE_END_ARGS()

			virtual ~SPreviewOutliners()
			{
				Clear();
			}

			/** AssetClassToSelect is the asset class whose row gets selected once the rebuilt outliner has it, so the user keeps editing the same asset type. */
			void SetNodeContainer(UInterchangeBaseNodeContainer* InNodeContainer, TSet<UClass*>&& InTranslatedAssetClasses = {}, UClass* AssetClassToSelect = nullptr);
			void Clear();
			
			void OnOutlinerSelectionChanged(FSceneOutlinerTreeItemPtr TreeItem, ESelectInfo::Type Type, bool bIsLevelOutliner);

			void Construct(const FArguments& InArgs, TWeakPtr<SInterchangeImportDialogPreviewSection>& InOwnerWidgetWeakPtr, bool bInIsSceneImport);

			bool IsLevelOutlinerActive() const;

			// SWidget interface
			virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
			virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
			// End of SWidget interface

		private:
			/** Level rows are not selectable. */
			ESelectionMode::Type GetLevelOutlinerSelectionMode() const;

			static constexpr int32 LevelOutlinerIndex = 1;

			void OnNodeSkipChanged(const FString& NodeUid, UClass* AssetClass, bool bSkip);
			void RemoveSkippedNodes(UClass* AssetClass);
			void OnAssetOutlinerItemAdded(SSceneOutliner& Outliner, FSceneOutlinerTreeItemPtr Item);

		private:

			/**
			 * Rerunning the pipelines rebuilds every factory node, we store their UID with node's asset class in order to bring their selection back in the outliner.
			 */
			TMap<FString, UClass*> SkippedNodeAssetClasses;
			TSet<UClass*> TranslatedAssetClasses;
			TWeakPtr<SInterchangeImportDialogPreviewSection> OwnerWidgetWeakPtr;
			TWeakObjectPtr<UInterchangeBaseNodeContainer> NodeContainer;
			TSharedPtr<SWidgetSwitcher> Switcher;
			TSharedPtr<SVerticalBox> AssetOutliner;
			TSharedPtr<SVerticalBox> LevelOutliner;
			TWeakPtr<FGraphNodeTreeItem> SelectedNodeItem;
			UClass* PendingAssetClassToSelect = nullptr;
			TPair<TSharedPtr<SSceneOutliner>, TSharedPtr<SSceneOutliner>> SceneOutliners;
			bool bIsSceneImport = false;
			/** Raised when a mouse press is previewed, before the rows receive it. Lowered on the next tick, before the rows are painted. */
			bool bIsMouseButtonDown = false;
		};

		class SPreviewSettings
			: public SCompoundWidget
			, public FGCObject
		{
		public:

			SLATE_BEGIN_ARGS(SPreviewSettings) {}
			SLATE_END_ARGS()

			void SetPipelines(TArray<UInterchangePipelineBase*>&& InPipelines);
			void OnClassSelected(UClass* AssetClass);
			void DisplayBuildSettings(UClass* AssetClass = nullptr, FInstancedStruct* BuildSettings = nullptr);
			void Clear();

			void Construct(const FArguments& InArgs, TWeakPtr<SInterchangeImportDialogPreviewSection>& InOwnerWidgetWeakPtr, TArray<UInterchangePipelineBase*>&& InPipelines);

			/** FGCObject Interface begins*/
			virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
			virtual FString GetReferencerName() const override
			{
				return TEXT("SPreviewSettings");
			}
			/** FGCObject Interface ends*/
		private:
			TSharedRef<IDetailCustomization> MakeInstance();
			void UpdateDetailView();

			/** The container holding the whole pipeline stack, fetched through the owning section. */
			UInterchangeImportDialogPipelines* GetPipelineContainer() const;

			/** Drives both details views from the single search box shown above them. */
			void OnSearchTextChanged(const FText& NewText);

			TWeakPtr<SInterchangeImportDialogPreviewSection> OwnerWidgetWeakPtr;

			TSharedPtr<IDetailsView> PipelinesDetailView;
			TSharedPtr<SBox> BuildSettingsWidget;
			TSharedPtr<IStructureDetailsView> BuildSettingsDetailView;
			FText SearchText;

			TSet<FName> AllowedCategoryList;
			TSharedPtr<FStructOnScope> StructScope;

			/** The pipelines themselves live in the owner's container, which is what the details view edits. */
			bool bHasPipelines = false;
		};
	}

	class SInterchangeImportDialogPreviewSection 
		: public SImportDialogSectionBase
		, public FGCObject
	{
	public:
		SLATE_BEGIN_ARGS(SInterchangeImportDialogPreviewSection){}
		SLATE_END_ARGS()

		virtual ~SInterchangeImportDialogPreviewSection() {}

		void Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidget, UInterchangeImportPresetAsset* InPresetAsset);

		virtual const TCHAR* GetTitle() const override { return TEXT("Preview Section"); }
		virtual void SetPresetAsset(UInterchangeImportPresetAsset* NewPresetAsset) override;
		virtual bool IsSectionEmpty() const override
		{ 
			return !PresetAsset.IsValid() || !Switcher || !PreviewOutliners || !PipelineOptions;
		}
		virtual void OnImportStatusChanged(EImportStatus NewImportStatus) override;
		
		/** FGCObject Interface begins*/
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override
		{
			return TEXT("SInterchangeImportDialogPreviewSection");
		}
		/** FGCObject Interface ends*/

		/**
		 * Sets the pipeline flag importing AssetClass. Reruns the pipelines so its assets show up.
		 * @return Whether a flag has changed
		 */
		bool SetAssetClassImport(UClass* AssetClass, bool bEnable);
		TOptional<bool> IsAssetClassImportEnabled(UClass* AssetClass) const;
		bool IsAssetClassImportLocked(UClass* AssetClass) const;

		void OnAssetClassSelected(UClass* Class);
		void OnBuildSettingsModified(UClass* AssetClass);
		void OnPresetModified()
		{
			if (FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin())
			{
				OwnerWidget->OnPresetModified();
			}
		}

		/** Always true for now: the preview category is fixed open. */
		bool IsPreviewExpanded() const;

		/** Drops the progress display once the owner has stopped the running operation. */
		void OnOperationStopped();

		/** The container holding the whole pipeline stack, which is what the settings details view edits. */
		UInterchangeImportDialogPipelines* GetPipelineContainer() const;

	private:
		void UpdateBuildSettings(UClass* AssetClass);
		FText GetOperationText() const;
		EVisibility GetPipelineOptionsVisibility() const;

	private:
		TSharedPtr<SWidgetSwitcher> Switcher;
		TSharedPtr<PreviewSection::SPreviewOutliners> PreviewOutliners;
		TSharedPtr<PreviewSection::SPreviewSettings> PipelineOptions;

		TMap<UClass*, FInstancedStruct> BuildSettingsMap;
		UClass* SelectedAssetClass = nullptr;

		EImportStatus ImportStatus = EImportStatus::DialogOpen;
	};
}
