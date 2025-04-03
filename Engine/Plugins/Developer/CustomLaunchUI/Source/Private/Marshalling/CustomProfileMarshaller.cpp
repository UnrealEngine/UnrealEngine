// Copyright Epic Games, Inc. All Rights Reserved.

#include "Marshalling/CustomProfileMarshaller.h"
#include "Model/CustomLaunchUIModel.h"
#include "Widgets/Shared/SCustomLaunchProjectCombo.h"
#include "Widgets/Shared/SCustomLaunchBuildTargetCombo.h"
#include "Widgets/Shared/SCustomLaunchPlatformCombo.h"
#include "Widgets/Shared/SCustomLaunchContentSchemeCombo.h"
#include "Widgets/Shared/SCustomLaunchDeviceListView.h"
#include "Widgets/Shared/SCustomLaunchMapListView.h"
#include "Widgets/Shared/SCustomLaunchCombo.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "SResizeBox.h"
#include "SSearchableComboBox.h"
#include "SlateOptMacros.h"
#include "PlatformInfo.h"
#include "IDesktopPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/ITargetPlatform.h"
#include "GameProjectHelper.h"



#define LOCTEXT_NAMESPACE "CustomProfileMarshaller"

class FCustomProfileMarshaller : public ILaunchProfileMarshaller, public TSharedFromThis<FCustomProfileMarshaller>
{
public:
	FCustomProfileMarshaller( const ILauncherProfileRef& Profile, const TSharedRef<CustomLaunchUI::FModel>& InModel );
	virtual ~FCustomProfileMarshaller() = default;

	virtual void Construct() override;

	virtual FString GetName() const override
	{
		return TEXT("CustomProfile");
	}

	virtual FLaunchProfileTreeDataRef GetProfileTree() override
	{
		return TreeData;
	}

protected:
	TArray<FString> CachedMapsToCook;
	enum class EMapOption : uint8
	{
		Startup,
		Selected,
	};
	EMapOption MapOption = EMapOption::Startup;

	TArray<FString> CachedDeployDeviceIDs;
	enum class EDeployDeviceOption : uint8
	{
		Default,
		Selected,
	};
	EDeployDeviceOption DeployDeviceOption = EDeployDeviceOption::Default;


	FString GetProjectPath() const;
	void SetProjectName(FString ProjectPath);
	bool HasProject() const;

	FString GetBuildTarget() const;
	void SetBuildTarget(FString BuildTarget);
	TArray<EBuildTargetType> GetSupportedBuildTargetTypes() const;

	void SetBuildConfiguration(EBuildConfiguration BuildConfiguration);
	EBuildConfiguration GetBuildConfiguration() const;

	void SetContentScheme(CustomLaunchUI::EContentScheme ContentScheme);
	bool IsContentSchemeAvailable(CustomLaunchUI::EContentScheme, FText& OutReason) const;

	FString GetCommandLine() const;
	void SetCommandLine( const FString& NewCommandLine );

	void SetSelectedPlatforms( TArray<FString> SelectedPlatforms );
	TArray<FString> GetSelectedPlatforms() const;

	void SetCook( bool bCook );
	bool GetCook( ILauncherProfilePtr InProfile = nullptr ) const;

	void SetMapsToCook(TArray<FString> MapsToCook);
	TArray<FString> GetMapsToCook() const;
	EMapOption GetMapOption() const;
	void SetMapOption( EMapOption MapOption );
	float GetMapListHeight() const;
	void SetMapListHeight( float NewHeight );
	TSharedRef<SWidget> CreateMapListWidget();
	float MapListHeight = 300.0f;


	void SetDeployDeviceIDs(TArray<FString> DeployDeviceIDs);
	TArray<FString> GetDeployDeviceIDs() const;
	EDeployDeviceOption GetDeployDeviceOption() const;
	void SetDeployDeviceOption( EDeployDeviceOption DeployDeviceOption );
	float GetDeployDeviceListHeight() const;
	void SetDeployDeviceListHeight( float NewHeight );
	void OnDeviceRemoved(FString DeviceID);
	TSharedRef<SWidget> CreateDeployDeviceWidget();
	float DeployDeviceListHeight = 150.0f;

	void SetBuild( bool bBuild );
	bool GetBuild( ILauncherProfilePtr InProfile = nullptr ) const;

	void SetForceBuild( bool bForceBuild );
	bool GetForceBuild( ILauncherProfilePtr InProfile = nullptr ) const;

	void SetArchitecture( FString Architecture );
	FString GetArchitecture() const;
	FText GetArchitectureDisplayName( FString Architecture );

	void SetDeployToDevice( bool bDeployToDevice );
	bool GetDeployToDevice( ILauncherProfilePtr InProfile = nullptr ) const;

	void SetIsRunning( bool bRun );
	bool GetIsRunning( ILauncherProfilePtr InProfile = nullptr ) const;

	void OnInitialMapChanged( TSharedPtr<FString> InitialMap, ESelectInfo::Type );
	TSharedPtr<FString> GetInitialMap() const;



protected:

	virtual void OnPropertyChanged() override;
	void RefreshContentScheme();
	void CacheStartupMapList();
	void CacheArchitectures();
	TSharedRef<SWidget> OnGenerateComboWidget( TSharedPtr<FString> InComboString );


	FLaunchProfileTreeDataRef TreeData;
	const ILauncherProfileRef Profile;
	const ILauncherProfileRef DefaultProfile;
	const TSharedRef<CustomLaunchUI::FModel> Model;

