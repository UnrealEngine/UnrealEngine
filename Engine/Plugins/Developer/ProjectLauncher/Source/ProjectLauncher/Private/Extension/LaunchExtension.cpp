// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extension/LaunchExtension.h"
#include "Model/ProjectLauncherModel.h"
#include "Utils/LauncherCmdLineUtils.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "ILauncherServicesModule.h"
#include "PlatformInfo.h"
#include <atomic>

#define LOCTEXT_NAMESPACE "FLaunchExtensionInstance"


namespace ProjectLauncher
{
	static TArray<TSharedPtr<FLaunchExtension>> GExtensions;
	static TMap<ILauncherProfilePtr, TArray<TSharedPtr<FLaunchExtensionInstance>>> GExtensionInstances;
	static TMap<TSharedPtr<FLaunchExtension>,TArray<TSharedPtr<FLaunchExtensionInstance>>> GInstancesPerExtension;
	static FCriticalSection GExtensionsCS;
	static std::atomic<bool> GExtensionsDestroyed = false;


	void ShutdownLaunchExtensions()
	{
		if (!GExtensionsDestroyed)
		{
			GExtensions.Reset();
			GExtensionInstances.Reset();
			GInstancesPerExtension.Reset();

			GExtensionsDestroyed = true;
		}
	}


	void RegisterExtension( TSharedRef<FLaunchExtension> Extension )
	{
		check(!GExtensionsDestroyed);

		FScopeLock Lock(&GExtensionsCS);
		GExtensions.Add(Extension);
		GInstancesPerExtension.Add(Extension);
	}

	void UnregisterExtension( TSharedRef<FLaunchExtension> Extension )
	{
		if (!GExtensionsDestroyed)
		{
			FScopeLock Lock(&GExtensionsCS);
			GExtensions.Remove(Extension);
			GInstancesPerExtension.Remove(Extension);

			for (TTuple<ILauncherProfilePtr, TArray<TSharedPtr<FLaunchExtensionInstance>>>& Pair : GExtensionInstances)
			{
				TArray<TSharedPtr<FLaunchExtensionInstance>>& ExtensionInstances = Pair.Value;
				ExtensionInstances.RemoveAll( [Extension](TSharedPtr<FLaunchExtensionInstance> ExtensionInstance)
				{
					return ExtensionInstance->GetExtension() == Extension;
				});
			}
		}
	}


	void ApplyExtensionVariables( const ILauncherProfileRef& InProfile, FString& InOutCommandLine, TSharedRef<FModel> InModel, EBuildTargetType InBuildTargetType )
	{
		// take a snapshot of the extension instances for this profile
		TArray<TSharedPtr<FLaunchExtensionInstance>> ExtensionInstances;
		{
			FScopeLock Lock(&GExtensionsCS);
			if (GExtensionInstances.Contains(InProfile))
			{
				ExtensionInstances = GExtensionInstances[InProfile];
			}
		}


		for (TSharedPtr<FLaunchExtensionInstance> ExtensionInstance : ExtensionInstances)
		{
			if (ExtensionInstance.IsValid())
			{
				// apply variable substitutions
				TArray<FString> Variables;
				if (ExtensionInstance->GetExtensionVariables(Variables))
				{
					for (const FString& Variable : Variables)
					{
						if (InOutCommandLine.Contains(Variable, ESearchCase::IgnoreCase))
						{
							FString VariableValue;
							if (ExtensionInstance->GetExtensionVariableValue( Variable, VariableValue ))
							{
								InOutCommandLine.ReplaceInline( *Variable, *VariableValue, ESearchCase::IgnoreCase );
							}
						}
					}
				}

				// allow for advanced command line customization
				if (InBuildTargetType == EBuildTargetType::Unknown)
				{
					ExtensionInstance->CustomizeLaunchCommandLine( InOutCommandLine );
				}
				else
				{
					ExtensionInstance->CustomizeTargetLaunchCommandLine( InOutCommandLine, InBuildTargetType );
				}
			}
		}
	}


