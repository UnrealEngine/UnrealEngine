// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorViewportToolBar.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTileView.h"

#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "PropertyCustomizationHelpers.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "SMetaHumanCharacterEditorViewport.h"
#include "MetaHumanCharacterEditorViewportClient.h"
#include "MetaHumanCharacterEditorCommands.h"

#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "ToolMenus.h"
#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"
#include "ContentBrowserDelegates.h"
#include "FileHelpers.h"
#include "IAssetTools.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "SPositiveActionButton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Logging/MessageLog.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTextComboBox.h"
#include "Widgets/Input/SSpinBox.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorViewportToolBar"

void GetCustomLightPresetComboBoxOptions(TArray<TSharedPtr<FString>>& OutCustomLightPresetComboBoxOptions)
{
	const UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetDefault<UMetaHumanCharacterEditorSettings>();
	for (const TTuple<FString, TSoftObjectPtr<UWorld>>& CustomLightPreset: MetaHumanEditorSettings->CustomLightPresets)
	{
		// A deleted preset can still be in memory and IsNull would return false, hence the extra asset registry check
		if (!CustomLightPreset.Value.IsNull() && IAssetRegistry::Get()->GetAssetByObjectPath(CustomLightPreset.Value.ToSoftObjectPath()).IsValid())
		{
			OutCustomLightPresetComboBoxOptions.Add(MakeShared<FString>(CustomLightPreset.Key));
		}
	}
}