	CustomLaunchUI::EContentScheme ContentScheme;
	bool bShouldCook;
	TArray<TSharedPtr<FString>> CachedStartupMaps;
	TSharedPtr<SSearchableComboBox> InitalMapCombo;
	TSharedPtr<SCustomLaunchMapListView> MapListView;
	TSharedPtr<SCustomLaunchDeviceListView> DeployDeviceListView;
	TArray<FString> CachedArchitectures;
	EBuildTargetType CachedBuildTargetType = EBuildTargetType::Game;
};


FCustomProfileMarshaller::FCustomProfileMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<CustomLaunchUI::FModel>& InModel )
	: TreeData( MakeShared<FLaunchProfileTreeData>(InProfile, InModel, this) )
	, Profile(InProfile)
	, DefaultProfile(InModel->GetDefaultCustomLaunchProfile())
	, Model(InModel)
{
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void FCustomProfileMarshaller::Construct()
{
	auto ForPak = [this]()
	{
		return (ContentScheme == CustomLaunchUI::EContentScheme::PakFiles || ContentScheme == CustomLaunchUI::EContentScheme::DevelopmentPackage);
	};

	auto ForZenWS = [this]()
	{
		return (ContentScheme == CustomLaunchUI::EContentScheme::ZenPakStreaming);
	};

	auto ForCooked = [this]()
	{
		return (ContentScheme != CustomLaunchUI::EContentScheme::ZenPakStreaming && ContentScheme != CustomLaunchUI::EContentScheme::CookOnTheFly);
	};

	auto ForEnabledCooked = [this]()
	{
		return (bShouldCook && ContentScheme != CustomLaunchUI::EContentScheme::ZenPakStreaming && ContentScheme != CustomLaunchUI::EContentScheme::CookOnTheFly);
	};

	auto ForCode = [this]()
	{
		return GetBuild();
	};

	auto ForDeployment = [this]()
	{
		return GetDeployToDevice();
	};

	auto ForRun = [this]()
	{
		return GetIsRunning();
	};

	auto EmptyString = []()
	{
		return FString();
	};



	TreeData->AddHeading( LOCTEXT("GeneralSettingsHeading", "General Settings") )

		.AddWidget( LOCTEXT("ProjectLabel", "Project"), 
			SNew(SCustomLaunchProjectCombo)
			.OnSelectionChanged(this, &FCustomProfileMarshaller::SetProjectName)
			.SelectedProject(this, &FCustomProfileMarshaller::GetProjectPath)
			.HasProject(this, &FCustomProfileMarshaller::HasProject)
			.ShowAnyProjectOption(true)
			.CurrentProjectOption(SCustomLaunchProjectCombo::ECurrentProjectOption::ActualProject)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
		)

		.AddWidget( LOCTEXT("TargetLabel", "Target"), 
			{
				.IsDefault = [this]()		{ return !Profile->HasBuildTargetSpecified() || Profile->GetBuildTarget().IsEmpty(); },
				.SetToDefault = [this]()	{ SetBuildTarget(FString()); },
				.IsEnabled = [this]()		{ return Profile->HasProjectSpecified(); },
			},
			SNew(SCustomLaunchBuildTargetCombo)
			.OnSelectionChanged(this, &FCustomProfileMarshaller::SetBuildTarget)
			.SelectedBuildTarget(this, &FCustomProfileMarshaller::GetBuildTarget)
			.SupportedTargetTypes(this, &FCustomProfileMarshaller::GetSupportedBuildTargetTypes)
			.SelectedProject(this, &FCustomProfileMarshaller::GetProjectPath)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
		)

		.AddWidget( LOCTEXT("PlatformLabel", "Platform"), 
			SNew(SCustomLaunchPlatformCombo)
			.SelectedPlatforms(this, &FCustomProfileMarshaller::GetSelectedPlatforms)
			.OnSelectionChanged(this, &FCustomProfileMarshaller::SetSelectedPlatforms)
			.BasicPlatformsOnly(CustomLaunchUI::bUseFriendlyBuildTargetSelection)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
		)

		.AddWidget( LOCTEXT("ConfigurationLabel", "Configuration"), 
			SNew(SCustomLaunchLexToStringCombo<EBuildConfiguration>)
			.OnSelectionChanged(this, &FCustomProfileMarshaller::SetBuildConfiguration)
			.SelectedItem(this, &FCustomProfileMarshaller::GetBuildConfiguration)
			.Items( TArray<EBuildConfiguration>({ EBuildConfiguration::Debug, EBuildConfiguration::Development, EBuildConfiguration::Test, EBuildConfiguration::Shipping }) )
		)

		.AddWidget( LOCTEXT("ContentSchemeLabel", "Content Scheme"), 
			SNew(SCustomLaunchContentSchemeCombo)
			.OnSelectionChanged(this, &FCustomProfileMarshaller::SetContentScheme)
			.SelectedContentScheme_Lambda( [this]() { return ContentScheme; } )
			.IsContentSchemeAvailable(this, &FCustomProfileMarshaller::IsContentSchemeAvailable)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
		)
	;


	TreeData->AddHeading( LOCTEXT("ContentSchemeHeading", "Content Scheme") )

		.AddBoolean( LOCTEXT("CompressPakFilesLabel", "Compress Pak Files"),
			{
				.GetValue = [this]()			{ return Profile->IsCompressed(); },
				.SetValue = [this](bool bValue)	{ Profile->SetCompressed(bValue); },
				.GetDefaultValue = [this]()		{ return DefaultProfile->IsCompressed(); },
				.IsVisible = ForPak,
			}
		)

		.AddBoolean( LOCTEXT("UseIoStoreLabel", "Use Io Store"),
			{
				.GetValue = [this]()			{ return Profile->IsUsingIoStore(); },
				.SetValue = [this](bool bValue)	{ Profile->SetUseIoStore(bValue); },
				.GetDefaultValue = [this]()		{ return DefaultProfile->IsUsingIoStore(); },
				.IsVisible = ForPak,
			}
		)

		.AddBoolean( LOCTEXT("GenerateChunksLabel", "Generate Chunks"),
			{
				.GetValue = [this]()			{ return Profile->IsGeneratingChunks(); },
				.SetValue = [this](bool bValue)	{ Profile->SetGenerateChunks(bValue); },
				.GetDefaultValue = [this]()		{ return DefaultProfile->IsGeneratingChunks(); },
				.IsVisible = ForPak,
			}
		)

		.AddBoolean( LOCTEXT("ImportZenSnapshotLabel", "Import Best Match Zen Snapshot"),
			{
				.GetValue = [this]()			{ return Profile->IsImportingZenSnapshot(); },
				.SetValue = [this](bool bValue)	{ Profile->SetImportingZenSnapshot(bValue); },
				.GetDefaultValue = [this]()		{ return DefaultProfile->IsImportingZenSnapshot(); },
				.IsVisible = ForCooked,
			}
		)

		.AddDirectoryString( LOCTEXT("ZenPakStreamingPathLabel", "Zen Pak Streaming Path"),
			{
				.GetValue = [this]()				{ return Profile->GetZenPakStreamingPath(); },
				.SetValue = [this](FString Value)	{ Profile->SetZenPakStreamingPath(Value); },
				.GetDefaultValue = EmptyString,
				.IsVisible = ForZenWS,
			}
		)

		.AddBoolean( LOCTEXT("IncrementalCookLabel", "Incremental Cook"),
			{
				.GetValue = [this]()			{ return Profile->IsCookingIncrementally() || Profile->IsImportingZenSnapshot(); }, // show it as ticked when snapshot import is enabled for now to indicate that it will be doing something incremental. eventually this is likely to become a separate field
				.SetValue = [this](bool bValue)	{ Profile->SetIncrementalCooking(bValue); },
				.GetDefaultValue = [this]()		{ return DefaultProfile->IsCookingIncrementally(); },
				.IsVisible = ForCooked,
				.IsEnabled = [this]()			{ return !Profile->IsImportingZenSnapshot(); }, // zen snapshot import & incremental cooking can't be used together. '-iterativecook' is the 'old' system, and zen import will enable the new '-cookincremental' & the two flags don't play nicely together
			}
		)
	;


	TreeData->AddHeading( LOCTEXT("CookingHeading", "Maps And Cooking") )

		.AddBoolean( LOCTEXT("CookLabel", "Cook Content"),
			{
				.GetValue = [this]()			{ return GetCook(); },
				.SetValue = [this](bool bValue)	{ SetCook(bValue); },
				.GetDefaultValue = [this]()		{ return GetCook(DefaultProfile); },
				.IsVisible = ForCooked
			}
		)

		.AddWidget( LOCTEXT("MapsToCookLabel", "Maps To Cook"), 
			{
				.IsVisible = ForEnabledCooked,
			},
			CreateMapListWidget()
		)

		.AddString( LOCTEXT("AdditionalCookerOptionsLabel", "Additional Cooker Options"), 
			{
				.GetValue = [this]()				{ return Profile->GetCookOptions(); },
				.SetValue = [this](FString Value)	{ Profile->SetCookOptions( Value ); },
				.GetDefaultValue = EmptyString,
				.IsVisible = ForEnabledCooked,
			}
		)
	;


	TreeData->AddHeading( LOCTEXT("BuildHeading", "Build") )

		.AddBoolean( LOCTEXT("BuildLabel", "Build the game"),
			{
				.GetValue = [this]()			{ return GetBuild(); },
				.SetValue = [this](bool bValue)	{ SetBuild(bValue); },
				.GetDefaultValue = [this]()		{ return GetBuild(DefaultProfile); },
			}
		)

		.AddBoolean( LOCTEXT("ForceBuildLabel", "Build even if a pre-built target exists"),
			{
				.GetValue = [this]()			{ return GetForceBuild(); },
				.SetValue = [this](bool bValue)	{ SetForceBuild(bValue); },
				.GetDefaultValue = [this]()		{ return GetForceBuild(DefaultProfile); },
				.IsEnabled = ForCode,
			}
		)

		// hiding this option for now - no good reason to buid UAT it for the majority of normal use cases
		//.AddBoolean( LOCTEXT("BuildUATLabel", "Build UAT"),
		//	{
		//		.GetValue = [this]()			{ return Profile->IsBuildingUAT(); },
		//		.SetValue = [this](bool bValue)	{ Profile->SetBuildUAT(bValue); },
		//		.GetDefaultValue = [this]()		{ return DefaultProfile->IsBuildingUAT(); },
		//		.IsEnabled = ForCode,
		//	}
		//)

		.AddWidget( LOCTEXT("ArchitectureLabel", "Architecture"),
			{
				.IsDefault = [this]()		{ return GetArchitecture().IsEmpty(); },
				.SetToDefault = [this]()	{ SetArchitecture(FString()); },
				.IsVisible = [this]()       { return CachedArchitectures.Num() > 0; }
			},
			SNew(SCustomLaunchStringCombo)
			.OnSelectionChanged( this, &FCustomProfileMarshaller::SetArchitecture )
			.SelectedItem( this, &FCustomProfileMarshaller::GetArchitecture)
			.GetDisplayName( this, &FCustomProfileMarshaller::GetArchitectureDisplayName )
			.Items_Lambda( [this]() { return CachedArchitectures;} )
		)
	;



	TreeData->AddHeading( LOCTEXT("DirectoryHeading", "Directory") )

		// unlikely to want to change this in most use cases
		//.AddDirectoryString( LOCTEXT("CustomStagingPathLabel", "Custom Stage Directory"),
		//	{
		//		.GetValue = [this]()				{ return Profile->GetPackageDirectory(); },
		//		.SetValue = [this](FString Value)	{ Profile->SetPackageDirectory(Value); },
		//		.GetDefaultValue = EmptyString,
		//		.IsVisible = ForCooked,
		//	}
		//)

		.AddBoolean( LOCTEXT("ArchiveBuildLabel", "Archive Build"),
			{
				.GetValue = [this]()			{ return Profile->IsArchiving(); },
				.SetValue = [this](bool bValue)	{ Profile->SetArchive(bValue); },
				.GetDefaultValue = [this]()		{ return DefaultProfile->IsArchiving(); },
				.IsVisible = ForCooked,
			}
		)

		.AddDirectoryString( LOCTEXT("ArchivePathLabel", "Archive Directory"),
			{
				.GetValue = [this]()				{ return Profile->GetArchiveDirectory(); },
				.SetValue = [this](FString Value)	{ Profile->SetArchiveDirectory(Value); },
				.GetDefaultValue = EmptyString,
				.IsVisible = ForCooked,				
				.IsEnabled = [this]()				{ return Profile->IsArchiving(); }
			}
		)
	;



	TreeData->AddHeading( LOCTEXT("DeployAndRunHeading", "Deploy And Run") )

		.AddBoolean( LOCTEXT("DeployLabel", "Deploy To Device"),
			{
				.GetValue = [this]()			{ return GetDeployToDevice(); },
				.SetValue = [this](bool bValue)	{ SetDeployToDevice(bValue); },
				.GetDefaultValue = [this]()		{ return GetDeployToDevice(DefaultProfile); },
				.IsVisible = [this]()			{ return (ContentScheme != CustomLaunchUI::EContentScheme::CookOnTheFly); }
			}
		)

		// not relevant to most scenarios now
		//.AddBoolean( LOCTEXT("DeployModifiedLabel", "Only Deploy Modified Content"),
		//	{
		//		.GetValue = [this]()			{ return Profile->IsDeployingIncrementally(); },
		//		.SetValue = [this](bool bValue)	{ Profile->SetIncrementalDeploying(bValue); },
		//		.GetDefaultValue = [this]()		{ return DefaultProfile->IsDeployingIncrementally(); },
		//		.IsEnabled = ForDeployment,
		//	}
		//)

		.AddWidget( LOCTEXT("TargetDeviceLabel", "Target Device"), 
			{
				.IsEnabled = ForDeployment,
			},
			CreateDeployDeviceWidget()
		)

		.AddBoolean( LOCTEXT("RunLabel", "Run"),
			{
				.GetValue = [this]()			{ return GetIsRunning(); },
				.SetValue = [this](bool bValue)	{ SetIsRunning(bValue); },
				.GetDefaultValue = [this]()		{ return GetIsRunning(DefaultProfile); },
			}
		)

		// todo: custom map picker 
		.AddWidget( LOCTEXT("InitialMapLabel", "Initial Map"), 
			{
				.IsDefault = [this]()		{ return Profile->GetDefaultLaunchRole()->GetInitialMap().IsEmpty(); },
				.SetToDefault = [this]()	{ Profile->GetDefaultLaunchRole()->SetInitialMap(FString()); InitalMapCombo->SetSelectedItem(GetInitialMap()); },
				.IsEnabled = ForRun,
			},
			SAssignNew(InitalMapCombo, SSearchableComboBox)
			.OptionsSource(&CachedStartupMaps)
			.OnSelectionChanged( this, &FCustomProfileMarshaller::OnInitialMapChanged )
			.OnGenerateWidget( this, &FCustomProfileMarshaller::OnGenerateComboWidget )
			.Content()
			[
				SNew(STextBlock)
				.Text_Lambda( [this]() { return FText::FromString( *GetInitialMap() ); } )
				.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
			]
		)

		.AddString( LOCTEXT("CommandLineLabel", "Command Line"), 
			{
				.GetValue = [this]()				{ return GetCommandLine(); },
				.SetValue = [this](FString Value)	{ SetCommandLine(Value); },
				.GetDefaultValue = EmptyString,
				.IsEnabled = ForRun
			}
		)
	;



	MapOption = Profile->GetCookedMaps().Num() > 0 ? EMapOption::Selected : EMapOption::Startup;
	DeployDeviceOption = Profile->GetDeployedDeviceGroup()->GetDeviceIDs().Num() > 0 ? EDeployDeviceOption::Selected : EDeployDeviceOption::Default;
	bShouldCook = GetCook();
	ContentScheme = Model->DetermineProfileContentScheme(Profile);
	CachedBuildTargetType = Model->GetBuildTargetInfo(Profile).Type;
	
	CacheStartupMapList();
	CacheArchitectures();
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION



void FCustomProfileMarshaller::OnPropertyChanged()
{
	Model->GetProfileManager()->SaveJSONProfile(Profile);
}


void FCustomProfileMarshaller::CacheStartupMapList()
{
	CachedStartupMaps.Reset();
	CachedStartupMaps.Add(MakeShared<FString>());
	for ( const FString& Map : FGameProjectHelper::GetAvailableMaps(Profile->GetProjectBasePath(), Profile->SupportsEngineMaps(), true))
	{
		CachedStartupMaps.Add(MakeShared<FString>(Map));
	}

	InitalMapCombo->SetSelectedItem( GetInitialMap(), ESelectInfo::Direct );
	InitalMapCombo->RefreshOptions();
}

void FCustomProfileMarshaller::CacheArchitectures()
{
	CachedArchitectures.Reset();

	const PlatformInfo::FTargetPlatformInfo* PlatformInfo = Model->GetPlatformInfo(Profile);
	if (PlatformInfo != nullptr)
	{
		const ITargetPlatform* TargetPlatform = GetTargetPlatformManager()->FindTargetPlatform(PlatformInfo->IniPlatformName);
		if (TargetPlatform)
		{
			TargetPlatform->GetPossibleArchitectures(CachedArchitectures);
			if (CachedArchitectures.Num() > 0)
			{
				CachedArchitectures.Insert(FString(), 0); // empty string for "project default" option
			}
		}
	}
}



TSharedRef<SWidget> FCustomProfileMarshaller::OnGenerateComboWidget( TSharedPtr<FString> InComboString )
{
	return SNew(STextBlock)
		.Text(InComboString.IsValid() ? FText::FromString(*InComboString) : FText::GetEmpty() )
		.Font(FCoreStyle::Get().GetFontStyle("SmallFont"));

}



void FCustomProfileMarshaller::SetSelectedPlatforms( TArray<FString> SelectedPlatforms )
{
	Profile->ClearCookedPlatforms();

	if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
	{
		FTargetInfo BuildTargetInfo = CustomLaunchUI::FModel::GetBuildTargetInfo(GetBuildTarget(), GetProjectPath());

		for (const FString& Platform : SelectedPlatforms)
		{
			Profile->AddCookedPlatform( CustomLaunchUI::FModel::GetBuildTargetPlatformName(Platform, BuildTargetInfo));
		}
	}
	else
	{
		for (const FString& Platform : SelectedPlatforms)
		{
			Profile->AddCookedPlatform(Platform);
		}
	}
	OnPropertyChanged();

	DeployDeviceListView->OnSelectedPlatformChanged();

	CacheArchitectures();
}

TArray<FString> FCustomProfileMarshaller::GetSelectedPlatforms() const
{
	TArray<FString> Platforms;

	if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
	{
		for (const FString& Platform : Profile->GetCookedPlatforms())
		{
			Platforms.Add(CustomLaunchUI::FModel::GetVanillaPlatformName(Platform));
		}
	}
	else
	{
		Platforms = Profile->GetCookedPlatforms();
	}

	return MoveTemp(Platforms);
}


FString FCustomProfileMarshaller::GetProjectPath() const
{
	if (Profile->HasProjectSpecified())
	{
		return Profile->GetProjectPath();
	}

	return FString();
}

void FCustomProfileMarshaller::SetProjectName(FString ProjectPath)
{
	Profile->SetProjectSpecified(!ProjectPath.IsEmpty());
	Profile->SetProjectPath(ProjectPath);

	if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
	{
		Model->UpdateCookedPlatformsFromBuildTarget(Profile);
	}

	OnPropertyChanged();

	if (MapListView.IsValid())
	{
		MapListView->RefreshMapList();
	}

	CacheStartupMapList();
}

bool FCustomProfileMarshaller::HasProject() const
{
	return Profile->HasProjectSpecified();
}


FString FCustomProfileMarshaller::GetBuildTarget() const
{
	return Profile->GetBuildTarget();
}

void FCustomProfileMarshaller::SetBuildTarget(FString BuildTarget)
{
	Profile->SetBuildTargetSpecified(!BuildTarget.IsEmpty());
	Profile->SetBuildTarget(BuildTarget);

	if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
	{
		Model->UpdateCookedPlatformsFromBuildTarget(Profile);
	}

	CachedBuildTargetType = Model->GetBuildTargetInfo(Profile).Type;
	OnPropertyChanged();
}

TArray<EBuildTargetType> FCustomProfileMarshaller::GetSupportedBuildTargetTypes() const
{
	TArray<EBuildTargetType> Result;

	if (Profile->GetCookedPlatforms().Num() > 0)
	{
		const PlatformInfo::FTargetPlatformInfo* PlatformInfo = PlatformInfo::FindPlatformInfo(FName(Profile->GetCookedPlatforms()[0]));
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

void FCustomProfileMarshaller::SetBuildConfiguration(EBuildConfiguration BuildConfiguration)
{
	Profile->SetBuildConfiguration(BuildConfiguration);
	OnPropertyChanged();
}

EBuildConfiguration FCustomProfileMarshaller::GetBuildConfiguration() const
{
	return Profile->GetBuildConfiguration();
}



void FCustomProfileMarshaller::RefreshContentScheme()
{
	CustomLaunchUI::EContentScheme CurrentContentScheme = Model->DetermineProfileContentScheme(Profile);
	SetContentScheme(CurrentContentScheme);
}

void FCustomProfileMarshaller::SetContentScheme(CustomLaunchUI::EContentScheme InContentScheme)
{
	ELauncherProfileDeploymentModes::Type DeploymentMode = GetDeployToDevice() ? ELauncherProfileDeploymentModes::CopyToDevice : ELauncherProfileDeploymentModes::DoNotDeploy;
	Model->SetProfileContentScheme(InContentScheme, Profile, bShouldCook, DeploymentMode );
	OnPropertyChanged();

	// refresh the cached content scheme in case the option that was selected is not available
	ContentScheme = Model->DetermineProfileContentScheme(Profile);
}

bool FCustomProfileMarshaller::IsContentSchemeAvailable(CustomLaunchUI::EContentScheme InContentScheme, FText& OutReason) const
{
	CustomLaunchUI::FProjectSettings ProjectSettings = Model->GetProjectSettings(Profile);

	// loose files can't be selected if the project is using zen store because there's no way to opt-out of Zen Store from the UAT command line.
	if (InContentScheme == CustomLaunchUI::EContentScheme::LooseFiles && ProjectSettings.bUseZenStore)
	{
		OutReason = LOCTEXT("NoLooseFilesReason", "Loose Files cannot be used when Zen Store is enabled in Project Settings");
		return false;
	}

	// don't show zen pak streaming option if it isn't going to be set up automatically by UAT
	// @todo: could potentially look at shelling out to Zen & querying if we have a dynamic workspace? no support for async config queries in this tool yet though
	if (InContentScheme == CustomLaunchUI::EContentScheme::ZenPakStreaming && !ProjectSettings.bHasAutomaticZenPakStreamingWorkspaceCreation)
	{
		OutReason = LOCTEXT("NoZenPakReason", "Automatic Zen Pak streaming workspace creation has not been enabled in Project Settings");
		return false;
	}
	
	// cannot launch via Zen if we're targeting a remote device and Zen isn't accepting external connections
	if ((InContentScheme == CustomLaunchUI::EContentScheme::ZenStreaming || InContentScheme == CustomLaunchUI::EContentScheme::ZenPakStreaming) 
		&& !ProjectSettings.bAllowRemoteNetworkService && !Model->IsHostPlatform(Profile))
	{
		OutReason = LOCTEXT("NoZenReason", "Zen Streaming to a remote device requires AllowRemoteNetworkService");
		return false;
	}

	return true;
}



FString FCustomProfileMarshaller::GetCommandLine() const
{
	// get unified command line from these two fields. the first is presented in "Build" for old Project Launcher, and the latter is presented in "Launch" for old Project Launcher)
	// when we save back to the profile, this will be stored just in the "Build" one for clarity (because multiple roles are not supported in old or new project launcher)
	FString CommandLine = Profile->GetAdditionalCommandLineParameters().TrimStartAndEnd() + TEXT(" ") + Profile->GetDefaultLaunchRole()->GetUATCommandLine().TrimStartAndEnd();
	CommandLine.TrimStartAndEndInline();

	return CommandLine;
}

void FCustomProfileMarshaller::SetCommandLine( const FString& NewCommandLine )
{
	Profile->SetAdditionalCommandLineParameters(NewCommandLine);
	Profile->GetDefaultLaunchRole()->SetCommandLine(TEXT(""));
	OnPropertyChanged();
}




BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SWidget> FCustomProfileMarshaller::CreateMapListWidget()
{
	MapListView = 
		SNew(SCustomLaunchMapListView)
		.OnSelectionChanged(this, &FCustomProfileMarshaller::SetMapsToCook)
		.SelectedMaps(this, &FCustomProfileMarshaller::GetMapsToCook)
		.ProjectPath(this, &FCustomProfileMarshaller::GetProjectPath)
	;

	return SNew(SVerticalBox)

		// map option controls
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0,2)
		[
			SNew(SHorizontalBox)

			// map option
			+SHorizontalBox::Slot()
			.Padding(0, 0)
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSegmentedControl<EMapOption>)
				.Value( this, &FCustomProfileMarshaller::GetMapOption)
				.OnValueChanged(this, &FCustomProfileMarshaller::SetMapOption)

				+SSegmentedControl<EMapOption>::Slot(EMapOption::Startup)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("StartupMapsLabel", "Startup Maps"))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]

				+SSegmentedControl<EMapOption>::Slot(EMapOption::Selected)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SelectedMapsLabel", "Selected Maps"))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]
			]

			// map selector controls (search etc)
			+SHorizontalBox::Slot()
			.Padding(8, 0)
			.FillWidth(1)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility_Lambda([this](){ return GetMapOption() == EMapOption::Selected  ? EVisibility::Visible : EVisibility::Collapsed; } )
				[
					MapListView->MakeControlsWidget()
				]
			]
		]

		// map list
		+SVerticalBox::Slot()
		.FillHeight(1)
		[
			SNew(SVerticalResizeBox)
			.Visibility_Lambda([this](){ return (GetMapOption() == EMapOption::Selected) ? EVisibility::Visible : EVisibility::Collapsed; } )
			.HandleHeight(4)
			.ContentHeight(this, &FCustomProfileMarshaller::GetMapListHeight)
			.ContentHeightChanged(this, &FCustomProfileMarshaller::SetMapListHeight)
			.HandleColor( FAppStyle::Get().GetSlateColor("Colors.Secondary").GetSpecifiedColor() )
			[
				MapListView.ToSharedRef()
			]
		]
	;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION


