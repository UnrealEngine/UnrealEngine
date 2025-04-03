// Copyright Epic Games, Inc. All Rights Reserved.

#include "Marshalling/BasicProfileMarshaller.h"
#include "Model/CustomLaunchUIModel.h"
#include "Widgets/Shared/SCustomLaunchProjectCombo.h"
#include "Widgets/Shared/SCustomLaunchBuildTargetCombo.h"
#include "Widgets/Shared/SCustomLaunchContentSchemeCombo.h"
#include "Widgets/Shared/SCustomLaunchCombo.h"
#include "Widgets/Shared/SCustomLaunchDeviceListView.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "SlateOptMacros.h"


#define LOCTEXT_NAMESPACE "CustomProfileMarshaller"

class FBasicProfileMarshaller : public ILaunchProfileMarshaller, public TSharedFromThis<FBasicProfileMarshaller>
{
public:
	FBasicProfileMarshaller( const ILauncherProfileRef& Profile, const TSharedRef<CustomLaunchUI::FModel>& InModel );
	virtual ~FBasicProfileMarshaller() = default;

	virtual void Construct() override;

	virtual FString GetName() const override
	{
		return TEXT("BasicProfile");
	}

	virtual FLaunchProfileTreeDataRef GetProfileTree() override
	{
		return TreeData;
	}

protected:

	FString GetProjectPath() const;
	void SetProjectName(FString ProjectPath);
	bool HasProject() const;

	void SetBuildTarget(FString BuildTarget);
	FString GetBuildTarget() const;

	void SetBuildConfiguration(EBuildConfiguration BuildConfiguration);
	EBuildConfiguration GetBuildConfiguration() const;

	void SetContentScheme(CustomLaunchUI::EContentScheme ContentScheme);
	bool IsContentSchemeAvailable(CustomLaunchUI::EContentScheme, FText& OutReason ) const;

	FText GetCommandLine() const;
	void SetCommandLine( const FText& NewText, ETextCommit::Type InTextCommit );

	void SetDeployDeviceIDs(TArray<FString> DeployDeviceIDs);
	TArray<FString> GetDeployDeviceIDs() const;

protected:
	virtual void OnPropertyChanged() override;

	FLaunchProfileTreeDataRef TreeData;
	const ILauncherProfileRef Profile;
	const ILauncherProfileRef DefaultProfile;
	const TSharedRef<CustomLaunchUI::FModel> Model;
	CustomLaunchUI::EContentScheme ContentScheme;
};