TSharedRef<SWidget> CreateEnvironmentWidget(TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport)
{
	check(MetaHumanCharacterEditorViewport);

	UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
	check(MetaHumanCharacter);

	FProperty* LightRotationProperty = FMetaHumanCharacterViewportSettings::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterViewportSettings, LightRotation));
	const float MinValue = LightRotationProperty->GetFloatMetaData(TEXT("ClampMin"));
	const float MaxValue = LightRotationProperty->GetFloatMetaData(TEXT("ClampMax"));

	FProperty* BackgroundColorProperty = FMetaHumanCharacterViewportSettings::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterViewportSettings, BackgroundColor));
	check(BackgroundColorProperty);

	TWeakPtr<SMetaHumanCharacterEditorTileView<EMetaHumanCharacterEnvironment>> WeakCharacterEnvironmentTileView;

	TArray<TSharedPtr<FString>> CustomLightPresetComboBoxOptions;
	GetCustomLightPresetComboBoxOptions(CustomLightPresetComboBoxOptions);

	TSharedPtr<FString> InitiallySelectedCustomLightPreset;
	if (MetaHumanCharacter->ViewportSettings.CharacterEnvironment == EMetaHumanCharacterEnvironment::Custom)
	{
		const UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetDefault<UMetaHumanCharacterEditorSettings>();
		if (const FString* CurrentlySelectedCustomLightPreset = MetaHumanEditorSettings->CustomLightPresets.FindKey(MetaHumanCharacter->ViewportSettings.CustomLightingEnvironment))
		{
			for (const TSharedPtr<FString>& CustomLightPresetComboBoxOption: CustomLightPresetComboBoxOptions)
			{
				if (*CustomLightPresetComboBoxOption == *CurrentlySelectedCustomLightPreset)
				{
					InitiallySelectedCustomLightPreset = CustomLightPresetComboBoxOption;
					break;
				}
			}
		}
	}

	TSharedRef<TWeakPtr<SMetaHumanCharacterEditorTextComboBox>> CustomLightPresetComboBoxHolder = MakeShared<TWeakPtr<SMetaHumanCharacterEditorTextComboBox>>();
	TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = MetaHumanCharacterEditorViewport;

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(5.0f, 5.0f, 5.f, 5.0f)
		[
			SNew(SBox)
			.WidthOverride(310.f)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(5.0f, 5.0f, 5.f, 5.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.MinWidth(300)
					[
						SAssignNew(WeakCharacterEnvironmentTileView, SMetaHumanCharacterEditorTileView<EMetaHumanCharacterEnvironment>)
						.ExcludedItems({ EMetaHumanCharacterEnvironment::Custom })
						.IsFocusable_Lambda([WeakMetaHumanCharacterEditorViewport]() -> bool
						{
							if (const TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
							{
								UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
								check(MetaHumanCharacter);
								return MetaHumanCharacter->ViewportSettings.CharacterEnvironment != EMetaHumanCharacterEnvironment::Custom;
							}
							return true;
						})
						.InitiallySelectedItem_Lambda([WeakMetaHumanCharacterEditorViewport]
						{
							if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
							{
								UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
								UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
								check(MetaHumanCharacter);
								return MetaHumanCharacter->ViewportSettings.CharacterEnvironment;
							}
							return EMetaHumanCharacterEnvironment::Studio;
						})
						.OnGetSlateBrush_Lambda([](uint8 InItem) -> const FSlateBrush*
						{
							const FString EnvironmentName = StaticEnum<EMetaHumanCharacterEnvironment>()->GetAuthoredNameStringByValue(InItem);
							const FString EnvironmentBrushName = FString::Format(TEXT("Viewport.LightScenarios.{0}"), { EnvironmentName });
							return FMetaHumanCharacterEditorStyle::Get().GetBrush(*EnvironmentBrushName);
						})
						.OnSelectionChanged_Lambda([WeakMetaHumanCharacterEditorViewport, CustomLightPresetComboBoxHolder](uint8 InItem)
						{
							if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
							{
								UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
								check(MetaHumanCharacter);
								MetaHumanCharacter->ViewportSettings.CharacterEnvironment = static_cast<EMetaHumanCharacterEnvironment>(InItem);

								if (const TSharedPtr<SMetaHumanCharacterEditorTextComboBox> CustomLightPresetComboBox = CustomLightPresetComboBoxHolder->Pin())
								{
									CustomLightPresetComboBox->ClearSelection();
								}

								UMetaHumanCharacterEditorSubsystem::Get()->NotifyLightingEnvironmentChanged(MetaHumanCharacter);
								MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->Invalidate();
							}
						})
						]
					]
					+ SVerticalBox::Slot()
					.Padding(5.0f, 5.0f, 5.0f, 0.0f)
					.AutoHeight()
					[
						SAssignNew(*CustomLightPresetComboBoxHolder, SMetaHumanCharacterEditorTextComboBox, CustomLightPresetComboBoxOptions, InitiallySelectedCustomLightPreset)
						.PlaceholderText(LOCTEXT("SelectCustomLightPresetsText", "Select Custom Light Presets"))
						.OnSelectionChangedItem_Lambda([WeakMetaHumanCharacterEditorViewport, WeakCharacterEnvironmentTileView](const FString& InItem)
						{
							if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
							{
								UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
								check(MetaHumanCharacter);
								const UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetDefault<UMetaHumanCharacterEditorSettings>();
								MetaHumanCharacter->ViewportSettings.CustomLightingEnvironment = MetaHumanEditorSettings->CustomLightPresets.FindChecked(InItem);
								MetaHumanCharacter->ViewportSettings.CharacterEnvironment = EMetaHumanCharacterEnvironment::Custom;

								if (TSharedPtr<SMetaHumanCharacterEditorTileView<EMetaHumanCharacterEnvironment>> CharacterEnvironmentTileView = WeakCharacterEnvironmentTileView.Pin())
								{
									CharacterEnvironmentTileView->ClearSelection();
								}

								UMetaHumanCharacterEditorSubsystem::Get()->NotifyLightingEnvironmentChanged(MetaHumanCharacter);
								MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->Invalidate();
							}
						})
					]
					+ SVerticalBox::Slot()
					.Padding(5.0f, 5.0f, 5.0f, 10.0f)
					.AutoHeight()
					[
						SNew(SPositiveActionButton)
						.Icon(FAppStyle::GetBrush("Icons.Plus"))
						.Text(LOCTEXT("CustomLightPresetText", "Custom Light Preset"))
						.ToolTipText(LOCTEXT("CustomLightPresetToolTipText", "Creates a Custom Light Preset Level from currently selected environment"))
						.OnClicked_Lambda([WeakMetaHumanCharacterEditorViewport, WeakCharacterEnvironmentTileView, CustomLightPresetComboBoxHolder]() -> FReply
						{
							if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
							{
								UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
								check(MetaHumanCharacter);
								FString CurrentLightingEnvObjectPath;
								FString CurrentLightingEnvName;
								FString Suffix = TEXT("");
								// If CharacterEnvironment is Custom, CustomLightingEnvironment would be valid
								if (MetaHumanCharacter->ViewportSettings.CharacterEnvironment == EMetaHumanCharacterEnvironment::Custom)
								{
									CurrentLightingEnvName = MetaHumanCharacter->ViewportSettings.CustomLightingEnvironment.GetAssetName();
									CurrentLightingEnvObjectPath = MetaHumanCharacter->ViewportSettings.CustomLightingEnvironment.ToSoftObjectPath().ToString();
								}
								else
								{
									Suffix = TEXT("_Custom");
									CurrentLightingEnvName = StaticEnum<EMetaHumanCharacterEnvironment>()->GetAuthoredNameStringByValue(static_cast<uint8>(MetaHumanCharacter->ViewportSettings.CharacterEnvironment));
									CurrentLightingEnvObjectPath = FString::Format(TEXT("/{0}/LightingEnvironments/{1}.{1}"), { UE_PLUGIN_NAME, CurrentLightingEnvName });
								}

								IAssetTools& AssetTools = IAssetTools::Get();
								FString OutPackageName;
								FString OutAssetName;
								AssetTools.CreateUniqueAssetName(
									FPackageName::GetLongPackagePath(MetaHumanCharacter->GetPackage()->GetPathName()) / CurrentLightingEnvName,
									Suffix, OutPackageName, OutAssetName);

								FSaveAssetDialogConfig SaveAssetDialogConfig;
								SaveAssetDialogConfig.DefaultPath = FPackageName::GetLongPackagePath(OutPackageName);
								SaveAssetDialogConfig.DefaultAssetName = OutAssetName;
								SaveAssetDialogConfig.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::Disallow;
								SaveAssetDialogConfig.DialogTitleOverride = LOCTEXT("SaveCustomLightPresetTitle", "Save Custom Light Preset");

								const FString AssetPathAndName = IContentBrowserSingleton::Get().CreateModalSaveAssetDialog(SaveAssetDialogConfig);

								if (!AssetPathAndName.IsEmpty())
								{
									const FString SaveAssetName = FPackageName::ObjectPathToPathWithinPackage(AssetPathAndName);
									const FString SaveAssetDir = FPackageName::GetLongPackagePath(AssetPathAndName);

									UObject* SourceAsset = LoadObject<UWorld>(nullptr, *CurrentLightingEnvObjectPath);
									if (!IsValid(SourceAsset))
									{
										FFormatNamedArguments FormatArguments;
										FormatArguments.Add(TEXT("LevelPackage"), FText::FromString(FPackageName::ObjectPathToPackageName(CurrentLightingEnvObjectPath)));
										FMessageLog(UE::MetaHuman::MessageLogName).Error(FText::Format(LOCTEXT("FailedToLoadLevel", "Failed to load level ({LevelPackage}) to duplicate Custom Light Preset from"), FormatArguments));
										FMessageLog(UE::MetaHuman::MessageLogName).Open();
										return FReply::Handled();
									}

									UObject* DuplicatedAsset = AssetTools.DuplicateAsset(SaveAssetName, SaveAssetDir, SourceAsset);
									if (IsValid(DuplicatedAsset))
									{
										GEditor->SyncBrowserToObject(DuplicatedAsset);
									}
									else
									{
										FFormatNamedArguments FormatArguments;
										FormatArguments.Add(TEXT("LevelPackage"), FText::FromString(FPackageName::ObjectPathToPackageName(CurrentLightingEnvObjectPath)));
										FMessageLog(UE::MetaHuman::MessageLogName).Error(FText::Format(LOCTEXT("FailedToDuplicateLevel", "Failed to duplicate level ({LevelPackage}) to create Custom Light Preset"), FormatArguments));
										FMessageLog(UE::MetaHuman::MessageLogName).Open();
										return FReply::Handled();
									}

									UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetMutableDefault<UMetaHumanCharacterEditorSettings>();
									// Same map name in different dirs can exist which can cause a key to not be unique. MakeUniqueKeyForCustomLightPresets ensures that does not happen.
									const FString UniqueKey = UMetaHumanCharacterEditorSettings::MakeUniqueKey(DuplicatedAsset->GetName(), [MetaHumanEditorSettings](const FString& Key)
									{
										return MetaHumanEditorSettings->CustomLightPresets.Contains(Key);
									});
									MetaHumanEditorSettings->CustomLightPresets.Add(UniqueKey, CastChecked<UWorld>(DuplicatedAsset));
									MetaHumanEditorSettings->SaveConfig();

									if (const TSharedPtr<SMetaHumanCharacterEditorTextComboBox> CustomLightPresetComboBox = CustomLightPresetComboBoxHolder->Pin())
									{
										TArray<TSharedPtr<FString>> ComboBoxOptions;
										GetCustomLightPresetComboBoxOptions(ComboBoxOptions);
										CustomLightPresetComboBox->SetOptions(ComboBoxOptions);
									}

									MetaHumanCharacter->ViewportSettings.CharacterEnvironment = EMetaHumanCharacterEnvironment::Custom;
									MetaHumanCharacter->ViewportSettings.CustomLightingEnvironment = CastChecked<UWorld>(DuplicatedAsset);

									if (TSharedPtr<SMetaHumanCharacterEditorTileView<EMetaHumanCharacterEnvironment>> CharacterEnvironmentTileView = WeakCharacterEnvironmentTileView.Pin())
									{
										CharacterEnvironmentTileView->ClearSelection();
									}

									UMetaHumanCharacterEditorSubsystem::Get()->NotifyLightingEnvironmentChanged(MetaHumanCharacter);
									MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->Invalidate();
								}
							}

							return FReply::Handled();
						})
					]
					+ SVerticalBox::Slot()
					.Padding(5.0f, 10.0f, 5.0f, 5.0f)
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Center)
						.Padding(5.0f, 5.0f)
						[
							SNew(STextBlock)
							.Text(BackgroundColorProperty->GetDisplayNameText())
						]
						+ SHorizontalBox::Slot()
						[
							SNew(SColorBlock)
							.Color_Lambda([WeakMetaHumanCharacterEditorViewport]
							{
								if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
								{
									TNotNull<UMetaHumanCharacter*> MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
									return MetaHumanCharacter->ViewportSettings.BackgroundColor;
								}
								return FLinearColor::White;
							})
							.OnMouseButtonDown_Lambda([WeakMetaHumanCharacterEditorViewport](const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
							{
								if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
								{
									TNotNull<UMetaHumanCharacter*> MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();

									if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
									{
										return FReply::Unhandled();
									}

									FColorPickerArgs Args;
									Args.bIsModal = false;
									Args.bOnlyRefreshOnMouseUp = false;
									Args.bOnlyRefreshOnOk = false;
									Args.bUseAlpha = false;
									Args.bOpenAsMenu = false;
									Args.bClampValue = true;
									Args.ParentWidget = MetaHumanCharacterEditorViewport;
									Args.InitialColor = MetaHumanCharacter->ViewportSettings.BackgroundColor;
									Args.OnColorCommitted = FOnLinearColorValueChanged::CreateWeakLambda(MetaHumanCharacter,
									[MetaHumanCharacter, WeakMetaHumanCharacterEditorViewport](const FLinearColor& NewColor)
									{
										if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
										{
											UMetaHumanCharacterEditorSubsystem::Get()->UpdateBackgroundColor(MetaHumanCharacter, NewColor);
											MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->Invalidate();
										}
									});
										OpenColorPicker(Args);
									}

								return FReply::Handled();
							})
							.AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
							.AlphaBackgroundBrush(FAppStyle::Get().GetBrush("ColorPicker.RoundedAlphaBackground"))
							.ShowBackgroundForAlpha(true)
							.CornerRadius(FVector4(2.f, 2.f, 2.f, 2.f))
						]
					]
					+ SVerticalBox::Slot()
					.Padding(5.0f, 5.0f)
					.AutoHeight()
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.Padding(5.0f, 5.0f)
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(LOCTEXT("LightRigRotationLabel", "Light Rig Rotation"))
						]
						+ SVerticalBox::Slot()
						.Padding(0.0f, 5.0f)
						.AutoHeight()
						[
							SNew(SSlider)
							.MinValue(MinValue)
							.MaxValue(MaxValue)
							.Value_Lambda([WeakMetaHumanCharacterEditorViewport]
							{
								float Value = 0.0f;
								if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
								{
									if(UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get())
									{
										return MetaHumanCharacter->ViewportSettings.LightRotation;
									}
								}
								return Value;
							})
							.OnValueChanged_Lambda([WeakMetaHumanCharacterEditorViewport, LightRotationProperty](float NewValue)
							{
								if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
								{
									UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
									check(MetaHumanCharacter);
									UMetaHumanCharacterEditorSubsystem::Get()->UpdateLightRotation(MetaHumanCharacter, NewValue);
									MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->Invalidate();
								}
							})
						]
					]
					+ SVerticalBox::Slot()
					.Padding(5.0f, 5.0f)
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.Padding(0.0f, 5.0f)
						.AutoWidth()
						[
							SNew(STextBlock)
							.Text(LOCTEXT("TonemapperLabel", "Tonemapper"))
						]
						+ SHorizontalBox::Slot()
						.Padding(0.0f, 5.0f)
						.AutoWidth()
						[
							SNew(SCheckBox)
							.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
							{
								bool Value = false;
								if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
								{
									UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
									return MetaHumanCharacter->ViewportSettings.bTonemapperEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
								}
								return ECheckBoxState::Unchecked;
							})
							.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
							{
								if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
								{
									UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
									UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
									check(MetaHumanCharacter);
									MetaHumanCharacter->ViewportSettings.bTonemapperEnabled = NewState == ECheckBoxState::Checked? true : false;
									UMetaHumanCharacterEditorSubsystem::Get()->NotifyLightingEnvironmentChanged(MetaHumanCharacter);
									MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->Invalidate();
								}
							})
						]
					]
				]
			];
}

