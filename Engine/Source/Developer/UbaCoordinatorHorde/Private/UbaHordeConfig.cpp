// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaHordeConfig.h"
#include "UbaHordeMetaClient.h"

#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "XmlParser.h"


const TCHAR* FUbaHordeConfig::ClusterDefault = TEXT("default");
const TCHAR* FUbaHordeConfig::ClusterAuto = TEXT("_auto");

UBACOORDINATORHORDE_API const FString& FUbaHordeConfig::GetHordePool() const
{
	if (!OverrideHordePool.IsEmpty())
	{
		return OverrideHordePool;
	}
#if PLATFORM_WINDOWS
	if (!WindowsHordePool.IsEmpty())
	{
		return WindowsHordePool;
	}
#endif
#if PLATFORM_MAC
	if (!MacHordePool.IsEmpty())
	{
		return MacHordePool;
	}
#endif
#if PLATFORM_LINUX
	if (!LinuxHordePool.IsEmpty())
	{
		return LinuxHordePool;
	}
#endif
	return DefaultHordePool;
}

bool FUbaHordeConfig::ParseConfigFromXmlFile(const TCHAR* InBuildConfigFilename)
{
	FXmlFile XmlFile;
	if (!XmlFile.LoadFile(InBuildConfigFilename))
	{
		return false;
	}

	static const FString ConfigurationTag(TEXT("Configuration"));
	static const FString BuildConfigurationTag(TEXT("BuildConfiguration"));
	static const FString AllowUBAExecutorTag(TEXT("bAllowUBAExecutor"));
	static const FString MaxParallelActionsTag(TEXT("MaxParallelActions"));
	static const FString HordeTag(TEXT("Horde"));
	static const FString UbaDisabledTag(TEXT("bDisableHorde"));
	static const FString ServerTag(TEXT("Server"));
	static const FString ConnectionModeTag(TEXT("ConnectionMode"));
	static const FString EncryptionTag(TEXT("Encryption"));
	static const FString ClusterTag(TEXT("Cluster"));
	static const FString DefaultPoolTag(TEXT("Pool"));
	static const FString MacPoolTag(TEXT("MacPool"));
	static const FString UBASentryUrlTag(TEXT("UBASentryUrl"));

	const FXmlNode* ConfigurationNode = XmlFile.GetRootNode();
	if (ConfigurationNode == nullptr || ConfigurationNode->GetTag() != ConfigurationTag)
	{
		return false;
	}

	if (const FXmlNode* BuildConfigurationNode = ConfigurationNode->FindChildNode(BuildConfigurationTag))
	{
		/*if (const FXmlNode* AllowUBAExecutorNode = BuildConfigurationNode->FindChildNode(AllowUBAExecutorTag))
		{
			//@todo-laura.hermanns: Once shader compiler and UBT are menat to use the same configuration source to enable UBA, make use of this XML tag
		}*/
		if (const FXmlNode* MaxParallelActionsNode = BuildConfigurationNode->FindChildNode(MaxParallelActionsTag))
		{
			MaxParallelActions = FCString::Atoi(*MaxParallelActionsNode->GetContent());
		}
	}

	if (const FXmlNode* HordeNode = ConfigurationNode->FindChildNode(HordeTag))
	{
		if (const FXmlNode* UbaDisabledNode = HordeNode->FindChildNode(UbaDisabledTag))
		{
			if (UbaDisabledNode->GetContent() == TEXT("true"))
			{
				HordeEnabled = EUbaHordeEnabledMode::Disabled;
			}
		}
		if (const FXmlNode* DefaultPoolNode = HordeNode->FindChildNode(DefaultPoolTag))
		{
			DefaultHordePool = DefaultPoolNode->GetContent();
		}
		if (const FXmlNode* MacPoolNode = HordeNode->FindChildNode(MacPoolTag))
		{
			MacHordePool = MacPoolNode->GetContent();
		}
		if (const FXmlNode* ServerNode = HordeNode->FindChildNode(ServerTag))
		{
			HordeServer = ServerNode->GetContent();
		}
		if (const FXmlNode* ConnectionModeNode = HordeNode->FindChildNode(ConnectionModeTag))
		{
			LexFromString(HordeConnectionMode, *ConnectionModeNode->GetContent());
		}
		if (const FXmlNode* EncryptionNode = HordeNode->FindChildNode(EncryptionTag))
		{
			LexFromString(HordeEncryption, *EncryptionNode->GetContent());
		}
		if (const FXmlNode* ClusterNode = HordeNode->FindChildNode(ClusterTag))
		{
			HordeCluster = ClusterNode->GetContent();
		}
		if (const FXmlNode* UBASentryUrlNode = HordeNode->FindChildNode(UBASentryUrlTag))
		{
			UbaSentryUrl = UBASentryUrlNode->GetContent();
		}
	}

	return true;
}