	void ApplyExtensionVariablesForUATCommand( FUATCommandPostProcessParameters& InPostProcessParameters, TSharedRef<FModel> InModel )
	{
		// take a snapshot of the extension instances for this profile
		TArray<TSharedPtr<FLaunchExtensionInstance>> ExtensionInstances;
		{
			FScopeLock Lock(&GExtensionsCS);
			if (GExtensionInstances.Contains(InPostProcessParameters.Profile))
			{
				ExtensionInstances = GExtensionInstances[InPostProcessParameters.Profile];
			}
		}


		for (TSharedPtr<FLaunchExtensionInstance> ExtensionInstance : ExtensionInstances)
		{
			if (ExtensionInstance.IsValid())
			{
				// apply variable substitutions
				TArray<FString> Variables;
				if (ExtensionInstance->GetExtensionVariables(Variables))
				{
					for (const FString& Variable : Variables)
					{
						if (InPostProcessParameters.UATCommandLine.Contains(Variable, ESearchCase::IgnoreCase))
						{
							FString VariableValue;
							if (ExtensionInstance->GetExtensionVariableValue( Variable, VariableValue ))
							{
								InPostProcessParameters.UATCommandLine.ReplaceInline( *Variable, *VariableValue, ESearchCase::IgnoreCase );
							}
						}
					}
				}

				// allow for advanced command line customization
				bool bKnownCommand = false;
				const ILauncherProfileAutomatedTestPtr AutomatedTest = InPostProcessParameters.UATCommand->AsAutomatedTest();
				if (AutomatedTest.IsValid())
				{
					bKnownCommand = ExtensionInstance->CustomizeAutomatedTestCommandLine( AutomatedTest.ToSharedRef(), InPostProcessParameters.UATCommandLine );
				}
				else
				{
					bKnownCommand = ExtensionInstance->CustomizeUATCommandLine( InPostProcessParameters.UATCommand, InPostProcessParameters.UATCommandLine );
				}

				// don't skip this command if something knows about it
				InPostProcessParameters.bShouldBeSkipped &= !bKnownCommand;
			}
		}
	}



	void RemoveExtensionInstancesForProfile( const ILauncherProfileRef& Profile )
	{
		FScopeLock Lock(&GExtensionsCS);
		GExtensionInstances.Remove(Profile.ToSharedPtr());

		for (TTuple<TSharedPtr<FLaunchExtension>,TArray<TSharedPtr<FLaunchExtensionInstance>>>& Pair : GInstancesPerExtension)
		{
			TArray<TSharedPtr<FLaunchExtensionInstance>>& ExtensionInstances = Pair.Value;
			ExtensionInstances.RemoveAll( [Profile](TSharedPtr<FLaunchExtensionInstance> ExtensionInstance)
			{
				return ExtensionInstance->GetProfile() == Profile;
			});
		}
	}



	TArray<TSharedRef<FLaunchExtension>> FLaunchExtension::GetExtensions()
	{
		FScopeLock Lock(&GExtensionsCS);

		TArray<TSharedRef<FLaunchExtension>> Result;
		for ( const TSharedPtr<FLaunchExtension>& Extension : GExtensions)
		{
			Result.Add(Extension.ToSharedRef());
		}

		return Result;
	}