TSharedPtr<SMetaHumanCharacterEditorViewport> GetMetaHumanCharacterEditorViewportFromContext(UUnrealEdViewportToolbarContext* const InEditorViewportContext)
{
	if (!InEditorViewportContext)
	{
		return {};
	}

	const TSharedPtr<SEditorViewport> EditorViewport = InEditorViewportContext->Viewport.Pin();
	if (!EditorViewport)
	{
		return {};
	}

	TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = StaticCastSharedPtr<SMetaHumanCharacterEditorViewport>(EditorViewport);
	return MetaHumanCharacterEditorViewport;
}

TSharedRef<SWidget> CreateFOVMenuWidget(const TSharedRef<SEditorViewport>& InViewport)
{
	constexpr float FOVMin = 5.0f;
	constexpr float FOVMax = 170.0f;

	TWeakPtr<FEditorViewportClient> ViewportClientWeak = InViewport->GetViewportClient();

	return
		SNew(SBox)
		.HAlign(HAlign_Left)
		[
			SNew(SBox)
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 0.0f))
			.WidthOverride(100.0f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("Menu.WidgetBorder"))
				.Padding(FMargin(1.0f))
				[
					SNew(SSpinBox<float>)
					.Style(&FAppStyle::Get(), "Menu.SpinBox")
					.Font( FAppStyle::GetFontStyle(TEXT("MenuItem.Font")))
					.MinValue(FOVMin)
					.MaxValue(FOVMax)
					.Value_Lambda([ViewportClientWeak]()
					{
						if (TSharedPtr<FEditorViewportClient> ViewportClient = ViewportClientWeak.Pin())
						{
							return ViewportClient->ViewFOV;
						}
						// Same FoV used in MHC
						return 18.001738f;
					})
					.OnValueChanged_Lambda([ViewportClientWeak](float InNewValue)
					{
						if (TSharedPtr<FEditorViewportClient> ViewportClient = ViewportClientWeak.Pin())
						{
							ViewportClient->FOVAngle = InNewValue;
							ViewportClient->ViewFOV = InNewValue;
							ViewportClient->Invalidate();
						}
					})
				]
			]
		];
}

