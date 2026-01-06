// Copyright Epic Games, Inc. All Rights Reserved.

#include "DeprecatedProperties/DeprecatedPropertiesLaunchExtension.h"
#include "Model/ProjectLauncherModel.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CoreMisc.h"
#include "Widgets/Shared/SCustomLaunchCombo.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBorder.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "FDeprecatedPropertiesLaunchExtensionInstance"



FDeprecatedPropertiesLaunchExtensionInstance::FDeprecatedPropertiesLaunchExtensionInstance( FArgs& InArgs ) 
	: ProjectLauncher::FLaunchExtensionInstance(InArgs)
	, Owner(StaticCastSharedRef<FDeprecatedPropertiesLaunchExtension>(InArgs.Extension))
{
}


void FDeprecatedPropertiesLaunchExtensionInstance::CustomizeTree( ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData )
{
	AddDefaultHeading(ProfileTreeData)
		.AddWidget( FText::GetEmpty(),
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.LightGroupBorder"))
			.BorderBackgroundColor_Lambda( [this]()
			{
				return Owner->HasDeprecatedProperties(GetProfile(), GetDefaultProfile())
					? FAppStyle::Get().GetSlateColor("Colors.Warning")
					: FAppStyle::Get().GetSlateColor("Colors.AccentGreen");
			})
			[
				SNew(STextBlock)
				.ColorAndOpacity(FLinearColor::White)
				.Text_Lambda( [this]() 
				{ 
					return Owner->HasDeprecatedProperties(GetProfile(), GetDefaultProfile()) 
						? LOCTEXT("DeprecatedItemsBanner", "These properties may be removed in future engine releases.") 
						: LOCTEXT("NoDeprecatedItemsBanner", "These properties may be removed in future engine releases. You are not using any at the moment.");
				})
			]
		)
		
		// ... http chunks ...
		.AddBoolean( LOCTEXT("CreateHttpChunksLabel", "Create Http Chunk Install Data"),
			{
				.GetValue = [this]()				{ return GetProfile()->IsGenerateHttpChunkData(); },
				.SetValue = [this](bool bValue)		{ GetProfile()->SetGenerateHttpChunkData(bValue); },
				.GetDefaultValue = [this]()			{ return GetDefaultProfile()->IsGenerateHttpChunkData(); },
			}
		)
		.AddDirectoryString( LOCTEXT("HttpChunkDirLabel", "Http Chunk Install Data Path"),
			{
				.GetValue = [this]()				{ return GetProfile()->GetHttpChunkDataDirectory(); },
				.SetValue = [this](FString Value)	{ GetProfile()->SetHttpChunkDataDirectory(Value); },
				.GetDefaultValue = [this]()			{ return GetDefaultProfile()->GetHttpChunkDataDirectory(); },
				.IsEnabled = [this]()				{ return GetProfile()->IsGenerateHttpChunkData(); },
			}
		)
		.AddString( LOCTEXT("HttpChunkReleaseName", "Http Chunk Install Release Name"),
			{
				.GetValue = [this]()				{ return GetProfile()->GetHttpChunkDataReleaseName(); },
				.SetValue = [this](FString Value)	{ GetProfile()->SetHttpChunkDataReleaseName(Value); },
				.GetDefaultValue = [this]()			{ return GetDefaultProfile()->GetHttpChunkDataReleaseName(); },
				.IsEnabled = [this]()				{ return GetProfile()->IsGenerateHttpChunkData(); },
			}
		)

		// ... misc items ...
		.AddBoolean( LOCTEXT("SkipEditorContentLabel", "Don't include editor content in the build"),
			{
				.GetValue = [this]()				{ return GetProfile()->GetSkipCookingEditorContent(); },
				.SetValue = [this](bool bValue)		{ GetProfile()->SetSkipCookingEditorContent(bValue); },
				.GetDefaultValue = [this]()			{ return GetDefaultProfile()->GetSkipCookingEditorContent(); },
			}
		)
		.AddWidget( LOCTEXT("CookerConfigLabel", "Cooker build configuration"), 
			{
				.IsDefault = [this]()				{ return GetProfile()->GetCookConfiguration() == GetDefaultProfile()->GetCookConfiguration(); },
				.SetToDefault = [this]()			{ return GetProfile()->SetCookConfiguration( GetDefaultProfile()->GetCookConfiguration() ); },
			},
			SNew(SCustomLaunchLexToStringCombo<EBuildConfiguration>)
			.OnSelectionChanged_Lambda( [this](EBuildConfiguration Value) { GetProfile()->SetCookConfiguration(Value); } )
			.SelectedItem_Lambda( [this]() { return GetProfile()->GetCookConfiguration(); } )
			.Items(TArray<EBuildConfiguration>{ EBuildConfiguration::Debug, EBuildConfiguration::DebugGame, EBuildConfiguration::Development, EBuildConfiguration::Test, EBuildConfiguration::Shipping })
		)
		.AddDirectoryString( LOCTEXT("PackageDirLabel", "Staging Directory Override"),
			{
				.GetValue = [this]()				{ return GetProfile()->GetPackageDirectory(); },
				.SetValue = [this](FString Value)	{ GetProfile()->SetPackageDirectory(Value); },
				.GetDefaultValue = [this]()			{ return GetDefaultProfile()->GetPackageDirectory(); },
			}
		)
		.AddBoolean( LOCTEXT("IoStoreLabel", "Use container files for optimized loading (I/O Store)"),
			{
				.GetValue = [this]()				{ return GetProfile()->IsUsingIoStore(); },
				.SetValue = [this](bool bValue)		{ GetProfile()->SetUseIoStore(bValue); },
				.GetDefaultValue = [this]()			{ return GetDefaultProfile()->IsUsingIoStore(); },
			}
		)
		.AddFileString( LOCTEXT("IoStoreRefContainerLabel", "Optional I/O Store Reference Chunk Database"),
			{
				.GetValue = [this]()				{ return GetProfile()->GetReferenceContainerGlobalFileName(); },
				.SetValue = [this](FString Value)	{ GetProfile()->SetReferenceContainerGlobalFileName(Value); },
				.GetDefaultValue = [this]()			{ return GetDefaultProfile()->GetReferenceContainerGlobalFileName(); },
				.IsEnabled = [this]()				{ return GetProfile()->IsUsingIoStore(); },
			},
			TEXT("global.utoc files|global.utoc")
		)
		.AddFileString( LOCTEXT("IoStoreRefCryptoKeys", "Optional I/O Store Reference Chunk Crypto Key"),
			{
				.GetValue = [this]()				{ return GetProfile()->GetReferenceContainerCryptoKeysFileName(); },
				.SetValue = [this](FString Value)	{ GetProfile()->SetReferenceContainerCryptoKeysFileName(Value); },
				.GetDefaultValue = [this]()			{ return GetDefaultProfile()->GetReferenceContainerCryptoKeysFileName(); },
				.IsEnabled = [this]()				{ return GetProfile()->IsUsingIoStore(); },
			},
			TEXT("crypto.json files|crypto.json")
		)
	;
}

