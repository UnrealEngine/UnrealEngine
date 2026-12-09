// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangePresetProjectSettingsCustomization.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InterchangeImportPresetAsset.h"
#include "InterchangeProjectSettings.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/TransactionObjectEvent.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/SegmentedControlStyle.h"
#include "Styling/StyleColors.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UObject/Class.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"

namespace
{
	// Persist a config object to the correct .ini, mirroring FSettingsSection::Save so edits land in the same
	// file the settings editor would use. 
	void SaveSettingsConfig(UObject* Object)
	{
		if (!Object)
		{
			return;
		}

		UClass* Class = Object->GetClass();
		if (Class->HasAnyClassFlags(CLASS_DefaultConfig))
		{
			Object->TryUpdateDefaultConfigFile();
		}
		else if (Class->HasAnyClassFlags(CLASS_GlobalUserConfig))
		{
			Object->UpdateGlobalUserConfigFile();
		}
		else if (Class->HasAnyClassFlags(CLASS_ProjectUserConfig))
		{
			Object->UpdateProjectUserConfigFile();
		}
		else
		{
			Object->SaveConfig();
		}
	}

	// Notifies a Profiles-array change through its property handle so the settings editor changes persists into
	// the correct .ini file (with source control, analytics and undo)
	struct FScopeNotifyProfileChange
	{
	public:
		template<typename Predicate>
		FScopeNotifyProfileChange(TSharedPtr<IPropertyHandle> Handle, Predicate&& Pred, const FText& TransactionDescription = NSLOCTEXT("InterchangePresetSettings", "EditPresetSettings", "Edit Interchange Preset Settings"))
			: Transaction{ TransactionDescription } // Without an open transaction the settings object's Modify() records nothing, so edits are not undoable.
			, Handle{ Handle }
		{
			if (ensure(Handle.IsValid()))
			{
				Handle->NotifyPreChange();

				::Invoke(std::forward<Predicate>(Pred));
			}
		}

		~FScopeNotifyProfileChange()
		{
			if (Handle.IsValid())
			{
				// Notify will fire a PostEditChangeProperty and refresh any details views bound to the handle.
				Handle->NotifyPostChange(EPropertyChangeType::ValueSet);
				Handle->NotifyFinishedChangingProperties();

				// Unlike NotifiyPostChange above we need to replicate the code in FSettingsSection::Save
				// to ensure that everything is serialized in the correct .ini file
				TArray<UObject*> OuterObjects;
				Handle->GetOuterObjects(OuterObjects);
				for (UObject* Object : OuterObjects)
				{
					SaveSettingsConfig(Object);
				}
			}
		}
	private:
		// Must be declared first to be constructed first (opens the Transaction) and destroyed last (commits it)
		FScopedTransaction Transaction;
		TSharedPtr<IPropertyHandle> Handle;
	};

	bool IsPresetAssetUnavailable(const FSoftObjectPath& PresetAssetPath)
	{
		if (PresetAssetPath.IsNull())
		{
			return false;
		}

		const IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (!AssetRegistry)
		{
			return false;
		}

		return !AssetRegistry->IsLoadingAssets() ?
			!AssetRegistry->GetAssetByObjectPath(PresetAssetPath).IsValid() :
			false;
	}

	/** Returns the list of plugins that needs to be enabled if a preset is not available*/
	FText ResolvePresetAssetOwningPlugin(const FSoftObjectPath& PresetAssetPath)
	{
		if (!PresetAssetPath.IsValid())
		{
			return FText::FromString(TEXT("The referenced preset asset is not available."));
		}

		IPluginManager& PluginManager = IPluginManager::Get();
		const FString PackageName = PresetAssetPath.GetLongPackageName();
		FString RootPath, PackagePath, LeafName;
		FPackageName::SplitPackageName(PackageName, &RootPath, &PackagePath, &LeafName);
		TSharedPtr<IPlugin> OwningPlugin = PluginManager.FindPluginFromPath(RootPath);
		if (!OwningPlugin)
		{
			return FText::FromString(FString::Printf(TEXT("'%s' is not available.\nThe plugin that provides it is likely disabled."), *PackageName));
		}

		if (!OwningPlugin->IsHidden())
		{
			return FText::FromString(FString::Printf(TEXT("'%s' is not available.\nEnable the '%s' plugin to use it."), *PackageName, *OwningPlugin->GetFriendlyName()));
		}

		TArray<FString> Dependents;
		TArray<TSharedRef<IPlugin>> DiscoveredPlugins = PluginManager.GetDiscoveredPlugins();
		for (TSharedRef<IPlugin> DiscoveredPlugin : DiscoveredPlugins)
		{
			if (DiscoveredPlugin->IsHidden())
			{
				continue;
			}

			for (const FPluginReferenceDescriptor& Reference : DiscoveredPlugin->GetDescriptor().Plugins)
			{
				if (Reference.bEnabled && Reference.Name == OwningPlugin->GetName())
				{
					Dependents.AddUnique(DiscoveredPlugin->GetFriendlyName());
					break;
				}
			}
		}

		if (Dependents.IsEmpty())
		{
			return FText::FromString(FString::Printf(
					TEXT("'%s' is not available.\nIt is provided by the hidden '%s' plugin, which must be enabled by a plugin that depends on it."),
					*PackageName, *OwningPlugin->GetFriendlyName()));
		}
		else if (Dependents.Num() == 1)
		{
			return FText::FromString(FString::Printf(
				TEXT("'%s' is not available.\nEnable the '%s' plugin to use it."),
				*PackageName, *Dependents[0]));
		}
		else
		{
			return FText::FromString(FString::Printf(
				TEXT("'%s' is not available.\nEnable one of these plugins to use it: %s."),
				*PackageName, *FString::Join(Dependents, TEXT(", "))));
		}
	}
}