FToolMenuEntry CreateEnvironmentSubmenu()
{
	return FToolMenuEntry::InitDynamicEntry(
		"DynamicEnvironmentOptions",
		FNewToolMenuSectionDelegate::CreateLambda(
			[](FToolMenuSection& InDynamicSection) -> void
			{
				TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InDynamicSection.FindContext<UUnrealEdViewportToolbarContext>());

				const TAttribute<FText> Label = TAttribute<FText>::CreateLambda(
					[WeakMetaHumanCharacterEditorViewport]()
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
							if (UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get())
							{
								{
									if (MetaHumanCharacter->ViewportSettings.CharacterEnvironment != EMetaHumanCharacterEnvironment::Custom)
									{
										return UEnum::GetDisplayValueAsText(MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.CharacterEnvironment);
									}
									else
									{
										const UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetDefault<UMetaHumanCharacterEditorSettings>();
										const FString* SelectedCustomLightPreset = MetaHumanEditorSettings->CustomLightPresets.FindKey(MetaHumanCharacter->ViewportSettings.CustomLightingEnvironment);
										return FText::FromString(SelectedCustomLightPreset ? *SelectedCustomLightPreset : TEXT(""));
									}
								}
							}

						return LOCTEXT("EnvironmentLabel", "Environment");
					}
				);

				FToolMenuEntry& Entry = InDynamicSection.AddSubMenu(
					"Environment",
					Label,
					LOCTEXT("EnvironmentSubmenuTooltip", "Select environment"),
					FNewToolMenuDelegate::CreateLambda(
						[](UToolMenu* Submenu) -> void
						{
							TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(Submenu->FindContext<UUnrealEdViewportToolbarContext>());
							if (!MetaHumanCharacterEditorViewport.IsValid())
							{
								return;
							}

							Submenu->AddMenuEntry(NAME_None, FToolMenuEntry::InitWidget(NAME_None, CreateEnvironmentWidget(MetaHumanCharacterEditorViewport), FText()));
						}
					),
					false,
					FSlateIcon(FMetaHumanCharacterEditorStyle::Get().GetStyleSetName(), "Viewport.Icons.Environment")
				);
				Entry.ToolBarData.ResizeParams.ClippingPriority = 800;
			}
		)
	);
}

