// Copyright Epic Games, Inc. All Rights Reserved.

#include "SInterchangeImportDialogPresetSection.h"

#include "InterchangeAssetImportData.h"
#include "InterchangeEditorUtilitiesBase.h"
#include "InterchangeImportDialogLog.h"
#include "InterchangeImportDialogStyle.h"
#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportPresetAsset.h"
#include "InterchangeImportPresetUtilities.h"
#include "InterchangeManager.h"
#include "InterchangePipelineBase.h"
#include "InterchangePipelineUtilities.h"
#include "SInterchangeImportDialogWithPreset.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Dialog/SCustomDialog.h"
#include "Dialogs/DlgPickPath.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "StructUtils/InstancedStruct.h"
#include "Styling/SlateIconFinder.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Interchange::ImportDialog
{
	constexpr float ImageSize = 16.0f;
	// Spacing between the Save / Save As / Reset text buttons.
	constexpr float ButtonPadding = 4.0f;

	namespace
	{
		static UInterchangeImportPresetAsset* CreateTransientPreset(const TArray<UObject*>& Pipelines, const UInterchangeTranslatorSettings* TranslatorSettings, const UInterchangeTranslatorBase& Translator, bool bIsSceneImport, bool bIsOverride)
		{
			UInterchangeImportPresetAsset* Preset = NewObject<UInterchangeImportPresetAsset>(GetTransientPackageAsObject(), NAME_None, RF_Transient);
			if (!Preset->SetTranslatorClass(Translator.GetClass()))
			{
				return nullptr;
			}

			if (TranslatorSettings)
			{
				if(!Preset->SetTranslatorSettings(TranslatorSettings))
				{
					UE_LOGF(LogInterchangeImportDialog, Warning, "CreateTransientPreset: Translator settings do not match translator %ls, using its defaults.", *Translator.GetClass()->GetName());
				}
			}

			for (UObject* PipelineObject : Pipelines)
			{
				const UInterchangePipelineBase* Pipeline = FInterchangePipelineUtilities::GetPipelineBase(PipelineObject);
				if (Pipeline && (bIsOverride || Pipeline->SupportReimport()))
				{
					Preset->AddPipelineObject(PipelineObject);
				}
			}

			if (Preset->GetPipelineObjectCount() == 0)
			{
				Preset->MarkAsGarbage();
				return nullptr;
			}

			Preset->ImportType = bIsSceneImport ? EImportPresetType::LevelImport : EImportPresetType::AssetImport;
			return Preset;
		}

		/**
		 * A reimport keeps the build settings of the mesh, not those of any preset, so the reimport preset shows them
		 * instead of the defaults it was created with.
		 */
		static void SetBuildSettingsFromMesh(UInterchangeImportPresetAsset& Preset, const UObject* ReimportObject)
		{
			if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(ReimportObject))
			{
				if (Preset.HasBuildSettings(UStaticMesh::StaticClass()) && StaticMesh->IsSourceModelValid(0))
				{
					FInterchangeStaticMeshBuildSettings MeshSettings;
					MeshSettings.BuildSettings = StaticMesh->GetSourceModel(0).BuildSettings;
					MeshSettings.NaniteSettings = StaticMesh->GetNaniteSettings();
					Preset.SetBuildSettings(UStaticMesh::StaticClass(), FInstancedStruct::Make(MeshSettings));
				}
			}
			else if (const USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(ReimportObject))
			{
				const FSkeletalMeshLODInfo* LODInfo = SkeletalMesh->GetLODInfo(0);
				if (Preset.HasBuildSettings(USkeletalMesh::StaticClass()) && LODInfo)
				{
					FInterchangeSkeletalMeshBuildSettings MeshSettings;
					MeshSettings.BuildSettings = LODInfo->BuildSettings;
					MeshSettings.NaniteSettings = SkeletalMesh->GetNaniteSettings();
					Preset.SetBuildSettings(USkeletalMesh::StaticClass(), FInstancedStruct::Make(MeshSettings));
				}
			}
		}
	}

	bool SInterchangeImportDialogPresetSection::InitializeFromTranslator(UInterchangeTranslatorBase* Translator, bool bIsSceneImport)
	{
		using namespace UE::Interchange;
		using namespace UE::Interchange::PresetAsset;

		if (!Translator)
		{
			return false;
		}

		FString SelectedPresetName = FPresetAssetUtilities::GetPresetAssetsForTranslator(*Translator, bIsSceneImport, DefaultPresets, EditablePresets);

		if ((DefaultPresets.IsEmpty() && EditablePresets.IsEmpty()))
		{
			return false;
		}

		// If no default preset selected for this translator, then the fallbacks will pick the 1st editable one
		const FString* SelectedPresetNamePtr = !SelectedPresetName.IsEmpty() ? &SelectedPresetName : nullptr;

		auto FindEditablePreset = [](const TArray<FAssetData>& AssetDataList, const FString* PresetName)
		{
			return AssetDataList.IndexOfByPredicate(
				[PresetName](const FAssetData& AssetData)
				{
					if (!AssetData.IsValid())
					{
						return false;
					}

					if (PresetName)
					{
						FString PresetDiplayName;
						AssetData.GetTagValue(FRegistryTags::DisplayNameTag, PresetDiplayName);
						if (PresetDiplayName != *PresetName)
						{
							return false;
						}
					}

					const UInterchangeImportPresetAsset* Asset = Cast<UInterchangeImportPresetAsset>(AssetData.GetAsset());
					return Asset && Asset->IsEditable();
				});
		};

		bool bAssetDataIsDefault = true;
		int32 SelectionIndex = FindEditablePreset(DefaultPresets, SelectedPresetNamePtr);
		if (SelectionIndex == INDEX_NONE)
		{
			bAssetDataIsDefault = false;
			SelectionIndex = FindEditablePreset(EditablePresets, SelectedPresetNamePtr);
		}

		if (SelectionIndex == INDEX_NONE)
		{
			bAssetDataIsDefault = true;
			SelectionIndex = FindEditablePreset(DefaultPresets, nullptr);
		}

		if (SelectionIndex == INDEX_NONE)
		{
			bAssetDataIsDefault = false;
			SelectionIndex = FindEditablePreset(EditablePresets, nullptr);
		}

		if (SelectionIndex == INDEX_NONE)
		{
			UE_LOGF(LogInterchangeImportDialog, Warning, "Import dialog: no editable import preset found for translator '%ls'", *Translator->GetName());
			return false;
		}

		OnSelectedPresetChanged(SelectionIndex, bAssetDataIsDefault);
		if (!ensure(PresetAsset.IsValid()))
		{
			return false;
		}

		if (FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin())
		{
			CurrentSelection.bIsDirty = OwnerWidget->WasPresetRestoredFromCache();
		}

		return true;
	}

	bool SInterchangeImportDialogPresetSection::InitializeForReimport(const UE::Interchange::FImportAsyncHelper& AsyncHelper, bool bIsSceneImport)
	{
		using namespace UE::Interchange;
		if (AsyncHelper.Translators.IsEmpty() || !AsyncHelper.Translators[0])
		{
			return false;
		}

		UInterchangeAssetImportData* ImportData = UInterchangeAssetImportData::GetFromObject(AsyncHelper.TaskData.ReimportObject);
		if (!ImportData)
		{
			return false;
		}

		const UInterchangeTranslatorBase* Translator = AsyncHelper.Translators[0];
		UInterchangeImportPresetAsset* Preset = CreateTransientPreset(ImportData->GetPipelines(), ImportData->GetTranslatorSettings(), *Translator, bIsSceneImport, /*bIsOverride*/false);
		if (!Preset)
		{
			return false;
		}

		SetBuildSettingsFromMesh(*Preset, AsyncHelper.TaskData.ReimportObject);

		// Init the Reimport Preset
		TransientPreset.Reset(Preset);
		TransientPresetType = ETransientPresetType::Reimport;
		TransientPresetLabelText = FText::Format(NSLOCTEXT("ImportDialogPresetSection", "ReimportPresetLabel", "Reimport Settings ({0})"),
												FText::FromString(AsyncHelper.TaskData.ReimportObject->GetName()));

		DefaultPresets.Reset();
		EditablePresets.Reset();
		FPresetAssetUtilities::GetPresetAssetsForTranslator(*Translator, bIsSceneImport, DefaultPresets, EditablePresets);

		OnTransientPresetSelected();

		if (!ensure(PresetAsset.IsValid()))
		{
			// Leave the section as it was so the caller can fall back to InitializeFromTranslator
			TransientPreset.Reset();
			TransientPresetType = ETransientPresetType::None;
			TransientPresetLabelText = FText::GetEmpty();
			DefaultPresets.Reset();
			EditablePresets.Reset();
			CurrentSelection = FSelectionData{};
			return false;
		}

		// Nothing is restored from the settings cache on reimport, so what is shown matches the asset's import data.
		CurrentSelection.bIsDirty = false;

		return true;
	}

	bool SInterchangeImportDialogPresetSection::InitializeForOverride(UE::Interchange::FImportAsyncHelper& AsyncHelper, bool bIsSceneImport)
	{
		using namespace UE::Interchange;
		if (AsyncHelper.Translators.IsEmpty() || !AsyncHelper.Translators[0])
		{
			return false;
		}

		// The override pipelines are instances generated from the import parameters. Python ones cannot be stored
		// in a preset as they are, the original pipelines wrap them in assets that can.
		AsyncHelper.UpdateOriginalPipelines();

		const UInterchangeTranslatorBase* Translator = AsyncHelper.Translators[0];
		UInterchangeImportPresetAsset* Preset = CreateTransientPreset(AsyncHelper.OriginalPipelines, Translator->GetSettings(), *Translator, bIsSceneImport, /*bIsOverride*/true);
		if (!Preset)
		{
			return false;
		}

		// Init the Override Preset
		// The registry presets are not listed: the caller asked for these pipelines and nothing else.
		TransientPreset.Reset(Preset);
		TransientPresetType = ETransientPresetType::Override;
		TransientPresetLabelText = NSLOCTEXT("ImportDialogPresetSection", "OverridePresetLabel", "Override Settings");

		OnTransientPresetSelected();

		if (!ensure(PresetAsset.IsValid()))
		{
			// Leave the section as it was so the caller can fall back to InitializeFromTranslator
			TransientPreset.Reset();
			TransientPresetType = ETransientPresetType::None;
			TransientPresetLabelText = FText::GetEmpty();
			CurrentSelection = FSelectionData{};
			return false;
		}

		// The settings cache is not applied on top of override pipelines, so what is shown matches what the caller passed in.
		CurrentSelection.bIsDirty = false;

		return true;
	}

	void SInterchangeImportDialogPresetSection::Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset)
	{
		using namespace UE::Interchange;
		using namespace UE::Interchange::PresetAsset;

		SImportDialogSectionBase::Construct(SImportDialogSectionBase::FArguments(), InOwnerWidgetWeakPtr, InPresetAsset);
		if (!OwnerWidgetWeakPtr.IsValid())
		{
			return;
		}

		const bool bIsSceneImport = InArgs._ImportType == EImportType::ImportType_Scene;
		bool bReimportOrOverride = false;

		// Override and reimport are mutually exclusive, override has precedence
		if (FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin())
		{
			FImportAsyncHelperPtr AsyncHelper = OwnerWidget->GetAsyncHelper();
			if (AsyncHelper.IsValid())
			{
				if (AsyncHelper->TaskData.bIsOverride)
				{
					bReimportOrOverride = InitializeForOverride(*AsyncHelper, bIsSceneImport);
				}
				else if (AsyncHelper->TaskData.bIsReimport)
				{
					bReimportOrOverride = InitializeForReimport(*AsyncHelper, bIsSceneImport);
				}
			}
		}

		if (!bReimportOrOverride)
		{
			if (!InitializeFromTranslator(InArgs._Translator, bIsSceneImport))
			{
				return;
			}
		}

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Left)
			.Padding(0.f, 0.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, Layout::LabelPadding, 0.f)
				[
					// Reserve the shared label column width so the dropdown lines up with the import source path.
					SNew(SBox)
					.MinDesiredWidth(Layout::LabelColumnWidth)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
						.Text(NSLOCTEXT("ImportDialogPresetSection", "PresetLabel", "Preset"))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				.Padding(0.f, 0.f, 0.f, 0.f)
				[
					GetComboButtonWidget()
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				.Padding(0.f, 0.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					.Padding(ButtonPadding, 0.f, 0.f, 0.f)
					[
						GetSaveButtonWidget()
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					.Padding(ButtonPadding, 0.f, 0.f, 0.f)
					[
						GetSaveAsButtonWidget()
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					.Padding(ButtonPadding, 0.f, 0.f, 0.f)
					[
						GetResetButtonWidget()
					]
				]
			]
		];
	}

	TSharedRef<SWidget> SInterchangeImportDialogPresetSection::GetComboButtonWidget()
	{
		static const FSlateIcon SlateIcon = FSlateIconFinder::FindIcon("PipelineConfigurationIcon.PipelineStackPreset");

		return SNew(SComboButton)
		.OnGetMenuContent(this, &SInterchangeImportDialogPresetSection::GetMenuContent)
		.HasDownArrow(true)
		.ButtonContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 0.f, 0.f)
			[
				SNew(SBox)
				.WidthOverride(ImageSize)
				.HeightOverride(ImageSize)
				[
					SNew(SImage)
					.Image(SlateIcon.GetOptionalIcon())
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0)
			.VAlign(VAlign_Center)
			.Padding(Layout::LabelPadding, 0.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text(this, &SInterchangeImportDialogPresetSection::GetSelectedPresetDisplayLabelText)
				.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
			]
		];
	}

	FText SInterchangeImportDialogPresetSection::GetSelectedPresetDisplayLabelText() const
	{
		using namespace UE::Interchange::PresetAsset;

		static const FText NoSelection = NSLOCTEXT("ImportDialogPresetSection", "NoPresetSelected", "No Selection");

		if (CurrentSelection.bIsTransient)
		{
			return GetTransientPresetLabelText();
		}

		if (const FAssetData* AssetData = GetAssetDataFromSelection())
		{
			FString PresetDisplayName;
			AssetData->GetTagValue(FRegistryTags::DisplayNameTag, PresetDisplayName);
			return FText::FromString(PresetDisplayName);
		}

		return NoSelection;
	}

	const FText& SInterchangeImportDialogPresetSection::GetTransientPresetLabelText() const
	{
		return TransientPresetLabelText;
	}

	TSharedRef<SWidget> SInterchangeImportDialogPresetSection::GetSaveButtonWidget()
	{
		return SNew(SButton)
		.IsEnabled_Lambda([this]() { return IsSelectionValid() && !CurrentSelection.bIsTransient && !CurrentSelection.bIsDefault && CurrentSelection.bIsDirty; })
		.ToolTipText_Lambda(
			[this]()
			{
				if (CurrentSelection.bIsTransient)
				{
					return TransientPresetType == ETransientPresetType::Override
						? NSLOCTEXT("ImportDialogPresetSection", "SaveTooltip_Override", "Save is disabled for an override.")
						: NSLOCTEXT("ImportDialogPresetSection", "SaveTooltip_Reimport", "Save is disabled for a reimport.");
				}

				return NSLOCTEXT("ImportDialogPresetSection", "SaveTooltip", "Save the changes made to the preset.");
			})
		.OnClicked(this, &SInterchangeImportDialogPresetSection::OnSavePreset)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		[
			SNew(STextBlock)
				.Text(NSLOCTEXT("ImportDialogPresetSection", "SaveLabel", "Save"))
				.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
		];
	}

	TSharedRef<SWidget> SInterchangeImportDialogPresetSection::GetSaveAsButtonWidget()
	{
		return SNew(SButton)
		.IsEnabled_Lambda([this]() { return IsSelectionValid() && !CurrentSelection.bIsTransient && CurrentSelection.bIsDirty; })
			.ToolTipText_Lambda(
				[this]()
				{
					if (CurrentSelection.bIsTransient)
					{
						return TransientPresetType == ETransientPresetType::Override
							? NSLOCTEXT("ImportDialogPresetSection", "SaveAsTooltip_Override", "Save As is disabled for an override.")
							: NSLOCTEXT("ImportDialogPresetSection", "SaveAsTooltip_Reimport", "Save As is disabled for a reimport.");
					}

					return NSLOCTEXT("ImportDialogPresetSection", "SaveAsTooltip", "Save the changes made to the current preset as a new preset.");
				})
		.OnClicked(this, &SInterchangeImportDialogPresetSection::OnSavePresetAs)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		[
			SNew(STextBlock)
			.Text(NSLOCTEXT("ImportDialogPresetSection", "SaveAsLabel", "Save As"))
			.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
		];
	}

	TSharedRef<SWidget> SInterchangeImportDialogPresetSection::GetResetButtonWidget()
	{
		return SNew(SButton)
		.IsEnabled_Lambda([this]() { return IsSelectionValid() && CurrentSelection.bIsDirty; })
		.ToolTipText(NSLOCTEXT("ImportDialogPresetSection", "ResetTooltip", "Reset all pipelines' properties and translator settings to original values."))
		.OnClicked(this, &SInterchangeImportDialogPresetSection::OnResetPreset)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		[
			SNew(STextBlock)
			.Text(NSLOCTEXT("ImportDialogPresetSection", "ResetLabel", "Reset"))
			.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
		];
	}

	TSharedRef<SWidget> SInterchangeImportDialogPresetSection::GetMenuContent()
	{
		using namespace UE::Interchange::PresetAsset;

		static const FSlateIcon PipelineStackIcon = FSlateIconFinder::FindIcon("PipelineConfigurationIcon.PipelineStackPreset");

		constexpr bool bInShouldCloseWindowAfterMenuSelection = true;
		constexpr bool bCloseSelfOnly = true;
		constexpr bool bSearchable = false;
		FMenuBuilder MenuBuilder(bInShouldCloseWindowAfterMenuSelection, nullptr, nullptr, bCloseSelfOnly, &FCoreStyle::Get(), bSearchable);

		TSharedRef<SInterchangeImportDialogPresetSection> ThisSharedRef(StaticCastSharedRef<SInterchangeImportDialogPresetSection>(AsShared()));

		auto AddEntry = [&MenuBuilder](const FText& Label, const FExecuteAction& ExecuteAction)
		{
			FUIAction EntryAction;
			EntryAction.ExecuteAction = ExecuteAction;

			// Use the custom-widget overload rather than passing the icon to AddMenuEntry: the default
			// menu entry layout leaves the label almost flush against the icon, so we lay out the icon
			// and the label ourselves to control the spacing between them.
			MenuBuilder.AddMenuEntry(
				EntryAction,
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
						.WidthOverride(ImageSize)
						.HeightOverride(ImageSize)
						[
							SNew(SImage)
								.Image(PipelineStackIcon.GetOptionalIcon())
						]
				]
			+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(Layout::LabelPadding, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock)
						.Text(Label)
						.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
				]
				);
		};

		auto AddPresetEntry = [&ThisSharedRef, &AddEntry](const FAssetData* AssetData, int32 Index, bool bIsDefault)
		{
			if (AssetData && AssetData->IsValid())
			{
				FString PresetDisplayName;
				AssetData->GetTagValue(FRegistryTags::DisplayNameTag, PresetDisplayName);
				AddEntry(FText::FromString(PresetDisplayName), FExecuteAction::CreateSP(ThisSharedRef, &SInterchangeImportDialogPresetSection::OnSelectedPresetChanged, Index, bIsDefault));
			}
		};

		// Reimport or Override Section
		if (TransientPreset.IsValid())
		{
			const FText HeadingText = TransientPresetType == ETransientPresetType::Override
				? NSLOCTEXT("ImportDialogPresetSection", "OverridePresetsLabel", "Override")
				: NSLOCTEXT("ImportDialogPresetSection", "ReimportPresetsLabel", "Reimport");
			MenuBuilder.BeginSection(NAME_None, HeadingText);
			AddEntry(GetTransientPresetLabelText(), FExecuteAction::CreateSP(ThisSharedRef, &SInterchangeImportDialogPresetSection::OnTransientPresetSelected));
			MenuBuilder.EndSection();
		}

		// Default Section
		// On reimport there may be no registry preset at all, so an empty header is not shown.
		if (!DefaultPresets.IsEmpty())
		{
			MenuBuilder.BeginSection(NAME_None, NSLOCTEXT("ImportDialogPresetSection", "DefaultPresetsLabel", "Default Presets"));
			for (int32 Index = 0; Index < DefaultPresets.Num(); ++Index)
			{
				AddPresetEntry(&DefaultPresets[Index], Index, true);
			}
			MenuBuilder.EndSection();
		}

		// Custom Section
		if (EditablePresets.Num() > 0)
		{
			MenuBuilder.BeginSection(NAME_None, NSLOCTEXT("ImportDialogPresetSection", "CustomPresetsLabel", "Custom Presets"));
			for (int32 Index = 0; Index < EditablePresets.Num(); ++Index)
			{
				AddPresetEntry(&EditablePresets[Index], Index, false);
			}
			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

	void SInterchangeImportDialogPresetSection::OnSelectedPresetChanged(int32 NewIndex, bool bIsDefault)
	{
		if (!CurrentSelection.bIsTransient && CurrentSelection.bIsDefault == bIsDefault && CurrentSelection.Index == NewIndex)
		{
			return;
		}

		if (FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin())
		{
			const FAssetData* AssetData = GetAssetDataFromIndex(NewIndex, bIsDefault);
			if (AssetData == nullptr)
			{
				return;
			}

			UInterchangeImportPresetAsset* SelectedPresetAsset = Cast<UInterchangeImportPresetAsset>(AssetData->GetAsset());
			if (!ensure(SelectedPresetAsset && SelectedPresetAsset->IsEditable()))
			{
				return;
			}

			FSelectionData PreviousSelection = CurrentSelection;

			CurrentSelection.Index = NewIndex;
			CurrentSelection.bIsDefault = bIsDefault;
			CurrentSelection.bIsDirty = false;
			CurrentSelection.bIsTransient = false;

			PresetAsset = OwnerWidget->SetPresetAsset(SelectedPresetAsset);
			if (!ensure(PresetAsset.IsValid()))
			{
				CurrentSelection = MoveTemp(PreviousSelection);
			}
		}
	}

	void SInterchangeImportDialogPresetSection::OnTransientPresetSelected()
	{
		if (FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin())
		{
			if (!TransientPreset.IsValid() || CurrentSelection.bIsTransient)
			{
				return;
			}

			FSelectionData PreviousSelection = CurrentSelection;
			CurrentSelection.Index = INDEX_NONE;
			CurrentSelection.bIsDefault = false;
			CurrentSelection.bIsDirty = false;
			CurrentSelection.bIsTransient = true;

			PresetAsset = OwnerWidget->SetPresetAsset(TransientPreset.Get());
			if (!ensure(PresetAsset.IsValid()))
			{
				CurrentSelection = MoveTemp(PreviousSelection);
			}
		}
	}

	bool SInterchangeImportDialogPresetSection::IsSelectionValid() const
	{
		return
			CurrentSelection.bIsTransient ? TransientPreset.IsValid() :
			CurrentSelection.bIsDefault ? DefaultPresets.IsValidIndex(CurrentSelection.Index) : EditablePresets.IsValidIndex(CurrentSelection.Index);
	}

	const FAssetData* SInterchangeImportDialogPresetSection::GetAssetDataFromSelection() const
	{
		if (CurrentSelection.bIsTransient || !IsSelectionValid())
		{
			return nullptr;
		}

		return IsSelectionValid() ? (CurrentSelection.bIsDefault ? &DefaultPresets[CurrentSelection.Index] : &EditablePresets[CurrentSelection.Index]) : nullptr;
	}

	FReply SInterchangeImportDialogPresetSection::OnSavePreset()
	{
		if (CurrentSelection.bIsTransient)
		{
			return FReply::Handled();
		}

		const FAssetData* AssetData = GetAssetDataFromSelection();
		FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		if (AssetData && PresetAsset.IsValid() && OwnerWidget.IsValid())
		{
			if (UInterchangeEditorUtilitiesBase* EditorUtilities = UInterchangeManager::GetInterchangeManager().GetEditorUtilities())
			{
				if (UInterchangeImportPresetAsset* OriginalAsset = Cast<UInterchangeImportPresetAsset>(AssetData->GetAsset()))
				{
					if (!OwnerWidget->ApplyPipelinesToPresetAsset())
					{
						return FReply::Handled();
					}

					if (OriginalAsset == PresetAsset.Get())
					{
						if (EditorUtilities->SaveAsset(PresetAsset.Get()))
						{
							CurrentSelection.bIsDirty = false;
						}

						return FReply::Handled();
					}

					UPackage* OriginalPackage = OriginalAsset->GetPackage();
					const FString OriginalName = OriginalAsset->GetName();

					constexpr ERenameFlags DiscardRenameFlags = REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional | REN_AllowPackageLinkerMismatch;

					// Standalone keeps a garbage asset alive, see DiscardNewPresetAsset in OnSavePresetAs
					auto DiscardPresetAsset = [](UInterchangeImportPresetAsset* Asset)
					{
						Asset->ClearFlags(RF_Standalone | RF_Public);
						Asset->MarkAsGarbage();
					};

					FName NewName = MakeUniqueObjectName(GetTransientPackage(), UInterchangeImportPresetAsset::StaticClass(), TEXT("PresetAsset_Deleted"));
					OriginalAsset->Rename(*NewName.ToString(), GetTransientPackage(), DiscardRenameFlags);
					const EObjectFlags OrigCachedFlags = OriginalAsset->GetFlags();
					OriginalAsset->SetFlags(RF_Transient);

					// Saved from a copy so that PresetAsset stays the dialog's transient working copy.
					// Handing PresetAsset itself over would otherwise let a Reset reads back from the live asset (saved or not).					
					const EObjectFlags CopiedFlags = OrigCachedFlags & (RF_Public | RF_Standalone | RF_Transactional);
					UInterchangeImportPresetAsset* SavedAsset = NewObject<UInterchangeImportPresetAsset>(OriginalPackage, *OriginalName, CopiedFlags);

					if (ensure(SavedAsset->DeepCopy(PresetAsset.Get())) && EditorUtilities->SaveAsset(SavedAsset))
					{
						DiscardPresetAsset(OriginalAsset);
						CurrentSelection.bIsDirty = false;
					}
					else
					{
						// Restore original asset's path
						NewName = MakeUniqueObjectName(GetTransientPackage(), UInterchangeImportPresetAsset::StaticClass(), TEXT("PresetAsset_Deleted"));
						SavedAsset->Rename(*NewName.ToString(), GetTransientPackage(), DiscardRenameFlags);
						DiscardPresetAsset(SavedAsset);

						OriginalAsset->Rename(*OriginalName, OriginalPackage);
						if (!(OrigCachedFlags & RF_Transient))
						{
							OriginalAsset->ClearFlags(RF_Transient);
						}
					}
				}
			}
		}

		return FReply::Handled();
	}

	void SPresetSaveAsWidget::Construct(const FArguments& InArgs, const FString& InContentPath, const FString& InOriginalDisplayName, TSet<FString> InUsedDisplayNames)
	{
		ContentPath = InContentPath;
		OriginalDisplayName = InOriginalDisplayName;
		UsedDisplayNames = MoveTemp(InUsedDisplayNames);
		DisplayName = OriginalDisplayName + TEXT("_New");
		AssetName = TEXT("NewPresetAsset");

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.HAlign(HAlign_Left)
			.Padding(0.f, 0.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock).Text(NSLOCTEXT("ImportDialogPresetSection", "AssetNameLabel", "Preset Asset Name: "))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.HAlign(HAlign_Fill)
				[
					SAssignNew(AssetNameWidget, SEditableTextBox)
					.MinDesiredWidth(64.0f)
					.MaximumLength(64)
					.Text(FText::FromString(AssetName))
					.OnTextChanged_Lambda([this](const FText& /*NewText*/)
						{
							AssetName.Reset();
						})
					.OnVerifyTextChanged(this, &SPresetSaveAsWidget::ValidateAssetName)
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.HAlign(HAlign_Left)
			.Padding(0.f, 0.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock).Text(NSLOCTEXT("ImportDialogPresetSection", "PresetDisplayNameLabel", "Preset Display Name: "))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.HAlign(HAlign_Fill)
				[
					SAssignNew(DisplayNameWidget, SEditableTextBox)
					.MinDesiredWidth(64.0f)
					.MaximumLength(64)
					.Text(FText::FromString(DisplayName))
					.HintText(NSLOCTEXT("ImportDialogPresetSection", "DisplayNameHint", "Put a name not already used"))
					.OnTextChanged_Lambda([this](const FText& /*NewText*/)
						{
							DisplayName.Reset();
						})
					.OnVerifyTextChanged(this, &SPresetSaveAsWidget::ValidateDisplayName)
				]
			]
		];

		FText ErrorMessage;
		ValidateAssetName(FText::FromString(AssetName), ErrorMessage);
		AssetNameWidget->SetError(ErrorMessage);

		ErrorMessage = FText::GetEmpty();
		ValidateDisplayName(FText::FromString(DisplayName), ErrorMessage);
		DisplayNameWidget->SetError(ErrorMessage);
	}

	bool SPresetSaveAsWidget::ValidateAssetName(const FText& NewAssetNameText, FText& OutErrorMessage)
	{
		static FString InvalidCharacters = INVALID_OBJECTNAME_CHARACTERS;
		FString CurrentInvalidCharacter;
		FString FoundInvalidCharacters;
		FString NewAssetName = NewAssetNameText.ToString().TrimStartAndEnd();

		// Check whether the new name is valid.
		for (int32 StringIndex = 0; StringIndex < InvalidCharacters.Len(); ++StringIndex)
		{
			CurrentInvalidCharacter = InvalidCharacters.Mid(StringIndex, 1);

			if (NewAssetName.Contains(CurrentInvalidCharacter))
			{
				FoundInvalidCharacters += CurrentInvalidCharacter;
			}
		}

		if (!FoundInvalidCharacters.IsEmpty())
		{
			static const FText ErrorFormat = NSLOCTEXT("ImportDialogPresetSection", "NameContainsInvalidCharacters", "The object name may not contain the following characters:  {0}");
			OutErrorMessage = FText::Format(ErrorFormat, FText::FromString(FoundInvalidCharacters));
			AssetName.Reset();
			return false;
		}

		// Check whether an asset already exists, whatever its class is
		// 'Save As' always creates the preset, so a name already taken would have it built over an existing asset.
		FSoftObjectPath AssetPath = FSoftObjectPath(FTopLevelAssetPath(*FPaths::Combine(ContentPath, NewAssetName), *NewAssetName));

		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(AssetPath);

		if (AssetData.IsValid())
		{
			static const FText ErrorFormat = NSLOCTEXT("ImportDialogPresetSection", "AssetAlreadyExist", "An asset {0} already exists");
			OutErrorMessage = FText::Format(ErrorFormat, FText::FromString(AssetPath.ToString()));
			AssetName.Reset();
			return false;
		}

		AssetName = MoveTemp(NewAssetName);
		return true;
	}

	bool SPresetSaveAsWidget::ValidateDisplayName(const FText& NewDisplayNameText, FText& OutErrorMessage)
	{
		// #import_ui : We may want to restrict what a DisplayName should be
		FString NewDisplayName = NewDisplayNameText.ToString().TrimStartAndEnd();

		if (NewDisplayName.IsEmpty())
		{
			OutErrorMessage = NSLOCTEXT("ImportDialogPresetSection", "DisplayNameEmpty", "The display name cannot be empty");
			DisplayName.Reset();
			return false;
		}

		static const FString InvalidCharacters = FString(INVALID_OBJECTNAME_CHARACTERS).Replace(TEXT(" "), TEXT(""));
		FString FoundInvalidCharacters;
		for (const TCHAR InvalidCharacter : InvalidCharacters)
		{
			int32 FoundIndex = INDEX_NONE;
			if (NewDisplayName.FindChar(InvalidCharacter, FoundIndex))
			{
				FoundInvalidCharacters.AppendChar(InvalidCharacter);
			}
		}

		if (!FoundInvalidCharacters.IsEmpty())
		{
			static const FText ErrorFormat = NSLOCTEXT("ImportDialogPresetSection", "DisplayNameContainsInvalidCharacters", "The display name may not contain the following characters:  {0}");
			OutErrorMessage = FText::Format(ErrorFormat, FText::FromString(FoundInvalidCharacters));
			DisplayName.Reset();
			return false;
		}

		if (UsedDisplayNames.Contains(NewDisplayName))
		{
			static const FText ErrorFormat = NSLOCTEXT("ImportDialogPresetSection", "DisplayNameAlreadyUsed", "A preset named {0} already exists");
			OutErrorMessage = FText::Format(ErrorFormat, FText::FromString(NewDisplayName));
			DisplayName.Reset();
			return false;
		}

		DisplayName = MoveTemp(NewDisplayName);
		return true;
	}

	FReply SInterchangeImportDialogPresetSection::OnSavePresetAs()
	{
		using namespace UE::Interchange::PresetAsset;

		if (CurrentSelection.bIsTransient)
		{
			return FReply::Handled();
		}

		FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		if (OwnerWidget.IsValid() && PresetAsset.IsValid())
		{
			if (UInterchangeEditorUtilitiesBase* EditorUtilities = UInterchangeManager::GetInterchangeManager().GetEditorUtilities())
			{
				// Ask the user for the root path where they want to save the preset
				FString ContentPath("/Game");
				{
					TSharedRef<SDlgPickPath> PickContentPathDlg =
						SNew(SDlgPickPath)
						.Title(NSLOCTEXT("ImportDialogPresetSection", "ChooseImportRootContentPath", "Choose Location for saving the preset asset"))
						.DefaultPath(FText::FromString(ContentPath));

					if (PickContentPathDlg->ShowModal() == EAppReturnType::Cancel)
					{
						return FReply::Handled();
					}

					ContentPath = PickContentPathDlg->GetPath().ToString();
				}

				// Presets are picked by display name when the dialog opens, see InitializeFromTranslator
				TSet<FString> UsedDisplayNames;
				for (const TArray<FAssetData>* AssetDataArray : { &DefaultPresets, &EditablePresets })
				{
					for (const FAssetData& AssetData : *AssetDataArray)
					{
						FString PresetDisplayName;
						if (AssetData.IsValid() && AssetData.GetTagValue(FRegistryTags::DisplayNameTag, PresetDisplayName))
						{
							UsedDisplayNames.Add(MoveTemp(PresetDisplayName));
						}
					}
				}

				TSharedPtr<SPresetSaveAsWidget> SaveAsWidget = SNew(SPresetSaveAsWidget, ContentPath, PresetAsset->DisplayName.ToString(), MoveTemp(UsedDisplayNames));

				bool bSaveConfirmed = false;

				TSharedRef<SCustomDialog> PresetSaveDialog = SNew(SCustomDialog)
				.WindowArguments(
					SWindow::FArguments()
					.SizingRule(ESizingRule::UserSized)
				)
				.Title(FText(NSLOCTEXT("ImportDialogPresetSection", "PresetSaveDialog", "Save New Preset")))
				.ContentAreaPadding(FMargin{ 10.0f })
				.Content()
				[
					SaveAsWidget.ToSharedRef()
				]
				.Buttons({
					SCustomDialog::FButton(
					NSLOCTEXT("ImportDialogPresetSection", "PresetSaveDialog_Save", "Save"),
					FSimpleDelegate::CreateLambda([&bSaveConfirmed]()
					{
						bSaveConfirmed = true;
					}),
					SCustomDialog::EButtonRole::Confirm)
					.SetIsEnabled(TAttribute<bool>::CreateLambda([&SaveAsWidget]()
					{
						return !SaveAsWidget->AssetName.IsEmpty() && !SaveAsWidget->DisplayName.IsEmpty();
					})),
					SCustomDialog::FButton(
					NSLOCTEXT("ImportDialogPresetSection", "PresetSaveDialog_Cancel", "Cancel"),
					FSimpleDelegate::CreateLambda([&SaveAsWidget]()
					{
						SaveAsWidget->AssetName = FString();
					}),
					SCustomDialog::EButtonRole::Cancel)
				});

				PresetSaveDialog->ShowModal();

				if (bSaveConfirmed && !SaveAsWidget->AssetName.IsEmpty() && !SaveAsWidget->DisplayName.IsEmpty())
				{
					if (!OwnerWidget->ApplyPipelinesToPresetAsset())
					{
						return FReply::Handled();
					}

					if (UPackage* Package = CreatePackage(*FPaths::Combine(ContentPath, SaveAsWidget->AssetName)))
					{
						Package->FullyLoad();

						UInterchangeImportPresetAsset* NewPresetAsset = NewObject<UInterchangeImportPresetAsset>(Package, *(SaveAsWidget->AssetName), RF_Standalone | RF_Public | RF_Transactional);

						// Standalone keeps it alive, and it would stay at that path for the next Save As to run into
						auto DiscardNewPresetAsset = [NewPresetAsset]()
							{
								NewPresetAsset->ClearFlags(RF_Standalone | RF_Public);
								NewPresetAsset->MarkAsGarbage();
							};

						if (!ensure(NewPresetAsset->DeepCopy(PresetAsset.Get())))
						{
							DiscardNewPresetAsset();
							return FReply::Handled();
						}

						NewPresetAsset->DisplayName = *SaveAsWidget->DisplayName;

						if (EditorUtilities->SaveAsset(NewPresetAsset))
						{
							IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
							AssetRegistry.AssetCreated(NewPresetAsset);

							FAssetData NewAssetData = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(NewPresetAsset));

							FNotificationInfo Info(FText::Format(
								NSLOCTEXT("ImportDialogPresetSection", "PresetSavedNotification", "Preset saved: {0}"),
								FText::FromString(NewPresetAsset->GetPathName())));
							Info.ExpireDuration = 5.0f;
							FSlateNotificationManager::Get().AddNotification(Info);

							OwnerWidget->SavedPresetAssets.Add(NewAssetData);

							int32 SelectionIndex = EditablePresets.Add(MoveTemp(NewAssetData));
							OnSelectedPresetChanged(SelectionIndex, false);
						}
						else
						{
							DiscardNewPresetAsset();
						}
					}
				}
			}
		}

		return FReply::Handled();
	}

	FReply SInterchangeImportDialogPresetSection::OnResetPreset()
	{
		FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		if (!OwnerWidget)
		{
			return FReply::Handled();
		}

		UInterchangeImportPresetAsset* SourcePreset = nullptr;
		if (CurrentSelection.bIsTransient)
		{
			SourcePreset = TransientPreset.Get();
		}

		else if (const FAssetData* AssetData = GetAssetDataFromSelection())
		{
			// Dropped as well, otherwise resetting would only last until the dialog is reopened and the settings
			// the user just discarded were applied again.
			OwnerWidget->ClearCachedPreset();
			SourcePreset = Cast<UInterchangeImportPresetAsset>(AssetData->GetAsset());
		}

		if (SourcePreset)
		{
			// On failure the owner keeps its previous preset, so this section keeps pointing at it too
			UInterchangeImportPresetAsset* NewPresetAsset = OwnerWidget->SetPresetAsset(SourcePreset);
			if (ensure(NewPresetAsset))
			{
				PresetAsset = NewPresetAsset;
				CurrentSelection.bIsDirty = false;
			}
		}

		return FReply::Handled();
	}
}