FInterchangePresetSettingsCustomization::~FInterchangePresetSettingsCustomization()
{
	if (SettingsCDO)
	{
		SettingsCDO->OnSettingsReloaded().RemoveAll(this);
	}
}

TSharedRef<IDetailCustomization> FInterchangePresetSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FInterchangePresetSettingsCustomization());
}

void FInterchangePresetSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);

	SettingsCDO = Objects.IsValidIndex(0) ? Cast<UInterchangePresetProjectSettings>(Objects[0].Get()) : nullptr;

	if (!SettingsCDO)
	{
		return;
	}

	// Make sure that the Default profile cannot be renamed.
	SettingsCDO->DefaultProfile.ProfileName = TEXT("Default");

	// Store the Profiles handle so changes are notified and saved to config. Editing the Default profile
	// also persists through it, because a config=Engine object always does a full section save.
	ProfilesHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UInterchangePresetProjectSettings, Profiles));
	if (!ProfilesHandle.IsValid())
	{
		return;
	}
	DetailBuilder.HideProperty(ProfilesHandle);

	// The Default profile is a distinct property from the Profiles array, so it needs its own handle for the
	// settings editor to persist edits to it. It is hidden because the custom profile bar already renders it.
	DefaultProfileHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UInterchangePresetProjectSettings, DefaultProfile));
	if (!DefaultProfileHandle.IsValid())
	{
		return;
	}
	DetailBuilder.HideProperty(DefaultProfileHandle);

	DetailBuilder.EditCategory(TEXT("Editor Interface"));
	DetailBuilder.EditCategory(TEXT("General"));
	DetailBuilder.EditCategory(TEXT("Editor Generic Pipeline Class"));
	DetailBuilder.EditCategory(TEXT("Converters"));

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Import Preset Per Group"));

	Category.AddCustomRow(NSLOCTEXT("InterchangePresetSettings", "ProfileBarFilterString", "Interchange Preset Profile Profiles Import Preset Per Group Default"))
		[
			BuildProfileBar()
		];

	Category.AddCustomRow(NSLOCTEXT("InterchangePresetSettings", "PresetAssetsFilterString", "Interchange Preset Assets Profile Import Preset Per Group Show Dialog On"))
		[
			SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			BuildPresetWidget()
		]
		];

	// "Reset to Defaults" reloads config in-place without firing a property-change event, so listen to
	// the settings object's own reload broadcast to rebuild our cached widgets.
	SettingsCDO->OnSettingsReloaded().AddSP(this, &FInterchangePresetSettingsCustomization::HandleSettingsReloaded);
}

void FInterchangePresetSettingsCustomization::HandleSettingsReloaded()
{
	if (!SettingsCDO)
	{
		return;
	}

	// External changes (e.g. "Reset to Defaults") can reset the profiles and the active index, so
	// re-establish the same invariants CustomizeDetails sets up on first open.
	SettingsCDO->DefaultProfile.ProfileName = TEXT("Default");
	SettingsCDO->SetActiveProfile();

	RefreshWidgets();
}

void FInterchangePresetSettingsCustomization::RefreshWidgets()
{
	// Rebuild our cached widgets so they reflect the current settings state immediately.
	RefreshProfileBar();
	if (PresetWidget.IsValid())
	{
		PresetWidget->Refresh();
	}
}

bool FInterchangePresetSettingsCustomization::MatchesContext(const FTransactionContext& InContext, const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts) const
{
	for (const TPair<UObject*, FTransactionObjectEvent>& ObjectContext : TransactionObjectContexts)
	{
		if (ObjectContext.Key == SettingsCDO)
		{
			return true;
		}
	}

	return false;
}

void FInterchangePresetSettingsCustomization::PostUndo(bool bSuccess)
{
	if (!bSuccess || !SettingsCDO)
	{
		return;
	}

	// The transactor reverts SettingsCDO in memory but never touches the .ini, so re-save it here to keep disk
	// in sync with the undone/redone state. Without this the change reappears on the next editor launch or on
	// any PostReloadConfig, because the previously saved .ini still holds the pre-undo values.
	SaveSettingsConfig(SettingsCDO);

	// The transactor has already restored SettingsCDO (including ActiveProfileIndex), so unlike a config
	// reload we must NOT call SetActiveProfile() here - just rebuild the cached widgets. SDetailsView only
	// invalidates standard property nodes on undo, so our custom rows would otherwise show stale data.
	RefreshWidgets();
}

void FInterchangePresetSettingsCustomization::PostRedo(bool bSuccess)
{
	PostUndo(bSuccess);
}

TSharedRef<SWidget> FInterchangePresetSettingsCustomization::BuildProfileBar()
{
	SAssignNew(ProfileBar, SHorizontalBox);
	RefreshProfileBar();
	return ProfileBar.ToSharedRef();
}

