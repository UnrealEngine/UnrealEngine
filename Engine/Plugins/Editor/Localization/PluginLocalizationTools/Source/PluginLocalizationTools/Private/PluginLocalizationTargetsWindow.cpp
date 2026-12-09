// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PluginLocalizationTargetsWindow.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "PluginDescriptor.h"
#include "PluginLocalizationUtils.h"
#include "SourceControlHelpers.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "PluginLocalizationTargetsWindow"

void SPluginLocalizationTargetsWindow::Construct(const FArguments& InArgs)
{
	for (int32 Index = 0; Index < (int32)ELocalizationTargetDescriptorLoadingPolicy::Max; ++Index)
	{
		PolicyOptions.Add(MakeShared<ELocalizationTargetDescriptorLoadingPolicy::Type>((ELocalizationTargetDescriptorLoadingPolicy::Type)Index));
	}
	for (int32 Index = 0; Index < (int32)ELocalizationConfigGenerationPolicy::Max; ++Index)
	{
		GenerationPolicyOptions.Add(MakeShared<ELocalizationConfigGenerationPolicy::Type>((ELocalizationConfigGenerationPolicy::Type)Index));
	}

	ChildSlot
	[
		SNew(SSplitter)

		// Left: plugin list
		+ SSplitter::Slot()
		.Value(0.4f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchHint", "Search plugins"))
				.OnTextChanged_Lambda([this](const FText& InText)
				{
					FilterString = InText.ToString();
					ApplyFilter(false);
				})
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.f, 0.f, 4.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 12.f, 0.f)
				[
					MakeFilterToggle(&bOnlyGameFeaturePlugins, LOCTEXT("OnlyGameFeatures", "Game Feature plugins only"),
						LOCTEXT("OnlyGFPTip", "Only show plugins that belong to Game Features."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 12.f, 0.f)
				[
					MakeFilterToggle(&bOnlyContentPlugins, LOCTEXT("OnlyContent", "Content plugins only"),
						LOCTEXT("OnlyContentTip", "Only show plugins that can contain content."))
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					MakeFilterToggle(&bShowEnginePlugins, LOCTEXT("ShowEngine", "Engine plugins"),
						LOCTEXT("ShowEngineTip", "Include plugins that live in the engine folder."))
				]

				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNullWidget::NullWidget
				]

				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 12.f, 0.f)
				[
					MakeFilterToggle(&bOnlyMissingTargets, LOCTEXT("OnlyMissing", "Missing targets only"),
						LOCTEXT("OnlyMissingTip", "Only show plugins with no localization targets."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 12.f, 0.f)
				[
					MakeFilterToggle(&bFilterBySettings, LOCTEXT("FilterBySettings", "Filter by settings"),
						LOCTEXT("FilterBySettingsTip", "Only show the plugins that are filtered by this tool's settings."))
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
						.Text(LOCTEXT("FixAll", "Add default targets"))
						.ToolTipText(LOCTEXT("FixTip", "Attempts to execute on all listed plugins that are missing a localization target; All the applicable plugins will have a default localization target added and saved."))
						.IsEnabled(this, &SPluginLocalizationTargetsWindow::FilterBySettings)
						.OnClicked(this, &SPluginLocalizationTargetsWindow::OnFixAllClicked)
				]
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SAssignNew(PluginListView, SListView<FPluginItemPtr>)
				.ListItemsSource(&FilteredItems)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SPluginLocalizationTargetsWindow::OnGeneratePluginRow)
				.OnSelectionChanged(this, &SPluginLocalizationTargetsWindow::OnPluginSelectionChanged)
			]
		]

		// Right: targets for the selected plugin
		+ SSplitter::Slot()
		.Value(0.6f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(8.f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
					.Text(this, &SPluginLocalizationTargetsWindow::GetSelectedPluginTitle)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 2.f, 0.f, 8.f)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(this, &SPluginLocalizationTargetsWindow::GetSelectedPluginPath)
				]

				// Read-only banner
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 8.f)
				[
					SNew(SHorizontalBox)
					.Visibility_Lambda([this]()
					{
						return SelectedPlugin.IsValid() && !IsSelectedPluginEditable() ? EVisibility::Visible : EVisibility::Collapsed;
					})
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SImage).Image(FAppStyle::GetBrush("Icons.Lock"))
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.Text(this, &SPluginLocalizationTargetsWindow::GetReadOnlyReason)
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f)
					[
						SNew(STextBlock).Text(LOCTEXT("TargetNameHeader", "Target name"))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(SBox).WidthOverride(160.f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("PolicyHeader", "Loading policy"))
							.ToolTipText(LOCTEXT("PolicyHeaderTip", "When the target's localization data is loaded."))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SBox).WidthOverride(152.f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("GenerationHeader", "Config generation"))
							.ToolTipText(LOCTEXT("GenerationHeaderTip", "Never: no localization pipeline data. User: you provide Config/Localization ini files. Auto: temporary configs are generated during the pipeline."))
						]
					]
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(TargetsBox, SVerticalBox)
						.IsEnabled(this, &SPluginLocalizationTargetsWindow::IsSelectedPluginEditable)
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 8.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SComboButton)
						.IsEnabled(this, &SPluginLocalizationTargetsWindow::IsSelectedPluginEditable)
						.OnGetMenuContent(this, &SPluginLocalizationTargetsWindow::MakeAddTargetMenu)
						.ButtonContent()
						[
							SNew(STextBlock).Text(LOCTEXT("AddTarget", "Add Target"))
						]
					]

					+ SHorizontalBox::Slot().FillWidth(1.f)
					[
						SNullWidget::NullWidget
					]

					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(SButton)
						.Text(LOCTEXT("Revert", "Revert"))
						.IsEnabled_Lambda([this]() { return bDirty; })
						.OnClicked(this, &SPluginLocalizationTargetsWindow::OnRevertClicked)
					]

					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
						.Text(LOCTEXT("Save", "Save"))
						.ToolTipText(LOCTEXT("SaveTip", "Check out the .uplugin and write the localization targets."))
						.IsEnabled_Lambda([this]() { return bDirty && IsSelectedPluginEditable(); })
						.OnClicked(this, &SPluginLocalizationTargetsWindow::OnSaveClicked)
					]
				]
			]
		]
	];

	RefreshPluginList();
	RebuildTargetsPanel();
}