FToolMenuEntry CreateCameraSelectionSubmenu()
{
	return FToolMenuEntry::InitDynamicEntry(
		"DynamicCameraOptions",
		FNewToolMenuSectionDelegate::CreateLambda(
			[](FToolMenuSection& InDynamicSection) -> void
			{
				TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InDynamicSection.FindContext<UUnrealEdViewportToolbarContext>());

				const TAttribute<FText> Label = TAttribute<FText>::CreateLambda(
					[WeakMetaHumanCharacterEditorViewport]()
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							if(UMetaHumanCharacter* Character = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get())
							{
								return UEnum::GetDisplayValueAsText(Character->ViewportSettings.CameraMode);
							}
						}
						return LOCTEXT("CameraSelectionSubmenuLabel", "Camera Selection");
					}
				);

				FToolMenuEntry& Entry = InDynamicSection.AddSubMenu(
					"Camera",
					Label,
					LOCTEXT("CameraSelectionSubmenuTooltip", "Select camera framing"),
					FNewToolMenuDelegate::CreateLambda(
						[WeakMetaHumanCharacterEditorViewport](UToolMenu* Submenu) -> void
						{
							const FMetaHumanCharacterEditorViewportToolbarCommands& Commands = FMetaHumanCharacterEditorViewportToolbarCommands::Get();

							{
								FToolMenuSection& ProjectionSection = Submenu->AddSection("Projection", LOCTEXT("ProjectionSelection", "Projection"));
								ProjectionSection.AddMenuEntry(Commands.PerspectiveProjection);
								ProjectionSection.AddMenuEntry(Commands.OrthographicProjection);
							}

							{
								FToolMenuSection& PerspectiveSection = Submenu->AddSection("Perspective", LOCTEXT("PerspectiveProjection","Perspective"));

								PerspectiveSection.AddMenuEntry(Commands.FocusFace);
								PerspectiveSection.AddMenuEntry(Commands.FocusBody);
								PerspectiveSection.AddMenuEntry(Commands.FocusFar);
								PerspectiveSection.AddMenuEntry(Commands.FocusHands);
								PerspectiveSection.AddMenuEntry(Commands.FocusFeet);
							}

							{
								FToolMenuSection& OrthoSection = Submenu->AddSection("Orthographic", LOCTEXT("OrthographicProjection", "Orthographic"));

								OrthoSection.AddMenuEntry(Commands.OrthoTop);
								OrthoSection.AddMenuEntry(Commands.OrthoBottom);
								OrthoSection.AddMenuEntry(Commands.OrthoLeft);
								OrthoSection.AddMenuEntry(Commands.OrthoRight);
								OrthoSection.AddMenuEntry(Commands.OrthoFront);
								OrthoSection.AddMenuEntry(Commands.OrthoBack);
							}

							if (const TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
							{
								FToolMenuSection& ViewSection = Submenu->AddSection("View", LOCTEXT("ViewSection", "View"));

								FToolMenuEntry CameraFOV = FToolMenuEntry::InitWidget(
									"CameraFOV",
									CreateFOVMenuWidget(MetaHumanCharacterEditorViewport.ToSharedRef()),
									LOCTEXT("CameraSubmenu_FieldOfViewLabel", "Field of View"), 
									/* bNoIndent */ true
								);
								CameraFOV.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ViewportToolbar.FieldOfView");
								CameraFOV.ToolTip = LOCTEXT("CameraMovementTooltip", "Sets the field of view of the viewport's camera.");

								ViewSection.AddEntry(CameraFOV);
								ViewSection.Visibility = UE::UnrealEd::GetIsPerspectiveAttribute(MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient());
							}
						}
					),
					false,
					FSlateIcon(FMetaHumanCharacterEditorStyle::Get().GetStyleSetName(), "Viewport.Icons.Camera")
				);
				Entry.ToolBarData.ResizeParams.ClippingPriority = 800;

			}
		)
	);
}

void PopulateLODMenu(UToolMenu* InMenu)
{
	TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InMenu->FindContext<UUnrealEdViewportToolbarContext>());
	if (!WeakMetaHumanCharacterEditorViewport.IsValid())
	{
		return;
	}

	FToolMenuSection& LODSection = InMenu->FindOrAddSection("MetaHumanCharacterEditorViewport_LOD", LOCTEXT("LODSubmenuLabel", "Level of Detail"));

	for (EMetaHumanCharacterLOD LODOption : TEnumRange<EMetaHumanCharacterLOD>())
	{
		LODSection.AddMenuEntry(
			NAME_None,
			UEnum::GetDisplayValueAsText(LODOption),
			UEnum::GetDisplayValueAsText(LODOption),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([WeakMetaHumanCharacterEditorViewport, LODOption]()
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();

							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							check(MetaHumanCharacter);

							MetaHumanCharacterSubsystem->UpdateCharacterLOD(MetaHumanCharacter, LODOption);
						}
					}),
				FCanExecuteAction::CreateLambda([WeakMetaHumanCharacterEditorViewport, LODOption]() -> bool
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();

							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							check(MetaHumanCharacter);

							return LODOption == EMetaHumanCharacterLOD::LOD0 || MetaHumanCharacterSubsystem->GetRiggingState(MetaHumanCharacter) != EMetaHumanCharacterRigState::Unrigged;
						}
						return false;
					})

			),
			EUserInterfaceActionType::Button
		);
	}

	LODSection.AddSeparator(NAME_None);

	LODSection.AddMenuEntry(
		NAME_None,
		LOCTEXT("AlwaysUseCardsLabel", "Always Use Hair Cards"),
		LOCTEXT("AlwaysUseCardsSubmenuTooltip", "Toggle always use hair cards on groom components"),
		FSlateIcon(),
		FUIAction(
		FExecuteAction::CreateLambda([WeakMetaHumanCharacterEditorViewport]()
		{
			if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
			{
				UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
				UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
				check(MetaHumanCharacter);
				const bool bUseCards = !MetaHumanCharacter->ViewportSettings.bAlwaysUseHairCards;
				MetaHumanCharacter->ViewportSettings.bAlwaysUseHairCards = bUseCards;
				MetaHumanCharacterSubsystem->UpdateAlwaysUseHairCardsOption(MetaHumanCharacter, bUseCards);
				MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->Invalidate();
			}
		}),
		FCanExecuteAction(),
		FIsActionChecked::CreateLambda([WeakMetaHumanCharacterEditorViewport]()
		{
			if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
			{
				UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();

				UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
				check(MetaHumanCharacter);

				return MetaHumanCharacter->ViewportSettings.bAlwaysUseHairCards;
			}
			return false;
		})
		),
		EUserInterfaceActionType::Check
	);
}

FToolMenuEntry CreateLODSubmenu()
{
	return FToolMenuEntry::InitDynamicEntry(
		"DynamicLODOptions",
		FNewToolMenuSectionDelegate::CreateLambda(
			[](FToolMenuSection& InDynamicSection) -> void
			{
				TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InDynamicSection.FindContext<UUnrealEdViewportToolbarContext>());

				const TAttribute<FText> Label = TAttribute<FText>::CreateLambda(
					[WeakMetaHumanCharacterEditorViewport]()
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							return UEnum::GetDisplayValueAsText(MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.LevelOfDetail);
						}
						return LOCTEXT("LODSelectionSubmenuLabel", "LOD Selection");
					}
				);

				FToolMenuEntry& Entry = InDynamicSection.AddSubMenu(
					"LOD",
					Label,
					LOCTEXT("LODSubmenuTooltip", "Select LOD"),
					FNewToolMenuDelegate::CreateLambda(
						[](UToolMenu* Submenu) -> void
						{
							PopulateLODMenu(Submenu);
							Submenu->bSearchable = false;
						}
					),
					false,
					FSlateIcon(FMetaHumanCharacterEditorStyle::Get().GetStyleSetName(), "Viewport.Icons.LOD")
				);
				Entry.ToolBarData.ResizeParams.ClippingPriority = 800;
			}
		)
	);
}