void FInterchangePresetSettingsCustomization::RefreshProfileBar()
{
	if (!ProfileBar.IsValid() || !SettingsCDO)
	{
		return;
	}

	ProfileBar->ClearChildren();

	// Default profile tab
	ProfileBar->AddSlot()
		.AutoWidth()
		.Padding(2.f)
		[
			CreateProfileTab(INDEX_NONE)
		];

	for (int32 Index = 0; Index < SettingsCDO->Profiles.Num(); ++Index)
	{
		ProfileBar->AddSlot()
			.AutoWidth()
			.Padding(2.f)
			[
				CreateProfileTab(Index)
			];
	}

	// Add a Preset Profile
	ProfileBar->AddSlot()
		.AutoWidth()
		.Padding(6.f, 0.f)
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(TEXT("SimpleButton")))
				.ContentPadding(4)
				.ToolTipText(FText::FromString(TEXT("Add Profile")))
				.OnClicked_Lambda(
					[this]()
					{
						FScopeNotifyProfileChange
						(ProfilesHandle,
						 [this]()
						 {
							 SettingsCDO->Modify();
							 
							 auto ProfileExists = [this](const FString& Name)
							 {
								return SettingsCDO->Profiles.ContainsByPredicate(
								[&](const FInterchangeImportPresetProfile& Profile)
								{
									return Profile.ProfileName.Equals(Name, ESearchCase::IgnoreCase);
								});
							 };

							 int32 Index = 1;
							 FString NewName;
							 do
							 {
								 NewName = FString::Printf(TEXT("Profile%d"), Index);
								 Index++;
							 } while (ProfileExists(NewName));

							 FInterchangeImportPresetProfile& NewProfile = SettingsCDO->Profiles.AddDefaulted_GetRef();
							 NewProfile.ProfileName = NewName;

							 SettingsCDO->SetActiveProfile(SettingsCDO->Profiles.Num() - 1);

							 if (PresetWidget.IsValid())
							 {
								 PresetWidget->Refresh();
							 }
						 });
						RefreshProfileBar();
						return FReply::Handled();
					})

				[
					SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Plus"))
						.ColorAndOpacity(FStyleColors::AccentGreen)
				]
		];
}