void FCustomProfileMarshaller::SetCook( bool bCook )
{
	bShouldCook = bCook;
	RefreshContentScheme();
}

bool FCustomProfileMarshaller::GetCook(ILauncherProfilePtr InProfile) const
{
	if (InProfile == nullptr)
	{
		InProfile = Profile;
	}
	return (InProfile->GetCookMode() != ELauncherProfileCookModes::DoNotCook);
}



void FCustomProfileMarshaller::SetMapsToCook(TArray<FString> MapsToCook)
{
	Profile->ClearCookedMaps(); 
	for (const FString& Map : MapsToCook)
	{
		Profile->AddCookedMap(Map);
	}

	OnPropertyChanged();
}

TArray<FString> FCustomProfileMarshaller::GetMapsToCook() const
{
	return Profile->GetCookedMaps();
}

float FCustomProfileMarshaller::GetMapListHeight() const
{
	return MapListHeight;
}

void FCustomProfileMarshaller::SetMapListHeight( float NewHeight )
{
	static const float MinMapListHeight = 100.0f;

	MapListHeight = FMath::Max(NewHeight, MinMapListHeight);
}

FCustomProfileMarshaller::EMapOption FCustomProfileMarshaller::GetMapOption() const
{
	return MapOption;
}

void FCustomProfileMarshaller::SetMapOption( EMapOption NewMapOption )
{
	bool bShow = (NewMapOption == EMapOption::Selected);

	MapOption = NewMapOption;

	if (bShow)
	{
		// restore the cooked maps again, if any
		if (CachedMapsToCook.Num() > 0 && Profile->GetCookedMaps().Num() == 0)
		{
			SetMapsToCook(CachedMapsToCook);
			CachedMapsToCook.Reset();
		}
	}
	else
	{
		// to set the 'cook startup maps only', its necessary to remove all the cooked maps - take a copy of the values to allow it to be restored
		CachedMapsToCook = Profile->GetCookedMaps();
		SetMapsToCook(TArray<FString>());
	}

	OnPropertyChanged();

	MapListView->RefreshMapList();
}




BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SWidget> FCustomProfileMarshaller::CreateDeployDeviceWidget()
{
	return SNew(SVerticalBox)

		// device picker options
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0,2)
		[
			SNew(SHorizontalBox)

			+SHorizontalBox::Slot()
			.Padding(0, 0)
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSegmentedControl<EDeployDeviceOption>)
				.Value( this, &FCustomProfileMarshaller::GetDeployDeviceOption)
				.OnValueChanged(this, &FCustomProfileMarshaller::SetDeployDeviceOption)

				+SSegmentedControl<EDeployDeviceOption>::Slot(EDeployDeviceOption::Default)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("DefaultDeviceLabel", "Default Device"))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]

				+SSegmentedControl<EDeployDeviceOption>::Slot(EDeployDeviceOption::Selected)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SelectedDevicesLabel", "Selected Devices"))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]
			]
		]

		// device picker list
		+SVerticalBox::Slot()
		.FillHeight(1)
		[
			SNew(SVerticalResizeBox)
			.Visibility_Lambda([this](){ return (GetDeployDeviceOption() == EDeployDeviceOption::Selected) ? EVisibility::Visible : EVisibility::Collapsed; } )
			.HandleHeight(4)
			.ContentHeight(this, &FCustomProfileMarshaller::GetDeployDeviceListHeight)
			.ContentHeightChanged(this, &FCustomProfileMarshaller::SetDeployDeviceListHeight)
			.HandleColor( FAppStyle::Get().GetSlateColor("Colors.Secondary").GetSpecifiedColor() )
			[
				SAssignNew(DeployDeviceListView, SCustomLaunchDeviceListView)
				.OnDeviceRemoved( this, &FCustomProfileMarshaller::OnDeviceRemoved)
				.OnSelectionChanged(this, &FCustomProfileMarshaller::SetDeployDeviceIDs)
				.SelectedDevices(this, &FCustomProfileMarshaller::GetDeployDeviceIDs)
				.Platforms(this, &FCustomProfileMarshaller::GetSelectedPlatforms)
			]
		]
	;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION


void FCustomProfileMarshaller::SetDeployDeviceIDs(TArray<FString> DeployDeviceIDs)
{
	if (Profile->GetDeployedDeviceGroup() == nullptr)
	{
		Profile->SetDeployedDeviceGroup(Model->GetProfileManager()->AddNewDeviceGroup());
	}

	Profile->GetDeployedDeviceGroup()->RemoveAllDevices(); 
	for ( const FString& DeviceID : DeployDeviceIDs )
	{
		Profile->GetDeployedDeviceGroup()->AddDevice(DeviceID);
	}
	// Model->UpdatedCookedPlatformsFromDeployDeviceProxy(Profile); // fixme: needed?

	OnPropertyChanged();
}

TArray<FString> FCustomProfileMarshaller::GetDeployDeviceIDs() const
{
	return Profile->GetDeployedDeviceGroup()->GetDeviceIDs();
}

float FCustomProfileMarshaller::GetDeployDeviceListHeight() const
{
	return DeployDeviceListHeight;
}

void FCustomProfileMarshaller::SetDeployDeviceListHeight( float NewHeight )
{
	static const float MinDeployDeviceListHeight = 100.0f;

	DeployDeviceListHeight = FMath::Max(NewHeight, MinDeployDeviceListHeight);
}

void FCustomProfileMarshaller::OnDeviceRemoved(FString DeviceID)
{
	CachedDeployDeviceIDs.Remove(DeviceID);
}

