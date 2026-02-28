// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_ONLINEMCP
#include "ToolModes/OnlineToolMode.h"

#include "BuildPatchOnlineMcpModule.h"
#include "BuildPatchTool.h"
#include "BuildPatchToolVersion.h"
#include "Common/ManifestMetadataSerializer.h"
#include "Common/MetadataSerialiser.h"
#include "Common/DiffAbortThresholdArgument.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "ToolModes/HelpToolMode.h"
#include "ToolModes/ToolModesHelp.h"

template <class THelpProvider> class FOnlineHelpModeWrapper : public BuildPatchTool::IToolMode
{
public:
	FOnlineHelpModeWrapper(BuildPatchTool::EReturnCode InReturnCode)
		: HelpProvider(new BuildPatchTool::THelpToolMode<THelpProvider>())
		, ReturnCode(InReturnCode)
	{

	}

	virtual BuildPatchTool::EReturnCode Execute() override
	{
		if (ReturnCode != BuildPatchTool::EReturnCode::OK)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("ERROR: No mode was detected on the commandline, please check the provided args. You can use -help for information on available modes."));
			UE_LOG(LogBuildPatchTool, Display, TEXT(""));
		}
		HelpProvider->Execute();
		return ReturnCode;
	}

private:
	TUniquePtr<BuildPatchTool::IToolMode> HelpProvider;
	BuildPatchTool::EReturnCode ReturnCode;
};

BuildPatchTool::EReturnCode ToBuildPatchToolReturnCode(EOnlineModeError RunError)
{
	switch (RunError)
	{
		case EOnlineModeError::NoError:
			return BuildPatchTool::EReturnCode::OK;
			break;
		case EOnlineModeError::OnlineMcpError:
			return BuildPatchTool::EReturnCode::OnlineMcpError;
			break;
		case EOnlineModeError::ToolFailure:
			return BuildPatchTool::EReturnCode::ToolFailure;
			break;
		case EOnlineModeError::DirectoryNotFound:
			return BuildPatchTool::EReturnCode::DirectoryNotFound;
			break;
		case EOnlineModeError::FileNotFound:
			return BuildPatchTool::EReturnCode::FileNotFound;
			break;
		case EOnlineModeError::ArgumentProcessingError:
			return BuildPatchTool::EReturnCode::ArgumentProcessingError;
			break;
		case EOnlineModeError::InvalidData:
			return BuildPatchTool::EReturnCode::InvalidData;
			break;
		default:
			check(false);
			return BuildPatchTool::EReturnCode::ToolFailure;
			break;
	}
}

template<class TMode> BuildPatchTool::EReturnCode ExecuteHelper(TMode& Mode, BuildPatchTool::EReturnCode OverrideReturnCode)
{
	if (BuildPatchTool::EReturnCode::OK != OverrideReturnCode)
	{
		return OverrideReturnCode;
	}
	EOnlineModeError RunError = Mode->Run();
	return ToBuildPatchToolReturnCode(RunError);
}

TArray<FString> GetAllowedCdns()
{
	TArray<FString> AllowedCdns;
	GConfig->GetArray(TEXT("Portal.DistributionOverrides"), TEXT("AllowedDistributionPoints"), AllowedCdns, GEngineIni);
	return AllowedCdns;
}

class FBinaryDeltaOptimiseToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FBinaryDeltaOptimizeHelp;

	FBinaryDeltaOptimiseToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FBinaryDeltaOptimiseConfig Config;
		if (!ProcessCommandLine(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}

		const bool bNeedToForceNonSignedUrls = Config.bForceSignedUrls.IsSet() && Config.bForceSignedUrls.GetValue() == false;
		// In all cases where we don't need to force non-signed urls, we need to create and set SignedUriProviders
		if (!bNeedToForceNonSignedUrls)
		{
			TArray<FString> AllowedCdns = GetAllowedCdns();
			FSignedUriProviderConfig SignedUriProviderConfigA{ Config.ArtifactIdA, Config.BuildVersionA, Config.ProductId, Config.OrganizationId, AllowedCdns, false };
			FSignedUriProviderConfig SignedUriProviderConfigB{ Config.ArtifactIdB, Config.BuildVersionB, Config.ProductId, Config.OrganizationId, AllowedCdns, false };

			Config.SignedUriProviderA = Configuration.BpMcpModule.CreateSignedUriProvider(SignedUriProviderConfigA);
			Config.SignedUriProviderB = Configuration.BpMcpModule.CreateSignedUriProvider(SignedUriProviderConfigB);
		}

		Mode = TUniquePtr<IBinaryDeltaOptimiseMode>(Configuration.BpMcpModule.CreateBinaryDeltaOptimiseMode(Configuration.BpsInterface, MoveTemp(Config)));
	}
public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}

	bool IsOnline() const override
	{
		return true;
	}

private:
	bool ProcessCommandLine(FBinaryDeltaOptimiseConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Config.Switch, Switches)