TSharedRef<SWidget> FInterchangePresetSettingsCustomization::CreateProfileTab(int32 Index)
{
	// INDEX_NONE is the Default profile tab; it can be duplicated but not renamed or removed.
	const bool bIsDefault = (Index == INDEX_NONE);

	auto DisableMenuForDefault = FCanExecuteAction::CreateLambda([bIsDefault]() { return !bIsDefault; });

	const FName CheckBoxStyle = SettingsCDO->IsProfileActive(Index) ? "SegmentedCombo.Left" : "DetailsView.SectionButton";

	// Editable text used to rename the tab either from the menu or when double-clicked
	TSharedPtr<SInlineEditableTextBlock> InlineText;

	SAssignNew(InlineText, SInlineEditableTextBlock)
		.Text_Lambda(
			[this, Index]()
			{
				if (!SettingsCDO->IsValidProfileIndex(Index))
				{
					return FText::GetEmpty();
				}

				return FText::FromString(SettingsCDO->GetProfile(Index).ProfileName);
			})
		.OnTextCommitted_Lambda(
			[this, Index, bIsDefault](const FText& NewText, ETextCommit::Type TextCommitType)
			{
				if (bIsDefault || !SettingsCDO->IsValidProfileIndex(Index))
				{
					return;
				}

				// Cancel the rename
				if (TextCommitType == ETextCommit::OnCleared)
				{
					return;
				}

				const FString NewName = NewText.ToString().TrimStartAndEnd();

				const FString OldName = SettingsCDO->GetProfile(Index).ProfileName;

				if (NewName.IsEmpty() || NewName == OldName)
				{
					return;
				}

				// Update the UInterchangeEditorSettings::UsedPresetGroupName after a renaming
				UInterchangeEditorSettings* EditorSettings = GetMutableDefault<UInterchangeEditorSettings>();
				const bool bRenameGroupName= EditorSettings && EditorSettings->GetUsedPresetGroupName() == FName(*OldName);

				FScopeNotifyProfileChange(ProfilesHandle, [this, Index, &NewName, EditorSettings, bRenameGroupName]()
				{
					SettingsCDO->Modify();
					SettingsCDO->GetProfile(Index).ProfileName = NewName;

					if (bRenameGroupName)
					{
						EditorSettings->Modify();
						EditorSettings->SetUsedPresetGroupName(FName(*NewName));
					}
				});
				RefreshProfileBar();
			})
		.OnVerifyTextChanged_Lambda(
			[this, Index, bIsDefault](const FText& InText, FText& OutErrorMessage)
			{
				const FString NewName = InText.ToString().TrimStartAndEnd();

				if (NewName.IsEmpty())
				{
					OutErrorMessage = NSLOCTEXT("InterchangePresetSettings", "EmptyProfileName", "Name cannot be empty");
					return false;
				}
				
				if (!FName::IsValidXName(NewName, INVALID_LONGPACKAGE_CHARACTERS INVALID_OBJECTNAME_CHARACTERS, &OutErrorMessage))
				{
					return false;
				}

				const FText DuplicateError = NSLOCTEXT("InterchangePresetSettings", "DuplicateProfileName", "A profile with this name already exists");

				if (!bIsDefault && SettingsCDO->DefaultProfile.ProfileName.Equals(NewName, ESearchCase::IgnoreCase))
				{
					OutErrorMessage = DuplicateError;
					return false;
				}

				for (int32 ProfileIndex = 0; ProfileIndex < SettingsCDO->Profiles.Num(); ++ProfileIndex)
				{
					if (ProfileIndex == Index)
					{
						continue;
					}

					if (SettingsCDO->Profiles[ProfileIndex].ProfileName.Equals(NewName, ESearchCase::IgnoreCase))
					{
						OutErrorMessage = DuplicateError;
						return false;
					}
				}

				return true;
			})
		.ColorAndOpacity(FSlateColor::UseForeground());

	// Build the right segment's combo style once, re-tinting it with the same Primary colors the
	// active (checked) left segment uses, so both halves of the tab show the exact same blue.
	if (!bActiveTabComboStyleInitialized)
	{
		ActiveTabComboStyle = FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SegmentedCombo.Right");

		FButtonStyle ActiveButton = ActiveTabComboStyle.ButtonStyle;
		ActiveButton.Normal.TintColor  = FStyleColors::Primary;       // matches left CheckedImage
		ActiveButton.Hovered.TintColor = FStyleColors::PrimaryHover;  // matches left CheckedHoveredImage
		ActiveButton.Pressed.TintColor = FStyleColors::PrimaryPress;  // matches left CheckedPressedImage
		ActiveTabComboStyle.SetButtonStyle(ActiveButton);

		bActiveTabComboStyleInitialized = true;
	}

	// The thin divider is the SegmentedControl's Input-colored background showing through a 1px gap,
	// exactly like the native control. The style (and its brush) is owned by the style set, so taking
	// its address is safe for the widget's lifetime.
	const FSegmentedControlStyle& SegmentedStyle = FAppStyle::Get().GetWidgetStyle<FSegmentedControlStyle>("SegmentedControl");

	return
		SNew(SBorder)
		.BorderImage_Lambda(
			[this, Index, BackgroundBrush = &SegmentedStyle.BackgroundBrush]()
			{
				// Only the active tab shows the divider/frame; inactive tabs stay flat.
				return SettingsCDO->IsProfileActive(Index) ? BackgroundBrush : FStyleDefaults::GetNoBrush();
			})
		.Padding(FMargin(1.f))
		[
			SNew(SHorizontalBox)
			// Tab button
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SCheckBox)
				.Style(FAppStyle::Get(), CheckBoxStyle)
				.IsChecked_Lambda(
					[this, Index]()
					{
						return SettingsCDO->IsProfileActive(Index) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda(
					[this, Index, WeakInlineText = TWeakPtr<SInlineEditableTextBlock>(InlineText)](ECheckBoxState NewState)
					{
						if (NewState != ECheckBoxState::Checked)
						{
							return;
						}

						FScopeNotifyProfileChange(ProfilesHandle, [this, Index]()
						{
							SettingsCDO->Modify();
							SettingsCDO->SetActiveProfile(Index);
						});

						if (PresetWidget.IsValid())
						{
							PresetWidget->Refresh();
						}
						RefreshProfileBar();
					})
				[
					SNew(SBorder)
						.BorderImage(FStyleDefaults::GetNoBrush())
						.OnMouseDoubleClick_Lambda(
							[bIsDefault, WeakInlineText = TWeakPtr<SInlineEditableTextBlock>(InlineText)]
							(const FGeometry&, const FPointerEvent&)
							{
								if (bIsDefault)
								{
									return FReply::Handled();
								}

								if (TSharedPtr<SInlineEditableTextBlock> Pinned = WeakInlineText.Pin())
								{
									Pinned->EnterEditingMode();
								}
								return FReply::Handled();
							})
						[
							InlineText.ToSharedRef()
						]
				]
		]

	// Menu button (vertical dots)
	+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(1.f, 0.f, 0.f, 0.f)
		[
			SNew(SComboButton)
				.ComboButtonStyle(&ActiveTabComboStyle)
				.HasDownArrow(false)
				.ForegroundColor(FSlateColor::UseForeground())
				.Visibility_Lambda(
					[this, Index]()
					{
						return SettingsCDO->IsProfileActive(Index) ? EVisibility::Visible : EVisibility::Collapsed;
					})
				.OnGetMenuContent_Lambda(
					[this, Index, DisableMenuForDefault, WeakInlineText = TWeakPtr<SInlineEditableTextBlock>(InlineText)]() // Avoid keeping a strong reference on the widget (small optimization?)
					{
						FMenuBuilder MenuBuilder(true, nullptr);

						// Rename Menu
						MenuBuilder.AddMenuEntry(
							FText::FromString("Rename Profile"),
							FText::GetEmpty(),
							FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
							FUIAction{
							FExecuteAction::CreateLambda(
								[WeakInlineText]()
								{
									if (TSharedPtr<SInlineEditableTextBlock> Pinned = WeakInlineText.Pin())
									{
										Pinned->EnterEditingMode();
									}
								})
							,
							DisableMenuForDefault });

						// Duplicate Menu
						MenuBuilder.AddMenuEntry(
							FText::FromString("Duplicate Profile"),
							FText::GetEmpty(),
							FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Duplicate"),
							FExecuteAction::CreateLambda(
							[this, Index]()
							{
								if (!SettingsCDO->IsValidProfileIndex(Index))
								{
									return;
								}

								FScopeNotifyProfileChange(ProfilesHandle, [this, Index]()
								{
									SettingsCDO->Modify();
									FInterchangeImportPresetProfile Copy = SettingsCDO->GetProfile(Index);
									Copy.ProfileName += TEXT("_Copy");
									SettingsCDO->Profiles.Add(Copy);
									SettingsCDO->SetActiveProfile(SettingsCDO->Profiles.Num() - 1);
								});

								if (PresetWidget.IsValid())
								{
									PresetWidget->Refresh();
								}
								RefreshProfileBar();
							}));

						// Delete Menu
						MenuBuilder.AddMenuEntry(
							FText::FromString("Delete Profile"),
							FText::GetEmpty(),
							FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
							FUIAction{
							FExecuteAction::CreateLambda(
							[this, Index]()
							{
								if (!SettingsCDO->Profiles.IsValidIndex(Index))
								{
									return;
								}

								FScopeNotifyProfileChange(ProfilesHandle, [this, Index]()
								{
									SettingsCDO->Modify();
									SettingsCDO->Profiles.RemoveAt(Index);
									SettingsCDO->SetActiveProfile(); // fall back to the Default tab
								});

								if (PresetWidget.IsValid())
								{
									PresetWidget->Refresh();
								}
								RefreshProfileBar();
							}),
							DisableMenuForDefault });

						return MenuBuilder.MakeWidget();
					})
				.ButtonContent()
				[
					SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.EllipsisVerticalNarrow"))
				]
			]
		];
}

