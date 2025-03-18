// Copyright Epic Games, Inc. All Rights Reserved.

#include "LauncherProfileSettingsDetails.h"

#include "DetailWidgetRow.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Shared/SCustomLaunchPlatformCombo.h"
#include "Widgets/Shared/SCustomLaunchMapListView.h"
#include "Widgets/Shared/SCustomLaunchDeviceListView.h"
#include "Widgets/Shared/SCustomLaunchProjectCombo.h"
#include "Widgets/Shared/SCustomLaunchBuildTargetCombo.h"
#include "Widgets/Shared/SCustomLaunchContentSchemeCombo.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"
#include "SResizeBox.h"

#include "SlateOptMacros.h"
#include "Misc/Paths.h"
#include "Misc/NotifyHook.h"
#include "Interfaces/IMainFrameModule.h"
#include "ILauncherServicesModule.h"
#include "DesktopPlatformModule.h"
#include "GameProjectHelper.h"
#include "PlatformInfo.h"
#include "Model/CustomLaunchUIModel.h"

#define LOCTEXT_NAMESPACE "LauncherProfileSettingsDetails"



void FLauncherBasicLaunchProfileSettingsDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	FBaseLauncherProfileDetails::CustomizeDetails(DetailBuilder);

	// customize project selector
	TSharedRef<IPropertyHandle> ProjectsPropertyHandle = DetailBuilder.GetProperty(TEXT("ProjectPath"));
	DetailBuilder.EditDefaultProperty(ProjectsPropertyHandle)->CustomWidget()
	.OverrideResetToDefault(FResetToDefaultOverride::Hide())
	.NameContent()	
	[
		ProjectsPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SCustomLaunchProjectCombo)
		.OnSelectionChanged(this, &FLauncherBasicLaunchProfileSettingsDetails::SetProjectName)
		.SelectedProject(this, &FLauncherBasicLaunchProfileSettingsDetails::GetProjectPath)
		.HasProject(this, &FLauncherBasicLaunchProfileSettingsDetails::HasProject)
		.CurrentProjectOption(SCustomLaunchProjectCombo::ECurrentProjectOption::Empty)
		.Font(IDetailLayoutBuilder::GetDetailFont())
	];
	
	// customize the build target combo
	TSharedRef<IPropertyHandle> TargetPropertyHandle = DetailBuilder.GetProperty(TEXT("Target"));
	DetailBuilder.EditDefaultProperty(TargetPropertyHandle)->CustomWidget()
	.OverrideResetToDefault(FResetToDefaultOverride::Hide())
	.NameContent()	
	[
		TargetPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SCustomLaunchBuildTargetCombo)
		.OnSelectionChanged(this, &FLauncherBasicLaunchProfileSettingsDetails::SetBuildTarget)
		.SelectedBuildTarget(this, &FLauncherBasicLaunchProfileSettingsDetails::GetBuildTarget)
		.SelectedProject(this, &FLauncherBasicLaunchProfileSettingsDetails::GetProjectPath)
		.Font(IDetailLayoutBuilder::GetDetailFont())
	];

	// customize the configuration combo
	TSharedPtr<IPropertyHandle> ConfigurationPropertyHandle = DetailBuilder.GetProperty(TEXT("Configuration"));
	DetailBuilder.EditDefaultProperty(ConfigurationPropertyHandle)->CustomWidget()
	.NameContent()
	[
		ConfigurationPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		ConfigurationPropertyHandle->CreatePropertyValueWidget()
	];

	// customize the content scheme combo
	TSharedRef<IPropertyHandle> ContentSchemePropertyHandle = DetailBuilder.GetProperty(TEXT("ContentScheme"));
	DetailBuilder.EditDefaultProperty(ContentSchemePropertyHandle)->CustomWidget()
	.NameContent()
	[
		ContentSchemePropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SCustomLaunchContentSchemeCombo)
		.OnSelectionChanged(this, &FLauncherBasicLaunchProfileSettingsDetails::SetContentScheme)
		.SelectedContentScheme(this, &FLauncherBasicLaunchProfileSettingsDetails::GetContentScheme)
		.IsContentSchemeAvailable(this, &FLauncherBasicLaunchProfileSettingsDetails::IsContentSchemeAvailable)
		.Font(IDetailLayoutBuilder::GetDetailFont())
	];

	// customize the command line textbox
	TSharedRef<IPropertyHandle> CommandLinePropertyHandle = DetailBuilder.GetProperty(TEXT("CommandLine"));
	DetailBuilder.EditDefaultProperty(CommandLinePropertyHandle)->CustomWidget()
	.ShouldAutoExpand(true)
	.NameContent()	
	[
		CommandLinePropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SMultiLineEditableTextBox)
		.AllowMultiLine(false)
		.AutoWrapText(true)
		.Text(this, &FLauncherBasicLaunchProfileSettingsDetails::GetCommandLine)
		.OnTextCommitted(this, &FLauncherBasicLaunchProfileSettingsDetails::SetCommandLine)
	];

	// put the device selection list at the bottom of the properties, full width
	TSharedRef<IPropertyHandle> DeployDeviceIDPropertyHandle = DetailBuilder.GetProperty(TEXT("DeployDeviceID"));
	DetailBuilder.EditDefaultProperty(DeployDeviceIDPropertyHandle)->CustomWidget()
	.OverrideResetToDefault(FResetToDefaultOverride::Hide())
	.NameContent()
	.VAlign(VAlign_Top)
	[
		DeployDeviceIDPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SCustomLaunchDeviceListView)
		.OnSelectionChanged(this, &FLauncherBasicLaunchProfileSettingsDetails::SetDeployDeviceIDs)
		.SelectedDevices(this, &FLauncherBasicLaunchProfileSettingsDetails::GetDeployDeviceIDs)
		.AllPlatforms(true)
		.SingleSelect(true)
	];
}





