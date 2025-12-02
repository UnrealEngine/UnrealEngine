// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extension/LaunchExtension.h"
#include "Model/ProjectLauncherModel.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Misc/Parse.h"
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
	static FCriticalSection GExtensionsCS;
	static std::atomic<bool> GExtensionsDestroyed = false;


	void ShutdownLaunchExtensions()
	{
		if (!GExtensionsDestroyed)
		{
			GExtensions.Reset();
			GExtensionInstances.Reset();

			GExtensionsDestroyed = true;
		}
	}


	void RegisterExtension( TSharedRef<FLaunchExtension> Extension )
	{
		check(!GExtensionsDestroyed);

		FScopeLock Lock(&GExtensionsCS);
		GExtensions.Add(Extension);
	}

	void UnregisterExtension( TSharedRef<FLaunchExtension> Extension )
	{
		if (!GExtensionsDestroyed)
		{
			FScopeLock Lock(&GExtensionsCS);
			GExtensions.Remove(Extension);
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
	}



	TArray<TSharedPtr<FLaunchExtensionInstance>> FLaunchExtension::CreateExtensionInstancesForProfile( ILauncherProfileRef InProfile, TSharedRef<FModel> InModel, FLaunchProfileTreeData& OwnerTreeData )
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

		// look up the default profile
		ILauncherProfileRef DefaultProfile = InModel->IsBasicLaunchProfile(InProfile) ? InModel->GetDefaultBasicLaunchProfile() : InModel->GetDefaultCustomLaunchProfile();

		// attempt to instantiate all extensions
		TArray<TSharedPtr<FLaunchExtensionInstance>> Result;
		for (TSharedPtr<FLaunchExtension> Extension : Extensions)
		{
			FLaunchExtensionInstance::FArgs Args
			{
				.Profile = InProfile,
				.DefaultProfile = DefaultProfile,
				.Model = InModel,
				.Extension = Extension.ToSharedRef(),
				.OwnerTreeData = OwnerTreeData,
			};

			TSharedPtr<FLaunchExtensionInstance> ExtensionInstance = Extension->CreateInstanceForProfile(Args);
			if (ExtensionInstance.IsValid())
			{
				ExtensionInstance->InternalInitialize();
				Result.Add(ExtensionInstance);
			}
		}

		// record the extension instances for the this profile
		{
			FScopeLock Lock(&GExtensionsCS);
			GExtensionInstances.Add(InProfile.ToSharedPtr(), Result);
		}
		return Result;
	}




	// common menu locations
	namespace
	{
		static const TCHAR* DefaultSectionName = TEXT("Common");
		static const FText DefaultSectionDisplayName = LOCTEXT("CommonSectionName","General Extensions");
	}

	const FLaunchExtensionInstance::FExtensionsMenuEntry FLaunchExtensionInstance::FExtensionsMenuEntry::None =
	{
		.Type = FLaunchExtensionInstance::FExtensionsMenuEntry::Type_None,
	};

	const FLaunchExtensionInstance::FExtensionsMenuEntry FLaunchExtensionInstance::FExtensionsMenuEntry::Default =
	{
		.SectionName = DefaultSectionName,
		.SectionDisplayName = DefaultSectionDisplayName,
		.Type = FLaunchExtensionInstance::FExtensionsMenuEntry::Type_Section,
	};

	const FLaunchExtensionInstance::FExtensionsMenuEntry FLaunchExtensionInstance::FExtensionsMenuEntry::OwnSection =
	{
		.Type = FLaunchExtensionInstance::FExtensionsMenuEntry::Type_Section,
	};

	const FLaunchExtensionInstance::FExtensionsMenuEntry FLaunchExtensionInstance::FExtensionsMenuEntry::Deprecated =
	{
		.SectionName = DefaultSectionName,
		.SubmenuName = TEXT("Deprecated"),
		.SectionDisplayName = DefaultSectionDisplayName,
		.SubmenuDisplayName = LOCTEXT("DeprecatedSubmenu", "Deprecated"),
		.Type = FLaunchExtensionInstance::FExtensionsMenuEntry::Type_SubMenu,
	};

	const FLaunchExtensionInstance::FExtensionsMenuEntry FLaunchExtensionInstance::FExtensionsMenuEntry::AutomatedTests =
	{
		.SectionName = DefaultSectionName,
		.SubmenuName = TEXT("AutomatedTests"),
		.SectionDisplayName = DefaultSectionDisplayName,
		.SubmenuDisplayName = LOCTEXT("AutotestMenuSubMenu", "Automated Tests"),
		.Type = FLaunchExtensionInstance::FExtensionsMenuEntry::Type_SubMenu,
	};


	const FLaunchExtensionInstance::FExtensionsMenuEntry FLaunchExtensionInstance::FExtensionsMenuEntry::UATCommands =
	{
		.SectionName = DefaultSectionName,
		.SubmenuName = TEXT("UATCommands"),
		.SectionDisplayName = DefaultSectionDisplayName,
		.SubmenuDisplayName = LOCTEXT("UATCommandsSubMenu", "More Buid Steps"),
		.Type = FLaunchExtensionInstance::FExtensionsMenuEntry::Type_SubMenu,
	};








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
		FString CommandLine = GetCommandLine();

		// InParameter is -Key=
		FString ParamValue;
		if (FParse::Value(*CommandLine, *InParameter, ParamValue, false))
		{
			return ParamValue;
		}

		// InParameter is -Key=Value
		FString ParamKey;
		if (InParameter.Split(TEXT("="), &ParamKey, &ParamValue))
		{
			ParamKey += TEXT("=");
			if (FParse::Value(*CommandLine, *ParamKey, ParamValue, false))
			{
				return ParamValue;
			}
		}

		return FString();
	}

	bool FLaunchExtensionInstance::UpdateParameterValue( const FString& InParameter, const FString& NewValue )
	{
		FString ParamKey, ParamValue;
		if (InParameter.Split(TEXT("="), &ParamKey, &ParamValue))
		{
			RemoveParameter(InParameter);

			FString NewParameter = ParamKey + "=" + NewValue;
			AddParameter(NewParameter);
			return true;
		}

		return false;

	}



	FString FLaunchExtensionInstance::GetFinalParameter( const FString& InParameter ) const
	{
		FString CommandLine = GetCommandLine();

		// get the parameter's key & value
		FString ParamName, ParamValue;
		bool bParameterHasValue = InParameter.Split(TEXT("="), &ParamName, &ParamValue);
		if (!bParameterHasValue)
		{
			ParamName = InParameter;
		}

		// the parameter's value may have been added or alterered - return how it is now
		FString ParamKey = ParamName + TEXT("=");
		if (FParse::Value(*CommandLine, *ParamKey, ParamValue, false))
		{
			return ParamKey + ParamValue;
		}
		
		// the parameter may not have a value or it has been removed - return how it is now
		FString Param = ParamName;
		if (Param.RemoveFromStart(TEXT("-")) && FParse::Param(*CommandLine, *Param))
		{
			return ParamName;
		}

		// return the parameter as-is
		return InParameter;
	}

	void FLaunchExtensionInstance::AddParameter( const FString& InParameter )
	{
		FString CommandLine = GetCommandLine() + TEXT(" ") + InParameter;
		SetCommandLine(CommandLine);
	}

	void FLaunchExtensionInstance::RemoveParameter( const FString& InParameter )
	{
		if (TryRemoveParameterGroup(InParameter))
		{
			return;
		}

		FString Parameter = GetFinalParameter(InParameter);
		FString CommandLine = GetCommandLine();

		// first try to remove the parameter and the preceding space
		FString ParameterWithSpace = TEXT(" ") + Parameter;
		if (CommandLine.ReplaceInline(*ParameterWithSpace, TEXT(""), ESearchCase::IgnoreCase) > 0)
		{
			SetCommandLine(CommandLine);
			return;
		}

		// next try to remove the parameter with a trailing space
		ParameterWithSpace = Parameter + TEXT(" ");
		if (CommandLine.ReplaceInline(*ParameterWithSpace, TEXT(""), ESearchCase::IgnoreCase) > 0)
		{
			SetCommandLine(CommandLine);
			return;
		}

		// a little unexpected... just remove the parameter on its own
		if (CommandLine.ReplaceInline(*Parameter, TEXT(""), ESearchCase::IgnoreCase) > 0)
		{
			SetCommandLine(CommandLine);
			return;
		}
	}


	bool FLaunchExtensionInstance::IsParameterUsed( const FString& InParameter ) const
	{
		FString Parameter = GetFinalParameter(InParameter);
		return GetCommandLine().Contains(Parameter, ESearchCase::IgnoreCase);
	}

	void FLaunchExtensionInstance::SetParameterUsed( const FString& InParameter, bool bUsed )
	{
		bool bIsUsed = IsParameterUsed(InParameter);
		if (bIsUsed != bUsed)
		{
			if (bIsUsed)
			{
				RemoveParameter(InParameter);
			}
			else
			{
				AddParameter(InParameter);
			}
		}
	}


	bool FLaunchExtensionInstance::IsParameterGroup( const FString& InParameter ) const
	{
		// see if InParameter contains just a simple -Key=Value or -Param
		FString ParsedParameter = InParameter;
		FString ParamKey, ParamValue;
		if (InParameter.Split(TEXT("="), &ParamKey, &ParamValue))
		{
			ParamKey += TEXT("=");
			if (FParse::Value(*InParameter, *ParamKey, ParamValue, false))
			{
				ParsedParameter = ParamKey + ParamValue;
			}
		}
		
		return (ParsedParameter.TrimStartAndEnd() != InParameter.TrimStartAndEnd());
	}

	bool FLaunchExtensionInstance::TryRemoveParameterGroup( const FString& InParameter )
	{
		if (!IsParameterGroup(InParameter))
		{
			return false;
		}

		// it may contain a group - handle them separately
		const TCHAR* Ptr = InParameter.GetCharArray().GetData();
		FString SubParameter = FParse::Token(Ptr, false);
		while (!SubParameter.IsEmpty())
		{
			RemoveParameter(SubParameter);
			SubParameter = FParse::Token(Ptr, false);
		}

		return true;
	}
		



	void FLaunchExtensionInstance::MakeCommandLineSubmenu( FMenuBuilder& MenuBuilder)
	{
		auto ToggleParameter = [this]( FString Parameter )
		{
			if (IsParameterUsed(Parameter))
			{
				RemoveParameter(Parameter);
			}
			else
			{
				AddParameter(Parameter);
			}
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
						FIsActionChecked::CreateLambda( [this, Parameter]() { return IsParameterUsed(Parameter); } )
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

	void FLaunchExtensionInstance::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
	{
		MenuEntry = FExtensionsMenuEntry::Default;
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

	void FUATCommandLaunchExtensionInstance::MakeCustomExtensionSubmenu( FMenuBuilder& MenuBuilder )
	{
		auto ToggleUATCommandEnabled = [this]()
		{
			ILauncherProfileUATCommandPtr ExistingUATCommand = GetUATCommand();
			if (ExistingUATCommand.IsValid())
			{
				OnUATCommandRemoved(ExistingUATCommand.ToSharedRef());
				GetProfile()->RemoveUATCommand(*GetUATCommandInternalName());
			}
			else
			{
				ILauncherProfileUATCommandRef UATCommand = GetProfile()->FindOrAddUATCommand(*GetUATCommandInternalName());
				OnUATCommandAdded(UATCommand);
				UATCommand->SetOrder(GetUATCommandOrder());
			}

			BroadcastPropertyChanged();
		};

		MenuBuilder.AddMenuEntry(
			GetExtension()->GetDisplayName(),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda(ToggleUATCommandEnabled),
				FCanExecuteAction(),
				FIsActionChecked::CreateRaw(this, &FUATCommandLaunchExtensionInstance::IsUATCommandActive )
			),
			NAME_None,
			EUserInterfaceActionType::Check);
	}

	bool FUATCommandLaunchExtensionInstance::IsUATCommandActive() const
	{
		return GetUATCommand() != nullptr;
	}

	ILauncherProfileUATCommandPtr FUATCommandLaunchExtensionInstance::GetUATCommand() const
	{
		return GetProfile()->GetUATCommand(*GetUATCommandInternalName());
	}

	void FUATCommandLaunchExtensionInstance::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
	{
		MenuEntry = FExtensionsMenuEntry::UATCommands;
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

	void FAutomatedTestLaunchExtensionInstance::MakeCustomExtensionSubmenu( FMenuBuilder& MenuBuilder )
	{
		auto ToggleTestEnabled = [this]()
		{
			ILauncherProfileAutomatedTestPtr ExistingAutomatedTest = GetTest();
			if (ExistingAutomatedTest.IsValid())
			{
				OnTestRemoved(ExistingAutomatedTest.ToSharedRef());
				GetProfile()->RemoveAutomatedTest(*GetTestInternalName());
			}
			else
			{
				ILauncherProfileAutomatedTestRef AutomatedTest = GetProfile()->FindOrAddAutomatedTest(*GetTestInternalName());
				OnTestAdded(AutomatedTest);

				int32 Order = GetTestOrder();
				check(Order > 0);
				AutomatedTest->SetOrder(Order);
			}

			BroadcastPropertyChanged();
		};

		MenuBuilder.AddMenuEntry(
			GetExtension()->GetDisplayName(),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda(ToggleTestEnabled),
				FCanExecuteAction(),
				FIsActionChecked::CreateRaw(this, &FAutomatedTestLaunchExtensionInstance::IsTestActive )
			),
			NAME_None,
			EUserInterfaceActionType::Check);
	}

	bool FAutomatedTestLaunchExtensionInstance::IsTestActive() const
	{
		return GetTest() != nullptr;
	}

	ILauncherProfileAutomatedTestPtr FAutomatedTestLaunchExtensionInstance::GetTest() const
	{
		return GetProfile()->GetAutomatedTest(*GetTestInternalName());
	}

	void FAutomatedTestLaunchExtensionInstance::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
	{
		MenuEntry = FExtensionsMenuEntry::AutomatedTests;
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