static bool GetConfigIdentifier(FConfigCacheIni& Config, const TCHAR* Section, const TCHAR* Key, FString& Value, const FString& Filename)
{
	if (Config.GetString(Section, Key, Value, Filename))
	{
		// Trim comments from string if this string was specified as 'Enabled=True ; False' instead of 'Enabled="True" ; False'
		const int32 CommentPosition = Value.Find(TEXT(";"));
		if (CommentPosition != INDEX_NONE)
		{
			Value.LeftInline(CommentPosition);
			Value.TrimCharInline(TEXT(' '), nullptr);
		}
		return true;
	}
	return false;
}

void FUbaHordeConfig::ParseConfigFromIniFile()
{
	GConfig->GetString(TEXT("Horde"), TEXT("ServerUrl"), HordeServer, GEngineIni);
	GConfig->GetString(TEXT("Horde"), TEXT("UbaToken"), HordeToken, GEngineIni);
	GConfig->GetString(TEXT("Horde"), TEXT("UbaPool"), DefaultHordePool, GEngineIni);
	GConfig->GetString(TEXT("Horde"), TEXT("UbaLinuxPool"), LinuxHordePool, GEngineIni);
	GConfig->GetString(TEXT("Horde"), TEXT("UbaMacPool"), MacHordePool, GEngineIni);
	GConfig->GetString(TEXT("Horde"), TEXT("UbaWindowsPool"), WindowsHordePool, GEngineIni);
	GConfig->GetString(TEXT("Horde"), TEXT("UbaCluster"), HordeCluster, GEngineIni);
	GConfig->GetString(TEXT("Horde"), TEXT("UbaLocalHost"), HordeHost, GEngineIni);
	GConfig->GetInt(TEXT("Horde"), TEXT("MaxCores"), HordeMaxCores, GEngineIni);
	GConfig->GetBool(TEXT("Horde"), TEXT("UbaAllowWine"), bHordeAllowWine, GEngineIni);

	FString UbaConnectionModeString;
	if (GConfig->GetString(TEXT("Horde"), TEXT("UbaConnectionMode"), UbaConnectionModeString, GEngineIni))
	{
		LexFromString(HordeConnectionMode, *UbaConnectionModeString);
	}

	FString UbaEncryptionString;
	if (GConfig->GetString(TEXT("Horde"), TEXT("UbaEncryption"), UbaEncryptionString, GEngineIni))
	{
		LexFromString(HordeEncryption, *UbaEncryptionString);
	}

	GConfig->GetString(TEXT("Horde"), TEXT("UbaSentryUrl"), UbaSentryUrl, GEngineIni);

	//@todo-laura.hermanns: This is for compatibility reasons with the build farm
	FString UbaEnabledString;
	if (GetConfigIdentifier(*GConfig, TEXT("UbaController"), TEXT("Enabled"), UbaEnabledString, GEngineIni))
	{
		LexFromString(HordeEnabled, *UbaEnabledString);
	}
}