	TArray<TSharedPtr<FLaunchExtensionInstance>> FLaunchExtension::CreateExtensionInstancesForProfile( ILauncherProfileRef InProfile, TSharedRef<FModel> InModel, FLaunchProfileTreeData& InOwnerTreeData )
	{
		check(!GExtensionsDestroyed);

		// make sure the extensions for this profile haven't been created already
		{
			FScopeLock Lock(&GExtensionsCS);
			const TArray<TSharedPtr<FLaunchExtensionInstance>>* ExistingInstances = GExtensionInstances.Find(InProfile.ToSharedPtr());
			if (ExistingInstances != nullptr)
			{
				return (*ExistingInstances);
			}
		}

		// take a snapshot of the extension list
		TArray<TSharedPtr<FLaunchExtension>> Extensions;
		{
			FScopeLock Lock(&GExtensionsCS);
			Extensions = GExtensions;
		}

		// attempt to instantiate all extensions
		for (TSharedPtr<FLaunchExtension> Extension : Extensions)
		{
			const bool* ValuePtr = InProfile->GetCustomBoolProperties().Find( FString::Printf(TEXT("%s.Instantiated"), Extension->GetInternalName() ) );
			bool bEnabled = ValuePtr && (*ValuePtr);

			if (Extension->IsAlwaysCreated(InProfile, InModel) || Extension->IsCreatedByDefault(InProfile, InModel) || bEnabled)
			{
				CreateExtensionInstance(Extension.ToSharedRef(), InProfile, InModel, InOwnerTreeData);
			}
		}

		// return all extensions
		{
			FScopeLock Lock(&GExtensionsCS);
			const TArray<TSharedPtr<FLaunchExtensionInstance>>* ExistingInstances = GExtensionInstances.Find(InProfile.ToSharedPtr());
			if (ExistingInstances != nullptr)
			{
				return (*ExistingInstances);
			}
		}

		return TArray<TSharedPtr<FLaunchExtensionInstance>>();
	}

	TSharedPtr<FLaunchExtensionInstance> FLaunchExtension::CreateExtensionInstance( TSharedRef<FLaunchExtension> InExtension, ILauncherProfileRef InProfile, TSharedRef<FModel> InModel, FLaunchProfileTreeData& InOwnerTreeData )
	{
		check(!GExtensionsDestroyed);

		TSharedPtr<FLaunchExtensionInstance> ExistingInstance = GetExtensionInstance(InExtension, InProfile);
		if (ExistingInstance.IsValid())
		{
			return ExistingInstance;
		}

		if (!InExtension->CanBeCreated(InProfile, InModel))
		{
			return nullptr;
		}

		// look up the default profile
		ILauncherProfileRef DefaultProfile = InModel->IsBasicLaunchProfile(InProfile) ? InModel->GetDefaultBasicLaunchProfile() : InModel->GetDefaultCustomLaunchProfile();

		

		FLaunchExtensionInstance::FArgs Args
		{
			.Profile = InProfile,
			.DefaultProfile = DefaultProfile,
			.Model = InModel,
			.Extension = InExtension,
			.OwnerTreeData = InOwnerTreeData,
		};
		TSharedPtr<FLaunchExtensionInstance> ExtensionInstance = InExtension->CreateInstanceForProfile(Args);

		if (ExtensionInstance.IsValid())
		{
			ExtensionInstance->InternalInitialize();

			// if this extension needs to be created dynamically, remember we have created it for next time and intialize it
			if (!InExtension->IsAlwaysCreated(InProfile, InModel))
			{
				InProfile->GetCustomBoolProperties().Add( FString::Printf(TEXT("%s.Instantiated"), InExtension->GetInternalName() ), true );
				ExtensionInstance->OnAdded();
			}

			// add it to the global caches
			{
				FScopeLock Lock(&GExtensionsCS);
				if (!GExtensionInstances.Contains(InProfile.ToSharedPtr()))
				{
					GExtensionInstances.Add(InProfile.ToSharedPtr());
				}
				GExtensionInstances.FindChecked(InProfile.ToSharedPtr()).Add(ExtensionInstance);
				GInstancesPerExtension.FindChecked(InExtension.ToSharedPtr()).Add(ExtensionInstance);
			}
		}

		return ExtensionInstance;
	}

	void FLaunchExtension::DestroyExtensionInstance( TSharedRef<FLaunchExtension> InExtension, ILauncherProfileRef InProfile, TSharedRef<FModel> InModel)
	{
		check(!GExtensionsDestroyed);

		// can't destroy auto-instantiated extensions
		check(!InExtension->IsAlwaysCreated(InProfile, InModel));

		// remember it is no longer created
		InProfile->GetCustomBoolProperties().Add( FString::Printf(TEXT("%s.Instantiated"), InExtension->GetInternalName() ), false );

		// remove it from the global caches
		TSharedPtr<FLaunchExtensionInstance> ExistingInstance = GetExtensionInstance(InExtension, InProfile);
		if (ExistingInstance.IsValid())
		{
			ExistingInstance->OnRemoved();

			FScopeLock Lock(&GExtensionsCS);
			GExtensionInstances.FindChecked(InProfile.ToSharedPtr()).Remove(ExistingInstance);
			GInstancesPerExtension.FindChecked(InExtension.ToSharedPtr()).Remove(ExistingInstance);
		}
	}