TSharedRef<SWidget> FInterchangePresetSettingsCustomization::BuildPresetWidget()
{
	// Rebuild every CustomizeDetails (don't cache): a cached list would keep a stale ProfilesHandle from
	// the previous layout, making its NotifyPostChange a no-op so in-place edits never save to config.
	PresetWidget = SNew(SInterchangePresetList, SettingsCDO.Get(), ProfilesHandle, DefaultProfileHandle);

	return PresetWidget.ToSharedRef();
}

void SInterchangePresetList::Construct(const FArguments&, UInterchangePresetProjectSettings* InSettings, TSharedPtr<IPropertyHandle> InProfilesHandle, TSharedPtr<IPropertyHandle> InDefaultProfileHandle)
{
	SettingsCDO = InSettings;
	ProfilesHandle = InProfilesHandle;
	DefaultProfileHandle = InDefaultProfileHandle;

	// Built once and kept alive for the lifetime of the widget: each row's SComboBox keeps a raw
	// pointer to this array through its OptionsSource.
	EnumOptions.Add(MakeShared<EInterchangeImportPreset>(EInterchangeImportPreset::Never));
	EnumOptions.Add(MakeShared<EInterchangeImportPreset>(EInterchangeImportPreset::Import));
	EnumOptions.Add(MakeShared<EInterchangeImportPreset>(EInterchangeImportPreset::Reimport));
	EnumOptions.Add(MakeShared<EInterchangeImportPreset>(EInterchangeImportPreset::ImportAndReimport));

	BuildSource();

	ChildSlot
		[
			SNew(SVerticalBox)

				// Header row
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(SHorizontalBox)

						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
								.Text(FText::FromString("Preset Assets"))
								.Font(IDetailLayoutBuilder::GetDetailFontBold())
						]

						// Search bar to filter the list by preset asset name
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(2.f, 0.f)
						.VAlign(VAlign_Center)
						[
							SNew(SBox)
								.WidthOverride(180.f)
								[
									SAssignNew(SearchBox, SSearchBox)
										.HintText(FText::FromString(TEXT("Search Presets")))
										.ToolTipText(FText::FromString(TEXT("Filter presets by asset name and/or translator class")))
										.OnTextChanged_Lambda(
											[this](const FText& NewText)
											{
												SearchText = NewText;
												Refresh();
											})
								]
						]

						// Add a new preset asset
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(2.f, 0.f)
						.VAlign(VAlign_Center)
						[
							SNew(SButton)
								.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(TEXT("SimpleButton")))
								.ContentPadding(4)
								.ToolTipText(FText::FromString(TEXT("Add Preset Asset")))
								.OnClicked_Lambda(
									[this]()
									{
										OnAddClicked();
										return FReply::Handled();
									})
								[
									SNew(SImage)
										.Image(FAppStyle::GetBrush("Icons.PlusCircle"))
										.ColorAndOpacity(FSlateColor::UseForeground())
								]
						]

						// Empty the whole array
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(2.f, 0.f)
						.VAlign(VAlign_Center)
						[
							SNew(SButton)
								.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(TEXT("SimpleButton")))
								.ContentPadding(4)
								.ToolTipText(FText::FromString(TEXT("Remove All Preset Assets")))
								.OnClicked_Lambda(
									[this]()
									{
										OnEmptyClicked();
										return FReply::Handled();
									})
								[
									SNew(SImage)
										.Image(FAppStyle::GetBrush("Icons.Delete"))
										.ColorAndOpacity(FSlateColor::UseForeground())
								]
						]
				]

			// Bound the list height so the SListView scrolls internally with its own scrollbar,
			// The max height is computed dynamically to fill the panel down to the bottom of the window.
			+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SAssignNew(ListContainer, SBox)
						.MaxDesiredHeight(this, &SInterchangePresetList::GetListMaxHeight)
						[
							SAssignNew(ListView, SListView<TSharedPtr<FRowItem>>)
								.ListItemsSource(&Items)
								.OnGenerateRow(this, &SInterchangePresetList::OnGenerateRow)
								.SelectionMode(ESelectionMode::None)
						]
				]
		];
}