void PopulateRenderingQualityMenu(UToolMenu* InMenu)
{
	TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InMenu->FindContext<UUnrealEdViewportToolbarContext>());
	if (!WeakMetaHumanCharacterEditorViewport.IsValid())
	{
		return;
	}

	FToolMenuSection& RenderingQualitySection = InMenu->FindOrAddSection("MetaHumanCharacterEditorViewport_RenderingQuality", LOCTEXT("RenderingQualitySubmenuLabel", "Rendering Quality"));

	for (EMetaHumanCharacterRenderingQuality RenderingQualityOption : TEnumRange<EMetaHumanCharacterRenderingQuality>())
	{
		RenderingQualitySection.AddMenuEntry(
			NAME_None,
			UEnum::GetDisplayValueAsText(RenderingQualityOption),
			UEnum::GetDisplayValueAsText(RenderingQualityOption),
			FSlateIcon(),
			FUIAction
			(
				FExecuteAction::CreateLambda([WeakMetaHumanCharacterEditorViewport, RenderingQualityOption]()
				{
					if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
					{
						UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
						check(MetaHumanCharacter);

						MetaHumanCharacter->ViewportSettings.RenderingQuality = RenderingQualityOption;
						MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ChangeRenderQuality(RenderingQualityOption);
					}
				}),
				FCanExecuteAction()
			),
			EUserInterfaceActionType::Button
		);

	}
}

FToolMenuEntry CreateRenderingQualitySubmenu()
{
	return FToolMenuEntry::InitDynamicEntry(
		"DynamicRenderingQualityOptions",
		FNewToolMenuSectionDelegate::CreateLambda(
			[](FToolMenuSection& InDynamicSection) -> void
			{
				TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InDynamicSection.FindContext<UUnrealEdViewportToolbarContext>());

				const TAttribute<FText> Label = TAttribute<FText>::CreateLambda(
					[WeakMetaHumanCharacterEditorViewport]()
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							return UEnum::GetDisplayValueAsText(MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.RenderingQuality);
						}
						return LOCTEXT("RenderingQualitySelectionSubmenuLabel", "Rendering Quality Selection");
					}
				);

				FToolMenuEntry& Entry = InDynamicSection.AddSubMenu(
					"RenderingQuality",
					Label,
					LOCTEXT("RenderingQualitySubmenuTooltip", "Select rendering quality"),
					FNewToolMenuDelegate::CreateLambda(
						[](UToolMenu* Submenu) -> void
						{
							PopulateRenderingQualityMenu(Submenu);
						}
					),
					false,
					FSlateIcon(FMetaHumanCharacterEditorStyle::Get().GetStyleSetName(), "Viewport.Icons.Quality")
				);
				Entry.ToolBarData.ResizeParams.ClippingPriority = 800;
			}
		)
	);
}