ULauncherBasicLaunchProfileSettings* FLauncherBasicLaunchProfileSettingsDetails::GetProfileSettings() const
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = nullptr;

	const TArray<TWeakObjectPtr<UObject>>& SelectedObjects = PropertyUtilities->GetSelectedObjects();
	for (const TWeakObjectPtr<UObject>& SelectedObject : SelectedObjects)
	{
		ProfileSettings = Cast<ULauncherBasicLaunchProfileSettings>(SelectedObject.Get());
		if (ProfileSettings != nullptr)
		{
			break;
		}
	}

	return ProfileSettings;
}

FString FLauncherBasicLaunchProfileSettingsDetails::GetProjectPath() const
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr && ProfileSettings->bHasProjectSpecified)
	{
		return ProfileSettings->ProjectPath;
	}
	else
	{
		return GetProfileManager()->GetProjectPath();
	}
}

void FLauncherBasicLaunchProfileSettingsDetails::SetProjectName(FString ProjectPath)
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();

	if (ProfileSettings != nullptr)
	{
		ProfileSettings->ProjectPath = ProjectPath;

		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, ProjectPath), ProfileSettings);
	}
}

bool FLauncherBasicLaunchProfileSettingsDetails::HasProject() const
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	return (ProfileSettings != nullptr && ProfileSettings->bHasProjectSpecified);
}



FString FLauncherBasicLaunchProfileSettingsDetails::GetBuildTarget() const
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr && ProfileSettings->bHasTargetSpecified)
	{
		return ProfileSettings->Target;
	}
	else
	{
		return GetProfileManager()->GetBuildTarget();
	}
}

void FLauncherBasicLaunchProfileSettingsDetails::SetBuildTarget(FString BuildTarget)
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();

	if (ProfileSettings != nullptr)
	{
		ProfileSettings->Target = BuildTarget;

		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, Target), ProfileSettings);
	}
}

CustomLaunchUI::EContentScheme FLauncherBasicLaunchProfileSettingsDetails::GetContentScheme() const
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		return (CustomLaunchUI::EContentScheme)ProfileSettings->ContentScheme;
	}

	return CustomLaunchUI::EContentScheme::PakFiles;
}

void FLauncherBasicLaunchProfileSettingsDetails::SetContentScheme(CustomLaunchUI::EContentScheme ContentScheme)
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->ContentScheme = (uint8)ContentScheme;
		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, ContentScheme), ProfileSettings);
	}

}

bool FLauncherBasicLaunchProfileSettingsDetails::IsContentSchemeAvailable(CustomLaunchUI::EContentScheme ContentScheme) const
{
	// @fixme: check the project supports the content scheme etc
	return ContentScheme != CustomLaunchUI::EContentScheme::ZenPakStreaming;
}