	TSharedPtr<FLaunchExtensionInstance> FLaunchExtension::GetExtensionInstance(TSharedRef<FLaunchExtension> InExtension, ILauncherProfileRef InProfile)
	{
		check(!GExtensionsDestroyed);

		FScopeLock Lock(&GExtensionsCS);
		
		const TArray<TSharedPtr<FLaunchExtensionInstance>>* InstancesForProfile = GExtensionInstances.Find(InProfile.ToSharedPtr());
		const TArray<TSharedPtr<FLaunchExtensionInstance>>* InstancesForExtension = GInstancesPerExtension.Find(InExtension.ToSharedPtr());
		if (InstancesForProfile != nullptr && InstancesForExtension != nullptr)
		{
			for (const TSharedPtr<FLaunchExtensionInstance>& ExtensionInstance : *InstancesForProfile)
			{
				if (InstancesForExtension->Contains(ExtensionInstance))
				{
					return ExtensionInstance;
				}
			}
		}

		return nullptr;
	}


	void FLaunchExtension::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
	{
		MenuEntry = FExtensionsMenuEntry::Default;
	}




	// common menu locations
	namespace
	{
		static const TCHAR* DefaultSectionName = TEXT("Common");
		static const FText DefaultSectionDisplayName = LOCTEXT("CommonSectionName","General Extensions");
	}

	const FLaunchExtension::FExtensionsMenuEntry FLaunchExtension::FExtensionsMenuEntry::None =
	{
		.Type = FLaunchExtension::FExtensionsMenuEntry::Type_None,
	};

	const FLaunchExtension::FExtensionsMenuEntry FLaunchExtension::FExtensionsMenuEntry::Default =
	{
		.SectionName = DefaultSectionName,
		.SectionDisplayName = DefaultSectionDisplayName,
		.Type = FLaunchExtension::FExtensionsMenuEntry::Type_Section,
	};

	const FLaunchExtension::FExtensionsMenuEntry FLaunchExtension::FExtensionsMenuEntry::OwnSection =
	{
		.Type = FLaunchExtension::FExtensionsMenuEntry::Type_Section,
	};

	const FLaunchExtension::FExtensionsMenuEntry FLaunchExtension::FExtensionsMenuEntry::Deprecated =
	{
		.SectionName = DefaultSectionName,
		.SubmenuName = TEXT("Deprecated"),
		.SectionDisplayName = DefaultSectionDisplayName,
		.SubmenuDisplayName = LOCTEXT("DeprecatedSubmenu", "Deprecated"),
		.Type = FLaunchExtension::FExtensionsMenuEntry::Type_SubMenu,
	};

	const FLaunchExtension::FExtensionsMenuEntry FLaunchExtension::FExtensionsMenuEntry::AutomatedTests =
	{
		.SectionName = DefaultSectionName,
		.SubmenuName = TEXT("AutomatedTests"),
		.SectionDisplayName = DefaultSectionDisplayName,
		.SubmenuDisplayName = LOCTEXT("AutotestMenuSubMenu", "Automated Tests"),
		.Type = FLaunchExtension::FExtensionsMenuEntry::Type_SubMenu,
	};


	const FLaunchExtension::FExtensionsMenuEntry FLaunchExtension::FExtensionsMenuEntry::UATCommands =
	{
		.SectionName = DefaultSectionName,
		.SubmenuName = TEXT("UATCommands"),
		.SectionDisplayName = DefaultSectionDisplayName,
		.SubmenuDisplayName = LOCTEXT("UATCommandsSubMenu", "More Build Steps"),
		.Type = FLaunchExtension::FExtensionsMenuEntry::Type_SubMenu,
	};



	void FAutomatedTestLaunchExtension::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
	{
		MenuEntry = FExtensionsMenuEntry::AutomatedTests;
	}