FBasicProfileMarshaller::FBasicProfileMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<CustomLaunchUI::FModel>& InModel )
	: TreeData( MakeShared<FLaunchProfileTreeData>(InProfile, InModel, this) )
	, Profile(InProfile)
	, DefaultProfile(InModel->GetDefaultBasicLaunchProfile())
	, Model(InModel)
{
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void FBasicProfileMarshaller::Construct()
{
	TreeData->AddHeading( LOCTEXT("GeneralSettingsHeading", "General Settings") )

		.AddWidget( LOCTEXT("ProjectLabel", "Project"), 
			SNew(SCustomLaunchProjectCombo)
			.OnSelectionChanged(this, &FBasicProfileMarshaller::SetProjectName)
			.SelectedProject(this, &FBasicProfileMarshaller::GetProjectPath)
			.HasProject(this, &FBasicProfileMarshaller::HasProject)
			.CurrentProjectOption(SCustomLaunchProjectCombo::ECurrentProjectOption::Empty)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
		)

		.AddWidget( LOCTEXT("TargetLabel", "Target"), 
			{
				.IsDefault = [this]()		{ return !Profile->HasBuildTargetSpecified() || Profile->GetBuildTarget().IsEmpty(); },
				.SetToDefault = [this]()	{ SetBuildTarget(FString()); },
			},
			SNew(SCustomLaunchBuildTargetCombo)
			.OnSelectionChanged(this, &FBasicProfileMarshaller::SetBuildTarget)
			.SelectedBuildTarget(this, &FBasicProfileMarshaller::GetBuildTarget)
			.SelectedProject(this, &FBasicProfileMarshaller::GetProjectPath)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
		)

		.AddWidget( LOCTEXT("ConfigurationLabel", "Configuration"), 
			SNew(SCustomLaunchLexToStringCombo<EBuildConfiguration>)
			.OnSelectionChanged(this, &FBasicProfileMarshaller::SetBuildConfiguration)
			.SelectedItem(this, &FBasicProfileMarshaller::GetBuildConfiguration)
			.Items( TArray<EBuildConfiguration>({ EBuildConfiguration::Debug, EBuildConfiguration::Development, EBuildConfiguration::Test, EBuildConfiguration::Shipping }) )
		)

		.AddWidget( LOCTEXT("ContentSchemeLabel", "Content Scheme"), 
			SNew(SCustomLaunchContentSchemeCombo)
			.OnSelectionChanged(this, &FBasicProfileMarshaller::SetContentScheme)
			.SelectedContentScheme_Lambda( [this]() { return ContentScheme; } )
			.IsContentSchemeAvailable(this, &FBasicProfileMarshaller::IsContentSchemeAvailable)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
		)

		.AddWidget( LOCTEXT("CommandLineLabel", "Command Line"), 
			{
				.IsDefault = [this]()		{ return GetCommandLine().IsEmpty(); },
				.SetToDefault = [this]()	{ SetCommandLine(FText(), ETextCommit::Default); },
			},
			SNew(SMultiLineEditableTextBox)
			.AllowMultiLine(false)
			.AutoWrapText(true)
			.Text(this, &FBasicProfileMarshaller::GetCommandLine)
			.OnTextCommitted(this, &FBasicProfileMarshaller::SetCommandLine)
		)

		.AddWidget( LOCTEXT("TargetDeviceLabel", "Target Device"), 
			SNew(SCustomLaunchDeviceListView)
			.OnSelectionChanged(this, &FBasicProfileMarshaller::SetDeployDeviceIDs)
			.SelectedDevices(this, &FBasicProfileMarshaller::GetDeployDeviceIDs)
			.AllPlatforms(true)
			.SingleSelect(true)
		)
	;

	ContentScheme = Model->DetermineProfileContentScheme(Profile);
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

FString FBasicProfileMarshaller::GetProjectPath() const
{
	if (Profile->HasProjectSpecified())
	{
		return Profile->GetProjectPath();
	}
	else
	{
		return Model->GetProfileManager()->GetProjectPath();
	}
}

void FBasicProfileMarshaller::SetProjectName(FString ProjectPath)
{
	Profile->SetProjectPath(ProjectPath);
	Profile->SetProjectSpecified(!ProjectPath.IsEmpty());

	OnPropertyChanged();
}

bool FBasicProfileMarshaller::HasProject() const
{
	return Profile->HasProjectSpecified();
}

FString FBasicProfileMarshaller::GetBuildTarget() const
{
	if (Profile->HasBuildTargetSpecified())
	{
		return Profile->GetBuildTarget();
	}
	else
	{
		return Model->GetProfileManager()->GetBuildTarget();
	}
}

void FBasicProfileMarshaller::SetBuildTarget(FString BuildTarget)
{
	Profile->SetBuildTarget(BuildTarget);
	Profile->SetBuildTargetSpecified(!BuildTarget.IsEmpty());

	Model->UpdatedCookedPlatformsFromDeployDeviceProxy(Profile);

	OnPropertyChanged();
}

void FBasicProfileMarshaller::SetBuildConfiguration(EBuildConfiguration BuildConfiguration)
{
	Profile->SetBuildConfiguration(BuildConfiguration);
	OnPropertyChanged();
}

EBuildConfiguration FBasicProfileMarshaller::GetBuildConfiguration() const
{
	return Profile->GetBuildConfiguration();
}

void FBasicProfileMarshaller::SetContentScheme(CustomLaunchUI::EContentScheme InContentScheme)
{
	Model->SetProfileContentScheme(InContentScheme, Profile);
	OnPropertyChanged();

	// refresh the cached content scheme in case the option that was selected is not available
	ContentScheme = Model->DetermineProfileContentScheme(Profile);
}

bool FBasicProfileMarshaller::IsContentSchemeAvailable(CustomLaunchUI::EContentScheme InContentScheme, FText& OutReason) const
{
	CustomLaunchUI::FProjectSettings ProjectSettings = Model->GetProjectSettings(Profile);

	// loose files can't be selected if the project is using zen store because there's no way to opt-out of Zen Store from the UAT command line.
	if (InContentScheme == CustomLaunchUI::EContentScheme::LooseFiles && ProjectSettings.bUseZenStore)
	{
		OutReason = LOCTEXT("NoLooseFilesReason", "Loose Files cannot be used when Zen Store is enabled in Project Settings");
		return false;
	}

	// cannot launch via Zen if we're targeting a remote device and Zen isn't accepting external connections
	if (InContentScheme == CustomLaunchUI::EContentScheme::ZenStreaming && !ProjectSettings.bAllowRemoteNetworkService && !Model->IsHostPlatform(Profile))
	{
		OutReason = LOCTEXT("NoZenReason", "Zen Streaming to a remote device requires AllowRemoteNetworkService");
		return false;
	}

	// basic launch is aimed at launching the current content, not an external build
	if (InContentScheme == CustomLaunchUI::EContentScheme::ZenPakStreaming)
	{
		// don't set a reason - just hide the item for Basic Launch
		return false;
	}

	return true;
}

FText FBasicProfileMarshaller::GetCommandLine() const
{
	// get unified command line from these two fields. the first is presented in "Build" for old Project Launcher, and the latter is presented in "Launch" for old Project Launcher)
	// when we save back to the profile, this will be stored just in the "Build" one for clarity (because multiple roles are not supported in old or new project launcher)
	FString CommandLine = Profile->GetAdditionalCommandLineParameters().TrimStartAndEnd() + TEXT(" ") + Profile->GetDefaultLaunchRole()->GetUATCommandLine().TrimStartAndEnd();
	CommandLine.TrimStartAndEndInline();

	return FText::FromString(CommandLine);
}

void FBasicProfileMarshaller::SetCommandLine( const FText& NewText, ETextCommit::Type InTextCommit )
{
	FString CommandLine = NewText.ToString();
	Profile->SetAdditionalCommandLineParameters(CommandLine);
	Profile->GetDefaultLaunchRole()->SetCommandLine(TEXT(""));

	OnPropertyChanged();
}

void FBasicProfileMarshaller::SetDeployDeviceIDs(TArray<FString> DeployDeviceIDs)
{
	if (Profile->GetDeployedDeviceGroup() == nullptr)
	{
		Profile->SetDeployedDeviceGroup(Model->GetProfileManager()->AddNewDeviceGroup());
	}

	Profile->GetDeployedDeviceGroup()->RemoveAllDevices();
	for (const FString& DeployDeviceID : DeployDeviceIDs)
	{
		Profile->GetDeployedDeviceGroup()->AddDevice(DeployDeviceID);
	}
	Model->UpdatedCookedPlatformsFromDeployDeviceProxy(Profile);

	OnPropertyChanged();
}

TArray<FString> FBasicProfileMarshaller::GetDeployDeviceIDs() const
{
	return Profile->GetDeployedDeviceGroup()->GetDeviceIDs();
}


void FBasicProfileMarshaller::OnPropertyChanged()
{
	// do not save basic profiles - they're transient
}



TSharedPtr<ILaunchProfileMarshaller> FBasicProfileMarshallerFactory::TryCreateMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<CustomLaunchUI::FModel>& InModel )
{
	if (InModel->IsBasicLaunchProfile(InProfile))
	{
		return MakeShared<FBasicProfileMarshaller>(InProfile, InModel);
	}

	return nullptr;
}



#undef LOCTEXT_NAMESPACE