static bool ParseCmdLineBoolean(const TCHAR* CmdLine, const TCHAR* Parameter, bool& bOutValue)
{
	if (FParse::Param(CmdLine, Parameter))
	{
		FString ArgumentStringValue;
		if (FParse::Value(CmdLine, *FString::Printf(TEXT("%s="), Parameter), ArgumentStringValue))
		{
			bOutValue = ArgumentStringValue != TEXT("false") && ArgumentStringValue != TEXT("0");
		}
		else
		{
			bOutValue = true;
		}
		return true;
	}
	return false;
}

template <typename T>
static bool ParseCmdLineEnum(const TCHAR* CmdLine, const TCHAR* Parameter, T& OutValue)
{
	FString ArgumentStringValue;
	if (FParse::Value(CmdLine, Parameter, ArgumentStringValue))
	{
		LexFromString(OutValue, *ArgumentStringValue);
		return true;
	}
	return false;
}

void FUbaHordeConfig::ParseConfigFromCommandline(const TCHAR* CmdLine)
{
	FParse::Value(CmdLine, TEXT("UBAHorde="), HordeServer);
	FParse::Value(CmdLine, TEXT("UBAHordeToken="), HordeToken);
	FParse::Value(CmdLine, TEXT("UBAHordePool="), OverrideHordePool);
	ParseCmdLineBoolean(CmdLine, TEXT("UBAHordeAllowWine"), bHordeAllowWine);
	FParse::Value(CmdLine, TEXT("UBAHordeMaxCores="), HordeMaxCores);
	FParse::Value(CmdLine, TEXT("UBAHordeHost="), HordeHost);
	FParse::Value(CmdLine, TEXT("UBAHordeCluster="), HordeCluster);
	ParseCmdLineEnum(CmdLine, TEXT("UBAHordeConnectionMode="), HordeConnectionMode);
	ParseCmdLineEnum(CmdLine, TEXT("UBAHordeEncryption="), HordeEncryption);
	FParse::Value(CmdLine, TEXT("UBASentryUrl="), UbaSentryUrl);
	if (FParse::Param(CmdLine, TEXT("UBADisableHorde")))
	{
		HordeEnabled = EUbaHordeEnabledMode::Disabled;
	}
	else if (FParse::Param(CmdLine, TEXT("UBAEnableHorde")))
	{
		HordeEnabled = EUbaHordeEnabledMode::Enabled;
	}

	FParse::Value(CmdLine, TEXT("MaxParallelActions="), MaxParallelActions);
	if (FParse::Param(CmdLine, TEXT("ExclusiveRemoteShaderCompiling")))
	{
		MaxParallelActions = 0; // -ExclusiveRemoteShaderCompiling overrides -MaxParallelActions
	}
}