void SInterchangePresetList::Refresh()
{
	BuildSource();

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

FOptionalSize SInterchangePresetList::GetListMaxHeight() const
{
	constexpr float FallbackHeight = 300.f;
	constexpr float MinHeight = 120.f;
	constexpr float BottomMargin = 40.f;

	if (!ListContainer.IsValid())
	{
		return FOptionalSize(FallbackHeight);
	}

	const FGeometry& ListGeometry = ListContainer->GetTickSpaceGeometry();
	const FVector2f LocalSize = ListGeometry.GetLocalSize();
	if (LocalSize.X <= 0.f)
	{
		return FOptionalSize(FallbackHeight);
	}

	TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(ListContainer.ToSharedRef());
	if (!Window.IsValid())
	{
		return FOptionalSize(FallbackHeight);
	}

	const FGeometry& WindowGeometry = Window->GetTickSpaceGeometry();
	const float ListTopAbsolute = ListGeometry.GetAbsolutePosition().Y;
	const float WindowBottomAbsolute = WindowGeometry.GetAbsolutePosition().Y + WindowGeometry.GetAbsoluteSize().Y;

	// Convert the absolute space available below the list into local units for the desired-size constraint.
	const float AbsolutePerLocal = ListGeometry.GetAbsoluteSize().X / LocalSize.X;
	if (AbsolutePerLocal <= 0.f)
	{
		return FOptionalSize(FallbackHeight);
	}

	const float AvailableLocal = (WindowBottomAbsolute - ListTopAbsolute) / AbsolutePerLocal - BottomMargin;
	return FOptionalSize(FMath::Max(AvailableLocal, MinHeight));
}

TSharedRef<ITableRow> SInterchangePresetList::OnGenerateRow(TSharedPtr<FRowItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	const FMargin RowPadding(6.f, 2.f);
	const FMargin FieldPadding(2.f, 2.f);
	// Fixed name/value proportions mimicking the default details-row split (not drag-resizable).
	constexpr float NameColumnFill = 0.33f;
	constexpr float ValueColumnFill = 0.27f;

	TSharedPtr<SBorder> RowBorder;

	TSharedRef<ITableRow> TableRow =
		SNew(STableRow<TSharedPtr<FRowItem>>, OwnerTable)
		.Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row"))
		.Padding(RowPadding)
		[
			// Block surrounding a single FInterchangeImportPresetAssetSettings entry
			SAssignNew(RowBorder, SBorder)
			.Padding(FMargin(6.f, 4.f))
			[
				SNew(SVerticalBox)

					// Block header: entry title + remove button
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)

							+ SHorizontalBox::Slot()
							.FillWidth(1.f)
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
									.Text_Lambda(
										[this, Item]()
										{
											if (const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index))
											{
												if (!Asset->GetPresetAsset().IsNull())
												{
													return FText::FromString(Asset->GetPresetAsset().GetAssetName());
												}
											}
											return FText::FromString(TEXT("Preset Asset"));
										})
									.Font(IDetailLayoutBuilder::GetDetailFontBold())
							]

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(SButton)
									.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(TEXT("SimpleButton")))
									.ContentPadding(4)
									.ToolTipText(FText::FromString(TEXT("Remove")))
									.OnClicked_Lambda(
										[this, Item]()
										{
											if (!SettingsCDO)
											{
												return FReply::Handled();
											}

											TArray<FInterchangeImportPresetAssetSettings>& Assets = SettingsCDO->GetActiveProfile().PresetAssets;

											if (Assets.IsValidIndex(Item->Index))
											{
												FScopeNotifyProfileChange(GetActiveProfileHandle(), [this, &Assets, Item]()
												{
													SettingsCDO->Modify();
													Assets.RemoveAt(Item->Index);
												},
												NSLOCTEXT("InterchangePresetSettings", "RemovePresetAsset", "Remove Preset Asset"));
												Refresh();
											}

											return FReply::Handled();
										})
									[
										SNew(SImage)
											.Image(FAppStyle::GetBrush("Icons.Delete"))
											.ColorAndOpacity(FSlateColor::UseForeground())
									]
							]
					]

					// Field row 1: Translator Class Path (read-only, class short name only)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FieldPadding)
					[
						SNew(SHorizontalBox)
							.Visibility_Lambda(
								[this, Item]()
								{
									const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index);
									return (Asset && IsPresetAssetUnavailable(Asset->GetPresetAsset())) ? EVisibility::Collapsed : EVisibility::Visible;
								})

							// Name column
							+ SHorizontalBox::Slot()
							.FillWidth(NameColumnFill)
							.VAlign(VAlign_Center)
							.Padding(2.f, 0.f, 8.f, 0.f)
							[
								SNew(STextBlock)
									.Text(FText::FromString("Translator"))
									.Font(IDetailLayoutBuilder::GetDetailFont())
							]

							// 1px vertical separator, like the details-view column divider
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SSeparator)
									.Orientation(Orient_Vertical)
									.Thickness(1.f)
							]

							// Value column
							+ SHorizontalBox::Slot()
							.FillWidth(ValueColumnFill)
							.VAlign(VAlign_Center)
							.Padding(8.f, 0.f, 0.f, 0.f)
							[
								SNew(STextBlock)
									.Font(IDetailLayoutBuilder::GetDetailFont())
									.Text_Lambda(
										[this, Item]()
										{
											if (const UInterchangeImportPresetAsset* PresetAsset = ResolvePresetAssetObject(Item->Index))
											{
												return FText::FromString(PresetAsset->GetTranslatorClassPath().GetAssetName());
											}

											return FText::GetEmpty();
										})
							]
					]

					// Field row 2: Import Type (read-only text)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FieldPadding)
					[
						SNew(SHorizontalBox)
							// Collapse this row when the preset asset is unavailable (see Field row 1).
							.Visibility_Lambda(
								[this, Item]()
								{
									const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index);
									return (Asset && IsPresetAssetUnavailable(Asset->GetPresetAsset())) ? EVisibility::Collapsed : EVisibility::Visible;
								})

							// Name column
							+ SHorizontalBox::Slot()
							.FillWidth(NameColumnFill)
							.VAlign(VAlign_Center)
							.Padding(2.f, 0.f, 8.f, 0.f)
							[
								SNew(STextBlock)
									.Text(FText::FromString("Import Type"))
									.Font(IDetailLayoutBuilder::GetDetailFont())
							]

							// 1px vertical separator, like the details-view column divider
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SSeparator)
									.Orientation(Orient_Vertical)
									.Thickness(1.f)
							]

							// Value column
							+ SHorizontalBox::Slot()
							.FillWidth(ValueColumnFill)
							.VAlign(VAlign_Center)
							.Padding(8.f, 0.f, 0.f, 0.f)
							[
								SNew(STextBlock)
									.Font(IDetailLayoutBuilder::GetDetailFont())
									.Text_Lambda(
										[this, Item]()
										{
											if (const UInterchangeImportPresetAsset* PresetAsset = ResolvePresetAssetObject(Item->Index))
											{
												return UEnum::GetDisplayValueAsText(PresetAsset->ImportType);
											}

											return FText::GetEmpty();
										})
							]
					]

					// Field row 3: Preset Asset picker
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FieldPadding)
					[
						SNew(SHorizontalBox)

							// Name column
							+ SHorizontalBox::Slot()
							.FillWidth(NameColumnFill)
							.VAlign(VAlign_Center)
							.Padding(2.f, 0.f, 8.f, 0.f)
							[
								SNew(STextBlock)
									.Text(FText::FromString("Preset Asset"))
									.Font(IDetailLayoutBuilder::GetDetailFont())
							]

							// 1px vertical separator, like the details-view column divider
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SSeparator)
									.Orientation(Orient_Vertical)
									.Thickness(1.f)
							]

							// Value column
							+ SHorizontalBox::Slot()
							.FillWidth(ValueColumnFill)
							.VAlign(VAlign_Center)
							.Padding(8.f, 0.f, 0.f, 0.f)
							[
								// Switch between the normal asset picker and a "Not available" message when the
								// referenced preset asset cannot be resolved (e.g. its providing plugin is disabled).
								SNew(SWidgetSwitcher)
								.WidgetIndex_Lambda(
									[this, Item]()
									{
										const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index);
										return (Asset && IsPresetAssetUnavailable(Asset->GetPresetAsset())) ? 1 : 0;
									})

								// Index 0: the reference is set to an available asset, or is unset - normal picker.
								+ SWidgetSwitcher::Slot()
								[
									SNew(SObjectPropertyEntryBox)
									.AllowedClass(UInterchangeImportPresetAsset::StaticClass())
									.AllowClear(true)
									.DisplayUseSelected(true)
									.DisplayThumbnail(true)
									.ThumbnailPool(UThumbnailManager::Get().GetSharedThumbnailPool())
									.DisplayCompactSize(true)
									// Hide assets already chosen in other rows of the active profile, so each
									// preset asset can only be picked once. The current row is skipped so its own
									// selection stays visible and can be re-picked.
									.OnShouldFilterAsset_Lambda(
										[this, Item](const FAssetData& AssetData)
										{
											if (!SettingsCDO)
											{
												return false;
											}
											
											UInterchangeImportPresetAsset* CurrentPresetAsset = Cast<UInterchangeImportPresetAsset>(AssetData.GetAsset());
											if (!CurrentPresetAsset)
											{
												return false;
											}

											const TArray<FInterchangeImportPresetAssetSettings>& Assets = SettingsCDO->GetActiveProfile().PresetAssets;

											for (int32 Index = 0; Index < Assets.Num(); ++Index)
											{
												if (Index == Item->Index)
												{
													continue;
												}

												if (UInterchangeImportPresetAsset* PresetAsset = Cast<UInterchangeImportPresetAsset>(Assets[Index].GetPresetAsset().TryLoad()))
												{
													if (CurrentPresetAsset->GetTranslatorClassPath() == PresetAsset->GetTranslatorClassPath() &&
														CurrentPresetAsset->ImportType == PresetAsset->ImportType)
													{
														return true;
													}
												}
											}

											return false;
										})
									.ObjectPath_Lambda(
										[this, Item]()
										{
											if (const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index))
											{
												return Asset->GetPresetAsset().GetAssetPathString();
											}

											return FString{};
										})
									.OnObjectChanged_Lambda(
										[this, Item](const FAssetData& Data)
										{
											if (FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index))
											{
												FScopeNotifyProfileChange(GetActiveProfileHandle(), [this, Asset, &Data]()
												{
													SettingsCDO->Modify();
													Asset->SetPresetAsset(Data.GetSoftObjectPath());
												});
											}
										})
								]

								// Index 1: the reference is set but the asset is unavailable (plugin disabled) -
								// show a message instead of the picker, which would otherwise just say "None".
								+ SWidgetSwitcher::Slot()
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("Not available")))
									.ToolTipText_Lambda(
										[this, Item]()
										{
											const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index);
											return ResolvePresetAssetOwningPlugin(Asset ? Asset->GetPresetAsset().GetAssetPathString() : FSoftObjectPath{});
										})
									.Font(IDetailLayoutBuilder::GetDetailFont())
									.ColorAndOpacity(FStyleColors::Warning)
								]
							]
					]

					// Field row 4: Show Dialog On enum
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FieldPadding)
					[
						SNew(SHorizontalBox)
							.Visibility_Lambda(
								[this, Item]()
								{
									const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index);
									return (Asset && IsPresetAssetUnavailable(Asset->GetPresetAsset())) ? EVisibility::Collapsed : EVisibility::Visible;
								})

							// Name column
							+ SHorizontalBox::Slot()
							.FillWidth(NameColumnFill)
							.VAlign(VAlign_Center)
							.Padding(2.f, 0.f, 8.f, 0.f)
							[
								SNew(STextBlock)
									.Text(FText::FromString("Show Dialog On"))
									.Font(IDetailLayoutBuilder::GetDetailFont())
							]

							// 1px vertical separator, like the details-view column divider
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SSeparator)
									.Orientation(Orient_Vertical)
									.Thickness(1.f)
							]

							// Value column
							+ SHorizontalBox::Slot()
							.FillWidth(ValueColumnFill)
							.VAlign(VAlign_Center)
							.Padding(8.f, 0.f, 0.f, 0.f)
							[
								SNew(SComboBox<TSharedPtr<EInterchangeImportPreset>>)
									.OptionsSource(&EnumOptions)
									.OnGenerateWidget_Lambda(
										[](TSharedPtr<EInterchangeImportPreset> Value)
										{
											return SNew(STextBlock).Text(UEnum::GetDisplayValueAsText(*Value));
										})
									.OnSelectionChanged_Lambda(
										[this, Item](TSharedPtr<EInterchangeImportPreset> NewValue, ESelectInfo::Type)
										{
											if (NewValue.IsValid())
											{
												if (FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index))
												{
													FScopeNotifyProfileChange(GetActiveProfileHandle(), [this, Asset, NewValue]()
													{
														SettingsCDO->Modify();
														Asset->SetShowDialogOn(*NewValue);
													});
												}
											}
										})
									[
										SNew(STextBlock).Text_Lambda(
											[this, Item]()
											{
												if (const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Item->Index))
												{
													return UEnum::GetDisplayValueAsText(Asset->GetShowDialogOn());
												}

												return FText::FromStringView(TEXT("Invalid"));
											})
									]
							]
					]
			]
		];

	RowBorder->SetBorderImage(TAttribute<const FSlateBrush*>::CreateLambda(
		[WeakBorder = TWeakPtr<SBorder>(RowBorder)]()
		{
			const bool bHovered = WeakBorder.IsValid() && WeakBorder.Pin()->IsHovered();
			return FAppStyle::Get().GetBrush(bHovered ? "Brushes.Header" : "Brushes.Panel");
		}));

	return TableRow;
}

