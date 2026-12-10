// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeImportDialogPreviewSection.h"

#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportDialogWithPreset.h"
#include "InterchangeImportPresetAsset.h"
#include "InterchangeImportDialogStyle.h"
#include "InterchangeManager.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include "DetailsViewArgs.h"
#include "IDetailsView.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SSceneOutliner.h"
#include "SceneOutlinerModule.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

constexpr int32 ResultWidgetIndex   = 0;
constexpr int32 ProgressWidgetIndex = 1;
constexpr int32 EmptyWidgetIndex    = 2;

namespace UE::Interchange::ImportDialog
{
	void SInterchangeImportDialogPreviewSection::Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset)
	{
		SImportDialogSectionBase::Construct(SImportDialogSectionBase::FArguments(), InOwnerWidgetWeakPtr, InPresetAsset);
		
		FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		if (!OwnerWidget.IsValid() || !ensure(PresetAsset.IsValid()))
		{
			return;
		}

		TWeakPtr<SInterchangeImportDialogPreviewSection> ThisWeakPtr = StaticCastWeakPtr<SInterchangeImportDialogPreviewSection>(AsWeak());

		TArray<UInterchangePipelineBase*> Pipelines;
		OwnerWidget->GetPipelines(Pipelines);
		
		Switcher = SNew(SWidgetSwitcher);

		// Add slot to display the result of transformation
		{
			SAssignNew(PreviewOutliners, PreviewSection::SPreviewOutliners, ThisWeakPtr, OwnerWidget->IsSceneImport());
			SAssignNew(PipelineOptions, PreviewSection::SPreviewSettings, ThisWeakPtr, MoveTemp(Pipelines));

			// Unlike the other sections, the Preview section is not collapsible it just has the same look as the other ones
			const FExpandableAreaStyle& ExpandableAreaStyle = FCoreStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("ExpandableArea");

			Switcher->AddSlot()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, -1.f, 0.f, 0.f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryTop"))
					.Padding(FMargin(4.f, 3.f))
					.Visibility(EVisibility::HitTestInvisible)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 3.f, 0.f)
						[
							SNew(SImage)
							.Image(&ExpandableAreaStyle.ExpandedImage)
							.ColorAndOpacity(FSlateColor::UseForeground())
							.IsEnabled(false)
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(OwnerWidget->IsSceneImport()
								  ? NSLOCTEXT("ImportDialogPreviewSection", "PreviewCategory_TextLevel", "Level Import")
								  : NSLOCTEXT("ImportDialogPreviewSection", "PreviewCategory_TextAssets", "Assets Import"))
							.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalBoldFont"))
						]
					]
				]
				+ SVerticalBox::Slot()
				.Padding(0.f, 5.f, 10.f, 5.0f)
				.FillHeight(1.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(0.5f)
					.VAlign(VAlign_Fill)
					.HAlign(HAlign_Fill)
					.Padding(0.f, 0.f, 0.f, 0.f)
					[
						PreviewOutliners.ToSharedRef()
					]
					+ SHorizontalBox::Slot()
					.FillWidth(0.5f)
					.VAlign(VAlign_Fill)
					.HAlign(HAlign_Fill)
					.Padding(0.f, 0.f, 0.f, 0.f)
					[
						SNew(SBox)
						.Visibility(this, &SInterchangeImportDialogPreviewSection::GetPipelineOptionsVisibility)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SSeparator)
								.Orientation(Orient_Vertical)
								.Thickness(1.f)
							]
							+ SHorizontalBox::Slot()
							.FillWidth(1.f)
							[
								PipelineOptions.ToSharedRef()
							]
						]
					]
				]
			];
		}

		// Add slot to display progress
		{
			Switcher->AddSlot()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(10.f, 10.f, 10.f, 5.0f)
				.FillHeight(1.0)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.Padding(0.f, 0.f, 0.f, 0.f)
					.FillWidth(1.f)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.Padding(0.f, 0.f, 0.f, 0.f)
						.AutoWidth()
						[
							SNew(SBox)
							[
								SNew(SCircularThrobber)
								.Radius(40.f)
							]
						]
						+ SHorizontalBox::Slot()
						.Padding(10.f, 0.f, 0.f, 0.f)
						.AutoWidth()
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.AutoWrapText(true)
							.Text(this, &SInterchangeImportDialogPreviewSection::GetOperationText)
						]
					]
				]
			];
		}

		// Add slot when there is nothing to display
		{
			Switcher->AddSlot()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(0.f, 0.f, 0.f, 0.f)
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.Padding(0.f, 0.f)
					.FillWidth(1.0f)
					[
						SNew(SBorder)
						.HAlign(HAlign_Fill)
						.VAlign(VAlign_Fill)
						.BorderBackgroundColor(FLinearColor::White)
					]
				]
			];
		}

		Switcher->SetActiveWidgetIndex(EmptyWidgetIndex);

		ChildSlot
		[
			Switcher.ToSharedRef()
		];
	}

	void SInterchangeImportDialogPreviewSection::SetPresetAsset(UInterchangeImportPresetAsset* NewPresetAsset)
	{
		if (IsSectionEmpty())
		{
			return;
		}

		SImportDialogSectionBase::SetPresetAsset(NewPresetAsset);

		PreviewOutliners->Clear();

		// The build settings belong to the preset, so nothing cached from the previous one carries over.
		// The settings view has to be dropped along with them, since its property delegate holds a raw pointer into this map, which would dangle past the reset.
		PipelineOptions->DisplayBuildSettings();
		BuildSettingsMap.Reset();
		SelectedAssetClass = nullptr;

		if (ensure(PresetAsset.IsValid()))
		{
			if (FImportDialogWithPresetPtr OwnerWidgetPtr = OwnerWidgetWeakPtr.Pin())
			{
				TArray<UInterchangePipelineBase*> Pipelines;
				OwnerWidgetPtr->GetPipelines(Pipelines);
				PipelineOptions->SetPipelines(MoveTemp(Pipelines));
			}
		}

		// Switch to nothing to display since everything has been reset because of the new selected preset
		Switcher->SetActiveWidgetIndex(EmptyWidgetIndex);
	}

	bool SInterchangeImportDialogPreviewSection::IsPreviewExpanded() const
	{
		// The category is fixed open
		return true;
	}

	UInterchangeImportDialogPipelines* SInterchangeImportDialogPreviewSection::GetPipelineContainer() const
	{
		FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		return OwnerWidget.IsValid() ? OwnerWidget->GetPipelines() : nullptr;
	}

	void SInterchangeImportDialogPreviewSection::OnImportStatusChanged(EImportStatus NewImportStatus)
	{
		FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		if (IsSectionEmpty() || !OwnerWidget.IsValid())
		{
			return;
		}

		switch (NewImportStatus)
		{
			case EImportStatus::ReadyToTransform:
			{
				// The BaseNodeContainer has changed, re-adjust the pipelines' context
				if (FImportAsyncHelperPtr AsyncHelper = OwnerWidget->GetAsyncHelper())
				{
					AsyncHelper->AdjustAllPipelineSettingFromTaskContext();
				}
			}
			[[fallthrough]];
			case EImportStatus::ReadyToTranslate:
			{
				Switcher->SetActiveWidgetIndex(EmptyWidgetIndex);
				break;
			}

			case EImportStatus::Translating:
			case EImportStatus::Transforming:
			{
				Switcher->SetActiveWidgetIndex(ProgressWidgetIndex);
				break;
			}

			case EImportStatus::ReadyToFinalize:
			{
				UInterchangeBaseNodeContainer* NodeContainer = OwnerWidget->GetNodeContainer();
				TSet<UClass*> TranslatedAssetClasses;

				if (NodeContainer)
				{
					TArray<UInterchangePipelineBase*> Pipelines;
					OwnerWidget->GetPipelines(Pipelines);
					for (const UInterchangePipelineBase* Pipeline : Pipelines)
					{
						TArray<FInterchangeSupportedAssetClass> PipelineSupportedAssetClasses;
						Pipeline->GetSupportAssetClassesFromTranslatedData(NodeContainer, PipelineSupportedAssetClasses);

						for (const FInterchangeSupportedAssetClass& SupportedAssetClass : PipelineSupportedAssetClasses)
						{
							FSectionHelper::GetSupportedAssetClasses(SupportedAssetClass.AssetClass, TranslatedAssetClasses);
						}
					}
				}

				// Rebuilding the outliner drops its selection, the asset type being edited is selected again so its settings stay displayed
				UClass* PreviousSelectedAssetClass = SelectedAssetClass;

				PreviewOutliners->SetNodeContainer(NodeContainer, MoveTemp(TranslatedAssetClasses), PreviousSelectedAssetClass);
				PipelineOptions->Clear();
				SelectedAssetClass = nullptr;

				if (PreviousSelectedAssetClass)
				{
					OnAssetClassSelected(PreviousSelectedAssetClass);
				}

				Switcher->SetActiveWidgetIndex(ResultWidgetIndex);
				break;
			}

			default:
			{
				break;
			}
		}

		ImportStatus = NewImportStatus;
	}

	void SInterchangeImportDialogPreviewSection::AddReferencedObjects(FReferenceCollector& Collector)
	{
		for (TPair<UClass*, FInstancedStruct>& Pair : BuildSettingsMap)
		{
			Pair.Value.AddStructReferencedObjects(Collector);
		}
	}

	void SInterchangeImportDialogPreviewSection::OnOperationStopped()
	{
		if (Switcher)
		{
			Switcher->SetActiveWidgetIndex(EmptyWidgetIndex);
		}
	}

	bool SInterchangeImportDialogPreviewSection::SetAssetClassImport(UClass* AssetClass, bool bEnable)
	{
		if (!FSectionHelper::SetImportOfAssetClass(GetPipelineContainer(), AssetClass, bEnable))
		{
			return false;
		}

		OnPresetModified();

		return true;
	}

	TOptional<bool> SInterchangeImportDialogPreviewSection::IsAssetClassImportEnabled(UClass* AssetClass) const
	{
		return FSectionHelper::IsImportOfAssetClassEnabled(GetPipelineContainer(), AssetClass);
	}

	bool SInterchangeImportDialogPreviewSection::IsAssetClassImportLocked(UClass* AssetClass) const
	{
		return FSectionHelper::IsImportOfAssetClassLocked(GetPipelineContainer(), AssetClass);
	}

	void SInterchangeImportDialogPreviewSection::OnAssetClassSelected(UClass* Class)
	{
		if (PipelineOptions)
		{
			PipelineOptions->OnClassSelected(Class);
			UpdateBuildSettings(Class);
		}
	}

	EVisibility SInterchangeImportDialogPreviewSection::GetPipelineOptionsVisibility() const
	{
		// The selection is kept while the level outliner is shown, so the settings come back with the asset outliner
		const bool bIsLevelOutlinerActive = PreviewOutliners && PreviewOutliners->IsLevelOutlinerActive();
		return SelectedAssetClass && !bIsLevelOutlinerActive ? EVisibility::Visible : EVisibility::Hidden;
	}

	FText SInterchangeImportDialogPreviewSection::GetOperationText() const
	{
		static const FTextFormat TranslationFormat(NSLOCTEXT("ImportDialogPreviewSection", "TranslationFormat_Text", "Translating file {0}"));
		static const FText TransformationText(NSLOCTEXT("ImportDialogPreviewSection", "Transformation_Text", "Running pipelines on translated nodes..."));

		if (FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin())
		{
			switch (ImportStatus)
			{
				case EImportStatus::Translating:
				{
					if (OwnerWidget->IsCancellingTranslation())
					{
						return NSLOCTEXT("ImportDialogPreviewSection", "CancellingTranslation_Text", "Cancelling translation...");
					}

					return FText::Format(TranslationFormat, FText::FromString(OwnerWidget->GetSourceFilename()));
				}

				case EImportStatus::Transforming:
				{
					return TransformationText;
				}

			}
		}

		return FText::GetEmpty();
	}

	void SInterchangeImportDialogPreviewSection::UpdateBuildSettings(UClass* AssetClass)
	{
		if (SelectedAssetClass == AssetClass)
		{
			return;
		}

		SelectedAssetClass = AssetClass;

		if (PipelineOptions && PresetAsset.IsValid())
		{
			if (AssetClass && PresetAsset->HasBuildSettings(AssetClass))
			{
				if (!BuildSettingsMap.Contains(AssetClass))
				{
					FInstancedStruct& BuildSettings = BuildSettingsMap.FindOrAdd(AssetClass);
					PresetAsset->GetBuildSettings(AssetClass, BuildSettings);
					PipelineOptions->DisplayBuildSettings(AssetClass, &BuildSettings);
				}
				else
				{
					FInstancedStruct& BuildSettings = BuildSettingsMap[AssetClass];
					PipelineOptions->DisplayBuildSettings(AssetClass, &BuildSettings);
				}
			}
			else
			{
				PipelineOptions->DisplayBuildSettings();
			}
		}
	}

	void SInterchangeImportDialogPreviewSection::OnBuildSettingsModified(UClass* AssetClass)
	{
		if (PipelineOptions && PresetAsset.IsValid())
		{
			if (AssetClass && ensure(PresetAsset->HasBuildSettings(AssetClass) && BuildSettingsMap.Contains(AssetClass)))
			{
				FInstancedStruct& BuildSettings = BuildSettingsMap[AssetClass];
				PresetAsset->SetBuildSettings(AssetClass, BuildSettings);
			}

			OnPresetModified();
		}
	}

	namespace PreviewSection
	{
		void SPreviewOutliners::Clear()
		{
			auto ClearSceneOutliner = [this](bool bUseForLevel)
				{
					TSharedPtr<SSceneOutliner>& SceneOutliner = bUseForLevel ? SceneOutliners.Get<1>() : SceneOutliners.Get<0>();
					if (SceneOutliner)
					{
						SceneOutliner->GetOnItemSelectionChanged().RemoveAll(this);
						SceneOutliner = nullptr;
					}
				};

			if (AssetOutliner)
			{
				ClearSceneOutliner(false);
				AssetOutliner->GetSlot(0)
				[
					SNullWidget::NullWidget
				];
			}

			if (LevelOutliner)
			{
				ClearSceneOutliner(true);
				LevelOutliner->GetSlot(0)
				[
					SNullWidget::NullWidget
				];
			}
		}

		void SPreviewOutliners::Construct(const FArguments& InArgs, TWeakPtr<SInterchangeImportDialogPreviewSection>& InOwnerWidgetWeakPtr, bool bInIsSceneImport)
		{
			if (!InOwnerWidgetWeakPtr.IsValid())
			{
				return;
			}

			static const FText AssetTabName(NSLOCTEXT("PreviewSection_PreviewCards", "AssetPage_Text", "Assets"));
			static const FText LevelTabName(NSLOCTEXT("PreviewSection_PreviewCards", "LevelPage_Text", "Outliner"));

			OwnerWidgetWeakPtr = InOwnerWidgetWeakPtr;
			bIsSceneImport = bInIsSceneImport;
			
			AssetOutliner = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNullWidget::NullWidget
			];
			
			Switcher = SNew(SWidgetSwitcher);

			Switcher->AddSlot()
			[
				AssetOutliner.ToSharedRef()
			];

			if (bIsSceneImport)
			{
				LevelOutliner = SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNullWidget::NullWidget
				];

				Switcher->AddSlot()
				[
					LevelOutliner.ToSharedRef()
				];
			}

			// An asset import has only the one page, so the strip still names what is below it but has
			// nothing to switch to.
			TSharedRef<SSegmentedControl<int32>> TabStrip = SNew(SSegmentedControl<int32>)
				.IsEnabled(bIsSceneImport)
				.Value_Lambda([WeakSwitcher = TWeakPtr<SWidgetSwitcher>(Switcher)]()
					{
						return WeakSwitcher.IsValid() ? WeakSwitcher.Pin()->GetActiveWidgetIndex() : 0;
					})
				.OnValueChanged_Lambda([WeakSwitcher = TWeakPtr<SWidgetSwitcher>(Switcher)](int32 NewIndex)
					{
						if (WeakSwitcher.IsValid())
						{
							WeakSwitcher.Pin()->SetActiveWidgetIndex(NewIndex);
						}
					})
				// Both tabs borrow the class icon the level editor's outliner puts on the kind of row the
				// page lists, so a tab reads the same here as it does there.
				+ SSegmentedControl<int32>::Slot(0)
					.Text(AssetTabName)
					.Icon(FAppStyle::Get().GetBrush("ClassIcon.StaticMeshActor"));

			if (bIsSceneImport)
			{
				TabStrip->AddSlot(LevelOutlinerIndex)
					.Text(LevelTabName)
					.Icon(FAppStyle::Get().GetBrush("ClassIcon.World"));
			}

			ChildSlot
			[
				SNew(SVerticalBox)
				// The strip sits above the outliner, so it reads as tabs over the search box and tree it
				// switches rather than as part of the enclosing category header.
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Left)
				.Padding(0.f, 0.f, 0.f, 5.f)
				[
					TabStrip
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					Switcher.ToSharedRef()
				]
			];
		}

		bool SPreviewOutliners::IsLevelOutlinerActive() const
		{
			return bIsSceneImport && Switcher && Switcher->GetActiveWidgetIndex() == LevelOutlinerIndex;
		}

		FReply SPreviewOutliners::OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
		{
			bIsMouseButtonDown = true;
			return FReply::Unhandled();
		}

		void SPreviewOutliners::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
		{
			SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
			bIsMouseButtonDown = false;
		}

		ESelectionMode::Type SPreviewOutliners::GetLevelOutlinerSelectionMode() const
		{
			return bIsMouseButtonDown ? ESelectionMode::None : ESelectionMode::Single;
		}

		void SPreviewOutliners::OnOutlinerSelectionChanged(FSceneOutlinerTreeItemPtr TreeItem, ESelectInfo::Type Type, bool bIsLevelOutliner)
		{
			if (bIsLevelOutliner)
			{
				// Level rows are not selectable. FGraphOutlinerMode blocks selection from input, this clears anything that gets through.
				// SSceneOutliner::ClearSelection is a no-op while it broadcasts the change, SetItemSelection clears the tree directly.
				if (TreeItem.IsValid())
				{
					if (const TSharedPtr<SSceneOutliner>& SceneOutliner = SceneOutliners.Get<1>())
					{
						SceneOutliner->SetItemSelection(TreeItem, false);
					}
				}
				return;
			}

			// A click on no row still signals a selection change, with no item to go with it
			if (TreeItem.IsValid())
			{
				if(FGraphNodeTreeItem * NodeItem = TreeItem->CastTo<FGraphNodeTreeItem>())
				{
					TSharedPtr<FGraphNodeTreeItem> PreviousNodeItem = SelectedNodeItem.Pin();

					if (!NodeItem->CanInteract())
					{
						if (const TSharedPtr<SSceneOutliner>& SceneOutliner = SceneOutliners.Get<0>())
						{
							SceneOutliner->ClearSelection();
							if (PreviousNodeItem.IsValid())
							{
								SceneOutliner->SetItemSelection(PreviousNodeItem, true);
							}
						}
						return;
					}

					if (PreviousNodeItem.IsValid() && PreviousNodeItem.Get() != NodeItem)
					{
						PreviousNodeItem->bIsSelected = false;
					}

					// The user picked a row while the rebuilt outliner was still populating, the restored selection must not override it
					PendingAssetClassToSelect = nullptr;

					SelectedNodeItem = StaticCastSharedPtr<FGraphNodeTreeItem>(TreeItem);
					NodeItem->bIsSelected = true;

					if (TSharedPtr<SInterchangeImportDialogPreviewSection> WidgetPtr = OwnerWidgetWeakPtr.Pin())
					{
						WidgetPtr->OnAssetClassSelected(NodeItem->SupportedAssetClass);
					}
				}
			}
		}

		void SPreviewOutliners::SetNodeContainer(UInterchangeBaseNodeContainer* InNodeContainer, TSet<UClass*>&& InTranslatedAssetClasses, UClass* AssetClassToSelect)
		{
			Clear();

			NodeContainer = InNodeContainer;
			TranslatedAssetClasses = MoveTemp(InTranslatedAssetClasses);
			PendingAssetClassToSelect = AssetClassToSelect;
			SelectedNodeItem.Reset();

			if (!NodeContainer.IsValid())
			{
				return;
			}

			for (const TPair<FString, UClass*>& SkippedNode : SkippedNodeAssetClasses)
			{
				if (UInterchangeFactoryBaseNode* FactoryNode = InNodeContainer->GetFactoryNode(SkippedNode.Key))
				{
					FactoryNode->SetSkipNodeImport();
				}
			}

			FSceneOutlinerInitializationOptions Options;
			Options.bShowHeaderRow = false;
			Options.bShowCreateNewFolder = false;
			Options.bShowTransient = true;

			Options.ColumnMap.Add(
				FCheckBoxColumn::GetID(),
				FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, /*priority*/ 0,
				FCreateSceneOutlinerColumn::CreateLambda([WeakOwner = OwnerWidgetWeakPtr, WeakThis = StaticCastWeakPtr<SPreviewOutliners>(AsWeak())](ISceneOutliner& Outliner)
				{
					return MakeShared<FCheckBoxColumn>(Outliner, FOnSetAssetClassImport::CreateLambda(
						[WeakOwner, WeakThis](UClass* AssetClass, bool bEnable)
						{
							if (TSharedPtr<SPreviewOutliners> This = WeakThis.Pin(); This && bEnable)
							{
								This->RemoveSkippedNodes(AssetClass);
							}

							TSharedPtr<SInterchangeImportDialogPreviewSection> Owner = WeakOwner.Pin();
							return Owner.IsValid() && Owner->SetAssetClassImport(AssetClass, bEnable);
						}),
						FOnIsAssetClassImportEnabled::CreateLambda([WeakOwner](UClass* AssetClass)
						{
							TSharedPtr<SInterchangeImportDialogPreviewSection> Owner = WeakOwner.Pin();
							return Owner.IsValid() ? Owner->IsAssetClassImportEnabled(AssetClass) : TOptional<bool>();
						}),
						FOnNodeSkipChanged::CreateLambda([WeakThis](const FString& NodeUid, UClass* AssetClass, bool bSkip)
						{
							if (TSharedPtr<SPreviewOutliners> This = WeakThis.Pin())
							{
								This->OnNodeSkipChanged(NodeUid, AssetClass, bSkip);
							}
						}),
						FOnIsAssetClassImportLocked::CreateLambda([WeakOwner](UClass* AssetClass)
						{
							TSharedPtr<SInterchangeImportDialogPreviewSection> Owner = WeakOwner.Pin();
							return Owner.IsValid() && Owner->IsAssetClassImportLocked(AssetClass);
						}));
				})));

			Options.ColumnMap.Add(FIconLabelColumn::GetID(),
				FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, /*priority*/ 10,
					FCreateSceneOutlinerColumn::CreateLambda([](ISceneOutliner& Outliner) { return MakeShared<FIconLabelColumn>(Outliner); })));

			Options.PrimaryColumnName = FIconLabelColumn::GetID();

			Options.FilterBarOptions.bHasFilterBar = false;

			FSceneOutlinerModule& Module = FModuleManager::LoadModuleChecked<FSceneOutlinerModule>("SceneOutliner");

			auto CreateOutliner = [this, &Options, &Module](TSharedPtr<SVerticalBox>& Widget, bool bUseForLevel) -> void
			{
				if (Widget.IsValid())
				{
					Options.OutlinerIdentifier = bUseForLevel ? "ImportLevelOutliner" : "ImportAssetOutliner";
					Options.ModeFactory = FCreateSceneOutlinerMode::CreateLambda([this, bUseForLevel](SSceneOutliner* Outliner)
					{
						TStrongObjectPtr<UInterchangeBaseNodeContainer> NodeContainerPtr = this->NodeContainer.Pin();

						FOnGraphItemAdded OnItemAdded;
						if (!bUseForLevel)
						{
							OnItemAdded.BindSPLambda(this, [this](SSceneOutliner& AddingOutliner, FSceneOutlinerTreeItemPtr Item)
							{
								OnAssetOutlinerItemAdded(AddingOutliner, Item);
							});
						}

						FGraphOutlinerMode* Mode = new FGraphOutlinerMode(Outliner, NodeContainerPtr.Get(), bUseForLevel ? TSet<UClass*>{} : TranslatedAssetClasses, bUseForLevel, MoveTemp(OnItemAdded));
						if (bUseForLevel)
						{
							Mode->SetSelectionMode(TAttribute<ESelectionMode::Type>::CreateSP(this, &SPreviewOutliners::GetLevelOutlinerSelectionMode));
						}

						return Mode;
					});

					TSharedRef<SSceneOutliner> SceneOutliner = StaticCastSharedRef<SSceneOutliner>(Module.CreateSceneOutliner(Options));
					SceneOutliner->GetOnItemSelectionChanged().AddRaw(this, &SPreviewOutliners::OnOutlinerSelectionChanged, bUseForLevel);

					TSharedPtr<SSceneOutliner>& SceneOutlinerRef = bUseForLevel ? SceneOutliners.Get<1>() : SceneOutliners.Get<0>();
					SceneOutlinerRef = SceneOutliner;

					Widget->GetSlot(0)
					[
						SceneOutliner
					];
				}
			};

			CreateOutliner(AssetOutliner, false);
			CreateOutliner(LevelOutliner, true);
		}

		void SPreviewOutliners::OnAssetOutlinerItemAdded(SSceneOutliner& Outliner, FSceneOutlinerTreeItemPtr Item)
		{
			if (!PendingAssetClassToSelect || !Item.IsValid())
			{
				return;
			}

			FGraphNodeTreeItem* NodeItem = Item->CastTo<FGraphNodeTreeItem>();
			if (!NodeItem || NodeItem->AssetTypeClass != PendingAssetClassToSelect)
			{
				return;
			}

			PendingAssetClassToSelect = nullptr;

			SelectedNodeItem = StaticCastSharedPtr<FGraphNodeTreeItem>(Item);
			NodeItem->bIsSelected = true;

			Outliner.SetItemSelection(Item, true);
		}

		void SPreviewOutliners::OnNodeSkipChanged(const FString& NodeUid, UClass* AssetClass, bool bSkip)
		{
			if (bSkip)
			{
				SkippedNodeAssetClasses.Add(NodeUid, AssetClass);
			}
			else
			{
				SkippedNodeAssetClasses.Remove(NodeUid);
			}
		}

		void SPreviewOutliners::RemoveSkippedNodes(UClass* AssetClass)
		{
			for (auto It = SkippedNodeAssetClasses.CreateIterator(); It; ++It)
			{
				if (It.Value() == AssetClass)
				{
					It.RemoveCurrent();
				}
			}
		}

		void SPreviewSettings::UpdateDetailView()
		{
			if (PipelinesDetailView.IsValid() && bHasPipelines)
			{
				PipelinesDetailView->RegisterInstancedCustomPropertyLayout(UInterchangeImportDialogPipelines::StaticClass(),
					FOnGetDetailCustomizationInstance::CreateLambda(
						[this]() -> TSharedRef<IDetailCustomization>
						{
							return this->MakeInstance();
						}
					)
				);

				// The container is the same object after a preset change, only the pipelines it holds were replaced
				PipelinesDetailView->SetObject(GetPipelineContainer(), /*bForceRefresh =*/ true);

				if (!SearchText.IsEmpty())
				{
					PipelinesDetailView->SetSearchText(SearchText);
				}
			}
		}


		void SPreviewSettings::Construct(const FArguments& InArgs, TWeakPtr<SInterchangeImportDialogPreviewSection>& InOwnerWidgetWeakPtr, TArray<UInterchangePipelineBase*>&& InPipelines)
		{
			if (!InOwnerWidgetWeakPtr.IsValid())
			{
				return;
			}

			OwnerWidgetWeakPtr = InOwnerWidgetWeakPtr;

			PipelinesDetailView = FSectionHelper::CreateDetailView();

			PipelinesDetailView->OnFinishedChangingProperties().AddLambda([this](const FPropertyChangedEvent& PropertyChangedEvent)
				{
					if (TSharedPtr<SInterchangeImportDialogPreviewSection> OwnerWidget = this->OwnerWidgetWeakPtr.Pin())
					{
						OwnerWidget->OnPresetModified();
					}
				});

			SetPipelines(MoveTemp(InPipelines));

			ChildSlot
			[
				SNew(SHorizontalBox)
				.Visibility(EVisibility::Visible)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Fill)
				.HAlign(HAlign_Fill)
				.Padding(0.f, 0.f, 0.f, 0.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 0.f, 0.f, 4.f)
					[
						SNew(SSearchBox)
						.HintText(NSLOCTEXT("ImportDialogPreviewSection", "SearchSettings_HintText", "Search Settings"))
						.OnTextChanged(this, &SPreviewSettings::OnSearchTextChanged)
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.f)
					[
						SNew(SScrollBox)
						.Orientation(Orient_Vertical)
						.ScrollBarAlwaysVisible(false)
						+ SScrollBox::Slot()
						[
							PipelinesDetailView.ToSharedRef()
						]
						// Add the Build Settings right after the Pipeline settings
						+ SScrollBox::Slot()
						[
							SAssignNew(BuildSettingsWidget, SBox)
						]
					]
				]
			];
		}

		void SPreviewSettings::AddReferencedObjects(FReferenceCollector& Collector)
		{
			if (StructScope.IsValid())
			{
				StructScope->AddReferencedObjects(Collector);
			}
		}

		UInterchangeImportDialogPipelines* SPreviewSettings::GetPipelineContainer() const
		{
			TSharedPtr<SInterchangeImportDialogPreviewSection> OwnerWidget = OwnerWidgetWeakPtr.Pin();
			return OwnerWidget.IsValid() ? OwnerWidget->GetPipelineContainer() : nullptr;
		}

		TSharedRef<IDetailCustomization> SPreviewSettings::MakeInstance()
		{
			return MakeShareable(new FPipelineDetailsCustomizationExtension(FOnGetAllowedCategoryList::CreateLambda(
				[this]() -> TSet<FName>
				{ 
					return this->AllowedCategoryList;
				}
			)));
		}

		void SPreviewSettings::SetPipelines(TArray<UInterchangePipelineBase*>&& InPipelines)
		{
			AllowedCategoryList.Empty();

			bHasPipelines = !InPipelines.IsEmpty();
			UpdateDetailView();
		}

		void SPreviewSettings::OnClassSelected(UClass* AssetClass)
		{
			if (PipelinesDetailView.IsValid() && bHasPipelines)
			{
				FSectionHelper::GetAllowedCategoryListFromClass(AssetClass, AllowedCategoryList);
				PipelinesDetailView->SetObject(GetPipelineContainer(), /*bForceRefresh =*/ true);

				if (!SearchText.IsEmpty())
				{
					PipelinesDetailView->SetSearchText(SearchText);
				}
			}
		}

		void SPreviewSettings::DisplayBuildSettings(UClass* AssetClass, FInstancedStruct* BuildSettings)
		{
			if (!BuildSettingsWidget.IsValid())
			{
				return;
			}

			const UScriptStruct* ScriptStruct = BuildSettings ? BuildSettings->GetScriptStruct() : nullptr;
			if (!ScriptStruct)
			{
				BuildSettingsWidget->SetContent(SNullWidget::NullWidget);
				BuildSettingsDetailView.Reset();
				return;
			}

			StructScope = MakeShared<FStructOnScope>(ScriptStruct);
			ScriptStruct->CopyScriptStruct(StructScope->GetStructMemory(), BuildSettings->GetMemory());

			FDetailsViewArgs DetailsViewArgs;
			// The section has a single search box of its own, above every category, so the view must not draw one.
			DetailsViewArgs.bAllowSearch = false;
			DetailsViewArgs.bShowPropertyMatrixButton = false;
			DetailsViewArgs.bShowSectionSelector = false;
			DetailsViewArgs.bShowModifiedPropertiesOption = false;
			DetailsViewArgs.bShowKeyablePropertiesOption = false;
			DetailsViewArgs.bShowAnimatedPropertiesOption = false;
			DetailsViewArgs.bShowHiddenPropertiesWhilePlayingOption = false;
			DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

			FStructureDetailsViewArgs StructureViewArgs;

			FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			TSharedPtr<IStructureDetailsView> StructureDetailsView;
			StructureDetailsView = PropertyEditorModule.CreateStructureDetailView(DetailsViewArgs, StructureViewArgs, StructScope);
			BuildSettingsDetailView = StructureDetailsView;

			StructureDetailsView->GetOnFinishedChangingPropertiesDelegate().AddLambda(
				[this, AssetClass, BuildSettings](const FPropertyChangedEvent& PropertyChangedEvent)
				{
					if (TSharedPtr<SInterchangeImportDialogPreviewSection> OwnerWidget = this->OwnerWidgetWeakPtr.Pin())
					{
						const UScriptStruct* ScriptStruct = BuildSettings->GetScriptStruct();
						ScriptStruct->CopyScriptStruct(BuildSettings->GetMutableMemory(), this->StructScope->GetStructMemory());
						OwnerWidget->OnBuildSettingsModified(AssetClass);
					}
				});

			BuildSettingsWidget->SetContent(StructureDetailsView->GetWidget().ToSharedRef());

			// The view is built on selection, long after the search box was last typed in, so it starts out unfiltered.
			if (!SearchText.IsEmpty())
			{
				if (IDetailsView* DetailsView = StructureDetailsView->GetDetailsView())
				{
					DetailsView->SetSearchText(SearchText);
				}
			}
		}

		void SPreviewSettings::OnSearchTextChanged(const FText& NewText)
		{
			SearchText = NewText;

			if (PipelinesDetailView.IsValid())
			{
				PipelinesDetailView->SetSearchText(SearchText);
			}

			if (BuildSettingsDetailView.IsValid())
			{
				if (IDetailsView* DetailsView = BuildSettingsDetailView->GetDetailsView())
				{
					DetailsView->SetSearchText(SearchText);
				}
			}
		}

		void SPreviewSettings::Clear()
		{
			AllowedCategoryList.Empty();
			if (PipelinesDetailView.IsValid() && bHasPipelines)
			{
				PipelinesDetailView->SetObject(GetPipelineContainer(), /*bForceRefresh =*/ true);

				if (!SearchText.IsEmpty())
				{
					PipelinesDetailView->SetSearchText(SearchText);
				}
			}

			DisplayBuildSettings();
		}
	}
}