// Matches same list of XML files to parse the configuration from as in XmlConfig.cs
static TArray<FString> GetBuildConfigFilePaths()
{
	//	"C:\ProgramData\Unreal Engine\UnrealBuildTool\BuildConfiguration.xml"
	const TCHAR* UEFolderName = TEXT("Unreal Engine");
	const TCHAR* UBTFolderName = TEXT("UnrealBuildTool");
	const TCHAR* BuildConfigFilename = TEXT("BuildConfiguration.xml");

	TArray<FString> OutPaths;

	// Skip all the config files under the Engine folder if it's an installed build
	if (!FApp::IsEngineInstalled())
	{
		// Check for the engine config file under /Engine/Programs/NotForLicensees/UnrealBuildTool
		OutPaths.Add(FPaths::Combine(FPaths::EngineDir(), TEXT("Restricted"), TEXT("NotForLicensees"), TEXT("Programs"), UBTFolderName, BuildConfigFilename));

		// Check for the engine user config file under /Engine/Saved/UnrealBuildTool
		OutPaths.Add(FPaths::Combine(FPaths::EngineDir(), TEXT("Saved"), UBTFolderName, BuildConfigFilename));
	}

	// Check for the global config file under ProgramData/Unreal Engine/UnrealBuildTool
	const FString ProgramDataFolder = FPlatformProcess::GetApplicationSettingsDir(FPlatformProcess::ApplicationSettingsContext{ FPlatformProcess::ApplicationSettingsContext::Context::ApplicationSpecific, /*bIsEpic:*/ false });
	if (!ProgramDataFolder.IsEmpty())
	{
		OutPaths.Add(FPaths::Combine(ProgramDataFolder, UEFolderName, UBTFolderName, BuildConfigFilename));
	}

	// Check for the global config file under AppData/Unreal Engine/UnrealBuildTool (Roaming)
	const FString AppDataFolder = FPlatformProcess::GetApplicationSettingsDir(FPlatformProcess::ApplicationSettingsContext{ FPlatformProcess::ApplicationSettingsContext::Context::RoamingUser, /*bIsEpic:*/ false });
	if (!AppDataFolder.IsEmpty())
	{
		OutPaths.Add(FPaths::Combine(AppDataFolder, UEFolderName, UBTFolderName, BuildConfigFilename));
	}

	// Check for the global config file under LocalAppData/Unreal Engine/UnrealBuildTool
	if (const TCHAR* LocalAppDataFolder = FPlatformProcess::UserSettingsDir())
	{
		OutPaths.Add(FPaths::Combine(LocalAppDataFolder, UEFolderName, UBTFolderName, BuildConfigFilename));
	}

	// Check for the global config file under My Documents/Unreal Engine/UnrealBuildTool
	if (const TCHAR* PersonalFolder = FPlatformProcess::UserDir())
	{
		OutPaths.Add(FPaths::Combine(PersonalFolder, UEFolderName, UBTFolderName, BuildConfigFilename));
	}

	return OutPaths;
}

/**
 * Reads the UBA / Horde configuration in the following order :
 *  1. From a list of BuildConfiguration.xml files (in application settings and user folders)
 *  2. From BaseEngine.ini configuration files under [Horde] section
 *  3. From command line argument (e.g. -UBAHorde=...)
 */
void FUbaHordeConfig::Initialize()
{
	// Read configurations from BuildConfiguration.xml files
	for (const FString& ConfigFilePath : GetBuildConfigFilePaths())
	{
		if (ParseConfigFromXmlFile(*ConfigFilePath))
		{
			UE_LOG(LogUbaHorde, Verbose, TEXT("Read UBA/Horde settings from %s"), *ConfigFilePath);
		}
	}

	// Override configuration entries by their configuration INI files
	ParseConfigFromIniFile();

	// Override configuration entries by their command line arguments
	ParseConfigFromCommandline(FCommandLine::Get());

	// If connection mode is "realy"-mode, encryption is implied and we use AES since UbaController does not support SSL/TLS yet
	if (HordeConnectionMode == EUbaHordeConnectionMode::Relay && HordeEncryption == EUbaHordeEncryption::None)
	{
		HordeEncryption = EUbaHordeEncryption::AES;
	}

	if (IsHordeEnabled())
	{
		UE_LOG(
			LogUbaHorde, Display,
			TEXT("UBA/Horde Configuration:")
			TEXT("\n  Server:            %s")
			TEXT("\n  Pool:              %s")
			TEXT("\n  Condition:         %s")
			TEXT("\n  Cluster:           %s")
			TEXT("\n  Host:              %s")
			TEXT("\n  MaxCores:          %d")
			TEXT("\n  Allow Wine:        %s")
			TEXT("\n  Mode:              %s")
			TEXT("\n  Encryption:        %s")
			, *HordeServer
			, *GetHordePool()
			, *HordeCondition
			, *HordeCluster
			, *HordeHost
			, HordeMaxCores
			, bHordeAllowWine ? TEXT("Yes") : TEXT("No")
			, LexToString(HordeConnectionMode)
			, LexToString(HordeEncryption)
		);
	}
	else
	{
		UE_LOG(LogUbaHorde, Display, TEXT("UBA/Horde Configuration: Not Enabled"));
	}
}