TSharedRef<SWidget> SPluginLocalizationTargetsWindow::MakeFilterToggle(bool* bValue, const FText& Label, const FText& ToolTip)
{
	return SNew(SCheckBox)
		.ToolTipText(ToolTip)
		.IsChecked_Lambda([bValue]()
		{
			return *bValue ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; 
		})
		.OnCheckStateChanged_Lambda([this, bValue](ECheckBoxState NewState)
		{
			*bValue = (NewState == ECheckBoxState::Checked);
			ApplyFilter();
		})
		[
			SNew(STextBlock).Text(Label)
		];
}

void SPluginLocalizationTargetsWindow::RefreshPluginList()
{
	AllItems.Reset();
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		AllItems.Add(MakeShared<FPluginItem>(Plugin));
	}
	AllItems.Sort([](const FPluginItemPtr& A, const FPluginItemPtr& B)
	{
		return A->Plugin->GetName() < B->Plugin->GetName();
	});
	ApplyFilter();
}

void SPluginLocalizationTargetsWindow::ApplyFilter(bool bRefresh)
{
	FilteredItems.Reset();
	FPluginItemPtr SelectedItem;

	if (bRefresh || FilteredItemsView.IsEmpty())
	{
		FilteredItemsView.Reset();
		for (const FPluginItemPtr& Item : AllItems)
		{
			const IPlugin& Plugin = *Item->Plugin;

			if (bFilterBySettings && (!UE::PluginLocalizationUtils::ShouldCheckPlugin(Plugin) || !UE::PluginLocalizationUtils::IsRequiredLocalizationTarget(Plugin)))
			{
				continue;
			}
			if (bOnlyGameFeaturePlugins && !UE::PluginLocalizationUtils::IsGameFeaturePlugin(Plugin))
			{
				continue;
			}
			if (!bShowEnginePlugins && Plugin.GetLoadedFrom() == EPluginLoadedFrom::Engine)
			{
				continue;
			}
			if (bOnlyContentPlugins && !Plugin.CanContainContent())
			{
				continue;
			}
			if (bOnlyMissingTargets && Plugin.GetDescriptor().LocalizationTargets.Num() > 0)
			{
				continue;
			}

			FilteredItemsView.Add(Item);
		}
	}

	/**
	* FilteredItemsView contains all the plugins that are filtered by the settings and filter option checkboxes.
	* FilteredItems is the final list that would be displayed, it is further filtered by the search box text, 
	* this is to avoid the extensive testing of plugins vs. the settings during text changes in the search box.
	*/
	for (const FPluginItemPtr& Item : FilteredItemsView)
	{
		const IPlugin& Plugin = *Item->Plugin;

		if (!FilterString.IsEmpty()
			&& !Plugin.GetName().Contains(FilterString)
			&& !Plugin.GetFriendlyName().Contains(FilterString))
		{
			continue;
		}

		FilteredItems.Add(Item);
		if (SelectedPlugin.IsValid() && SelectedPlugin == Item->Plugin)
		{
			SelectedItem = Item;
		}
	}

	if (PluginListView.IsValid())
	{
		TGuardValue<bool> Guard(bIgnoreSelectionChange, true);
		PluginListView->RequestListRefresh();
		if (SelectedItem.IsValid())
		{
			PluginListView->SetSelection(SelectedItem);
		}
	}
}