FCustomProfileMarshaller::EDeployDeviceOption FCustomProfileMarshaller::GetDeployDeviceOption() const
{
	return DeployDeviceOption;
}

void FCustomProfileMarshaller::SetDeployDeviceOption( EDeployDeviceOption NewDeployDeviceOption )
{
	bool bShow = (NewDeployDeviceOption == EDeployDeviceOption::Selected);

	DeployDeviceOption = NewDeployDeviceOption;

	if (bShow)
	{
		// restore the deployed device list again, if any
		if (CachedDeployDeviceIDs.Num() > 0 && Profile->GetDeployedDeviceGroup()->GetDeviceIDs().Num() == 0)
		{
			SetDeployDeviceIDs(Profile->GetDeployedDeviceGroup()->GetDeviceIDs());
			CachedDeployDeviceIDs.Reset();
		}
	}
	else
	{
		// to set the 'default' deploy option, its necessary to remove all the devices - take a copy of the values to allow it to be restored
		CachedDeployDeviceIDs = Profile->GetDeployedDeviceGroup()->GetDeviceIDs();
		SetDeployDeviceIDs(TArray<FString>());
	}

	OnPropertyChanged();

	DeployDeviceListView->RefreshDeviceList();
}


void FCustomProfileMarshaller::SetBuild( bool bBuild )
{
	if (!bBuild)
	{
		Profile->SetBuildMode(ELauncherProfileBuildModes::DoNotBuild);
	}
	else if (GetForceBuild(Profile))
	{
		Profile->SetBuildMode(ELauncherProfileBuildModes::Build);
	}
	else
	{
		Profile->SetBuildMode(ELauncherProfileBuildModes::Auto);
	}

	OnPropertyChanged();
}