FText FLauncherBasicLaunchProfileSettingsDetails::GetCommandLine() const
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		return FText::FromString(ProfileSettings->CommandLine);
	}

	return FText::GetEmpty();
}

void FLauncherBasicLaunchProfileSettingsDetails::SetCommandLine( const FText& NewText, ETextCommit::Type InTextCommit )
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->CommandLine = NewText.ToString();
		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, CommandLine), ProfileSettings);

		PropertyUtilities->RequestForceRefresh();
	}
}


void FLauncherBasicLaunchProfileSettingsDetails::SetDeployDeviceIDs(TArray<FString> DeployDeviceIDs)
{
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		if (DeployDeviceIDs.Num() > 0)
		{
			ProfileSettings->DeployDeviceID = DeployDeviceIDs[0];
		}
		else
		{
			ProfileSettings->DeployDeviceID = FString();
		}

		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, DeployDeviceID), ProfileSettings);
	}
}

TArray<FString> FLauncherBasicLaunchProfileSettingsDetails::GetDeployDeviceIDs() const
{
	TArray<FString> Result;
	
	ULauncherBasicLaunchProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr && !ProfileSettings->DeployDeviceID.IsEmpty())
	{
		Result.Add(ProfileSettings->DeployDeviceID);
	}

	return MoveTemp(Result);
}









void FLauncherCustomProfileSettingsDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	FBaseLauncherProfileDetails::CustomizeDetails(DetailBuilder);

	// customize platform selector
	TSharedRef<IPropertyHandle> PlatformPropertyHandle = DetailBuilder.GetProperty(TEXT("Platforms"));
	DetailBuilder.EditDefaultProperty(PlatformPropertyHandle)->ShowPropertyButtons(false)
	.OverrideResetToDefault(FResetToDefaultOverride::Hide())
	.CustomWidget()
	.NameContent()
	[
		PlatformPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()	
	.HAlign(HAlign_Fill)
	[
		SNew(SCustomLaunchPlatformCombo)
		.SelectedPlatforms(this, &FLauncherCustomProfileSettingsDetails::GetSelectedPlatforms)
		.OnSelectionChanged(this, &FLauncherCustomProfileSettingsDetails::SetSelectedPlatforms)
		.BasicPlatformsOnly(CustomLaunchUI::bUseFriendlyBuildTargetSelection)
		.Font(IDetailLayoutBuilder::GetDetailFont())
	];


	// customize project selector
	TSharedRef<IPropertyHandle> ProjectsPropertyHandle = DetailBuilder.GetProperty(TEXT("ProjectPath"));
	DetailBuilder.EditDefaultProperty(ProjectsPropertyHandle)->CustomWidget()
	.OverrideResetToDefault(FResetToDefaultOverride::Hide())
	.NameContent()	
	[
		ProjectsPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SCustomLaunchProjectCombo)
		.OnSelectionChanged(this, &FLauncherCustomProfileSettingsDetails::SetProjectName)
		.SelectedProject(this, &FLauncherCustomProfileSettingsDetails::GetProjectPath)
		.HasProject(this, &FLauncherCustomProfileSettingsDetails::HasProject)
		.ShowAnyProjectOption(true)
		.CurrentProjectOption(SCustomLaunchProjectCombo::ECurrentProjectOption::ActualProject)
		.Font(IDetailLayoutBuilder::GetDetailFont())
	];
	
	// customize the build target combo
	TSharedRef<IPropertyHandle> TargetPropertyHandle = DetailBuilder.GetProperty(TEXT("Target"));
	DetailBuilder.EditDefaultProperty(TargetPropertyHandle)->CustomWidget()
	.OverrideResetToDefault(FResetToDefaultOverride::Hide())
	.NameContent()	
	[
		TargetPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SCustomLaunchBuildTargetCombo)
		.OnSelectionChanged(this, &FLauncherCustomProfileSettingsDetails::SetBuildTarget)
		.SelectedBuildTarget(this, &FLauncherCustomProfileSettingsDetails::GetBuildTarget)
		.SupportedTargetTypes(this, &FLauncherCustomProfileSettingsDetails::GetSupportedBuildTargetTypes)
		.SelectedProject(this, &FLauncherCustomProfileSettingsDetails::GetProjectPath)
		.Font(IDetailLayoutBuilder::GetDetailFont())
	];

	// customize the configuration combo
	TSharedPtr<IPropertyHandle> ConfigurationPropertyHandle = DetailBuilder.GetProperty(TEXT("Configuration"));
	DetailBuilder.EditDefaultProperty(ConfigurationPropertyHandle)->CustomWidget()
	.NameContent()
	[
		ConfigurationPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		ConfigurationPropertyHandle->CreatePropertyValueWidget()
	];


	// customize the content scheme combo
	TSharedRef<IPropertyHandle> ContentSchemePropertyHandle = DetailBuilder.GetProperty(TEXT("ContentScheme"));
	DetailBuilder.EditDefaultProperty(ContentSchemePropertyHandle)->CustomWidget()
	.NameContent()
	[
		ContentSchemePropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SCustomLaunchContentSchemeCombo)
		.OnSelectionChanged(this, &FLauncherCustomProfileSettingsDetails::SetContentScheme)
		.SelectedContentScheme(this, &FLauncherCustomProfileSettingsDetails::GetContentScheme)
		.IsContentSchemeAvailable(this, &FLauncherCustomProfileSettingsDetails::IsContentSchemeAvailable)
		.Font(IDetailLayoutBuilder::GetDetailFont())
	];


	// customize the command line textbox
	TSharedRef<IPropertyHandle> CommandLinePropertyHandle = DetailBuilder.GetProperty(TEXT("CommandLine"));
	DetailBuilder.EditDefaultProperty(CommandLinePropertyHandle)->CustomWidget()
	.NameContent()	
	[
		CommandLinePropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SMultiLineEditableTextBox)
		.AllowMultiLine(false)
		.AutoWrapText(true)
		.Text(this, &FLauncherCustomProfileSettingsDetails::GetCommandLine)
		.OnTextCommitted(this, &FLauncherCustomProfileSettingsDetails::SetCommandLine)
	];




	// customize the additional cooker options textbox
	TSharedRef<IPropertyHandle> AdditionalCookerOptionsPropertyHandle = DetailBuilder.GetProperty(TEXT("AdditionalCookerOptions"));
	DetailBuilder.EditDefaultProperty(AdditionalCookerOptionsPropertyHandle)->CustomWidget()
	.NameContent()	
	[
		AdditionalCookerOptionsPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SMultiLineEditableTextBox)
		.AllowMultiLine(false)
		.AutoWrapText(true)
		.Text(this, &FLauncherCustomProfileSettingsDetails::GetAdditionalCookerOptions)
		.OnTextCommitted(this, &FLauncherCustomProfileSettingsDetails::SetAdditionalCookerOptions)
	];


	// customize map selector
	MapListView = 
		SNew(SCustomLaunchMapListView)
		.OnSelectionChanged(this, &FLauncherCustomProfileSettingsDetails::SetMapsToCook)
		.SelectedMaps(this, &FLauncherCustomProfileSettingsDetails::GetMapsToCook)
		.ProjectPath(this, &FLauncherCustomProfileSettingsDetails::GetProjectPath)
	;
	TSharedRef<IPropertyHandle> MapsToCookPropertyHandle = DetailBuilder.GetProperty(TEXT("MapsToCook"));
	DetailBuilder.EditDefaultProperty(MapsToCookPropertyHandle)->ShowPropertyButtons(false)
	.CustomWidget()
	.NameContent()
	.VAlign(VAlign_Top)
	[
		MapsToCookPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(SVerticalBox)

		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0,2)
		[
			CreateMapListViewOptionsWidget()
		]

		+SVerticalBox::Slot()
		.FillHeight(1)
		[
			SNew(SVerticalResizeBox)
			.Visibility_Lambda([this](){ return (GetMapOption() == ULauncherCustomProfileSettings::EMapOption::Selected) ? EVisibility::Visible : EVisibility::Collapsed; } )
			.HandleHeight(4)
			.ContentHeight(this, &FLauncherCustomProfileSettingsDetails::GetMapListHeight)
			.ContentHeightChanged(this, &FLauncherCustomProfileSettingsDetails::SetMapListHeight)
			.HandleColor( FAppStyle::Get().GetSlateColor("Colors.Secondary").GetSpecifiedColor() )
			[
				MapListView.ToSharedRef()
			]
		]
	];


	// customize device selector
	TSharedRef<IPropertyHandle> DeployDeviceIDsPropertyHandle = DetailBuilder.GetProperty(TEXT("DeployDeviceIDs"));
	DetailBuilder.EditDefaultProperty(DeployDeviceIDsPropertyHandle)->ShowPropertyButtons(false)
	.CustomWidget()
	.NameContent()
	.VAlign(VAlign_Top)
	[
		DeployDeviceIDsPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(SVerticalBox)

		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0,2)
		[
			CreateDeployDeviceSelectorOptionsWidget()
		]

		+SVerticalBox::Slot()
		.FillHeight(1)
		[
			SNew(SVerticalResizeBox)
			.Visibility_Lambda([this](){ return (GetDeployDeviceOption() == ULauncherCustomProfileSettings::EDeployDeviceOption::Selected) ? EVisibility::Visible : EVisibility::Collapsed; } )
			.HandleHeight(4)
			.ContentHeight(this, &FLauncherCustomProfileSettingsDetails::GetDeployDeviceListHeight)
			.ContentHeightChanged(this, &FLauncherCustomProfileSettingsDetails::SetDeployDeviceListHeight)
			.HandleColor( FAppStyle::Get().GetSlateColor("Colors.Secondary").GetSpecifiedColor() )
			[
				SAssignNew(DeployDeviceListView, SCustomLaunchDeviceListView)
				.OnDeviceRemoved( this, &FLauncherCustomProfileSettingsDetails::OnDeviceRemoved)
				.OnSelectionChanged(this, &FLauncherCustomProfileSettingsDetails::SetDeployDeviceIDs)
				.SelectedDevices(this, &FLauncherCustomProfileSettingsDetails::GetDeployDeviceIDs)
				.Platforms(this, &FLauncherCustomProfileSettingsDetails::GetSelectedPlatforms)
			]
		]
	];
				
	// customize zen pak streaming path field - hide it if the ZenPakStreaming content mode isn't selected
	// this is currently necessary because EditCondition with EditConditionHides does not seem to work with FDirectoryPath
	TSharedRef<IPropertyHandle> ZenPakStreamingPathPropertyHandle = DetailBuilder.GetProperty(TEXT("ZenPakStreamingPath"));
	DetailBuilder.EditDefaultProperty(ZenPakStreamingPathPropertyHandle)
		->Visibility( TAttribute<EVisibility>::CreateSP( this, &FLauncherCustomProfileSettingsDetails::GetZenPakStreamingPropertyVisibility ));
	;
}