UBACOORDINATORHORDE_API bool FUbaHordeConfig::IsHordeEnabled() const
{
	return HordeEnabled == EUbaHordeEnabledMode::Enabled || (HordeEnabled == EUbaHordeEnabledMode::EnabledForBuildMachineOnly && GIsBuildMachine);
}

UBACOORDINATORHORDE_API const FUbaHordeConfig& FUbaHordeConfig::Get()
{
	static FUbaHordeConfig Config;
	static FRWLock InitializedLock;
	static bool bInitialized = false;

	{
		FRWScopeLock LockGuard(InitializedLock, FRWScopeLockType::SLT_ReadOnly);
		if (bInitialized)
		{
			return Config;
		}
	}

	{
		FRWScopeLock LockGuard(InitializedLock, FRWScopeLockType::SLT_Write);
		if (!bInitialized)
		{
			Config.Initialize();
			bInitialized = true;
		}
	}

	return Config;
}

UBACOORDINATORHORDE_API const TCHAR* LexToString(EUbaHordeConnectionMode InConnectionMode)
{
	switch (InConnectionMode)
	{
	case EUbaHordeConnectionMode::Direct:	return TEXT("direct");
	case EUbaHordeConnectionMode::Tunnel:	return TEXT("tunnel");
	case EUbaHordeConnectionMode::Relay:	return TEXT("relay");
	}
	return TEXT("");
}

UBACOORDINATORHORDE_API bool LexFromString(EUbaHordeConnectionMode& OutConnectionMode, const TCHAR* InString)
{
	if (FCString::Stricmp(InString, TEXT("direct")) == 0)
	{
		OutConnectionMode = EUbaHordeConnectionMode::Direct;
	}
	else if (FCString::Stricmp(InString, TEXT("tunnel")) == 0)
	{
		OutConnectionMode = EUbaHordeConnectionMode::Tunnel;
	}
	else if (FCString::Stricmp(InString, TEXT("relay")) == 0)
	{
		OutConnectionMode = EUbaHordeConnectionMode::Relay;
	}
	else
	{
		return false;
	}
	return true;
}

UBACOORDINATORHORDE_API const TCHAR* LexToString(EUbaHordeEncryption InTransportEncrypted)
{
	switch (InTransportEncrypted)
	{
	case EUbaHordeEncryption::None:	break;
	case EUbaHordeEncryption::AES: return TEXT("aes");
	}
	return TEXT("");
}

UBACOORDINATORHORDE_API bool LexFromString(EUbaHordeEncryption& OutEncryption, const TCHAR* InString)
{
	if (FCString::Stricmp(InString, TEXT("NONE")) == 0)
	{
		OutEncryption = EUbaHordeEncryption::None;
	}
	else if (FCString::Stricmp(InString, TEXT("AES")) == 0)
	{
		OutEncryption = EUbaHordeEncryption::AES;
	}
	else
	{
		return false;
	}
	return true;
}

UBACOORDINATORHORDE_API const TCHAR* LexToString(EUbaHordeEnabledMode InEnabledMode)
{
	switch (InEnabledMode)
	{
	case EUbaHordeEnabledMode::Enabled: return TEXT("True");
	case EUbaHordeEnabledMode::Disabled: return TEXT("False");
	case EUbaHordeEnabledMode::EnabledForBuildMachineOnly: return TEXT("BuildMachineOnly");
	}
	return TEXT("");
}

UBACOORDINATORHORDE_API bool LexFromString(EUbaHordeEnabledMode& OutEnabledMode, const TCHAR* InString)
{
	if (FCString::Stricmp(InString, TEXT("True")) == 0)
	{
		OutEnabledMode = EUbaHordeEnabledMode::Enabled;
	}
	else if (FCString::Stricmp(InString, TEXT("False")) == 0)
	{
		OutEnabledMode = EUbaHordeEnabledMode::Disabled;
	}
	else if (FCString::Stricmp(InString, TEXT("BuildMachineOnly")) == 0)
	{
		OutEnabledMode = EUbaHordeEnabledMode::EnabledForBuildMachineOnly;
	}
	else
	{
		return false;
	}
	return true;
}