void PopulateDebugSubmenu(UToolMenu* InMenu)
{
	TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InMenu->FindContext<UUnrealEdViewportToolbarContext>());
	if (!WeakMetaHumanCharacterEditorViewport.IsValid())
	{
		return;
	}

	FToolMenuSection& FaceDebugOptionsSection = InMenu->FindOrAddSection("MetaHumanCharacterEditorViewport_FaceDebug", LOCTEXT("FaceDebugSubmenuLabel", "Face"));
	FToolMenuSection& BodyDebugOptionsSection = InMenu->FindOrAddSection("MetaHumanCharacterEditorViewport_BodyDebug", LOCTEXT("BodyDebugSubmenuLabel", "Body"));

	FaceDebugOptionsSection.AddEntry(FToolMenuEntry::InitWidget(
		NAME_None,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5.0f, 1.0f)
		.AutoHeight()
		[
			SNew(SCheckBox)
			.Padding(5.0f)
			.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
				{
					bool Value = false;
					if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
					{
						UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
						return MetaHumanCharacter->ViewportSettings.bShowFaceBones ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					}
				
					return ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
			{
				if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
				{
					UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
					MetaHumanCharacter->ViewportSettings.bShowFaceBones = NewState == ECheckBoxState::Checked ? true : false;
					MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowFaceBonesOnCharacter(NewState == ECheckBoxState::Checked ? true : false);
				}
			})
			.Content()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(1.f)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Persona.AssetClass.Skeleton"))
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(1.f)
				[
					SNew(STextBlock).Text(LOCTEXT("DebugSubmenuShowBonesOnFace", "Bones"))
				]
			]
			
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(5.0f, 1.0f)
		[
			SNew(SSlider)
			.Visibility_Lambda([WeakMetaHumanCharacterEditorViewport]() -> EVisibility
			{
				if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
				{
					UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
					return MetaHumanCharacter->ViewportSettings.bShowFaceBones? EVisibility::Visible : EVisibility::Collapsed;
				}
				return EVisibility::Collapsed;
			})
			.Value_Lambda([WeakMetaHumanCharacterEditorViewport]() -> float
			{
				float BoneSize = 1.f;	
				if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
				{
					UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
					BoneSize = MetaHumanCharacter->ViewportSettings.FaceBoneSize;
				}

				return BoneSize;
			})
			.OnValueChanged_Lambda([WeakMetaHumanCharacterEditorViewport](float InValue)
			{
				if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
				{
					UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
					MetaHumanCharacter->ViewportSettings.FaceBoneSize = InValue;

					MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowFaceBonesOnCharacter(true);
				}
			}
			)
		]
		,
		FText(),
		true
		));


	BodyDebugOptionsSection.AddEntry(FToolMenuEntry::InitWidget(
		NAME_None,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(5.0f,1.0)
		[
			SNew(SCheckBox)
			.Padding(5.0f)
			.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
			{
				bool Value = false;
				if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
				{
					UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
					return MetaHumanCharacter->ViewportSettings.bShowBodyBones ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				}

				return ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
			{
				if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
				{
					UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
					MetaHumanCharacter->ViewportSettings.bShowBodyBones = NewState == ECheckBoxState::Checked ? true : false;
					MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowBodyBonesOnCharacter(NewState == ECheckBoxState::Checked ? true : false);
				}
			})
			
			.Content()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(1.f)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Persona.AssetClass.Skeleton"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(1.f)
				[
					SNew(STextBlock).Text(LOCTEXT("DebugSubmenuShowBonesOnBody", "Bones"))
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(5.0f, 1.f)
		[
			SNew(SSlider)
				.Visibility_Lambda([WeakMetaHumanCharacterEditorViewport]() -> EVisibility
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							return MetaHumanCharacter->ViewportSettings.bShowBodyBones ? EVisibility::Visible : EVisibility::Collapsed;
						}
						return EVisibility::Collapsed;
					})
				.Value_Lambda([WeakMetaHumanCharacterEditorViewport]() -> float
					{
						float BoneSize = 1.f;
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							BoneSize = MetaHumanCharacter->ViewportSettings.BodyBoneSize;
						}

						return BoneSize;
					})
				.OnValueChanged_Lambda([WeakMetaHumanCharacterEditorViewport](float InValue)
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							MetaHumanCharacter->ViewportSettings.BodyBoneSize = InValue;

							MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowBodyBonesOnCharacter(true);
						}
					}
				)
		]
		,
		FText(),
		true
	));

	FaceDebugOptionsSection.AddEntry(FToolMenuEntry::InitWidget(
		NAME_None,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5.0f, 1.0f)
		[
			SNew(SCheckBox)
				.Padding(5.0f)
				.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
					{
						bool Value = false;
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							return MetaHumanCharacter->ViewportSettings.bShowFaceNormals ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						}

						return ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							MetaHumanCharacter->ViewportSettings.bShowFaceNormals = NewState == ECheckBoxState::Checked ? true : false;
							MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowFaceNormalsOnCharacter(NewState == ECheckBoxState::Checked ? true : false);
						}
					})
				.Content()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(1.f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("AnimViewportMenu.SetShowNormals.Small"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(1.f)
					[
						SNew(STextBlock).Text(LOCTEXT("DebugSubmenuShowNormalsOnFace", "Normals"))
					]
				]
		]
	,
		FText(),
		true
	));

	BodyDebugOptionsSection.AddEntry(FToolMenuEntry::InitWidget(
		NAME_None,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5.0f, 1.0f)
		[
			SNew(SCheckBox)
				.Padding(5.0f)
				.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
					{
						bool Value = false;
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							return MetaHumanCharacter->ViewportSettings.bShowBodyNormals ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						}

						return ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							MetaHumanCharacter->ViewportSettings.bShowBodyNormals = NewState == ECheckBoxState::Checked ? true : false;
							MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowBodyNormalsOnCharacter(NewState == ECheckBoxState::Checked ? true : false);
						}
					})
				.Content()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(1.f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("AnimViewportMenu.SetShowNormals.Small"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(1.f)
					[
						SNew(STextBlock).Text(LOCTEXT("DebugSubmenuShowNormalsOnBody", "Normals"))
					]
				]
		]
	,
		FText(),
		true
	));

	FaceDebugOptionsSection.AddEntry(FToolMenuEntry::InitWidget(
		NAME_None,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5.0f, 1.0f)
		[
			SNew(SCheckBox)
				.Padding(5.0f)
				.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
					{
						bool Value = false;
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							return MetaHumanCharacter->ViewportSettings.bShowFaceTangents ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						}

						return ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							MetaHumanCharacter->ViewportSettings.bShowFaceTangents = NewState == ECheckBoxState::Checked ? true : false;
							MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowFaceTangentsOnCharacter(NewState == ECheckBoxState::Checked ? true : false);
						}
					})
				.Content()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(1.f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("AnimViewportMenu.SetShowTangents.Small"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(1.f)
					[
						SNew(STextBlock).Text(LOCTEXT("DebugSubmenuShowTangentsOnFace", "Tangents"))
					]
				]
		]
	,
		FText(),
		true
	));

	BodyDebugOptionsSection.AddEntry(FToolMenuEntry::InitWidget(
		NAME_None,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5.0f, 1.0f)
		[
			SNew(SCheckBox)
				.Padding(5.0f)
				.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
					{
						bool Value = false;
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							return MetaHumanCharacter->ViewportSettings.bShowBodyTangents ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						}

						return ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							MetaHumanCharacter->ViewportSettings.bShowBodyTangents = NewState == ECheckBoxState::Checked ? true : false;
							MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowBodyTangentsOnCharacter(NewState == ECheckBoxState::Checked ? true : false);
						}
					})
				.Content()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(1.f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("AnimViewportMenu.SetShowTangents.Small"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(1.f)
					[
						SNew(STextBlock).Text(LOCTEXT("DebugSubmenuShowTangentsOnBody", "Tangents"))
					]
				]
		]
	,
		FText(),
		true
	));

	FaceDebugOptionsSection.AddEntry(FToolMenuEntry::InitWidget(
		NAME_None,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5.0f, 1.0f)
		[
			SNew(SCheckBox)
				.Padding(5.0f)
				.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
					{
						bool Value = false;
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							return MetaHumanCharacter->ViewportSettings.bShowFaceBinormals ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						}

						return ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							MetaHumanCharacter->ViewportSettings.bShowFaceBinormals = NewState == ECheckBoxState::Checked ? true : false;
							MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowFaceBinormalsOnCharacter(NewState == ECheckBoxState::Checked ? true : false);
						}
					})
				.Content()
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(1.f)
						[
							SNew(SImage)
								.Image(FAppStyle::GetBrush("AnimViewportMenu.SetShowBinormals.Small"))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(1.f)
						[
							SNew(STextBlock).Text(LOCTEXT("DebugSubmenuShowBinormalsOnFace", "Binormals"))
						]
				]
		]
	,
		FText(),
		true
	));

	BodyDebugOptionsSection.AddEntry(FToolMenuEntry::InitWidget(
		NAME_None,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5.0f, 1.0f)
		[
			SNew(SCheckBox)
				.Padding(5.0f)
				.IsChecked_Lambda([WeakMetaHumanCharacterEditorViewport]()
					{
						bool Value = false;
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							return MetaHumanCharacter->ViewportSettings.bShowBodyBinormals ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						}

						return ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([WeakMetaHumanCharacterEditorViewport](ECheckBoxState NewState)
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							MetaHumanCharacter->ViewportSettings.bShowBodyBinormals = NewState == ECheckBoxState::Checked ? true : false;
							MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->ShowBodyBinormalsOnCharacter(NewState == ECheckBoxState::Checked ? true : false);
						}
					})
				.Content()
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(1.f)
						[
							SNew(SImage)
								.Image(FAppStyle::GetBrush("AnimViewportMenu.SetShowBinormals.Small"))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(1.f)
						[
							SNew(STextBlock).Text(LOCTEXT("DebugSubmenuShowBinormalsOnBody", "Binormals"))
						]
				]
		]
	,
		FText(),
		true
	));

}