bool FCustomProfileMarshaller::GetBuild(ILauncherProfilePtr InProfile) const
{
	if (InProfile == nullptr)
	{
		InProfile = Profile;
	}
	return (InProfile->GetBuildMode() != ELauncherProfileBuildModes::DoNotBuild);
}

void FCustomProfileMarshaller::SetForceBuild( bool bForceBuild )
{
	if (!GetBuild())
	{
		Profile->SetBuildMode(ELauncherProfileBuildModes::DoNotBuild);
	}
	else if (bForceBuild)
	{
		Profile->SetBuildMode(ELauncherProfileBuildModes::Build);
	}
	else
	{
		Profile->SetBuildMode(ELauncherProfileBuildModes::Auto);
	}

	OnPropertyChanged();
}

bool FCustomProfileMarshaller::GetForceBuild(ILauncherProfilePtr InProfile) const
{
	if (InProfile == nullptr)
	{
		InProfile = Profile;
	}
	return (InProfile->GetBuildMode() == ELauncherProfileBuildModes::Build);
}

void FCustomProfileMarshaller::SetArchitecture( FString Architecture )
{
	// clear existing architectures
	TArray<FString> Empty;
	Profile->SetServerArchitectures(Empty);
	Profile->SetEditorArchitectures(Empty);
	Profile->SetClientArchitectures(Empty);

	// set new single architecture
	if (!Architecture.IsEmpty())
	{
		TArray<FString> Single;
		Single.Add(Architecture);

		switch (CachedBuildTargetType)
		{
			case EBuildTargetType::Server: Profile->SetServerArchitectures(Single); break;
			case EBuildTargetType::Editor: Profile->SetEditorArchitectures(Single); break;
			default:                       Profile->SetClientArchitectures(Single); break;
		}
	}

	OnPropertyChanged();
}