TSharedRef<ITableRow> SPluginLocalizationTargetsWindow::OnGeneratePluginRow(FPluginItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	const TSharedRef<IPlugin> Plugin = Item->Plugin;

	return SNew(STableRow<FPluginItemPtr>, OwnerTable)
		.Padding(FMargin(4.f, 2.f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Warning"))
				.ToolTipText(LOCTEXT("NoTargetsTip", "This plugin has no localization targets."))
				.Visibility_Lambda([Plugin]()
				{
					return Plugin->GetDescriptor().LocalizationTargets.Num() == 0 ? EVisibility::Visible : EVisibility::Hidden;
				})
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Plugin->GetName()))
				.ToolTipText(FText::FromString(Plugin->GetDescriptorFileName()))
				.HighlightText_Lambda([this]() { return FText::FromString(FilterString); })
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text_Lambda([Plugin]() { return DescribeTargets(*Plugin); })
			]
		];
}

void SPluginLocalizationTargetsWindow::OnPluginSelectionChanged(FPluginItemPtr Item, ESelectInfo::Type SelectInfo)
{
	// Deselection (e.g. the item was filtered out) keeps the current plugin open.
	if (bIgnoreSelectionChange || !Item.IsValid())
	{
		return;
	}

	const TSharedPtr<IPlugin> NewPlugin = Item->Plugin;
	if (NewPlugin == SelectedPlugin)
	{
		return;
	}

	// Check if the current plugin has unsaved edits.
	// to ensure consistent user experience: switching plugins and closing the tab both warn about unsaved changes.
	if (!DiscardChangesAndContinue(FText::Format(LOCTEXT("SelectDiscard", "Select {0}"), FText::FromString(NewPlugin->GetName()))))
	{
		// User chose to keep the changes, so revert the selection to the previous plugin.
		TGuardValue<bool> Guard(bIgnoreSelectionChange, true);
		const FPluginItemPtr* Previous = FilteredItems.FindByPredicate([this](const FPluginItemPtr& Candidate)
		{
			return Candidate->Plugin == SelectedPlugin;
		});
		if (Previous)
		{
			PluginListView->SetSelection(*Previous);
		}
		else
		{
			PluginListView->ClearSelection();
		}
		return;
	}

	// Clear the cache of available targets for the old selected plugin
	TargetsOnDisk.Empty();
	SelectedPlugin = NewPlugin;
	LoadSelectedPluginTargets();
}