#define _PARSE_REQUIRED_SWITCH(Switch, ConfigSwitch, bExpect) \
		if (ParseSwitch(TEXT(#Switch "="), ConfigSwitch, Switches) != bExpect) \
		{ \
			UE_LOG(LogBuildPatchTool, Error, #Switch SENTENCE_END); \
			bParametersOk = false; \
		}
#define PARSE_REQUIRED_SWITCH(Switch) _PARSE_REQUIRED_SWITCH(Switch, Config.Switch, true)
#define PARSE_REQUIRED_SWITCH_WITH_ALIAS(Switch, Alias) _PARSE_REQUIRED_SWITCH(Switch, Config.Alias, true)
#define PARSE_UNEXPECTED_SWITCH(Switch) do{FString Switch##Temp; _PARSE_REQUIRED_SWITCH(Switch, Switch##Temp, false);}while(false)

		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		// If help is requested, the help mode wrapper should be used.
		if (ParseOption(TEXT("help"), Switches))
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		const bool bHasForceNonSignedUrlsFlag = ParseOption(TEXT("forcenonsignedurls"), Switches);
		const bool bHasForceSignedUrlsFlag = ParseOption(TEXT("forcesignedurls"), Switches);

		// Use only one of these arguments.
		if (bHasForceNonSignedUrlsFlag && bHasForceSignedUrlsFlag)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("The forcenonsignedurls and forcesignedurls arguments cannot be used simultaneously. Use only one of them."));
			return false;
		}

		if (bHasForceNonSignedUrlsFlag)
		{
			Config.bForceSignedUrls = false;
		}
		else if (bHasForceSignedUrlsFlag)
		{
			Config.bForceSignedUrls = true;
		}

#define SENTENCE_END TEXT(" is a required parameter used when uploading to Epic services.")
		bool bParametersOk = true;
		// Get all required online parameters, we allow the auth manager to report errors with required params for client secret.
		FString ArtifactId;
		PARSE_REQUIRED_SWITCH(OrganizationId);
		PARSE_REQUIRED_SWITCH(ProductId);
		PARSE_REQUIRED_SWITCH(BuildVersionA);
		PARSE_REQUIRED_SWITCH(BuildVersionB);
		PARSE_REQUIRED_SWITCH_WITH_ALIAS(ArtifactId, ArtifactIdA);
		PARSE_REQUIRED_SWITCH(CloudDir);
#undef SENTENCE_END
#define SENTENCE_END TEXT(" should not be used when uploading to Epic services.")
		// Check for params that should not have been provided for online mode.
		PARSE_UNEXPECTED_SWITCH(ManifestA);
		PARSE_UNEXPECTED_SWITCH(ManifestB);
		PARSE_UNEXPECTED_SWITCH(DownloadCloudDirectory);
		PARSE_UNEXPECTED_SWITCH(OutputChunkSize);
#undef SENTENCE_END
		if (!bParametersOk)
		{
			return false;
		}

		if (Config.CloudDir.IsEmpty() || Config.ArtifactIdA.IsEmpty() || Config.OrganizationId.IsEmpty() || Config.ProductId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("CloudDir, ArtifactId, OrganizationId, ProductId arguments can't be empty"));
			return false;
		}

		if (Config.BuildVersionA.IsEmpty() || Config.BuildVersionA.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersionA for BinaryDeltaOptimise mode and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersionA))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersionA string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		if (Config.BuildVersionB.IsEmpty() || Config.BuildVersionB.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersionB for BinaryDeltaOptimise mode and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersionB))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersionB string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		NormalizeUriPath(Config.CloudDir);

		// Get optional values.
		if (PARSE_SWITCH(ArtifactIdB))
		{
			if (Config.ArtifactIdB.IsEmpty())
			{
				UE_LOG(LogBuildPatchTool, Error, TEXT("Argument ArtifactIdB found but empty. If you want to use it, set it to a non-empty value."));
				return false;
			}
		}
		else  // if we didn't find ArtifactIdB, then set it to ArtifactIdA value
		{
			Config.ArtifactIdB = Config.ArtifactIdA;
		}

		Config.DiffAbortThreshold = BuildPatchTool::FDiffAbortThresholdArgument::Parse(*this, Switches);

		PARSE_SWITCH(ScanWindowSize);
		const uint32 RequestedScanWindowSize = Config.ScanWindowSize;
		Config.ScanWindowSize = FMath::Clamp<uint32>(Config.ScanWindowSize, 128, 128*1024);
		if (RequestedScanWindowSize != Config.ScanWindowSize)
		{
			UE_LOG(LogBuildPatchTool, Warning, TEXT("Requested -ScanWindowSize=%u is outside of allowed range 128KiB >= n >= 128b. Please update your arg to be within range. Continuing with %u."), RequestedScanWindowSize, Config.ScanWindowSize);
		}


		return true;
#undef PARSE_UNEXPECTED_SWITCH
#undef PARSE_REQUIRED_SWITCH_WITH_ALIAS
#undef PARSE_REQUIRED_SWITCH
#undef _PARSE_REQUIRED_SWITCH
#undef PARSE_SWITCH
	}
