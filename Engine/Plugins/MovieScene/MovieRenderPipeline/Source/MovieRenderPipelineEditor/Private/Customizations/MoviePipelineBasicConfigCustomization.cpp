// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/MoviePipelineBasicConfigCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Graph/MovieRenderGraphEditorSettings.h"
#include "Graph/Nodes/MovieGraphFileOutputNode.h"
#include "Graph/Nodes/MovieGraphPathTracerPassNode.h"
#include "IDetailGroup.h"
#include "MoviePipelineBasicConfig.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

// Note: this static_assert needs to be done in the customization rather than where EMoviePipelineBasicDenoiserType is defined because it's
// defined in a module that cannot access EMovieGraphPathTracerDenoiserType.
static_assert(
	static_cast<uint8>(EMoviePipelineBasicDenoiserType::Spatial) == static_cast<uint8>(EMovieGraphPathTracerDenoiserType::Spatial)
	&& static_cast<uint8>(EMoviePipelineBasicDenoiserType::Temporal) == static_cast<uint8>(EMovieGraphPathTracerDenoiserType::Temporal),
	"EMoviePipelineBasicDenoiserType must match EMovieGraphPathTracerDenoiserType");

#define LOCTEXT_NAMESPACE "MoviePipelineBasicConfigCustomization"