void SInterchangePresetList::OnAddClicked()
{
	if (!SettingsCDO)
	{
		return;
	}

	FScopeNotifyProfileChange(GetActiveProfileHandle(), [this]()
	{
		SettingsCDO->Modify();
		SettingsCDO->GetActiveProfile().PresetAssets.AddDefaulted();
	},
	NSLOCTEXT("InterchangePresetSettings", "AddPresetAsset", "Add Preset Asset"));

	// A freshly added preset has no asset assigned (empty name), so an active search filter would hide
	// it. Clear the filter so the new row is visible at the top of the list.
	SearchText = FText::GetEmpty();
	if (SearchBox.IsValid())
	{
		SearchBox->SetText(FText::GetEmpty());
	}

	Refresh();
}

void SInterchangePresetList::OnEmptyClicked()
{
	if (!SettingsCDO)
	{
		return;
	}

	TArray<FInterchangeImportPresetAssetSettings>& Assets = SettingsCDO->GetActiveProfile().PresetAssets;

	if (Assets.IsEmpty())
	{
		return;
	}

	FScopeNotifyProfileChange(GetActiveProfileHandle(), [this, &Assets]()
	{
		SettingsCDO->Modify();
		Assets.Empty();
	},
	NSLOCTEXT("InterchangePresetSettings", "RemoveAllPresetAssets", "Remove All Preset Assets"));
	Refresh();
}