void SPluginLocalizationTargetsWindow::LoadSelectedPluginTargets()
{
	EditedTargets.Reset();
	if (SelectedPlugin.IsValid())
	{
		for (const FLocalizationTargetDescriptor& Target : SelectedPlugin->GetDescriptor().LocalizationTargets)
		{
			EditedTargets.Add(MakeShared<FLocalizationTargetDescriptor>(Target));
		}
	}
	// Clear the dirty flag after loading a fresh set of targets.
	// This is called after switching plugins or reverting changes, so the working copy matches the saved state.
	bDirty = false;
	RebuildTargetsPanel();
}

void SPluginLocalizationTargetsWindow::RebuildTargetsPanel()
{
	if (!TargetsBox.IsValid())
	{
		return;
	}

	TargetsBox->ClearChildren();

	if (!SelectedPlugin.IsValid())
	{
		TargetsBox->AddSlot().AutoHeight()
		[
			SNew(STextBlock).Text(LOCTEXT("NoSelection", "Select a plugin on the left."))
		];
		return;
	}

	if (EditedTargets.Num() == 0)
	{
		TargetsBox->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text(LOCTEXT("NoTargets", "This plugin has no localization targets. Use Add Target to create one."))
		];
		return;
	}

	for (const FTargetPtr& Target : EditedTargets)
	{
		TargetsBox->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			MakeTargetRow(Target)
		];
	}
}

TSharedRef<SWidget> SPluginLocalizationTargetsWindow::MakeTargetRow(FTargetPtr Target)
{
	const int32 PolicyIndex = FMath::Clamp((int32)Target->LoadingPolicy, 0, PolicyOptions.Num() - 1);
	const int32 GenerationIndex = FMath::Clamp((int32)Target->ConfigGenerationPolicy, 0, GenerationPolicyOptions.Num() - 1);

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SEditableTextBox)
			.Text_Lambda([Target]() 
			{
				return FText::FromString(Target->Name); 
			})
			.OnTextChanged_Lambda([this, Target](const FText& NewText)
			{
				if (Target->Name != NewText.ToString())
				{
					Target->Name = NewText.ToString();
					bDirty = true;
				}
			})
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(160.f)
			[
				SNew(SComboBox<FPolicyPtr>)
				.OptionsSource(&PolicyOptions)
				.InitiallySelectedItem(PolicyOptions[PolicyIndex])
				.OnGenerateWidget_Lambda([](FPolicyPtr Policy)
				{
					return SNew(STextBlock).Text(PolicyToText(*Policy));
				})
				.OnSelectionChanged_Lambda([this, Target](FPolicyPtr Policy, ESelectInfo::Type)
				{
					if (Policy.IsValid() && Target->LoadingPolicy != *Policy)
					{
						Target->LoadingPolicy = *Policy;
						bDirty = true;
					}
				})
				[
					SNew(STextBlock).Text_Lambda([Target]()
					{
						return PolicyToText(Target->LoadingPolicy);
					})
				]
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(120.f)
			[
				SNew(SComboBox<FGenerationPolicyPtr>)
				.OptionsSource(&GenerationPolicyOptions)
				.InitiallySelectedItem(GenerationPolicyOptions[GenerationIndex])
				.OnGenerateWidget_Lambda([](FGenerationPolicyPtr Policy)
				{
					return SNew(STextBlock).Text(GenerationPolicyToText(*Policy));
				})
				.OnSelectionChanged_Lambda([this, Target](FGenerationPolicyPtr Policy, ESelectInfo::Type)
				{
					if (Policy.IsValid() && Target->ConfigGenerationPolicy != *Policy)
					{
						Target->ConfigGenerationPolicy = *Policy;
						bDirty = true;
					}
				})
				[
					SNew(STextBlock).Text_Lambda([Target]() 
					{
						return GenerationPolicyToText(Target->ConfigGenerationPolicy); 
					})
				]
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("RemoveTarget", "Remove this target"))
			.OnClicked_Lambda([this, Target]()
			{
				EditedTargets.Remove(Target);
				bDirty = true;
				RebuildTargetsPanel();
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Delete"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		];
}

TSharedRef<SWidget> SPluginLocalizationTargetsWindow::MakeAddTargetMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);

	if (SelectedPlugin.IsValid())
	{
		const FString DefaultName = SelectedPlugin->GetName();
		const FText AddNamed = LOCTEXT("AddNamed", "Add \"{0}\"");

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("NewSection", "New"));
		MenuBuilder.AddMenuEntry(
			FText::Format(AddNamed, FText::FromString(DefaultName)),
			LOCTEXT("AddNamedTip", "Add a target named after the plugin (the usual convention)."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this, DefaultName]() { AddTarget(DefaultName); }),
				FCanExecuteAction::CreateLambda([this, DefaultName]() { return !HasEditedTarget(DefaultName); })));

		TArray<FString> PossibleTargets = UE::PluginLocalizationUtils::FindValidLocalizationTargets(*SelectedPlugin);
		for (FString PossibleTarget : PossibleTargets)
		{
			MenuBuilder.AddMenuEntry(
				FText::Format(AddNamed, FText::FromString(PossibleTarget)),
				LOCTEXT("AddPossibleTip", "Add this target."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([this, PossibleTarget]() { AddTarget(PossibleTarget); }),
					FCanExecuteAction::CreateLambda([this, PossibleTarget]() { return !HasEditedTarget(PossibleTarget); })));
		}

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AddEmpty", "Add empty target"),
			LOCTEXT("AddEmptyTip", "Add a target and type its name."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([this]() { AddTarget(FString()); })));
		MenuBuilder.EndSection();

		if (TargetsOnDisk.IsEmpty())
		{
			TargetsOnDisk = FindTargetNamesOnDisk();
		}

		if (TargetsOnDisk.Num() > 0)
		{
			MenuBuilder.BeginSection(NAME_None, LOCTEXT("OnDiskSection", "Found in plugin folder"));
			for (const FString& Name : TargetsOnDisk)
			{
				MenuBuilder.AddMenuEntry(
					FText::FromString(Name),
					LOCTEXT("OnDiskTip", "Existing Content/Localization folder or Config/Localization ini for this plugin."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([this, Name]() { AddTarget(Name); }),
						FCanExecuteAction::CreateLambda([this, Name]() { return !HasEditedTarget(Name); })));
			}
			MenuBuilder.EndSection();
		}
	}

	return MenuBuilder.MakeWidget();
}