	void FUATCommandLaunchExtension::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
	{
		MenuEntry = FExtensionsMenuEntry::UATCommands;
	}






	FLaunchExtensionInstance::FLaunchExtensionInstance( FArgs& InArgs )
		: Profile(InArgs.Profile)
		, DefaultProfile(InArgs.DefaultProfile)
		, Model(InArgs.Model)
		, Extension(InArgs.Extension)
		, OwnerTreeData(InArgs.OwnerTreeData)
	{
		Profile->OnCustomValidation().AddRaw( this, &FLaunchExtensionInstance::OnValidateProfile);
		Profile->OnProjectChanged().AddRaw( this, &FLaunchExtensionInstance::OnProjectChanged);
	}

	FLaunchExtensionInstance::~FLaunchExtensionInstance()
	{
		Profile->OnCustomValidation().RemoveAll(this);
		Profile->OnProjectChanged().RemoveAll(this);
	}

	bool FLaunchExtensionInstance::GetExtensionVariables( TArray<FString>& OutVariables ) const
	{
		return false;
	}

	bool FLaunchExtensionInstance::GetExtensionVariableValue( const FString& InParameter, FString& OutValue ) const
	{
		return false;
	}

	FText FLaunchExtensionInstance::GetExtensionParameterDisplayName( const FString& InParameter ) const
	{
		return FText::FromString(InParameter);
	}

	bool FLaunchExtensionInstance::GetExtensionParameters( TArray<FString>& OutParameters ) const
	{
		return false;
	}

	FString FLaunchExtensionInstance::GetParameterValue( const FString& InParameter ) const
	{
		return CmdLineUtils::GetParameterValue(GetCommandLine(), InParameter);
	}

	bool FLaunchExtensionInstance::UpdateParameterValue( const FString& InParameter, const FString& NewValue )
	{
		FString CommandLine = GetCommandLine();
		if (CmdLineUtils::UpdateParameterValue(CommandLine, InParameter, NewValue))
		{
			SetCommandLine(CommandLine);
			return true;
		}

		return false;
	}



	FString FLaunchExtensionInstance::GetFinalParameter( const FString& InParameter ) const
	{
		return CmdLineUtils::GetFinalParameter(GetCommandLine(), InParameter);
	}

	void FLaunchExtensionInstance::AddParameter( const FString& InParameter )
	{
		FString CommandLine = GetCommandLine();
		CmdLineUtils::AddParameter(CommandLine, InParameter);
		SetCommandLine(CommandLine);
	}

	void FLaunchExtensionInstance::RemoveParameter( const FString& InParameter )
	{
		FString CommandLine = GetCommandLine();
		if (CmdLineUtils::RemoveParameter(CommandLine, InParameter))
		{
			SetCommandLine(CommandLine);
		}
	}


	bool FLaunchExtensionInstance::IsParameterUsed( const FString& InParameter ) const
	{
		return CmdLineUtils::IsParameterUsed(GetCommandLine(), InParameter);
	}

	void FLaunchExtensionInstance::SetParameterUsed( const FString& InParameter, bool bUsed )
	{
		FString CommandLine = GetCommandLine();
		CmdLineUtils::SetParameterUsed(CommandLine, InParameter, bUsed);
		SetCommandLine(CommandLine);
	}



	void FLaunchExtensionInstance::MakeCommandLineSubmenu( FMenuBuilder& MenuBuilder)
	{
		auto ToggleParameter = [this]( FString Parameter )
		{
			FString CommandLine = GetCommandLine();
			if (CmdLineUtils::IsParameterUsed(CommandLine, Parameter))
			{
				CmdLineUtils::RemoveParameter(CommandLine, Parameter);
			}
			else
			{
				CmdLineUtils::AddParameter(CommandLine, Parameter);
			}
			SetCommandLine(CommandLine);
		};

		TArray<FString> Parameters;
		if (GetExtensionParameters(Parameters) && Parameters.Num() > 0)
		{
			for (const FString& Parameter : Parameters)
			{
				FText ParameterDisplayName = GetExtensionParameterDisplayName(Parameter);
				FText ParameterToolTip = FText::FromString(Parameter);

				MenuBuilder.AddMenuEntry( 
					ParameterDisplayName,
					ParameterToolTip,
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda(ToggleParameter, Parameter),
						FCanExecuteAction(),
						FIsActionChecked::CreateLambda( [this, Parameter]() { return CmdLineUtils::IsParameterUsed(GetCommandLine(), Parameter); } )
					),
					NAME_None,
					EUserInterfaceActionType::Check);
			}
		}