private:
	const TCHAR* CommandLine;
	TUniquePtr<IBinaryDeltaOptimiseMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FUploadBinaryToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FUploadBinaryHelp;

	FUploadBinaryToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FUploadBinaryConfig Config;
		if (!ProcessCommandline(Config, Configuration.BackendFeatureLevel))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		ManifestMetadataSerializer = TUniquePtr<IManifestMetadataSerializer>(new FManifestMetadataSerializer);
		Mode = TUniquePtr<IUploadBinaryMode>(Configuration.BpMcpModule.CreateUploadBinaryMode(Configuration.BpsInterface, MoveTemp(Config), [](float) {}, ManifestMetadataSerializer.Get()));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}

	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandline(FUploadBinaryConfig& Config, BuildPatchServices::EFeatureLevel BackendFeatureLevel)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Config.Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		// Grab the FeatureLevel. This is optional for UploadBinary mode, we default it to online value.
		BuildPatchServices::EFeatureLevel FeatureLevelToSetNumeric = BackendFeatureLevel;

		FString FeatureLevelString;
		Config.bFeatureLevelPresent = ParseSwitch(TEXT("FeatureLevel="), FeatureLevelString, Switches);
		if (Config.bFeatureLevelPresent)
		{
			FeatureLevelString.TrimStartAndEndInline();
			LexFromString(FeatureLevelToSetNumeric, *FeatureLevelString);
			if (BuildPatchServices::EFeatureLevel::Invalid == FeatureLevelToSetNumeric)
			{
				UE_LOG(LogBuildPatchTool, Error, TEXT("Invalid arg: -FeatureLevel=%s. FeatureLevel was provided, but not recognized. Please provide the FeatureLevel commandline argument which matches the existing client support."), *FeatureLevelString);
				return false;
			}
		}

		Config.FeatureLevel = FeatureLevelToSetNumeric;

		FString OutputFilename;
		if (ParseSwitch(TEXT("OutputFilename="), OutputFilename, Switches))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("It is not permitted to specify OutputFilename when running against Epic's online services."));
			return false;
		}

		// Get all required parameters
		if (!(PARSE_SWITCH(CloudDir)
			&& PARSE_SWITCH(BuildRoot)
			&& PARSE_SWITCH(ArtifactId)
			&& PARSE_SWITCH(BuildVersion)
			&& PARSE_SWITCH(AppLaunch)
			&& PARSE_SWITCH(AppArgs)))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("CloudDir, BuildRoot, ArtifactId, BuildVersion, AppLaunch, and AppArgs are required parameters"));
			return false;
		}
		NormalizeUriPath(Config.CloudDir);
		NormalizeUriPath(Config.BuildRoot);
		NormalizeUriFile(Config.AppLaunch);

		if (Config.BuildVersion.IsEmpty() || Config.BuildVersion.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersion for UploadBinary mode and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersion))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersion string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		// Trim directory names, because low level APIs will report trailing whitespace as fine for existence checks, but fail on actually writing data.
		Config.CloudDir.TrimStartAndEndInline();
		Config.BuildRoot.TrimStartAndEndInline();

		if (Config.BuildRoot.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("No build root was provided."));
			return false;
		}

		if (Config.CloudDir.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("No cloud directory was provided."));
			return false;
		}

		// Ensure CloudDir and BuildRoot paths are both absolute paths and normalized before comparing them to one another.
		Config.CloudDir = FPaths::ConvertRelativePathToFull(Config.CloudDir);
		Config.BuildRoot = FPaths::ConvertRelativePathToFull(Config.BuildRoot);

		// Check that the CloudDir and BuildRoot directories are not identical.
		if (FPaths::IsSamePath(Config.CloudDir, Config.BuildRoot))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("The BuildRoot and CloudDir directories must be different."));
			return false;
		}

		// Check that the CloudDir is not a child of the BuildRoot.
		if (Config.CloudDir.StartsWith(Config.BuildRoot) && (Config.CloudDir[Config.BuildRoot.Len()] == TEXT('/')))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("The CloudDir directory must not be a child of the BuildRoot directory."));
			return false;
		}

		// Check that the BuildRoot is not a child of the CloudDir.
		if (Config.BuildRoot.StartsWith(Config.CloudDir) && (Config.BuildRoot[Config.CloudDir.Len()] == TEXT('/')))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("The BuildRoot directory must not be a child of the CloudDir directory."));
			return false;
		}

		// Check that BuildRoot exists.
		if (!FPaths::DirectoryExists(Config.BuildRoot))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Specified BuildRoot directory does not exist."));
			return false;
		}

		// Check that BuildRoot is not empty.
		IFileManager& FM = IFileManager::Get();
		TArray<FString> FoundFiles;
		FM.FindFilesRecursive(FoundFiles, *Config.BuildRoot, TEXT("*"), true, false);

		bool bBuildRootIsEmpty = true;
		for (const FString& File : FoundFiles)
		{
			if (FM.FileSize(*File) > 0)
			{
				bBuildRootIsEmpty = false;
				break;
			}
		}

		if (bBuildRootIsEmpty)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildRoot must not be an empty directory or a directory tree containing only empty files/directories."));
			return false;
		}

		// Get optional parameters
		PARSE_SWITCH(ClientId);
		PARSE_SWITCH(OrganizationId);
		PARSE_SWITCH(ProductId);
		PARSE_SWITCH(FileList);
		PARSE_SWITCH(FileIgnoreList);
		PARSE_SWITCH(FileAttributeList);
		PARSE_SWITCH(PrereqPath);
		PARSE_SWITCH(PrereqArgs);
		PARSE_SWITCH(UninstallActionPath);
		PARSE_SWITCH(UninstallActionArgs);
		PARSE_SWITCH(AllowedArtifactIds);
		PARSE_SWITCH(MetadataOutput);
		PARSE_SWITCH(QueryEncryptionStatusTimeoutSec);
		Config.bFollowSymlinks = ParseOption(TEXT("FollowSymlinks"), Switches);
		Config.bSHA1Only = ParseOption(TEXT("SHA1Only"), Switches);
		Config.bUseEncryption = ParseOption(TEXT("UseEncryption"), Switches);

		// Note that -nofilecollisioncheck is left intentionally undocumented.
		Config.bNoFileCollisionCheck = ParseOption(TEXT("nofilecollisioncheck"), Switches);

		FString PreReqIdString;
		ParseSwitch(TEXT("PrereqIds="), PreReqIdString, Switches);
		if (!PreReqIdString.IsEmpty() && !ParsePrereqIds(PreReqIdString, Config.PrereqIds))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("An error occurred processing comma-separated list from commandline -PrereqIds=%s"), *PreReqIdString);
			return false;
		}

		NormalizeUriFile(Config.FileList);
		NormalizeUriFile(Config.FileIgnoreList);
		NormalizeUriFile(Config.FileAttributeList);
		NormalizeUriFile(Config.PrereqPath);
		NormalizeUriFile(Config.UninstallActionPath);
		NormalizeUriFile(Config.MetadataOutput);

		if (Config.OrganizationId.IsEmpty() != Config.ProductId.IsEmpty() || Config.OrganizationId.IsEmpty() != Config.ClientId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("When uploading to Epic services, ClientID, OrganizationId, and ProductId must be specified."));
			return false;
		}

		return true;
#undef PARSE_SWITCH
	}

	bool ParsePrereqIds(const FString& PreReqIdString, TSet<FString>& OutPrereqIds)
	{
		if (PreReqIdString.Contains(Constants::Slash)
			|| PreReqIdString.Contains(Constants::Backslash)
			|| PreReqIdString.Contains(Constants::DoubleQuote))
		{
			return false;
		}

		TArray<FString> ParamValues;
		PreReqIdString.ParseIntoArray(ParamValues, *Constants::Comma);
		for (FString& ParamValue : ParamValues)
		{
			ParamValue.TrimStartAndEndInline();
		}
		OutPrereqIds.Append(ParamValues);
		return true;
	}

