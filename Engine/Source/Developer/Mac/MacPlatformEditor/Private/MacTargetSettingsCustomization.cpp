// Copyright Epic Games, Inc. All Rights Reserved.

#include "MacTargetSettingsCustomization.h"
#include "MacTargetSettings.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Modules/ModuleManager.h"
#include "ISettingsEditorModule.h"
#include "SSettingsEditorCheckoutNotice.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MacTargetSettingsCustomization"

TSharedRef<IDetailCustomization> FMacTargetSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FMacTargetSettingsCustomization);
}

void FMacTargetSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	IDetailCategoryBuilder& RenderingCategory = DetailLayout.EditCategory(TEXT("Rendering"));
	RenderingCategory.AddCustomRow(LOCTEXT("UseBindlessWithSM5", "Use Bindless With SM5 (Experimental)"), false)
	.RowTag("UseBindlessWithSM5")
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text(LOCTEXT("UseBindlessWithSM5", "Use Bindless With SM5 (Experimental)"))
	]
	.ValueContent()
	[
		SNew(SCheckBox)
		.IsChecked(this, &FMacTargetSettingsCustomization::ShouldUseBindlessWithSM5)
		.OnCheckStateChanged(this, &FMacTargetSettingsCustomization::OnUseBindlessWithSM5Changed)
	];
}

constexpr TCHAR SM5SPSection[] = TEXT("ShaderPlatformConfig METAL_SM5");
constexpr TCHAR BindlessConfigurationKey[] = TEXT("BindlessConfiguration");

ECheckBoxState FMacTargetSettingsCustomization::ShouldUseBindlessWithSM5() const
{
	FString OutSetting;
	if (GConfig->GetString(SM5SPSection, BindlessConfigurationKey, OutSetting, GEngineIni))
	{
		return OutSetting.Equals(TEXT("Disabled"), ESearchCase::IgnoreCase) ? ECheckBoxState::Unchecked : ECheckBoxState::Checked;
	}
	else
	{
		return ECheckBoxState::Unchecked;
	}
}
void FMacTargetSettingsCustomization::OnUseBindlessWithSM5Changed(ECheckBoxState NewState)
{
	static const FString ClassConfigName = UMacTargetSettings::StaticClass()->ClassConfigName.ToString();
	static const FString DefaultConfigLayerFilename = UMacTargetSettings::StaticClass()->GetDefaultConfigFilename();

	if (!SettingsHelpers::CheckOutOrAddFile(DefaultConfigLayerFilename))
	{
		SettingsHelpers::MakeWritable(DefaultConfigLayerFilename);
	}

	// CF UObject::UpdateSingleSectionOfConfigFile implementation
	GConfig->Flush(false, *ClassConfigName);
	
	// Because BindlessConfiguration is not a UPROPERTY with config keyboard we have to do it this way.
	FConfigFile Temp;
	Temp.SetString(SM5SPSection, BindlessConfigurationKey, NewState == ECheckBoxState::Unchecked ? TEXT("Disabled") : TEXT("All"));
	Temp.UpdateSinglePropertyInSection(*DefaultConfigLayerFilename, BindlessConfigurationKey, SM5SPSection);
	
	// CF UObject::UpdateSingleSectionOfConfigFile implementation
	FConfigContext Context = FConfigContext::ForceReloadIntoGConfig();
	Context.bWriteDestIni = false;
	Context.Load(*ClassConfigName);
	
	FModuleManager::GetModuleChecked<ISettingsEditorModule>("SettingsEditor").OnApplicationRestartRequired();
}

#undef LOCTEXT_NAMESPACE