		CustomizeParametersSubmenu(MenuBuilder);
	}

	FString FLaunchExtensionInstance::GetCommandLine() const
	{
		return Profile->GetAdditionalCommandLineParameters();
	}

	void FLaunchExtensionInstance::SetCommandLine( const FString& CommandLine )
	{
		Profile->SetAdditionalCommandLineParameters(CommandLine);
		BroadcastPropertyChanged();
	}

	FName FLaunchExtensionInstance::GetLaunchPlatformName() const
	{
		TArray<const PlatformInfo::FTargetPlatformInfo*> Infos = GetModel()->GetPlatformInfos(GetProfile());
		if (Infos.Num() == 0)
		{
			return NAME_None;
		}
		if (Infos.Num() == 1)
		{
			return Infos[0]->IniPlatformName;
		}

		auto FindType = [Infos]( EBuildTargetType Type )
		{
			for (const PlatformInfo::FTargetPlatformInfo* Info : Infos)
			{
				if (Info->PlatformType == Type)
				{
					return Info;
				}
			}

			return (const PlatformInfo::FTargetPlatformInfo*)nullptr;
		};

		const PlatformInfo::FTargetPlatformInfo* Result = FindType(EBuildTargetType::Game);
		Result = Result ? Result : FindType(EBuildTargetType::Client);
		Result = Result ? Result : FindType(EBuildTargetType::Server);
		Result = Result ? Result : FindType(EBuildTargetType::Editor);

		return Result ? Result->IniPlatformName : NAME_None;
	}

	FString FLaunchExtensionInstance::GetConfigString( EConfig Config, const TCHAR* Name, const TCHAR* DefaultValue ) const
	{
		FString KeyName = GetConfigKeyName(Config, Name);

		if (Config == EConfig::PerProfile)
		{
			const FString* ValuePtr = Profile->GetCustomStringProperties().Find( KeyName );
			return ValuePtr ? *ValuePtr : DefaultValue;
		}
		else
		{
			FString Value;
			return GConfig->GetString( Model->GetConfigSection() , *KeyName, Value, Model->GetConfigIni() ) ? Value : DefaultValue;
		}
	}

	bool FLaunchExtensionInstance::GetConfigBool( EConfig Config, const TCHAR* Name, bool DefaultValue ) const
	{
		FString KeyName = GetConfigKeyName(Config, Name);

		if (Config == EConfig::PerProfile)
		{
			const bool* ValuePtr = Profile->GetCustomBoolProperties().Find( KeyName );
			return ValuePtr ? *ValuePtr : DefaultValue;

		}
		else
		{
			bool Value;
			return GConfig->GetBool( Model->GetConfigSection() , *KeyName, Value, Model->GetConfigIni() ) ? Value : DefaultValue;
		}
	}

	int32 FLaunchExtensionInstance::GetConfigInteger( EConfig Config, const TCHAR* Name, int32 DefaultValue ) const
	{
		FString KeyName = GetConfigKeyName(Config, Name);

		if (Config == EConfig::PerProfile)
		{
			const FString* ValuePtr = Profile->GetCustomStringProperties().Find( KeyName );
			return ValuePtr ? FCString::Atoi(ValuePtr->GetCharArray().GetData()) : DefaultValue;

		}
		else
		{
			int32 Value;
			return GConfig->GetInt( Model->GetConfigSection() , *KeyName, Value, Model->GetConfigIni() ) ? Value : DefaultValue;
		}
	}

	float FLaunchExtensionInstance::GetConfigFloat( EConfig Config, const TCHAR* Name, float DefaultValue ) const
	{
		FString KeyName = GetConfigKeyName(Config, Name);

		if (Config == EConfig::PerProfile)
		{
			const FString* ValuePtr = Profile->GetCustomStringProperties().Find( KeyName );
			return ValuePtr ? FCString::Atof(ValuePtr->GetCharArray().GetData()) : DefaultValue;

		}
		else
		{
			float Value;
			return GConfig->GetFloat( Model->GetConfigSection() , *KeyName, Value, Model->GetConfigIni() ) ? Value : DefaultValue;
		}
	}


	void FLaunchExtensionInstance::SetConfigString( EConfig Config, const TCHAR* Name, const FString& Value ) const
	{
		FString KeyName = GetConfigKeyName(Config, Name);

		if (Config == EConfig::PerProfile)
		{
			Profile->GetCustomStringProperties().Add(KeyName, Value);
			BroadcastPropertyChanged();
		}
		else
		{
			GConfig->SetString( Model->GetConfigSection(), *KeyName, *Value, Model->GetConfigIni() );
		}
	}

	void FLaunchExtensionInstance::SetConfigBool( EConfig Config, const TCHAR* Name, const bool& Value ) const
	{
		FString KeyName = GetConfigKeyName(Config, Name);

		if (Config == EConfig::PerProfile)
		{
			Profile->GetCustomBoolProperties().Add(KeyName, Value);
			BroadcastPropertyChanged();
		}
		else
		{
			GConfig->SetBool( Model->GetConfigSection() , *KeyName, Value, Model->GetConfigIni() );
		}
	}

	void FLaunchExtensionInstance::SetConfigInteger( EConfig Config, const TCHAR* Name, const int32& Value ) const
	{
		FString KeyName = GetConfigKeyName(Config, Name);

		if (Config == EConfig::PerProfile)
		{
			Profile->GetCustomStringProperties().Add(KeyName, ::LexToString(Value) );
			BroadcastPropertyChanged();
		}
		else
		{
			GConfig->SetInt( Model->GetConfigSection() , *KeyName, Value, Model->GetConfigIni() );
		}
	}

	void FLaunchExtensionInstance::SetConfigFloat( EConfig Config, const TCHAR* Name, const float& Value ) const
	{
		FString KeyName = GetConfigKeyName(Config, Name);

		if (Config == EConfig::PerProfile)
		{
			Profile->GetCustomStringProperties().Add(KeyName, ::LexToString(Value) );
			BroadcastPropertyChanged();
		}
		else
		{
			GConfig->SetFloat( Model->GetConfigSection() , *KeyName, Value, Model->GetConfigIni() );
		}
	}

	FString FLaunchExtensionInstance::GetConfigKeyName( EConfig Config, const TCHAR* Name ) const
	{
		switch (Config)
		{
			case EConfig::PerProfile:
			case EConfig::User_Common:
			{
				return FString::Printf(TEXT("%s.%s"), Extension->GetInternalName(), Name );
			}
			break;

			case EConfig::User_PerProfile:
			{
				FGuid ProfileId = Profile->GetId();
				return FString::Printf(TEXT("%s.%s.%s"), Extension->GetInternalName(), *ProfileId.ToString(), Name );
			}
			break;
		}

		checkNoEntry();
		return Name;
	}

	void FLaunchExtensionInstance::BroadcastPropertyChanged() const
	{
		PropertyChangedDelegate.Broadcast();
	}

	void FLaunchExtensionInstance::RequestTreeRefresh()
	{
		OwnerTreeData.RequestTreeRefresh();
	}

	FLaunchProfileTreeNode& FLaunchExtensionInstance::AddDefaultHeading(ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData) const
	{
		return AddDefaultHeading(ProfileTreeData, Extension->GetDisplayName());
	}

	FLaunchProfileTreeNode& FLaunchExtensionInstance::AddDefaultHeading(ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData, FText OverrideDisplayName) const
	{
		return ProfileTreeData.AddHeading(Extension->GetInternalName(), OverrideDisplayName, GetHeadingSortOrder() );
	}




	FUATCommandLaunchExtensionInstance::FUATCommandLaunchExtensionInstance( FArgs& InArgs )
		: FLaunchExtensionInstance(InArgs)
	{
	}

	void FUATCommandLaunchExtensionInstance::InternalInitialize()
	{
		ILauncherProfileUATCommandPtr UATCommand = GetUATCommand();
		if (UATCommand.IsValid())
		{
			OnUATCommandAdded(UATCommand.ToSharedRef());
			UATCommand->SetOrder(GetUATCommandOrder());
		}
	}

	void FUATCommandLaunchExtensionInstance::OnAdded()
	{
		ILauncherProfileUATCommandRef UATCommand = GetProfile()->FindOrAddUATCommand(*GetUATCommandInternalName());
		OnUATCommandAdded(UATCommand);
		UATCommand->SetOrder(GetUATCommandOrder());
		BroadcastPropertyChanged();
	}
	void FUATCommandLaunchExtensionInstance::OnRemoved()
	{
		ILauncherProfileUATCommandPtr ExistingUATCommand = GetUATCommand();
		if (ExistingUATCommand.IsValid())
		{
			OnUATCommandRemoved(ExistingUATCommand.ToSharedRef());
			GetProfile()->RemoveUATCommand(*GetUATCommandInternalName());
		}
		BroadcastPropertyChanged();
	}

	bool FUATCommandLaunchExtensionInstance::IsUATCommandActive() const
	{
		return GetUATCommand() != nullptr;
	}

	ILauncherProfileUATCommandPtr FUATCommandLaunchExtensionInstance::GetUATCommand() const
	{
		return GetProfile()->GetUATCommand(*GetUATCommandInternalName());
	}


	bool FUATCommandLaunchExtensionInstance::CustomizeUATCommandLine( const ILauncherProfileUATCommandRef& InUATCommand, FString& InOutCommandLine )
	{
		if (InUATCommand == GetUATCommand())
		{
			CustomizeUATCommandLine(InOutCommandLine);
			return true;
		}

		return false;
	}









	FAutomatedTestLaunchExtensionInstance::FAutomatedTestLaunchExtensionInstance( FArgs& InArgs )
		: FLaunchExtensionInstance(InArgs)
	{
	}

	void FAutomatedTestLaunchExtensionInstance::InternalInitialize()
	{
		ILauncherProfileAutomatedTestPtr AutomatedTest = GetTest();
		if (AutomatedTest.IsValid())
		{
			OnTestAdded(AutomatedTest.ToSharedRef());

			int32 Order = GetTestOrder();
			check(Order > 0);
			AutomatedTest->SetOrder(Order);
		}
	}


	void FAutomatedTestLaunchExtensionInstance::OnAdded()
	{
		ILauncherProfileAutomatedTestRef AutomatedTest = GetProfile()->FindOrAddAutomatedTest(*GetTestInternalName());
		OnTestAdded(AutomatedTest);

		int32 Order = GetTestOrder();
		check(Order > 0);
		AutomatedTest->SetOrder(Order);

		BroadcastPropertyChanged();

	}

	void FAutomatedTestLaunchExtensionInstance::OnRemoved()
	{
		ILauncherProfileAutomatedTestPtr ExistingAutomatedTest = GetTest();
		if (ExistingAutomatedTest.IsValid())
		{
			OnTestRemoved(ExistingAutomatedTest.ToSharedRef());
			GetProfile()->RemoveAutomatedTest(*GetTestInternalName());
		}
		BroadcastPropertyChanged();
	}

	bool FAutomatedTestLaunchExtensionInstance::IsTestActive() const
	{
		return GetTest() != nullptr;
	}

	ILauncherProfileAutomatedTestPtr FAutomatedTestLaunchExtensionInstance::GetTest() const
	{
		return GetProfile()->GetAutomatedTest(*GetTestInternalName());
	}


	bool FAutomatedTestLaunchExtensionInstance::CustomizeAutomatedTestCommandLine( const ILauncherProfileAutomatedTestRef& InAutomatedTest, FString& InOutCommandLine )
	{
		if (InAutomatedTest == GetTest())
		{
			CustomizeAutomatedTestCommandLine(InOutCommandLine);
			return true;
		}

		return false;
	}
}

#undef LOCTEXT_NAMESPACE