private:
	const TCHAR* CommandLine;
	TUniquePtr<IUploadBinaryMode> Mode;
	TUniquePtr<IManifestMetadataSerializer> ManifestMetadataSerializer;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FReuploadBinaryToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FReuploadBinaryHelp;

	FReuploadBinaryToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FReuploadBinaryConfig Config;
		if (!ProcessCommandline(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		Mode = TUniquePtr<IReuploadBinaryMode>(Configuration.BpMcpModule.CreateReuploadBinaryMode(Configuration.BpsInterface, MoveTemp(Config)));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}

	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandline(FReuploadBinaryConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Config.Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		// Grab the FeatureLevel. This is required param but safe to default, we can change this to a warning after first release, and then an error later, as part of a friendly roll out.
		FString FeatureLevelString;
		const bool bFeatureLevelPresent = ParseSwitch(TEXT("FeatureLevelOverride="), FeatureLevelString, Switches);
		FeatureLevelString.TrimStartAndEndInline();
		BuildPatchServices::EFeatureLevel FeatureLevelToSetNumeric = BuildPatchServices::EFeatureLevel::Invalid;
		if (bFeatureLevelPresent)
		{
			LexFromString(FeatureLevelToSetNumeric, *FeatureLevelString);
			if (BuildPatchServices::EFeatureLevel::Invalid == FeatureLevelToSetNumeric)
			{
				UE_LOG(LogBuildPatchTool, Error, TEXT("Invalid arg: -FeatureLevel=%s. FeatureLevel was provided, but not recognized. Please provide the FeatureLevel commandline argument which matches the existing client support."), *FeatureLevelString);
				return false;
			}
		}
		Config.FeatureLevelOverride = FeatureLevelToSetNumeric;

		// Get all required parameters
		if (!(PARSE_SWITCH(CloudDir)
			&& PARSE_SWITCH(BuildRoot)
			&& PARSE_SWITCH(ManifestFilePath)
			&& PARSE_SWITCH(ClientId)
			&& PARSE_SWITCH(OrganizationId)
			&& PARSE_SWITCH(ProductId)))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("ManifestFilePath, CloudDir, BuildRoot, ClientId, OrganizationId, and ProductId are required parameters"));
			return false;
		}
		NormalizeUriPath(Config.CloudDir);
		NormalizeUriPath(Config.BuildRoot);
		NormalizeUriFile(Config.ManifestFilePath);

		// Trim directory names, because low level APIs will report trailing whitespace as fine for existence checks, but fail on actually writing data.
		Config.CloudDir.TrimStartAndEndInline();
		Config.BuildRoot.TrimStartAndEndInline();

		if (Config.BuildRoot.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("No build root was provided."));
			return false;
		}

		if (Config.CloudDir.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("No cloud directory was provided."));
			return false;
		}

		if (Config.ManifestFilePath.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("No manifest file was provided."));
			return false;
		}

		// Ensure paths are both absolute paths and normalized before comparing them to one another.
		Config.CloudDir = FPaths::ConvertRelativePathToFull(Config.CloudDir);
		Config.BuildRoot = FPaths::ConvertRelativePathToFull(Config.BuildRoot);
		Config.ManifestFilePath = FPaths::ConvertRelativePathToFull(Config.ManifestFilePath);

		// Check that the CloudDir and BuildRoot directories are not identical.
		if (FPaths::IsSamePath(Config.CloudDir, Config.BuildRoot))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("The BuildRoot and CloudDir directories must be different."));
			return false;
		}

		// Check that the CloudDir is not a child of the BuildRoot.
		if (Config.CloudDir.StartsWith(Config.BuildRoot) && (Config.CloudDir[Config.BuildRoot.Len()] == TEXT('/')))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("The CloudDir directory must not be a child of the BuildRoot directory."));
			return false;
		}

		// Check that the BuildRoot is not a child of the CloudDir.
		if (Config.BuildRoot.StartsWith(Config.CloudDir) && (Config.BuildRoot[Config.CloudDir.Len()] == TEXT('/')))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("The BuildRoot directory must not be a child of the CloudDir directory."));
			return false;
		}

		// Check that BuildRoot exists.
		if (!FPaths::DirectoryExists(Config.BuildRoot))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Specified BuildRoot directory does not exist."));
			return false;
		}

		// Check that ManifestFilePath exists.
		if (!FPaths::FileExists(Config.ManifestFilePath))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Specified ManifestFilePath does not exist."));
			return false;
		}

		return true;
#undef PARSE_SWITCH
	}

private:
	const TCHAR* CommandLine;
	TUniquePtr<IReuploadBinaryMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FDiffBinariesToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FDiffBinariesHelp;

	FDiffBinariesToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FDiffBinariesConfig Config;
		if (!ProcessCommandLine(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}

		const bool bNeedToForceNonSignedUrls = Config.bForceSignedUrls.IsSet() && Config.bForceSignedUrls.GetValue() == false;
		// In all cases where we don't need to force non-signed urls, we need to create and set SignedUriProviders
		if (!bNeedToForceNonSignedUrls)
		{
			FSignedUriProviderConfig SignedUriProviderConfig{ Config.ArtifactId, Config.BuildVersionB, Config.ProductId, Config.OrganizationId, TArray<FString>() /* Disallowed CDNs are not used in this mode */, false };
			Config.SignedUriProvider = Configuration.BpMcpModule.CreateSignedUriProvider(SignedUriProviderConfig);
		}

		Mode = TUniquePtr<IDiffBinariesMode>(Configuration.BpMcpModule.CreateDiffBinariesMode(Configuration.BpsInterface, MoveTemp(Config)));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}
	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandLine(FDiffBinariesConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Config.Switch, Switches)