namespace UE::MovieRenderPipelineEditor::Private
{
namespace
{
/** The configs edited by a set of rows. Several configs are edited at once when several jobs (or shots) are selected. */
using FBasicConfigs = TArray<TWeakObjectPtr<UMoviePipelineBasicConfig>>;

/** Reads a flag (or any bool state) from a config. */
using FGetConfigFlag = TFunction<bool(const UMoviePipelineBasicConfig&)>;

/** Writes a flag (or any bool state) to a config. */
using FSetConfigFlag = TFunction<void(UMoviePipelineBasicConfig&, bool)>;

FBasicConfigs MakeBasicConfigs(const TConstArrayView<UMoviePipelineBasicConfig*> InConfigs)
{
	FBasicConfigs Configs;
	Configs.Reserve(InConfigs.Num());
	for (UMoviePipelineBasicConfig* Config : InConfigs)
	{
		if (Config)
		{
			Configs.Add(Config);
		}
	}
	return Configs;
}

void NotifyBasicConfigModified(UMoviePipelineBasicConfig* InConfig)
{
	if (InConfig)
	{
		InConfig->PostEditChange();
	}
}

/** Returns Checked/Unchecked if InGetFlag returns the same result for every config, else Undetermined. */
ECheckBoxState GetCommonCheckState(const FBasicConfigs& InConfigs, const FGetConfigFlag& InGetFlag)
{
	TOptional<bool> CommonValue;
	for (const TWeakObjectPtr<UMoviePipelineBasicConfig>& WeakConfig : InConfigs)
	{
		if (const UMoviePipelineBasicConfig* Config = WeakConfig.Get())
		{
			const bool bValue = InGetFlag(*Config);
			if (CommonValue.IsSet() && (CommonValue.GetValue() != bValue))
			{
				return ECheckBoxState::Undetermined;
			}
			CommonValue = bValue;
		}
	}

	return CommonValue.Get(false) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

/**
 * The check state for a section-style toggle button. That style has no distinct look for differing values, so they are shown as unchecked
 * (with a tooltip); clicking the button then sets it on every config.
 */
ECheckBoxState GetSectionButtonCheckState(const FBasicConfigs& InConfigs, const FGetConfigFlag& InGetFlag)
{
	const ECheckBoxState CheckState = GetCommonCheckState(InConfigs, InGetFlag);
	return (CheckState == ECheckBoxState::Undetermined) ? ECheckBoxState::Unchecked : CheckState;
}

FText GetSectionButtonToolTip(const FBasicConfigs& InConfigs, const FGetConfigFlag& InGetFlag)
{
	return (GetCommonCheckState(InConfigs, InGetFlag) == ECheckBoxState::Undetermined)
		? LOCTEXT("SectionButtonMultipleValuesToolTip", "Multiple Values")
		: FText::GetEmpty();
}

/** Returns true if InGetFlag returns true for every config (and there is at least one). */
bool IsFlagSetOnAllConfigs(const FBasicConfigs& InConfigs, const FGetConfigFlag& InGetFlag)
{
	return GetCommonCheckState(InConfigs, InGetFlag) == ECheckBoxState::Checked;
}

/** Returns true if InGetFlag returns true for any of the configs. */
bool IsFlagSetOnAnyConfig(const FBasicConfigs& InConfigs, const FGetConfigFlag& InGetFlag)
{
	return InConfigs.ContainsByPredicate([&InGetFlag](const TWeakObjectPtr<UMoviePipelineBasicConfig>& WeakConfig)
	{
		const UMoviePipelineBasicConfig* Config = WeakConfig.Get();
		return Config && InGetFlag(*Config);
	});
}

/**
 * Runs InModify on every config, in a single transaction. If InShouldModify is set, configs for which it returns false are left alone.
 */
void ModifyConfigs(const FBasicConfigs& InConfigs, TFunctionRef<void(UMoviePipelineBasicConfig&)> InModify, const FGetConfigFlag& InShouldModify = {})
{
	const FScopedTransaction Transaction(LOCTEXT("EditBasicConfig_Transaction", "Edit Basic Configuration"));
	for (const TWeakObjectPtr<UMoviePipelineBasicConfig>& WeakConfig : InConfigs)
	{
		UMoviePipelineBasicConfig* Config = WeakConfig.Get();
		if (Config && (!InShouldModify || InShouldModify(*Config)))
		{
			Config->Modify();
			InModify(*Config);
			NotifyBasicConfigModified(Config);
		}
	}
}

/** Sets a flag to the same value on every config. */
void SetFlagOnAllConfigs(const FBasicConfigs& InConfigs, const FSetConfigFlag& InSetFlag, const bool bInValue)
{
	ModifyConfigs(InConfigs, [&InSetFlag, bInValue](UMoviePipelineBasicConfig& Config)
	{
		InSetFlag(Config, bInValue);
	});
}

const TArray<FSoftClassPath>& GetVisibleBasicConfigOutputTypes(const UMovieRenderGraphEditorSettings* InSettings, const EMoviePipelineBasicConfigCustomizationContext InContext)
{
	return InContext == EMoviePipelineBasicConfigCustomizationContext::QuickRender
		? InSettings->VisibleQuickRenderBasicConfigOutputTypes
		: InSettings->VisibleBasicConfigOutputTypes;
}

TArray<FSoftClassPath>& GetVisibleBasicConfigOutputTypes(UMovieRenderGraphEditorSettings* InSettings, const EMoviePipelineBasicConfigCustomizationContext InContext)
{
	return InContext == EMoviePipelineBasicConfigCustomizationContext::QuickRender
		? InSettings->VisibleQuickRenderBasicConfigOutputTypes
		: InSettings->VisibleBasicConfigOutputTypes;
}

bool GetShowBurnInForBasicConfig(const UMovieRenderGraphEditorSettings* InSettings, const EMoviePipelineBasicConfigCustomizationContext InContext)
{
	return InContext == EMoviePipelineBasicConfigCustomizationContext::QuickRender
		? InSettings->bShowBurnInForQuickRenderBasicConfig
		: InSettings->bShowBurnInForBasicConfig;
}

void ToggleShowBurnInForBasicConfig(UMovieRenderGraphEditorSettings* InSettings, const EMoviePipelineBasicConfigCustomizationContext InContext)
{
	bool& bShowBurnIn = InContext == EMoviePipelineBasicConfigCustomizationContext::QuickRender
		? InSettings->bShowBurnInForQuickRenderBasicConfig
		: InSettings->bShowBurnInForBasicConfig;
	bShowBurnIn = !bShowBurnIn;
}

struct FToggleButtonDef
{
	FText Label;
	FGetConfigFlag GetValue;
	FSetConfigFlag SetValue;
	// Optional: returns false if the button cannot be unchecked on the given config; unchecking the button leaves such configs unchanged.
	// Use this for cross-button constraints (e.g. "at least one renderer must be active").
	FGetConfigFlag CanUncheck;
};

/**
 * Adds a row of toggle-style checkboxes to a detail category.
 * When InGetRowOverride is set (shot mode), a single override checkbox appears in the name column
 * controlling the whole row — all buttons and the row label are disabled when the override is off.
 */
void AddToggleButtonRow(
	IDetailCategoryBuilder& InCategory,
	const FBasicConfigs& InConfigs,
	const FText& InFilterText,
	const FText& InRowLabel,
	TArrayView<const FToggleButtonDef> InButtons,
	FGetConfigFlag InGetRowOverride = {},
	FSetConfigFlag InSetRowOverride = {})
{
	const bool bHasRowOverride = !!InGetRowOverride;

	// When a row override is present, all buttons and the label are enabled only when the override is active (on every config).
	TAttribute<bool> RowEnabled = bHasRowOverride
		? TAttribute<bool>::CreateLambda([InConfigs, InGetRowOverride]() { return IsFlagSetOnAllConfigs(InConfigs, InGetRowOverride); })
		: TAttribute<bool>(true);

	TSharedRef<SHorizontalBox> ButtonBox = SNew(SHorizontalBox);
	for (const FToggleButtonDef& Button : InButtons)
	{
		ButtonBox->AddSlot()
			.AutoWidth()
			.Padding(0, 0, 5, 0)
			[
				SNew(SCheckBox)
				.Style(FAppStyle::Get(), "DetailsView.SectionButton")
				.IsEnabled(RowEnabled)
				.IsChecked_Lambda([InConfigs, GetValue = Button.GetValue]()
				{
					return GetSectionButtonCheckState(InConfigs, GetValue);
				})
				.ToolTipText_Lambda([InConfigs, GetValue = Button.GetValue]()
				{
					return GetSectionButtonToolTip(InConfigs, GetValue);
				})
				.OnCheckStateChanged_Lambda([InConfigs, SetValue = Button.SetValue, CanUncheck = Button.CanUncheck](ECheckBoxState NewState)
				{
					const bool bNewValue = (NewState == ECheckBoxState::Checked);
					ModifyConfigs(InConfigs,
						[&SetValue, bNewValue](UMoviePipelineBasicConfig& Config)
						{
							SetValue(Config, bNewValue);
						},
						[&CanUncheck, bNewValue](const UMoviePipelineBasicConfig& Config)
						{
							return bNewValue || !CanUncheck || CanUncheck(Config);
						});
				})
				[
					SNew(STextBlock)
					.TextStyle(FAppStyle::Get(), "SmallText")
					.Text(Button.Label)
				]
			];
	}

	InCategory.AddCustomRow(InFilterText)
		.NameContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(-2, 0, 2, 0)
			[
				// Single override toggle for the whole row — visible in shot mode only.
				SNew(SCheckBox)
				.Visibility(bHasRowOverride ? EVisibility::Visible : EVisibility::Collapsed)
				.IsChecked_Lambda([InConfigs, bHasRowOverride, InGetRowOverride]()
				{
					return bHasRowOverride ? GetCommonCheckState(InConfigs, InGetRowOverride) : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([InConfigs, bHasRowOverride, InSetRowOverride](ECheckBoxState NewState)
				{
					if (bHasRowOverride)
					{
						SetFlagOnAllConfigs(InConfigs, InSetRowOverride, NewState == ECheckBoxState::Checked);
					}
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(InRowLabel)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.IsEnabled(RowEnabled)
			]
		]
		.ValueContent()
		[ ButtonBox ];
}

/**
 * Wires an inline override toggle to a property row if bInAddEditCondition is set. The toggle shows as enabled only if the override is
 * enabled on every config, and changing it sets the override on all of them.
 * Shots use this for their per-property overrides. For primary jobs, properties are always editable; their only toggles are the ones
 * declared on the property itself (EditCondition metadata), which only need to be driven here when several configs are edited, since the
 * stock toggle does not reliably give every object the same state when their states differ.
 */
void OptionallyAddInlineEditCondition(
	IDetailPropertyRow* InRow,
	const FBasicConfigs& InConfigs,
	const bool bInAddEditCondition,
	FGetConfigFlag InGetFlag,
	FSetConfigFlag InSetFlag)
{
	if (!bInAddEditCondition || !InRow)
	{
		return;
	}

	InRow->EditCondition(
		TAttribute<bool>::CreateLambda([InConfigs, InGetFlag]() -> bool
		{
			return IsFlagSetOnAllConfigs(InConfigs, InGetFlag);
		}),
		FOnBooleanValueChanged::CreateLambda([InConfigs, InSetFlag](const bool bNew)
		{
			SetFlagOnAllConfigs(InConfigs, InSetFlag, bNew);
		})
	);
}

TArray<UObject*> MakeConfigObjects(const TConstArrayView<UMoviePipelineBasicConfig*> InConfigs)
{
	TArray<UObject*> ConfigObjects;
	ConfigObjects.Reserve(InConfigs.Num());
	for (UMoviePipelineBasicConfig* Config : InConfigs)
	{
		if (Config)
		{
			ConfigObjects.Add(Config);
		}
	}
	return ConfigObjects;
}
}

void AddBasicConfigOutputTypeProperties(
	IDetailLayoutBuilder& InDetailBuilder,
	const TConstArrayView<UMoviePipelineBasicConfig*> InActiveConfigs,
	const bool bIsShot,
	const bool bShowFrameRangeProperties,
	const EMoviePipelineBasicConfigCustomizationContext InContext)
{
	const TArray<UObject*> ActiveConfigObjects = MakeConfigObjects(InActiveConfigs);
	const FBasicConfigs Configs = MakeBasicConfigs(InActiveConfigs);
	if (Configs.IsEmpty())
	{
		return;
	}

	// Properties with their own override toggle (EditCondition metadata) get a toggle that is driven for all configs
	const bool bDriveOwnOverrideToggles = bIsShot || (Configs.Num() > 1);

	IDetailCategoryBuilder& OutputCategory = InDetailBuilder.EditCategory(
		"Output", LOCTEXT("OutputCategory", "Output"));
	OptionallyAddInlineEditCondition(
		OutputCategory.AddExternalObjectProperty(ActiveConfigObjects, GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, OutputDirectory)),
		Configs, bIsShot,
		[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_OutputDirectory; },
		[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_OutputDirectory = bNewValue; });
	OptionallyAddInlineEditCondition(
		OutputCategory.AddExternalObjectProperty(ActiveConfigObjects, GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, FileNameFormat)),
		Configs, bIsShot,
		[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_FileNameFormat; },
		[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_FileNameFormat = bNewValue; });
	OptionallyAddInlineEditCondition(
		OutputCategory.AddExternalObjectProperty(ActiveConfigObjects, GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, OutputResolution)),
		Configs, bIsShot,
		[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_OutputResolution; },
		[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_OutputResolution = bNewValue; });

	// Custom Start/End Frame cannot be configured at the shot level
	if (!bIsShot && bShowFrameRangeProperties)
	{
		OptionallyAddInlineEditCondition(
			OutputCategory.AddExternalObjectProperty(ActiveConfigObjects, GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, CustomStartFrame)),
			Configs, bDriveOwnOverrideToggles,
			[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_CustomStartFrame; },
			[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_CustomStartFrame = bNewValue; });
		OptionallyAddInlineEditCondition(
			OutputCategory.AddExternalObjectProperty(ActiveConfigObjects, GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, CustomEndFrame)),
			Configs, bDriveOwnOverrideToggles,
			[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_CustomEndFrame; },
			[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_CustomEndFrame = bNewValue; });
	}