void SInterchangePresetList::BuildSource()
{
	Items.Empty();

	if (!SettingsCDO)
	{
		return;
	}

	const FString FilterString = SearchText.ToString().TrimStartAndEnd();
	const TArray<FInterchangeImportPresetAssetSettings>& PresetAssets = SettingsCDO->GetActiveProfile().PresetAssets;

	// Display newest-first added preset
	for (int32 Index = PresetAssets.Num() - 1; Index >= 0; --Index)
	{
		// Filter (case-insensitive) by preset asset name, and by the asset's TranslatorClassPath. An unset
		// asset has an empty name, so it is hidden while a filter is active. Empty filter shows every row.
		if (!FilterString.IsEmpty())
		{
			const FSoftObjectPath& PresetAssetPath = PresetAssets[Index].GetPresetAsset();

			bool bMatchesFilter = PresetAssetPath.GetAssetName().Contains(FilterString);

			// Only load the asset to inspect its translator class when the cheaper name match failed.
			if (!bMatchesFilter)
			{
				if (const UInterchangeImportPresetAsset* PresetAsset = Cast<UInterchangeImportPresetAsset>(PresetAssetPath.TryLoad()))
				{
					const FSoftClassPath& TranslatorClassPath = PresetAsset->GetTranslatorClassPath();
					bMatchesFilter = !TranslatorClassPath.IsNull() && TranslatorClassPath.ToString().Contains(FilterString);
				}
			}

			if (!bMatchesFilter)
			{
				continue;
			}
		}

		Items.Add(MakeShared<FRowItem>(FRowItem{ Index }));
	}
}

TSharedPtr<IPropertyHandle> SInterchangePresetList::GetActiveProfileHandle() const
{
	// Preset edits mutate SettingsCDO->GetActiveProfile().PresetAssets, which is the DefaultProfile property when
	// the Default profile is active and a Profiles array entry otherwise. Notify whichever property actually
	// owns the data so the settings editor persists it (the Default profile is not part of the Profiles array).
	if (SettingsCDO && SettingsCDO->ActiveProfileIndex == INDEX_NONE)
	{
		return DefaultProfileHandle;
	}
	return ProfilesHandle;
}

FInterchangeImportPresetAssetSettings* SInterchangePresetList::ResolvePresetAssetSettings(int32 Index) const
{
	if (!SettingsCDO)
	{
		return nullptr;
	}

	TArray<FInterchangeImportPresetAssetSettings>& Assets = SettingsCDO->GetActiveProfile().PresetAssets;
	return Assets.IsValidIndex(Index) ? &Assets[Index] : nullptr;
}

const UInterchangeImportPresetAsset* SInterchangePresetList::ResolvePresetAssetObject(int32 Index) const
{
	const FInterchangeImportPresetAssetSettings* Asset = ResolvePresetAssetSettings(Index);
	if (!Asset)
	{
		return nullptr;
	}

	const FSoftObjectPath& PresetAssetPath = Asset->GetPresetAsset();
	if (PresetAssetPath.IsNull())
	{
		return nullptr;
	}

	// TryLoad returns the already-in-memory object when resolved, so this is cheap once the preset is loaded.
	return Cast<UInterchangeImportPresetAsset>(PresetAssetPath.TryLoad());
}
