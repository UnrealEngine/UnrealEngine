// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Shared/SCustomLaunchBuildConfigurationCombo.h"

#include "SlateOptMacros.h"
#include "Widgets/Input/SComboButton.h"
#include "Styling/CustomLaunchUIStyle.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformMisc.h"

#define LOCTEXT_NAMESPACE "SCustomLaunchBuildConfigurationCombo"


BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SCustomLaunchBuildConfigurationCombo::Construct(const FArguments& InArgs)
{
	OnSelectionChanged = InArgs._OnSelectionChanged;
	SelectedBuildConfiguration = InArgs._SelectedBuildConfiguration;

	FSlateFontInfo Font = InArgs._Font.IsSet() ? InArgs._Font.Get() : InArgs._TextStyle->Font;

	ChildSlot
	[
		SNew(SComboButton)
		.ButtonContent()
		[
			SNew(STextBlock)
			.Text(this, &SCustomLaunchBuildConfigurationCombo::GetBuildConfigurationName)
			.Font(Font)
		]
		.OnGetMenuContent(this, &SCustomLaunchBuildConfigurationCombo::MakeBuildConfigurationSelectionWidget)
	];
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION



BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SWidget> SCustomLaunchBuildConfigurationCombo::MakeBuildConfigurationSelectionWidget()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	{
		static const EBuildConfiguration SupportedConfigurations[] =
		{
			EBuildConfiguration::Debug,
			EBuildConfiguration::Development,
			EBuildConfiguration::Test,
			EBuildConfiguration::Shipping,
		};

		for (const EBuildConfiguration& Configuration : SupportedConfigurations)
		{
			MenuBuilder.AddMenuEntry(
				EBuildConfigurations::ToText(Configuration), 
				LOCTEXT("SelectConfigTip","Select this configuration"), 
				FSlateIcon(), 
				FUIAction(
					FExecuteAction::CreateSP(this, &SCustomLaunchBuildConfigurationCombo::SetBuildConfiguration, Configuration),
					FCanExecuteAction(),
					FGetActionCheckState::CreateLambda( [this, Configuration]() { return (SelectedBuildConfiguration.Get() == Configuration) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				),
				NAME_None,
				EUserInterfaceActionType::Check);
		}
	}

	return MenuBuilder.MakeWidget();
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION


FText SCustomLaunchBuildConfigurationCombo::GetBuildConfigurationName() const
{
	EBuildConfiguration BuildConfiguration = SelectedBuildConfiguration.Get();
	return EBuildConfigurations::ToText(BuildConfiguration);
}

void SCustomLaunchBuildConfigurationCombo::SetBuildConfiguration(EBuildConfiguration BuildConfiguration)
{
	OnSelectionChanged.ExecuteIfBound(BuildConfiguration);
}

#undef LOCTEXT_NAMESPACE