void SPluginLocalizationTargetsWindow::AddTarget(const FString& Name)
{
	// Auto: the localization pipeline generates temporary configs, so a new target works without hand-written ini files.
	EditedTargets.Add(MakeShared<FLocalizationTargetDescriptor>(Name, ELocalizationTargetDescriptorLoadingPolicy::Always, ELocalizationConfigGenerationPolicy::Auto));
	// Mark as dirty so CanCloseWindow() will warn if the user closes without saving.
	bDirty = true;
	RebuildTargetsPanel();
}

bool SPluginLocalizationTargetsWindow::HasEditedTarget(const FString& Name) const
{
	return EditedTargets.ContainsByPredicate([&Name](const FTargetPtr& Target)
	{
		return Target->Name.Equals(Name, ESearchCase::IgnoreCase);
	});
}

TArray<FString> SPluginLocalizationTargetsWindow::FindTargetNamesOnDisk() const
{
	TArray<FString> Names;
	if (!SelectedPlugin.IsValid())
	{
		return Names;
	}

	// Content/Localization/<Target>/
	TArray<FString> Folders;
	IFileManager::Get().FindFiles(Folders, *(SelectedPlugin->GetContentDir() / TEXT("Localization") / TEXT("*")), /*Files*/ false, /*Directories*/ true);
	for (const FString& Folder : Folders)
	{
		Names.AddUnique(Folder);
	}

	// Config/Localization/<Target>_Gather.ini etc.
	TArray<FString> IniFiles;
	IFileManager::Get().FindFiles(IniFiles, *(SelectedPlugin->GetBaseDir() / TEXT("Config") / TEXT("Localization") / TEXT("*.ini")), /*Files*/ true, /*Directories*/ false);
	for (const FString& IniFile : IniFiles)
	{
		FString TargetName;
		if (FPaths::GetBaseFilename(IniFile).Split(TEXT("_"), &TargetName, nullptr, ESearchCase::CaseSensitive, ESearchDir::FromEnd) && !TargetName.IsEmpty())
		{
			Names.AddUnique(TargetName);
		}
	}

	Names.Sort();
	return Names;
}