#define PARSE_SWITCH_NO_CONFIG(Switch) ParseSwitch(TEXT(#Switch "="), Switch, Switches)
#define _PARSE_REQUIRED_SWITCH(Switch, bExpect) \
		if (PARSE_SWITCH(Switch) != bExpect) \
		{ \
			UE_LOG(LogBuildPatchTool, Error, #Switch SENTENCE_END); \
			bParametersOk = false; \
		}
#define PARSE_REQUIRED_SWITCH(Switch) _PARSE_REQUIRED_SWITCH(Switch, true)
#define PARSE_UNEXPECTED_SWITCH(Switch) \
		if (PARSE_SWITCH_NO_CONFIG(Switch) != false) \
		{ \
			UE_LOG(LogBuildPatchTool, Error, #Switch SENTENCE_END); \
			bParametersOk = false; \
		}
#define EXPECT_NONEMPTY_CONFIG(Switch) \
		if (Config.Switch.IsEmpty()) \
		{ \
			UE_LOG(LogBuildPatchTool, Error, #Switch SENTENCE_END); \
			bParametersOk = false; \
		}

		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		const bool bHasForceNonSignedUrlsFlag = ParseOption(TEXT("forcenonsignedurls"), Switches);
		const bool bHasForceSignedUrlsFlag = ParseOption(TEXT("forcesignedurls"), Switches);

		// Use only one of these arguments.
		if (bHasForceNonSignedUrlsFlag && bHasForceSignedUrlsFlag)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("The forcenonsignedurls and forcesignedurls arguments cannot be used simultaneously. Use only one of them."));
			return false;
		}

		if (bHasForceNonSignedUrlsFlag)
		{
			Config.bForceSignedUrls = false;
		}
		else if (bHasForceSignedUrlsFlag)
		{
			Config.bForceSignedUrls = true;
		}

#define SENTENCE_END TEXT(" is a required parameter used when uploading to Epic services.")
		bool bParametersOk = true;
		// Get all required online parameters, we allow the auth manager to report errors with required params for client secret.
		PARSE_REQUIRED_SWITCH(OrganizationId);
		PARSE_REQUIRED_SWITCH(ProductId);
		PARSE_REQUIRED_SWITCH(BuildVersionA);
		PARSE_REQUIRED_SWITCH(BuildVersionB);
		PARSE_REQUIRED_SWITCH(ArtifactId);
#undef SENTENCE_END
#define SENTENCE_END TEXT(" should not be used when uploading to Epic services.")
		// Check for params that should not have been provided for online mode.
		FString ManifestA, ManifestB;
		PARSE_UNEXPECTED_SWITCH(ManifestA);
		PARSE_UNEXPECTED_SWITCH(ManifestB);
#undef SENTENCE_END
#define SENTENCE_END TEXT(" must not be empty.")
		EXPECT_NONEMPTY_CONFIG(ArtifactId);
		EXPECT_NONEMPTY_CONFIG(OrganizationId);
		EXPECT_NONEMPTY_CONFIG(ProductId);
		if (!bParametersOk)
		{
			return false;
		}

		if (Config.BuildVersionA.IsEmpty() || Config.BuildVersionA.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersionA for DiffBinaries mode and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersionA))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersionA string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		if (Config.BuildVersionB.IsEmpty() || Config.BuildVersionB.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersionB for DiffBinaries mode and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersionB))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersionB string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}
		// Get optional parameters
		PARSE_SWITCH(InstallTagsA);
		PARSE_SWITCH(InstallTagsB);
		PARSE_SWITCH(OutputFile);
		NormalizeUriFile(Config.OutputFile);

		TArray<FString> CompareTagsArray;
		ParseSwitches(TEXT("CompareTagSet="), CompareTagsArray, Switches);

		for (const FString& CompareTagsList : CompareTagsArray)
		{
			Config.CompareTagSets.Add(ProcessTagList(CompareTagsList));
		}

		return true;
#undef SENTENCE_END
#undef EXPECT_NONEMPTY_CONFIG
#undef PARSE_UNEXPECTED_SWITCH
#undef PARSE_REQUIRED_SWITCH
#undef _PARSE_REQUIRED_SWITCH
#undef PARSE_SWITCH_NO_CONFIG
#undef PARSE_SWITCH
	}

	TSet<FString> ProcessTagList(const FString& TagCommandLine) const
	{
		TArray<FString> TagArray;
		TagCommandLine.ParseIntoArray(TagArray, TEXT(","), false);
		for (FString& Tag : TagArray)
		{
			Tag.TrimStartAndEndInline();
		}
		if (TagArray.Num() == 0)
		{
			TagArray.Add(TEXT(""));
		}
		return TSet<FString>(MoveTemp(TagArray));
	}
private:
	const TCHAR* CommandLine;
	TUniquePtr<IDiffBinariesMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FCopyBinaryToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FCopyBinaryHelp;

	FCopyBinaryToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FCopyBinaryConfig Config;
		if (!ProcessCommandline(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		Mode = TUniquePtr<ICopyBinaryMode>(Configuration.BpMcpModule.CreateCopyBinaryMode(Configuration.BpsInterface, MoveTemp(Config)));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}
	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandline(FCopyBinaryConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch) TEXT("="), Config.Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);

		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		// Get all required parameters
		if (!(PARSE_SWITCH(OrganizationId)
			&& PARSE_SWITCH(ProductId)
			&& PARSE_SWITCH(DestArtifactId)
			&& PARSE_SWITCH(BuildVersion)
			&& PARSE_SWITCH(SourceArtifactId)))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("OrganizationId, ProductId, DestArtifactId, BuildVersion and SourceArtifactId are required parameters"));
			return false;
		}

		if (Config.SourceArtifactId.IsEmpty() || Config.DestArtifactId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("SourceArtifactId and DestArtifactId arguments can't be empty"));
			return false;
		}

		if (Config.OrganizationId.IsEmpty() || Config.ProductId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please check your OrganizationId and ProductId have been specified correctly."));
			return false;
		}

		if (Config.BuildVersion.IsEmpty() || Config.BuildVersion.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersion for CopyBinary mode and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersion))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersion string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		return true;
#undef PARSE_SWITCH
	}
private:
	const TCHAR* CommandLine;
	TUniquePtr<ICopyBinaryMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FDeleteBinaryToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FDeleteBinaryHelp;

	FDeleteBinaryToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FDeleteBinaryConfig Config;
		if (!ProcessCommandline(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		Mode = TUniquePtr<IDeleteBinaryMode>(Configuration.BpMcpModule.CreateDeleteBinaryMode(Configuration.BpsInterface, MoveTemp(Config)));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}
	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandline(FDeleteBinaryConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch) TEXT("="), Config.Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		// Get all required parameters
		if (!(PARSE_SWITCH(OrganizationId)
			&& PARSE_SWITCH(ProductId)
			&& PARSE_SWITCH(ArtifactId)
			&& PARSE_SWITCH(BuildVersion)))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("OrganizationId, ProductId, ArtifactId and BuildVersion are required parameters"));
			return false;
		}

		if (Config.ArtifactId.IsEmpty() || Config.OrganizationId.IsEmpty() || Config.ProductId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please check your OrganizationId, ProductId and ArtifactId have been specified correctly."));
			return false;
		}

		if (Config.BuildVersion.IsEmpty() || Config.BuildVersion.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersion for DeleteBinary mode and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersion))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersion string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		return true;
#undef PARSE_SWITCH
	}