FString FCustomProfileMarshaller::GetArchitecture() const
{
	TArray<FString> Architectures;

	switch (CachedBuildTargetType)
	{
		case EBuildTargetType::Server: Architectures = Profile->GetServerArchitectures(); break;
		case EBuildTargetType::Editor: Architectures = Profile->GetEditorArchitectures(); break;
		default:                       Architectures = Profile->GetClientArchitectures(); break;
	}

	return (Architectures.Num() > 0) ? Architectures[0] : FString();
}

FText FCustomProfileMarshaller::GetArchitectureDisplayName( FString Architecture )
{
	if (Architecture.IsEmpty())
	{
		return LOCTEXT("DefaultArchName", "Project Default");
	}
	else if (Architecture == FPlatformMisc::GetHostArchitecture() && Model->IsHostPlatform(Profile))
	{
		return FText::Format(LOCTEXT("HostArchLabel", "{0} (this platform)"), FText::FromString(Architecture) );
	}
	else
	{
		return FText::FromString(Architecture);
	}
}



void FCustomProfileMarshaller::SetDeployToDevice( bool bDeployToDevice )
{
	if (ContentScheme != CustomLaunchUI::EContentScheme::CookOnTheFly)
	{
		Profile->SetDeploymentMode(bDeployToDevice ? ELauncherProfileDeploymentModes::CopyToDevice : ELauncherProfileDeploymentModes::DoNotDeploy );
		OnPropertyChanged();
	}
}

bool FCustomProfileMarshaller::GetDeployToDevice(ILauncherProfilePtr InProfile) const
{
	if (InProfile == nullptr)
	{
		InProfile = Profile;
	}
	return InProfile->GetDeploymentMode() != ELauncherProfileDeploymentModes::DoNotDeploy;
}


void FCustomProfileMarshaller::SetIsRunning( bool bRun )
{
	Profile->SetLaunchMode(bRun ? ELauncherProfileLaunchModes::DefaultRole : ELauncherProfileLaunchModes::DoNotLaunch);
}

bool FCustomProfileMarshaller::GetIsRunning( ILauncherProfilePtr InProfile) const
{
	if (InProfile == nullptr)
	{
		InProfile = Profile;
	}
	
	return InProfile->GetLaunchMode() != ELauncherProfileLaunchModes::DoNotLaunch;
}

void FCustomProfileMarshaller::OnInitialMapChanged( TSharedPtr<FString> InitialMap, ESelectInfo::Type )
{
	if (InitialMap.IsValid())
	{
		Profile->GetDefaultLaunchRole()->SetInitialMap(*InitialMap);
	}
	else
	{
		Profile->GetDefaultLaunchRole()->SetInitialMap(FString());
	}

	OnPropertyChanged();
}

TSharedPtr<FString> FCustomProfileMarshaller::GetInitialMap() const
{
	FString InitialMap = Profile->GetDefaultLaunchRole()->GetInitialMap();
	const TSharedPtr<FString>* FoundMapPtr = CachedStartupMaps.FindByPredicate( [InitialMap]( const TSharedPtr<FString>& Map )
	{
		return Map.IsValid() && (InitialMap == *Map);
	});

	if (FoundMapPtr)
	{
		return *FoundMapPtr;
	}
	else
	{
		return MakeShared<FString>();
	}
}






TSharedPtr<ILaunchProfileMarshaller> FCustomProfileMarshallerFactory::TryCreateMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<CustomLaunchUI::FModel>& InModel )
{
	if (!InModel->IsBasicLaunchProfile(InProfile) && !InModel->IsAdvancedProfile(InProfile))
	{
		return MakeShared<FCustomProfileMarshaller>(InProfile, InModel);
	}

	return nullptr;
}



#undef LOCTEXT_NAMESPACE