FToolMenuEntry CreateDebugSubmenu()
{
	return FToolMenuEntry::InitDynamicEntry(
		"DynamicDebugOptions",
		FNewToolMenuSectionDelegate::CreateLambda(
			[](FToolMenuSection& InDynamicSection) -> void
			{
				const TAttribute<FText> Label = TAttribute<FText>(FText::GetEmpty());
				
				FToolMenuEntry& Entry = InDynamicSection.AddSubMenu(
					"DebugSkeletalMesh",
					Label,
					LOCTEXT("DebugSkeletalMeshSubmenuTooltip", "Rendering debug options for SkeletalMeshes"),
					FNewToolMenuDelegate::CreateLambda(
						[](UToolMenu* Submenu)->void
						{
							PopulateDebugSubmenu(Submenu);
						}
					),
					false,
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Visibility", "Icons.Visibility.Small")
				);
				Entry.ToolBarData.ResizeParams.ClippingPriority = 800;
			}
		)
	);
}

void PopulatePreviewMaterialMenu(UToolMenu* InMenu)
{
	TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InMenu->FindContext<UUnrealEdViewportToolbarContext>());
	if (!WeakMetaHumanCharacterEditorViewport.IsValid())
	{
		return;
	}

	FToolMenuSection& PreviewMaterialSection = InMenu->FindOrAddSection("MetaHumanCharacterEditorViewport_PreviewMaterial", LOCTEXT("PreviewMaterialSubmenuLabel", "Preview Material"));

	for (EMetaHumanCharacterSkinPreviewMaterial PreviewMaterialOption : TEnumRange<EMetaHumanCharacterSkinPreviewMaterial>())
	{
		PreviewMaterialSection.AddMenuEntry(
			NAME_None,
			UEnum::GetDisplayValueAsText(PreviewMaterialOption),
			UEnum::GetDisplayValueAsText(PreviewMaterialOption),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([WeakMetaHumanCharacterEditorViewport, PreviewMaterialOption]()
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();

							UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
							check(MetaHumanCharacter);

							MetaHumanCharacterSubsystem->UpdateCharacterPreviewMaterial(MetaHumanCharacter, PreviewMaterialOption);
						}
					}),
				FCanExecuteAction()
			),
			EUserInterfaceActionType::Button
		);
	}
}

FToolMenuEntry CreatePreviewMaterialSubmenu()
{
	return FToolMenuEntry::InitDynamicEntry(
		"DynamicMaterialOptions",
		FNewToolMenuSectionDelegate::CreateLambda(
			[](FToolMenuSection& InDynamicSection) -> void
			{
				TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InDynamicSection.FindContext<UUnrealEdViewportToolbarContext>());

				const TAttribute<FText> Label = TAttribute<FText>::CreateLambda(
					[WeakMetaHumanCharacterEditorViewport]()
					{
						if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
						{
							return UEnum::GetDisplayValueAsText(MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->PreviewMaterialType);
						}
						return LOCTEXT("MaterialSubmenuLabel", "Preview Material");
					}
				);

				FToolMenuEntry& Entry = InDynamicSection.AddSubMenu(
					"PreviewMaterial",
					Label,
					LOCTEXT("MaterialSubmenuLabelTooltip", "Select preview material"),
					FNewToolMenuDelegate::CreateLambda(
						[](UToolMenu* Submenu) -> void
						{
							PopulatePreviewMaterialMenu(Submenu);
						}
					),
					false,
					FSlateIcon(FMetaHumanCharacterEditorStyle::Get().GetStyleSetName(), "Viewport.Icons.Clay")
				);
				Entry.ToolBarData.ResizeParams.ClippingPriority = 800;
			}
		)
	);
}

FToolMenuEntry CreateViewportOverlayToggle()
{
	return FToolMenuEntry::InitDynamicEntry(
		"DynamicViewportOverlayToggle",
		FNewToolMenuSectionDelegate::CreateLambda(
			[](FToolMenuSection& InDynamicSection) -> void
			{
				TWeakPtr<SMetaHumanCharacterEditorViewport> WeakMetaHumanCharacterEditorViewport = GetMetaHumanCharacterEditorViewportFromContext(InDynamicSection.FindContext<UUnrealEdViewportToolbarContext>());
				InDynamicSection.AddEntry(FToolMenuEntry::InitToolBarButton(
					NAME_None,
					FToolUIActionChoice(FUIAction(
						FExecuteAction::CreateLambda([WeakMetaHumanCharacterEditorViewport]()
							{
								if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
								{
									if (UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get())
									{
										MetaHumanCharacter->ViewportSettings.bShowViewportOverlays = !MetaHumanCharacter->ViewportSettings.bShowViewportOverlays;
									}
								}
							}),
						FCanExecuteAction(),
						FGetActionCheckState::CreateLambda([WeakMetaHumanCharacterEditorViewport]()
							{
								if (TSharedPtr<SMetaHumanCharacterEditorViewport> MetaHumanCharacterEditorViewport = WeakMetaHumanCharacterEditorViewport.Pin())
								{
									UMetaHumanCharacter* MetaHumanCharacter = MetaHumanCharacterEditorViewport->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get();
									if (MetaHumanCharacter)
									{
										return MetaHumanCharacter->ViewportSettings.bShowViewportOverlays ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
									}
								}
								return ECheckBoxState::Unchecked;
							})
					)),
					TAttribute<FText>{},
					LOCTEXT("ViewportToolbarToggleViewport", "Toggle viewport overlay"),
					FSlateIcon(FMetaHumanCharacterEditorStyle::Get().GetStyleSetName(), "Viewport.Icons.Keyboard"),
					EUserInterfaceActionType::ToggleButton
				));
			}
		)
	);
}



#undef LOCTEXT_NAMESPACE