private:
	const TCHAR* CommandLine;
	TUniquePtr<IDeleteBinaryMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FListBinariesToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FListBinariesHelp;

	FListBinariesToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FListBinariesConfig Config;
		if (!ProcessCommandline(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		Mode = TUniquePtr<IListBinariesMode>(Configuration.BpMcpModule.CreateListBinariesMode(Configuration.BpsInterface, MoveTemp(Config)));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}
	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandline(FListBinariesConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch) TEXT("="), Config.Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		// Get all required parameters
		if (!(PARSE_SWITCH(OrganizationId)
			&& PARSE_SWITCH(ProductId)
			&& PARSE_SWITCH(ArtifactId)))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("OrganizationId, ProductId and ArtifactId are required parameters"));
			return false;
		}

		if (Config.ArtifactId.IsEmpty() || Config.OrganizationId.IsEmpty() || Config.ProductId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please check your OrganizationId, ProductId and ArtifactId have been specified correctly."));
			return false;
		}

		// Optional parameters
		if (ParseSwitch<uint32>(TEXT("Num="), (uint32&)Config.Num, Switches))
		{
			// handle case where value string was empty
			if (Config.Num == 0)
			{
				Config.Num = -1;
				UE_LOG(LogBuildPatchTool, Warning, TEXT("Requested -Num=0 is not an allowed value. Please update your args to be within range. Continuing with -1."));
			}
		}

		Config.bOnlyLabeled = ParseOption(TEXT("onlylabeled"), Switches);
		PARSE_SWITCH(OutputFile);

		return true;
#undef PARSE_SWITCH
	}
private:
	const TCHAR* CommandLine;
	TUniquePtr<IListBinariesMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FUnlabelBinaryToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FUnlabelBinaryHelp;

	FUnlabelBinaryToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FUnlabelBinaryConfig Config;
		if (!ProcessCommandLine(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		Mode = TUniquePtr<IUnlabelBinaryMode>(Configuration.BpMcpModule.CreateUnlabelBinaryMode(Configuration.BpsInterface, MoveTemp(Config)));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}
	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandLine(FUnlabelBinaryConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch) TEXT("="), Config.Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		// Get all required parameters
		if (!(PARSE_SWITCH(OrganizationId)
			&& PARSE_SWITCH(ProductId)
			&& PARSE_SWITCH(ArtifactId)
			&& PARSE_SWITCH(BuildVersion)
			&& PARSE_SWITCH(Label)
			&& PARSE_SWITCH(Platform)))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("OrganizationId, ProductId, ArtifactId, BuildVersion, Label and Platform are required parameters"));
			return false;
		}

		if (Config.ArtifactId.IsEmpty() || Config.OrganizationId.IsEmpty() || Config.ProductId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please check your OrganizationId, ProductId and ArtifactId have been specified correctly."));
			return false;
		}

		if (Config.Label.IsEmpty() || Config.Platform.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Label and Platform arguments can't be empty"));
			return false;
		}

		if (Config.BuildVersion.IsEmpty() || Config.BuildVersion.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersion and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersion))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersion string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		// Get optional value
		PARSE_SWITCH(SandboxId);

		return true;
#undef PARSE_SWITCH
	}
private:
	const TCHAR* CommandLine;
	TUniquePtr<IUnlabelBinaryMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FLabelBinaryToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FLabelBinaryHelp;

	FLabelBinaryToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FLabelBinaryConfig Config;
		if (!ProcessCommandLine(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		Mode = TUniquePtr<ILabelBinaryMode>(Configuration.BpMcpModule.CreateLabelBinaryMode(Configuration.BpsInterface, MoveTemp(Config)));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}
	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandLine(FLabelBinaryConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch) TEXT("="), Config.Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		// Get all required parameters
		if (!(PARSE_SWITCH(OrganizationId)
			&& PARSE_SWITCH(ProductId)
			&& PARSE_SWITCH(ArtifactId)
			&& PARSE_SWITCH(BuildVersion)
			&& PARSE_SWITCH(Label)
			&& PARSE_SWITCH(Platform)))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("OrganizationId, ProductId, ArtifactId, BuildVersion, Label and Platform are required parameters"));
			return false;
		}

		if (Config.ArtifactId.IsEmpty() || Config.OrganizationId.IsEmpty() || Config.ProductId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please check your OrganizationId, ProductId and ArtifactId have been specified correctly."));
			return false;
		}

		if (Config.Label.IsEmpty() || Config.Platform.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Label and Platform arguments can't be empty"));
			return false;
		}

		if (Config.BuildVersion.IsEmpty() || Config.BuildVersion.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersion and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersion))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersion string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		// Get optional value
		PARSE_SWITCH(SandboxId);

		return true;
#undef PARSE_SWITCH
	}
private:
	const TCHAR* CommandLine;
	TUniquePtr<ILabelBinaryMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FContentProtectionToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FContentProtectionHelp;

	FContentProtectionToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FContentProtectionConfig Config;
		if (!ProcessCommandLine(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		Mode = TUniquePtr<IContentProtectionMode>(Configuration.BpMcpModule.CreateContentProtectionMode(Configuration.BpsInterface, MoveTemp(Config)));
	}

public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}
	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandLine(FContentProtectionConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch) TEXT("="), Config.Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		const bool bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

		// Get all required parameters
		if (!(PARSE_SWITCH(ArtifactId)
			&& PARSE_SWITCH(InputFile)
			&& PARSE_SWITCH(OutputFile)
			&& PARSE_SWITCH(Platform)
			&& PARSE_SWITCH(ExeFileEncoding)))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("ArtifactId, InputFile, OutputFile, Platform, ExeFileEncoding are required parameters."));
			return false;
		}

		if (!Config.ExeFileEncoding.Equals(TEXT("32bit")) && !Config.ExeFileEncoding.Equals(TEXT("64bit")))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Possible values for ExeFileEncoding are \"32bit\" and \"64bit\"."));
			return false;
		}

		if (Config.InputFile.IsEmpty() || Config.OutputFile.IsEmpty() || Config.InputFile.EndsWith(TEXT("/")) || Config.OutputFile.EndsWith((TEXT("/"))))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("InputFile and OutputFile are required parameters that can't be empty nor be a directory."));
			return false;
		}

		if (Config.InputFile == Config.OutputFile)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("InputFile and OutputFile should not point to the same file."));
			return false;
		}

		return true;
#undef PARSE_SWITCH
	}
private:
	const TCHAR* CommandLine;
	TUniquePtr<IContentProtectionMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

class FGetBinaryMetadataToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using ModeType = IGetBinaryMetadataMode;
	using ConfigType = FGetBinaryMetadataConfig;
	using HelpType = BuildPatchTool::FGetBinaryMetadataHelp;

	FGetBinaryMetadataToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		ConfigType Config;
		if (!ProcessCommandline(Configuration.CommandLine, Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}
		ManifestMetadataSerializer = TUniquePtr<IManifestMetadataSerializer>(new FManifestMetadataSerializer);
		Mode = TUniquePtr<ModeType>(Configuration.BpMcpModule.CreateGetBinaryMetadataMode(Configuration.BpsInterface, MoveTemp(Config), *ManifestMetadataSerializer));
	}

	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}

	bool IsOnline() const override
	{
		return true;
	}
private:
	bool ProcessCommandline(const TCHAR* CommandLine, ConfigType& Config)
	{
		bool bParametersOk = true;
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Config.Switch, Switches)
#define PARSE_REQUIRED_SWITCH(Switch) \
		if (!PARSE_SWITCH(Switch)) \
		{ \
			UE_LOG(LogBuildPatchTool, Error, #Switch TEXT(" is a required parameter.")); \
			bParametersOk = false; \
		} \
		else if (Config.Switch.IsEmpty()) \
		{ \
			UE_LOG(LogBuildPatchTool, Error, #Switch TEXT(" should not be empty.")); \
			bParametersOk = false; \
		}
#define PARSE_OPTIONAL_SWITCH(Switch) \
		if (PARSE_SWITCH(Switch) && Config.Switch.IsEmpty()) \
		{ \
			UE_LOG(LogBuildPatchTool, Error, #Switch TEXT(" should not be empty.")); \
			bParametersOk = false; \
		}

		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		// Get required params.
		PARSE_REQUIRED_SWITCH(OrganizationId);
		PARSE_REQUIRED_SWITCH(ProductId);
		PARSE_REQUIRED_SWITCH(ArtifactId);
		PARSE_REQUIRED_SWITCH(BuildVersion);
		PARSE_REQUIRED_SWITCH(OutputFile);

		// Get optional params.
		PARSE_OPTIONAL_SWITCH(OutputFormat);
		Config.bOpenOutput = ParseOption(TEXT("OpenOutput"), Switches);

		// Process params.
		if (bParametersOk)
		{
			NormalizeUriPath(Config.OutputFile);
			if (Config.OutputFormat.IsEmpty())
			{
				Config.OutputFormat = Config.OutputFile.EndsWith(".json") ? TEXT("json") : TEXT("human");
			}
			else
			{
				// Check the format is valid.
				EMetadataOutputFormat MetadataOutputFormat;
				LexFromString(MetadataOutputFormat, *Config.OutputFormat);
				if (MetadataOutputFormat == EMetadataOutputFormat::InvalidOrMax)
				{
					UE_LOG(LogBuildPatchTool, Error, TEXT("OutputFormat %s was not recognised."), *Config.OutputFormat);
					bParametersOk = false;
				}
			}
		}

		return bParametersOk;
#undef PARSE_OPTIONAL_SWITCH
#undef PARSE_REQUIRED_SWITCH
#undef PARSE_SWITCH
	}

private:
	BuildPatchTool::EReturnCode OverrideReturnCode;
	TUniquePtr<IManifestMetadataSerializer> ManifestMetadataSerializer;
	TUniquePtr<ModeType> Mode;
};

class FInstallBinaryToolModeWrapper : public BuildPatchTool::IToolMode
{
public:
	using HelpType = BuildPatchTool::FInstallBinaryHelp;

	FInstallBinaryToolModeWrapper(const BuildPatchTool::FToolModeConfiguration& Configuration)
		: CommandLine(Configuration.CommandLine)
		, OverrideReturnCode(BuildPatchTool::EReturnCode::OK)
	{
		FInstallBinaryConfig Config;
		if (!ProcessCommandLine(Config))
		{
			OverrideReturnCode = BuildPatchTool::EReturnCode::ArgumentProcessingError;
		}

		TSharedPtr<BuildPatchServices::FMessageHandler> SignedUriProvider;
		const bool bForceNonSignedUrls = FParse::Param(FCommandLine::Get(), TEXT("forcenonsignedurls"));
		if (!bForceNonSignedUrls)
		{
			FSignedUriProviderConfig SignedUriProviderConfig
			{
				Config.ArtifactId,
				Config.BuildVersion,
				Config.ProductId,
				Config.OrganizationId,
				TArray<FString>() /* Disallowed CDNs are not used now */,
				false
			};
			SignedUriProvider = Configuration.BpMcpModule.CreateSignedUriProvider(SignedUriProviderConfig);
		}

		Mode = TUniquePtr<IInstallBinaryMode>(Configuration.BpMcpModule.CreateInstallBinaryMode(Configuration.BpsInterface, MoveTemp(Config), MoveTemp(SignedUriProvider)));
	}
public:
	BuildPatchTool::EReturnCode Execute() override
	{
		return ExecuteHelper(Mode, OverrideReturnCode);
	}

	bool IsOnline() const override
	{
		return true;
	}

private:
	bool ProcessCommandLine(FInstallBinaryConfig& Config)
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Config.Switch, Switches)
#define _PARSE_REQUIRED_SWITCH(Switch, ConfigSwitch, bExpect) \
		if (ParseSwitch(TEXT(#Switch "="), ConfigSwitch, Switches) != bExpect) \
		{ \
			UE_LOG(LogBuildPatchTool, Error, #Switch SENTENCE_END); \
			bParametersOk = false; \
		}
#define PARSE_REQUIRED_SWITCH(Switch) _PARSE_REQUIRED_SWITCH(Switch, Config.Switch, true)
#define PARSE_UNEXPECTED_SWITCH(Switch) do{FString Tmp##Switch; _PARSE_REQUIRED_SWITCH(Switch, Tmp##Switch, false);}while(false)

		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(CommandLine, Tokens, Switches);

		// If help is requested, the help mode wrapper should be used.
		if (ParseOption(TEXT("help"), Switches))
		{
			// If help is requested, the help mode wrapper should be used.
			return false;
		}

#define SENTENCE_END TEXT(" is a required parameter used for downloading from Epic services.")
		bool bParametersOk = true;
		// Get all required online parameters, we allow the auth manager to report errors with required params for client secret.
		PARSE_REQUIRED_SWITCH(OrganizationId);
		PARSE_REQUIRED_SWITCH(ProductId);
		PARSE_REQUIRED_SWITCH(BuildVersion);
		PARSE_REQUIRED_SWITCH(ArtifactId);
		PARSE_REQUIRED_SWITCH(InstallDir);
#undef SENTENCE_END
#define SENTENCE_END TEXT(" should not be used for downloading from Epic services.")
		// Check for params that should not have been provided for online mode.
		PARSE_UNEXPECTED_SWITCH(Manifest);
		PARSE_UNEXPECTED_SWITCH(DownloadCloudDirectory);
		PARSE_UNEXPECTED_SWITCH(ScanWindowSize);
		PARSE_UNEXPECTED_SWITCH(OutputChunkSize);
#undef SENTENCE_END
		if (!bParametersOk)
		{
			return false;
		}
		
		PARSE_SWITCH(InstallTags);

		if (Config.InstallDir.IsEmpty() || Config.ArtifactId.IsEmpty() || Config.OrganizationId.IsEmpty() || Config.ProductId.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("InstallDir, ArtifactId, OrganizationId, ProductId arguments can't be empty"));
			return false;
		}

		if (Config.BuildVersion.IsEmpty() || Config.BuildVersion.Len() > 100)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Please ensure you've set the BuildVersion for InstallBinary mode and it is no more than 100 characters."));
			return false;
		}

		if (!BuildVersionContainsOnlyAllowedSymbols(Config.BuildVersion))
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("BuildVersion string should only contain characters from the following sets a-z, A-Z, 0-9, or .+-_"));
			return false;
		}

		NormalizeUriPath(Config.InstallDir);
		
		if (!PARSE_SWITCH(InstallMode) && Config.InstallMode == BuildPatchServices::EInstallMode::InvalidOrMax)
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Invalid parse of argument InstallMode. Check value of argument."));
			return false;
		}

		FString ParseErrorMessage;
		if (!ParsePairs(TEXT("EncryptionSecretId="), TEXT("EncryptionSecretKey="), Switches, Config.EncryptionSecrets, ParseErrorMessage) && !ParseErrorMessage.IsEmpty())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("%s"), *ParseErrorMessage);
			return false;
		}
		

		return true;