bool SPluginLocalizationTargetsWindow::ValidateEditedTargets(FText& OutError) const
{
	TSet<FString> Seen;
	for (const FTargetPtr& Target : EditedTargets)
	{
		const FString& Name = Target->Name;
		if (Name.IsEmpty())
		{
			OutError = LOCTEXT("EmptyName", "Target names can't be empty.");
			return false;
		}

		for (const TCHAR Char : Name)
		{
			if (!FChar::IsAlnum(Char) && Char != TEXT('_') && Char != TEXT(' '))
			{
				OutError = FText::Format(LOCTEXT("InvalidName", "'{0}' is not a valid target name. Use letters, digits, spaces and underscores."), FText::FromString(Name));
				return false;
			}
		}

		bool bAlreadySeen = false;
		Seen.Add(Name.ToLower(), &bAlreadySeen);
		if (bAlreadySeen)
		{
			OutError = FText::Format(LOCTEXT("DuplicateName", "Target '{0}' is listed more than once."), FText::FromString(Name));
			return false;
		}
	}
	return true;
}

bool SPluginLocalizationTargetsWindow::DiscardChangesAndContinue(const FText DiscardReason) const
{
	if (bDirty && SelectedPlugin.IsValid())
	{
		// Warn the user about unsaved changes and ask if they want to discard them.
		const EAppReturnType::Type Answer = FMessageDialog::Open(EAppMsgType::YesNo,
			FText::Format(LOCTEXT("UnsavedChanges",
				"Discard unsaved localization target changes for '{0}'?"),
				FText::FromString(SelectedPlugin->GetName())), DiscardReason);

		return Answer == EAppReturnType::Yes;
	}

	return true;
}

FReply SPluginLocalizationTargetsWindow::OnFixAllClicked()
{
	if (!DiscardChangesAndContinue(LOCTEXT("FixAllDiscard","Set default to all!")))
	{
		return FReply::Handled();
	}

	TArray<UE::PluginLocalizationUtils::FLogMessage> Messages;
	for (FPluginItemPtr& Item : FilteredItems)
	{
		// Fix All skips plugins that already have a localization target.
		if (UE::PluginLocalizationUtils::PluginHasLocalizationTargets(*Item->Plugin))
		{
			continue;
		}

		FText Error;
		if (!UE::PluginLocalizationUtils::AddModularLocalizationTarget(Item->Plugin, Error) && !Error.IsEmpty())
		{
			Messages.Add(UE::PluginLocalizationUtils::MakeLogMessage(Error, EMessageSeverity::Error));
		}
		else
		{
			Messages.Add(UE::PluginLocalizationUtils::MakeLogMessage(FText::Format(LOCTEXT("OnFixMessage", "Added a localization target to: {0}"), FText::FromString(Item->Plugin->GetDescriptorFileName()))));
		}
	}

	UE::PluginLocalizationUtils::LogChangeMessages(Messages);

	// Reload the selected plugin, since it may have changed after the default fix was applied.
	LoadSelectedPluginTargets();
	// Refresh the plugin list
	ApplyFilter();
	return FReply::Handled();
}