ULauncherCustomProfileSettings* FLauncherCustomProfileSettingsDetails::GetProfileSettings() const
{
	ULauncherCustomProfileSettings* ProfileSettings = nullptr;

	const TArray<TWeakObjectPtr<UObject>>& SelectedObjects = PropertyUtilities->GetSelectedObjects();
	for (const TWeakObjectPtr<UObject>& SelectedObject : SelectedObjects)
	{
		ProfileSettings = Cast<ULauncherCustomProfileSettings>(SelectedObject.Get());
		if (ProfileSettings != nullptr)
		{
			break;
		}
	}

	return ProfileSettings;
}

void FLauncherCustomProfileSettingsDetails::SetSelectedPlatforms( TArray<FString> SelectedPlatforms )
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();

	if (ProfileSettings != nullptr)
	{
		if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
		{
			FTargetInfo BuildTargetInfo = CustomLaunchUI::FModel::GetBuildTargetInfo(GetBuildTarget(), GetProjectPath());

			ProfileSettings->Platforms.Reset();
			for (const FString& Platform : SelectedPlatforms)
			{
				ProfileSettings->Platforms.Add( CustomLaunchUI::FModel::GetBuildTargetPlatformName(Platform, BuildTargetInfo));
			}
		}
		else
		{
			ProfileSettings->Platforms = SelectedPlatforms;
		}
		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, Platforms), ProfileSettings);
	}

	DeployDeviceListView->OnSelectedPlatformChanged();
}

TArray<FString> FLauncherCustomProfileSettingsDetails::GetSelectedPlatforms() const
{
	TArray<FString> Platforms;

	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
		{
			for (const FString& Platform : ProfileSettings->Platforms)
			{
				Platforms.Add(CustomLaunchUI::FModel::GetVanillaPlatformName(Platform));
			}
		}
		else
		{
			Platforms = ProfileSettings->Platforms;
		}
	}

	return MoveTemp(Platforms);
}