#undef PARSE_UNEXPECTED_SWITCH
#undef PARSE_REQUIRED_SWITCH
#undef _PARSE_REQUIRED_SWITCH
#undef PARSE_SWITCH
	}

private:
	const TCHAR* CommandLine;
	TUniquePtr<IInstallBinaryMode> Mode;
	BuildPatchTool::EReturnCode OverrideReturnCode;
};

template<typename TWrapper>
BuildPatchTool::IToolMode* CreateOnlineToolMode(const bool bRequestedHelp, const BuildPatchTool::FToolModeConfiguration& Configuration)
{
	if (bRequestedHelp)
	{
		return new FOnlineHelpModeWrapper<typename TWrapper::HelpType>(BuildPatchTool::EReturnCode::OK);
	}
	else
	{
		return new TWrapper(Configuration);
	}
}

namespace
{
	using OnlineToolModeCreateFunc = TFunction<BuildPatchTool::IToolMode* (const bool, const BuildPatchTool::FToolModeConfiguration&)>;
}

template<typename T>
TPair<FString, OnlineToolModeCreateFunc> CreateModePair()
{
	return TPair<FString, OnlineToolModeCreateFunc>{ T::Name, CreateOnlineToolMode<T> };
}

BuildPatchTool::IToolMode* BuildPatchTool::FOnlineToolModeFactory::Create(const FString& ToolModeValue, const BuildPatchTool::FToolModeConfiguration& Configuration)
{
	// Determine whether we're running in help mode.
	const bool bRequestedHelp = FParse::Param(Configuration.CommandLine, TEXT("help"));

	static const TMap<FString, OnlineToolModeCreateFunc> Modes{
		{ TEXT("labelbinary"), CreateOnlineToolMode<FLabelBinaryToolModeWrapper>},
		{ TEXT("unlabelbinary"), CreateOnlineToolMode<FUnlabelBinaryToolModeWrapper>},
		{ TEXT("listbinaries"), CreateOnlineToolMode<FListBinariesToolModeWrapper>},
		{ TEXT("deletebinary"), CreateOnlineToolMode<FDeleteBinaryToolModeWrapper>},
		{ TEXT("copybinary"), CreateOnlineToolMode<FCopyBinaryToolModeWrapper>},
		{ TEXT("binarydeltaoptimise"), CreateOnlineToolMode<FBinaryDeltaOptimiseToolModeWrapper>},
		{ TEXT("binarydeltaoptimize"), CreateOnlineToolMode<FBinaryDeltaOptimiseToolModeWrapper>},
		{ TEXT("diffbinaries"), CreateOnlineToolMode<FDiffBinariesToolModeWrapper>},
		{ TEXT("uploadbinary"), CreateOnlineToolMode<FUploadBinaryToolModeWrapper>},
		{ TEXT("applycontentprotection"), CreateOnlineToolMode<FContentProtectionToolModeWrapper>},
		{ TEXT("reuploadbinary"), CreateOnlineToolMode<FReuploadBinaryToolModeWrapper>},
		{ TEXT("getbinarymetadata"), CreateOnlineToolMode<FGetBinaryMetadataToolModeWrapper>},
		{ TEXT("installbinary"), CreateOnlineToolMode<FInstallBinaryToolModeWrapper>},
	};

	if (const OnlineToolModeCreateFunc* ToolModeCreator = Modes.Find(ToolModeValue))
	{
		return (*ToolModeCreator)(bRequestedHelp, Configuration);
	}

	// invalid, misspelled, or empty mode provided so create the generic help, which will return ok if - help was provided else return UnknownToolMode error
	return new FOnlineHelpModeWrapper<FNoModeHelp>(bRequestedHelp ? BuildPatchTool::EReturnCode::OK : BuildPatchTool::EReturnCode::UnknownToolMode);
}

BuildPatchTool::IToolMode* BuildPatchTool::FOnlineToolModeFactory::CreateGenericHelpMode(const TCHAR* CommandLine)
{
	// Determine whether we're running in help mode.
	const bool bRequestedHelp = FParse::Param(CommandLine, TEXT("help"));
	return new FOnlineHelpModeWrapper<FNoModeHelp>(bRequestedHelp ? BuildPatchTool::EReturnCode::OK : BuildPatchTool::EReturnCode::UnknownToolMode);
}
#endif