	// Discover ALL output node classes that opt in to Basic config via GetBasicConfigShortDisplayName()
	auto IsValidBasicConfigOutputType = [](const UClass* Class) -> bool
	{
		if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_Hidden | CLASS_HideDropDown))
		{
			return false;
		}
		const UMovieGraphFileOutputNode* CDO = Cast<UMovieGraphFileOutputNode>(Class->GetDefaultObject());
		return CDO && CDO->CanBeAddedByUser() && !CDO->GetBasicConfigShortDisplayName().IsEmpty();
	};

	auto SortByDisplayName = [](const UClass& A, const UClass& B)
	{
		const UMovieGraphFileOutputNode* CDOA = CastChecked<UMovieGraphFileOutputNode>(A.GetDefaultObject());
		const UMovieGraphFileOutputNode* CDOB = CastChecked<UMovieGraphFileOutputNode>(B.GetDefaultObject());
		return CDOA->GetBasicConfigShortDisplayName().CompareTo(CDOB->GetBasicConfigShortDisplayName()) < 0;
	};

	TArray<UClass*> AllOutputNodeClasses;
	GetDerivedClasses(UMovieGraphFileOutputNode::StaticClass(), AllOutputNodeClasses, /*bRecursive=*/ true);
	AllOutputNodeClasses.RemoveAll([&IsValidBasicConfigOutputType](const UClass* Class) { return !IsValidBasicConfigOutputType(Class); });
	AllOutputNodeClasses.Sort(SortByDisplayName);

	const FGetConfigFlag GetOutputTypesOverride = [](const UMoviePipelineBasicConfig& Config) { return !!Config.bOverride_EnabledOutputTypes; };

	// For shots: output type buttons are enabled only when the override flag is active.
	const TAttribute<bool> OutputTypeEnabled = bIsShot
		? TAttribute<bool>::CreateLambda([Configs, GetOutputTypesOverride]() { return IsFlagSetOnAllConfigs(Configs, GetOutputTypesOverride); })
		: TAttribute<bool>(true);

	// Create buttons for ALL output types; bind visibility to editor settings so
	// the gear menu can show/hide them without rebuilding the details panel.
	const TSharedRef<SWrapBox> OutputButtonBox = SNew(SWrapBox)
		// Avoid an over-wrapped first prepass before UseAllottedSize has ticked in virtualized details views.
		.PreferredSize(2000.f)
		.UseAllottedSize(true);
	for (const UClass* OutputClass : AllOutputNodeClasses)
	{
		TSoftClassPtr<UMovieGraphFileOutputNode> SoftClassPtr(OutputClass);
		FSoftClassPath ClassPath(OutputClass);
		const UMovieGraphFileOutputNode* OutputNodeCDO = CastChecked<UMovieGraphFileOutputNode>(OutputClass->GetDefaultObject());
		FText ButtonLabel = OutputNodeCDO->GetBasicConfigShortDisplayName();

		const FGetConfigFlag IsOutputTypeEnabled = [SoftClassPtr](const UMoviePipelineBasicConfig& Config)
		{
			return Config.EnabledOutputTypes.Contains(SoftClassPtr);
		};

		OutputButtonBox->AddSlot()
			.Padding(0, 0, 5, 2)
			[
				SNew(SCheckBox)
				.Visibility_Lambda([ClassPath, InContext, Configs, IsOutputTypeEnabled]()
				{
					// An enabled output type is always shown, even if it was hidden: hiding one also disables it, but undo can re-enable
					// it without restoring its visibility (which is an editor preference, outside of the transaction).
					const UMovieRenderGraphEditorSettings* Settings = GetDefault<UMovieRenderGraphEditorSettings>();
					return (GetVisibleBasicConfigOutputTypes(Settings, InContext).Contains(ClassPath) || IsFlagSetOnAnyConfig(Configs, IsOutputTypeEnabled))
						? EVisibility::Visible : EVisibility::Collapsed;
				})
				.Style(FAppStyle::Get(), "DetailsView.SectionButton")
				.IsEnabled(OutputTypeEnabled)
				.IsChecked_Lambda([Configs, IsOutputTypeEnabled]()
				{
					return GetSectionButtonCheckState(Configs, IsOutputTypeEnabled);
				})
				.ToolTipText_Lambda([Configs, IsOutputTypeEnabled]()
				{
					return GetSectionButtonToolTip(Configs, IsOutputTypeEnabled);
				})
				.OnCheckStateChanged_Lambda([Configs, SoftClassPtr, IsOutputTypeEnabled](ECheckBoxState NewState)
				{
					const bool bEnable = (NewState == ECheckBoxState::Checked);
					ModifyConfigs(Configs,
						[SoftClassPtr, bEnable](UMoviePipelineBasicConfig& Config)
						{
							if (bEnable)
							{
								Config.EnabledOutputTypes.AddUnique(SoftClassPtr);
							}
							else
							{
								Config.EnabledOutputTypes.Remove(SoftClassPtr);
							}
						},
						[&IsOutputTypeEnabled, bEnable](const UMoviePipelineBasicConfig& Config)
						{
							// Only change the configs whose state differs, and never remove a config's last output type
							const bool bIsEnabled = IsOutputTypeEnabled(Config);
							return (bIsEnabled != bEnable) && (bEnable || (Config.EnabledOutputTypes.Num() > 1));
						});
				})
				[
					SNew(STextBlock)
					.TextStyle(FAppStyle::Get(), "SmallText")
					.Text(ButtonLabel)
				]
			];
	}

	// Gear menu for controlling which output types are visible and burn-in visibility.
	// All changes take effect immediately via visibility bindings.
	const TSharedRef<SComboButton> OutputTypeGearMenu = SNew(SComboButton)
		.HasDownArrow(false)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.OnGetMenuContent_Lambda([Configs, AllOutputNodeClasses, InContext]() -> TSharedRef<SWidget>
		{
			FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ false, nullptr);
			UMovieRenderGraphEditorSettings* MutableSettings = GetMutableDefault<UMovieRenderGraphEditorSettings>();

			MenuBuilder.BeginSection(NAME_None, LOCTEXT("BasicOutputTypesSection", "Basic Output Types"));
			for (const UClass* OutputClass : AllOutputNodeClasses)
			{
				FSoftClassPath ClassPath(OutputClass);
				const UMovieGraphFileOutputNode* OutputNodeCDO = CastChecked<UMovieGraphFileOutputNode>(OutputClass->GetDefaultObject());
				FText Label = OutputNodeCDO->GetBasicConfigShortDisplayName();

				MenuBuilder.AddMenuEntry(
					Label,
					FText::GetEmpty(),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([MutableSettings, ClassPath, Configs, InContext]()
						{
							TArray<FSoftClassPath>& MutableVisibleOutputTypes = GetVisibleBasicConfigOutputTypes(MutableSettings, InContext);
							if (MutableVisibleOutputTypes.Contains(ClassPath))
							{
								const TSoftClassPtr<UMovieGraphFileOutputNode> SoftPtr(ClassPath);
								const FGetConfigFlag IsOutputTypeEnabled = [&SoftPtr](const UMoviePipelineBasicConfig& Config)
								{
									return Config.EnabledOutputTypes.Contains(SoftPtr);
								};

								// Don't allow hiding the last enabled output type of any config
								const bool bIsLastEnabledOutputType = IsFlagSetOnAnyConfig(Configs, [&IsOutputTypeEnabled](const UMoviePipelineBasicConfig& Config)
								{
									return IsOutputTypeEnabled(Config) && (Config.EnabledOutputTypes.Num() <= 1);
								});
								if (bIsLastEnabledOutputType)
								{
									return;
								}

								MutableVisibleOutputTypes.Remove(ClassPath);

								// Remove from EnabledOutputTypes to prevent phantom graph nodes
								ModifyConfigs(Configs,
									[&SoftPtr](UMoviePipelineBasicConfig& Config)
									{
										Config.EnabledOutputTypes.Remove(SoftPtr);
									},
									IsOutputTypeEnabled);
							}
							else
							{
								MutableVisibleOutputTypes.AddUnique(ClassPath);
							}

							MutableSettings->SaveConfig();
						}),
						FCanExecuteAction(),
						FIsActionChecked::CreateLambda([MutableSettings, ClassPath, InContext]()
						{
							return GetVisibleBasicConfigOutputTypes(MutableSettings, InContext).Contains(ClassPath);
						})
					),
					NAME_None,
					EUserInterfaceActionType::ToggleButton
				);
			}
			MenuBuilder.EndSection();

			MenuBuilder.AddSeparator();

			MenuBuilder.BeginSection(NAME_None);
			MenuBuilder.AddMenuEntry(
				LOCTEXT("BurnInClassMenu", "Burn In Class"),
				LOCTEXT("BurnInClassMenuTooltip", "Show the Burn In Class property in Basic Config"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([MutableSettings, InContext]()
					{
						ToggleShowBurnInForBasicConfig(MutableSettings, InContext);
						MutableSettings->SaveConfig();
					}),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([MutableSettings, InContext]()
					{
						return GetShowBurnInForBasicConfig(MutableSettings, InContext);
					})
				),
				NAME_None,
				EUserInterfaceActionType::ToggleButton
			);
			MenuBuilder.EndSection();

			return MenuBuilder.MakeWidget();
		})
		.ButtonContent()
		[
			SNew(SImage)
			.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
			.ColorAndOpacity(FSlateColor::UseForeground())
		];

	OutputCategory.AddCustomRow(LOCTEXT("OutputTypeFilter", "Output Type"))
		.NameContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(-2, 0, 2, 0)
			[
				// Override toggle — visible only in shot mode
				SNew(SCheckBox)
				.Visibility(bIsShot ? EVisibility::Visible : EVisibility::Collapsed)
				.IsChecked_Lambda([Configs, GetOutputTypesOverride]()
				{
					return GetCommonCheckState(Configs, GetOutputTypesOverride);
				})
				.OnCheckStateChanged_Lambda([Configs](const ECheckBoxState NewState)
				{
					SetFlagOnAllConfigs(Configs,
						[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_EnabledOutputTypes = bNewValue; },
						NewState == ECheckBoxState::Checked);
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("OutputTypeLabel", "Output Type"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.IsEnabled(OutputTypeEnabled)
			]
		]
		.ValueContent()
		.HAlign(HAlign_Fill)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				OutputButtonBox
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4, 0, 0, 0)
			[
				OutputTypeGearMenu
			]
		];

	// BurnInClass row — always created, visibility bound to editor settings
	if (IDetailPropertyRow* BurnInRow = OutputCategory.AddExternalObjectProperty(ActiveConfigObjects,
		GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, BurnInClass)))
	{
		BurnInRow->Visibility(TAttribute<EVisibility>::CreateLambda([InContext]()
		{
			const UMovieRenderGraphEditorSettings* Settings = GetDefault<UMovieRenderGraphEditorSettings>();
			return GetShowBurnInForBasicConfig(Settings, InContext) ? EVisibility::Visible : EVisibility::Collapsed;
		}));
		OptionallyAddInlineEditCondition(BurnInRow, Configs, bDriveOwnOverrideToggles,
			[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_BurnInClass; },
			[](UMoviePipelineBasicConfig& Config, const bool bInNewValue){ Config.bOverride_BurnInClass = bInNewValue; });
	}
}

void AddBasicConfigOutputTypeProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, const bool bIsShot, const bool bShowFrameRangeProperties, const EMoviePipelineBasicConfigCustomizationContext InContext)
{
	UMoviePipelineBasicConfig* const ActiveConfigs[] = { InActiveConfig };
	AddBasicConfigOutputTypeProperties(InDetailBuilder, ActiveConfigs, bIsShot, bShowFrameRangeProperties, InContext);
}

void AddBasicConfigRenderingProperties(
	IDetailLayoutBuilder& InDetailBuilder,
	const TConstArrayView<UMoviePipelineBasicConfig*> InActiveConfigs,
	const bool bIsShot)
{
	const TArray<UObject*> ActiveConfigObjects = MakeConfigObjects(InActiveConfigs);
	const FBasicConfigs Configs = MakeBasicConfigs(InActiveConfigs);
	if (Configs.IsEmpty())
	{
		return;
	}

	// Properties with their own override toggle (EditCondition metadata) get a toggle that is driven for all configs
	const bool bDriveOwnOverrideToggles = bIsShot || (Configs.Num() > 1);

	IDetailCategoryBuilder& RenderingCategory = InDetailBuilder.EditCategory(
		"Rendering", LOCTEXT("RenderingCategory", "Rendering"));
	RenderingCategory.SetShowAdvanced(false);

	const FGetConfigFlag UsesDeferredRenderer = [](const UMoviePipelineBasicConfig& Config) { return Config.bUseDeferredRenderer; };
	const FGetConfigFlag UsesPathTracedRenderer = [](const UMoviePipelineBasicConfig& Config) { return Config.bUsePathTracedRenderer; };

	// Renderer toggle row -- for shots, a single row-level override checkbox controls
	// both renderer flags together (renderer choice is a single setting, not two independent ones).
	const FToggleButtonDef RendererButtons[] = {
		{
			LOCTEXT("DeferredToggle", "Deferred"),
			UsesDeferredRenderer,
			[](UMoviePipelineBasicConfig& Config, const bool bNewValue) { Config.bUseDeferredRenderer = bNewValue; },
			UsesPathTracedRenderer
		},
		{
			LOCTEXT("PathTracedToggle", "Path Traced"),
			UsesPathTracedRenderer,
			[](UMoviePipelineBasicConfig& Config, const bool bNewValue) { Config.bUsePathTracedRenderer = bNewValue; },
			UsesDeferredRenderer
		},
	};
	AddToggleButtonRow(RenderingCategory, Configs,
		LOCTEXT("RendererFilter", "Renderer"),
		LOCTEXT("RendererLabel", "Renderer"),
		RendererButtons,
		// Row override: enabled in shot mode, controlling both renderer flags together.
		bIsShot
			? FGetConfigFlag([](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_bUseDeferredRenderer; })
			: FGetConfigFlag{},
		bIsShot
			? FSetConfigFlag([](UMoviePipelineBasicConfig& Config, const bool bNewValue)
				{
					Config.bOverride_bUseDeferredRenderer = bNewValue;
					Config.bOverride_bUsePathTracedRenderer = bNewValue;
				})
			: FSetConfigFlag{});

	// Properties that apply to all renderers
	OptionallyAddInlineEditCondition(
		RenderingCategory.AddExternalObjectProperty(ActiveConfigObjects,
			GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, NumWarmUpFrames)),
		Configs, bIsShot,
		[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_NumWarmUpFrames; },
		[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_NumWarmUpFrames = bNewValue; });
	OptionallyAddInlineEditCondition(
		RenderingCategory.AddExternalObjectProperty(ActiveConfigObjects,
			GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, TemporalSampleCount)),
		Configs, bIsShot,
		[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_TemporalSampleCount; },
		[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_TemporalSampleCount = bNewValue; });

	// Always create both renderer sub-groups; bind visibility so toggling is immediate without a full panel refresh. A group is visible if
	// any of the configs uses its renderer.
	const TAttribute<EVisibility> DeferredVisibility = TAttribute<EVisibility>::CreateLambda([Configs, UsesDeferredRenderer]()
	{
		return IsFlagSetOnAnyConfig(Configs, UsesDeferredRenderer) ? EVisibility::Visible : EVisibility::Collapsed;
	});
	const TAttribute<EVisibility> PathTracedVisibility = TAttribute<EVisibility>::CreateLambda([Configs, UsesPathTracedRenderer]()
	{
		return IsFlagSetOnAnyConfig(Configs, UsesPathTracedRenderer) ? EVisibility::Visible : EVisibility::Collapsed;
	});

	{
		IDetailGroup& DeferredGroup = RenderingCategory.AddGroup("DeferredRenderer",
			LOCTEXT("DeferredRendererGroup", "Deferred Renderer"), /*bForAdvanced=*/ false, /*bStartExpanded=*/ true);
		DeferredGroup.HeaderRow()
			.Visibility(DeferredVisibility)
			.NameContent()
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(LOCTEXT("DeferredRendererGroup", "Deferred Renderer"))
			];
		{
			IDetailPropertyRow& DeferredSpatialRow = DeferredGroup.AddExternalObjectProperty(ActiveConfigObjects,
				GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, DeferredSpatialSampleCount), EPropertyLocation::Default, FAddPropertyParams());
			DeferredSpatialRow.Visibility(DeferredVisibility);
			OptionallyAddInlineEditCondition(&DeferredSpatialRow, Configs, bIsShot,
				[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_DeferredSpatialSampleCount; },
				[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_DeferredSpatialSampleCount = bNewValue; });
		}
		{
			IDetailPropertyRow& DeferredAntiAliasingRow = DeferredGroup.AddExternalObjectProperty(ActiveConfigObjects,
				GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, DeferredAntiAliasingMethod), EPropertyLocation::Default, FAddPropertyParams());
			DeferredAntiAliasingRow.Visibility(DeferredVisibility);
			OptionallyAddInlineEditCondition(&DeferredAntiAliasingRow, Configs, bDriveOwnOverrideToggles,
				[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_DeferredAntiAliasingMethod; },
				[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_DeferredAntiAliasingMethod = bNewValue; });
		}
	}

	{
		IDetailGroup& PathTracedGroup = RenderingCategory.AddGroup("PathTracedRenderer",
			LOCTEXT("PathTracedRendererGroup", "Path Traced Renderer"), /*bForAdvanced=*/ false, /*bStartExpanded=*/ true);
		PathTracedGroup.HeaderRow()
			.Visibility(PathTracedVisibility)
			.NameContent()
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(LOCTEXT("PathTracedRendererGroup", "Path Traced Renderer"))
			];
		{
			IDetailPropertyRow& PathTracerSpatialRow = PathTracedGroup.AddExternalObjectProperty(ActiveConfigObjects,
				GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, PathTracedSpatialSampleCount), EPropertyLocation::Default, FAddPropertyParams());
			PathTracerSpatialRow.Visibility(PathTracedVisibility);
			OptionallyAddInlineEditCondition(&PathTracerSpatialRow, Configs, bIsShot,
				[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_PathTracedSpatialSampleCount; },
				[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_PathTracedSpatialSampleCount = bNewValue; });
		}
		{
			IDetailPropertyRow& PathTracerDenoiserRow = PathTracedGroup.AddExternalObjectProperty(ActiveConfigObjects,
				GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, PathTracedDenoiserType), EPropertyLocation::Default, FAddPropertyParams());
			PathTracerDenoiserRow.Visibility(PathTracedVisibility);
			OptionallyAddInlineEditCondition(&PathTracerDenoiserRow, Configs, bDriveOwnOverrideToggles,
				[](const UMoviePipelineBasicConfig& Config){ return !!Config.bOverride_PathTracedDenoiserType; },
				[](UMoviePipelineBasicConfig& Config, const bool bNewValue){ Config.bOverride_PathTracedDenoiserType = bNewValue; });
		}
	}
}

void AddBasicConfigRenderingProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, const bool bIsShot)
{
	UMoviePipelineBasicConfig* const ActiveConfigs[] = { InActiveConfig };
	AddBasicConfigRenderingProperties(InDetailBuilder, ActiveConfigs, bIsShot);
}

void AddBasicConfigProperties(IDetailLayoutBuilder& InDetailBuilder, const TConstArrayView<UMoviePipelineBasicConfig*> InActiveConfigs, const bool bIsShot, const bool bShowFrameRangeProperties, const EMoviePipelineBasicConfigCustomizationContext InContext)
{
	AddBasicConfigOutputTypeProperties(InDetailBuilder, InActiveConfigs, bIsShot, bShowFrameRangeProperties, InContext);
	AddBasicConfigRenderingProperties(InDetailBuilder, InActiveConfigs, bIsShot);
}

void AddBasicConfigProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, const bool bIsShot, const bool bShowFrameRangeProperties, const EMoviePipelineBasicConfigCustomizationContext InContext)
{
	UMoviePipelineBasicConfig* const ActiveConfigs[] = { InActiveConfig };
	AddBasicConfigProperties(InDetailBuilder, ActiveConfigs, bIsShot, bShowFrameRangeProperties, InContext);
}
}

#undef LOCTEXT_NAMESPACE