FString FLauncherCustomProfileSettingsDetails::GetProjectPath() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr && ProfileSettings->bHasProjectSpecified)
	{
		return ProfileSettings->ProjectPath;
	}

	return FString();
}

void FLauncherCustomProfileSettingsDetails::SetProjectName(FString ProjectPath)
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();

	if (ProfileSettings != nullptr)
	{
		ProfileSettings->bHasProjectSpecified = !ProjectPath.IsEmpty();
		ProfileSettings->ProjectPath = ProjectPath;

		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, ProjectPath), ProfileSettings);
	}

	if (MapListView.IsValid())
	{
		MapListView->RefreshMapList();
	}
}

bool FLauncherCustomProfileSettingsDetails::HasProject() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	return (ProfileSettings != nullptr && ProfileSettings->bHasProjectSpecified);
}


FString FLauncherCustomProfileSettingsDetails::GetBuildTarget() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		return ProfileSettings->Target;
	}
	else
	{
		return FString();
	}
}

void FLauncherCustomProfileSettingsDetails::SetBuildTarget(FString BuildTarget)
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();

	if (ProfileSettings != nullptr)
	{
		ProfileSettings->bHasTargetSpecified = !BuildTarget.IsEmpty();
		ProfileSettings->Target = BuildTarget;

		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, Target), ProfileSettings);
	}
}

TArray<EBuildTargetType> FLauncherCustomProfileSettingsDetails::GetSupportedBuildTargetTypes() const
{
	TArray<EBuildTargetType> Result;

	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr && ProfileSettings->Platforms.Num() > 0)
	{
		const PlatformInfo::FTargetPlatformInfo* PlatformInfo = PlatformInfo::FindPlatformInfo(FName(ProfileSettings->Platforms[0]));
		if (PlatformInfo)
		{
			if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
			{
				Result.Add(PlatformInfo->VanillaInfo->PlatformType);

				for (const PlatformInfo::FTargetPlatformInfo* PlatformFlavorInfo : PlatformInfo->VanillaInfo->Flavors)
				{
					Result.AddUnique(PlatformFlavorInfo->PlatformType);
				}
			}
			else
			{
				Result.Add(PlatformInfo->PlatformType);
			}
		}
	}

	return MoveTemp(Result);
}

CustomLaunchUI::EContentScheme FLauncherCustomProfileSettingsDetails::GetContentScheme() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		return (CustomLaunchUI::EContentScheme)ProfileSettings->ContentScheme;
	}

	return CustomLaunchUI::EContentScheme::PakFiles;
}

void FLauncherCustomProfileSettingsDetails::SetContentScheme(CustomLaunchUI::EContentScheme ContentScheme)
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->ContentScheme = (uint8)ContentScheme;
		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, ContentScheme), ProfileSettings);
	}

}

bool FLauncherCustomProfileSettingsDetails::IsContentSchemeAvailable(CustomLaunchUI::EContentScheme ContentScheme) const
{
	// @fixme: check the project supports the content scheme etc
	return true;
}



FText FLauncherCustomProfileSettingsDetails::GetCommandLine() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		return FText::FromString(ProfileSettings->CommandLine);
	}

	return FText::GetEmpty();
}

void FLauncherCustomProfileSettingsDetails::SetCommandLine( const FText& NewText, ETextCommit::Type InTextCommit )
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->CommandLine = NewText.ToString();
		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, CommandLine), ProfileSettings);

		PropertyUtilities->RequestForceRefresh();
	}
}


FText FLauncherCustomProfileSettingsDetails::GetAdditionalCookerOptions() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		return FText::FromString(ProfileSettings->AdditionalCookerOptions);
	}

	return FText::GetEmpty();
}

void FLauncherCustomProfileSettingsDetails::SetAdditionalCookerOptions( const FText& NewText, ETextCommit::Type InTextCommit )
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->AdditionalCookerOptions = NewText.ToString();
		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, AdditionalCookerOptions), ProfileSettings);

		PropertyUtilities->RequestForceRefresh();
	}
}


BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SWidget> FLauncherCustomProfileSettingsDetails::CreateMapListViewOptionsWidget()
{
	return SNew(SHorizontalBox)

		+SHorizontalBox::Slot()
		.Padding(0, 0)
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SSegmentedControl<ULauncherCustomProfileSettings::EMapOption>)
			.Value( this, &FLauncherCustomProfileSettingsDetails::GetMapOption)
			.OnValueChanged(this, &FLauncherCustomProfileSettingsDetails::SetMapOption)

			+SSegmentedControl<ULauncherCustomProfileSettings::EMapOption>::Slot(ULauncherCustomProfileSettings::EMapOption::Startup)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("StartupMapsLabel", "Startup Maps"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]

			+SSegmentedControl<ULauncherCustomProfileSettings::EMapOption>::Slot(ULauncherCustomProfileSettings::EMapOption::Selected)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SelectedMapsLabel", "Selected Maps"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
		]

		// map selector controls
		+SHorizontalBox::Slot()
		.Padding(8, 0)
		.FillWidth(1)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.Visibility_Lambda([this](){ return GetMapOption() == ULauncherCustomProfileSettings::EMapOption::Selected  ? EVisibility::Visible : EVisibility::Collapsed; } )
			[
				MapListView->MakeControlsWidget()
			]
		]
	;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

void FLauncherCustomProfileSettingsDetails::SetMapsToCook(TArray<FString> MapsToCook)
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->MapsToCook = MapsToCook;
		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, MapsToCook), ProfileSettings);
	}
}

TArray<FString> FLauncherCustomProfileSettingsDetails::GetMapsToCook() const
{
	TArray<FString> MapsToCook;
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		MapsToCook = ProfileSettings->MapsToCook;
	}

	return MoveTemp(MapsToCook);
}

float FLauncherCustomProfileSettingsDetails::GetMapListHeight() const
{
	return MapListHeight;
}

void FLauncherCustomProfileSettingsDetails::SetMapListHeight( float NewHeight )
{
	static const float MinMapListHeight = 100.0f;

	MapListHeight = FMath::Max(NewHeight, MinMapListHeight);
}

ULauncherCustomProfileSettings::EMapOption FLauncherCustomProfileSettingsDetails::GetMapOption() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		return ProfileSettings->MapOption;
	}
	else
	{
		return ULauncherCustomProfileSettings::EMapOption::Startup;
	}
}

void FLauncherCustomProfileSettingsDetails::SetMapOption( ULauncherCustomProfileSettings::EMapOption NewMapOption )
{
	bool bShow = (NewMapOption == ULauncherCustomProfileSettings::EMapOption::Selected);

	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->MapOption = NewMapOption;

		if (bShow)
		{
			// restore the cooked maps again, if any
			if (ProfileSettings->CachedMapsToCook.Num() > 0 && ProfileSettings->MapsToCook.Num() == 0)
			{
				SetMapsToCook(ProfileSettings->CachedMapsToCook);
				ProfileSettings->CachedMapsToCook.Reset();
			}
		}
		else
		{
			// to set the 'cook startup maps only', its necessary to remove all the cooked maps - take a copy of the values to allow it to be restored
			ProfileSettings->CachedMapsToCook = ProfileSettings->MapsToCook;
			SetMapsToCook(TArray<FString>());
		}
	}

	MapListView->RefreshMapList();
}




BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SWidget> FLauncherCustomProfileSettingsDetails::CreateDeployDeviceSelectorOptionsWidget()
{
	return SNew(SHorizontalBox)

		+SHorizontalBox::Slot()
		.Padding(0, 0)
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SSegmentedControl<ULauncherCustomProfileSettings::EDeployDeviceOption>)
			.Value( this, &FLauncherCustomProfileSettingsDetails::GetDeployDeviceOption)
			.OnValueChanged(this, &FLauncherCustomProfileSettingsDetails::SetDeployDeviceOption)

			+SSegmentedControl<ULauncherCustomProfileSettings::EDeployDeviceOption>::Slot(ULauncherCustomProfileSettings::EDeployDeviceOption::Default)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("DefaultDeviceLabel", "Default Device"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]

			+SSegmentedControl<ULauncherCustomProfileSettings::EDeployDeviceOption>::Slot(ULauncherCustomProfileSettings::EDeployDeviceOption::Selected)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SelectedDevicesLabel", "Selected Devices"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
		]
	;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION


void FLauncherCustomProfileSettingsDetails::SetDeployDeviceIDs(TArray<FString> DeployDeviceIDs)
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->DeployDeviceIDs = DeployDeviceIDs;
		NotifyPropertyChanged(GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, DeployDeviceIDs), ProfileSettings);
	}
}