FReply SPluginLocalizationTargetsWindow::OnSaveClicked()
{
	if (!SelectedPlugin.IsValid())
	{
		return FReply::Handled();
	}

	// Make sure we remove any leading or ending whitespace characters from the target names
	for (FTargetPtr& Target : EditedTargets)
	{
		Target->Name.TrimStartAndEndInline();
	}

	FText Error;
	if (!UE::PluginLocalizationUtils::CanEditPluginDescriptor(*SelectedPlugin, &Error) || !ValidateEditedTargets(Error))
	{
		UE::PluginLocalizationUtils::ShowNotification(Error, false);
		return FReply::Handled();
	}

	if (!UE::PluginLocalizationUtils::EditPluginDescriptor(SelectedPlugin, Error, true))
	{
		return FReply::Handled();
	}

	FPluginDescriptor NewDescriptor = SelectedPlugin->GetDescriptor();
	NewDescriptor.LocalizationTargets.Reset();
	for (const FTargetPtr& Target : EditedTargets)
	{
		NewDescriptor.LocalizationTargets.Add(*Target);
	}

	FText FailReason;
	if (!SelectedPlugin->UpdateDescriptor(NewDescriptor, FailReason))
	{
		UE::PluginLocalizationUtils::ShowNotification(FText::Format(LOCTEXT("SaveFailed", "Failed to update {0}: {1}"), FText::FromString(SelectedPlugin->GetName()), FailReason), false);
		return FReply::Handled();
	}

	UE::PluginLocalizationUtils::ShowNotification(FText::Format(LOCTEXT("Saved", "Saved localization targets for {0}. Restart the editor for loading changes to take effect."), FText::FromString(SelectedPlugin->GetName())), true);
	// Reload the saved targets and clear the dirty flag, allowing the window to close without prompting.
	LoadSelectedPluginTargets();
	ApplyFilter();
	return FReply::Handled();
}

FReply SPluginLocalizationTargetsWindow::OnRevertClicked()
{
	// Discard unsaved edits by reloading the targets from disk, which also clears the dirty flag.
	LoadSelectedPluginTargets();
	return FReply::Handled();
}

bool SPluginLocalizationTargetsWindow::CanCloseWindow() const
{
	return DiscardChangesAndContinue(LOCTEXT("CloseDiscard", "Closing Tab"));
}

FText SPluginLocalizationTargetsWindow::GetSelectedPluginTitle() const
{
	if (!SelectedPlugin.IsValid())
	{
		return LOCTEXT("NoPluginTitle", "No plugin selected");
	}
	// Show "(unsaved)" suffix when there are pending changes, so the user knows they have unsaved edits.
	// This matches the bDirty flag state and ties into CanCloseWindow() warnings.
	return FText::Format(LOCTEXT("PluginTitle", "{0}{1}"),
		FText::FromString(SelectedPlugin->GetName()),
		bDirty ? LOCTEXT("DirtySuffix", " (unsaved)") : FText::GetEmpty());
}

FText SPluginLocalizationTargetsWindow::GetSelectedPluginPath() const
{
	return SelectedPlugin.IsValid() ? FText::FromString(SelectedPlugin->GetDescriptorFileName()) : FText::GetEmpty();
}

bool SPluginLocalizationTargetsWindow::IsSelectedPluginEditable() const
{
	return SelectedPlugin.IsValid() && UE::PluginLocalizationUtils::CanEditPluginDescriptor(*SelectedPlugin);
}

bool SPluginLocalizationTargetsWindow::FilterBySettings() const
{
	return bFilterBySettings;
}

FText SPluginLocalizationTargetsWindow::GetReadOnlyReason() const
{
	FText Reason;
	if (SelectedPlugin.IsValid())
	{
		UE::PluginLocalizationUtils::CanEditPluginDescriptor(*SelectedPlugin, &Reason);
	}
	return Reason;
}

FText SPluginLocalizationTargetsWindow::PolicyToText(ELocalizationTargetDescriptorLoadingPolicy::Type Policy)
{
	return FText::FromString(ELocalizationTargetDescriptorLoadingPolicy::ToString(Policy));
}

FText SPluginLocalizationTargetsWindow::GenerationPolicyToText(ELocalizationConfigGenerationPolicy::Type Policy)
{
	return FText::FromString(ELocalizationConfigGenerationPolicy::ToString(Policy));
}

FText SPluginLocalizationTargetsWindow::DescribeTargets(const IPlugin& Plugin)
{
	const TArray<FLocalizationTargetDescriptor>& Targets = Plugin.GetDescriptor().LocalizationTargets;
	if (Targets.Num() == 0)
	{
		return LOCTEXT("NoTargetsShort", "no targets");
	}

	TArray<FString> Names;
	for (const FLocalizationTargetDescriptor& Target : Targets)
	{
		Names.Add(Target.Name);
	}
	return FText::FromString(FString::Join(Names, TEXT(", ")));
}

#undef LOCTEXT_NAMESPACE