bool FDeprecatedPropertiesLaunchExtensionInstance::CanBeRemoved() const
{
	// cannot remove the extension while there are deprecated properties set
	return !Owner->HasDeprecatedProperties(GetProfile(), GetDefaultProfile());
}

void FDeprecatedPropertiesLaunchExtension::MakeCustomExtensionSubmenu(FMenuBuilder& MenuBuilder, ILauncherProfileRef InProfile, TSharedRef<ProjectLauncher::FModel> InModel)
{
	// putting this here for now because it isn't serialized with the profile. @todo: should have a better home!
	MenuBuilder.AddMenuEntry(
		LOCTEXT("BuildUATLabel", "Build UAT"),
		LOCTEXT("BuildUATToolTip", "Build UAT before launching"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda( [this,InProfile]() { InProfile->SetBuildUAT(!InProfile->IsBuildingUAT()); } ),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda( [this,InProfile]() { return InProfile->IsBuildingUAT(); } )
		),
		NAME_None,
		EUserInterfaceActionType::Check
	);
}

void FDeprecatedPropertiesLaunchExtension::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
{
	MenuEntry = FExtensionsMenuEntry::Deprecated;	
}



TSharedPtr<ProjectLauncher::FLaunchExtensionInstance> FDeprecatedPropertiesLaunchExtension::CreateInstanceForProfile( ProjectLauncher::FLaunchExtensionInstance::FArgs& InArgs )
{
	return MakeShared<FDeprecatedPropertiesLaunchExtensionInstance>(InArgs);
}

const TCHAR* FDeprecatedPropertiesLaunchExtension::GetInternalName() const
{
	return TEXT("DeprecatedProperties");
}

FText FDeprecatedPropertiesLaunchExtension::GetDisplayName() const
{
	return LOCTEXT("ExtensionName", "Deprecated Properties");
}


bool FDeprecatedPropertiesLaunchExtension::IsCreatedByDefault( ILauncherProfileRef InProfile, TSharedRef<ProjectLauncher::FModel> InModel ) const
{
	ILauncherProfileRef DefaultProfile = InModel->GetDefaultCustomLaunchProfile();
	return HasDeprecatedProperties(InProfile, DefaultProfile);
}

bool FDeprecatedPropertiesLaunchExtension::HasDeprecatedProperties(ILauncherProfileRef InProfile, ILauncherProfileRef InDefaultProfile) const
{
	return	InProfile->GetSkipCookingEditorContent()				!=	InDefaultProfile->GetSkipCookingEditorContent() ||
			InProfile->GetCookConfiguration()						!=	InDefaultProfile->GetCookConfiguration() ||
			InProfile->GetPackageDirectory()						!=	InDefaultProfile->GetPackageDirectory() ||
			InProfile->IsUsingIoStore()								!=	InDefaultProfile->IsUsingIoStore() ||
			InProfile->GetReferenceContainerGlobalFileName()		!=	InDefaultProfile->GetReferenceContainerGlobalFileName() ||
			InProfile->GetReferenceContainerCryptoKeysFileName()	!=	InDefaultProfile->GetReferenceContainerCryptoKeysFileName()
		;

}



#undef LOCTEXT_NAMESPACE