TArray<FString> FLauncherCustomProfileSettingsDetails::GetDeployDeviceIDs() const
{
	TArray<FString> DeployDeviceIDs;
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		DeployDeviceIDs = ProfileSettings->DeployDeviceIDs;
	}

	return MoveTemp(DeployDeviceIDs);
}

float FLauncherCustomProfileSettingsDetails::GetDeployDeviceListHeight() const
{
	return DeployDeviceListHeight;
}

void FLauncherCustomProfileSettingsDetails::SetDeployDeviceListHeight( float NewHeight )
{
	static const float MinDeployDeviceListHeight = 100.0f;

	DeployDeviceListHeight = FMath::Max(NewHeight, MinDeployDeviceListHeight);
}

void FLauncherCustomProfileSettingsDetails::OnDeviceRemoved(FString DeviceID)
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->CachedDeployDeviceIDs.Remove(DeviceID);
	}
}

ULauncherCustomProfileSettings::EDeployDeviceOption FLauncherCustomProfileSettingsDetails::GetDeployDeviceOption() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		return ProfileSettings->DeployDeviceOption;
	}
	else
	{
		return ULauncherCustomProfileSettings::EDeployDeviceOption::Default;
	}
}

void FLauncherCustomProfileSettingsDetails::SetDeployDeviceOption( ULauncherCustomProfileSettings::EDeployDeviceOption NewDeployDeviceOption )
{
	bool bShow = (NewDeployDeviceOption == ULauncherCustomProfileSettings::EDeployDeviceOption::Selected);

	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr)
	{
		ProfileSettings->DeployDeviceOption = NewDeployDeviceOption;

		if (bShow)
		{
			// restore the deployed device list again, if any
			if (ProfileSettings->CachedDeployDeviceIDs.Num() > 0 && ProfileSettings->DeployDeviceIDs.Num() == 0)
			{
				SetDeployDeviceIDs(ProfileSettings->DeployDeviceIDs);
				ProfileSettings->CachedDeployDeviceIDs.Reset();
			}
		}
		else
		{
			// to set the 'default' deploy option, its necessary to remove all the devices - take a copy of the values to allow it to be restored
			ProfileSettings->CachedDeployDeviceIDs = ProfileSettings->DeployDeviceIDs;
			SetDeployDeviceIDs(TArray<FString>());
		}
	}

	DeployDeviceListView->RefreshDeviceList();
}


EVisibility FLauncherCustomProfileSettingsDetails::GetZenPakStreamingPropertyVisibility() const
{
	ULauncherCustomProfileSettings* ProfileSettings = GetProfileSettings();
	if (ProfileSettings != nullptr && ProfileSettings->ContentScheme == (uint8)CustomLaunchUI::EContentScheme::ZenPakStreaming)
	{
		return EVisibility::Visible;
	}

	return EVisibility::Collapsed;
}





void FBaseLauncherProfileDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	// cache property utilities
	PropertyUtilities = DetailBuilder.GetPropertyUtilities().ToSharedPtr();
}

ILauncherProfileManagerRef FBaseLauncherProfileDetails::GetProfileManager() const
{
	ILauncherServicesModule& LauncherServicesModule = FModuleManager::LoadModuleChecked<ILauncherServicesModule>("LauncherServices");
	return LauncherServicesModule.GetProfileManager();
}

void FBaseLauncherProfileDetails::NotifyPropertyChanged(FProperty* Property, UObject* OwnerObject) const
{
	// signal to the ULauncherXXXProfileSettings handler
	TArray<const UObject*> NotifyTopLevelObjects;
	NotifyTopLevelObjects.Add(OwnerObject);

	FPropertyChangedEvent ChangeEvent(Property, EPropertyChangeType::ValueSet, MakeArrayView(NotifyTopLevelObjects));
	OwnerObject->PostEditChangeProperty(ChangeEvent);
}

void FBaseLauncherProfileDetails::NotifyPropertyChanged(FName PropertyName, UObject* OwnerObject) const
{
	FProperty* Property = FindFProperty<FProperty>( OwnerObject->GetClass(), PropertyName );
	if (Property != nullptr)
	{
		NotifyPropertyChanged(Property, OwnerObject);
	}
}




#undef LOCTEXT_NAMESPACE
