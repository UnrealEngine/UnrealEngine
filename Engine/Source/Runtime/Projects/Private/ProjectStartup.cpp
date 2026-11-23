// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProjectStartup.h"

#include "CoreGlobals.h"
#include "HAL/FileManagerGeneric.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformProperties.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Logging/LogMacros.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"
#include "Misc/UProjectInfo.h"
#include "ProjectDescriptor.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/BootProfiling.h"

namespace UE::Projects
{

bool ParseProjectFromCommandLine(const TCHAR* CommandLine, FString& OutProjectFilePath, FString& OutProjectName)
{
	FString ProjectFilePathOption;
	const bool bHasProjectOption = FParse::Value(CommandLine, TEXT("project="), ProjectFilePathOption);
	FString FirstToken = FParse::Token(CommandLine, 0);

	// trim any whitespace at edges of string - this can happen if the token was quoted with leading or trailing whitespace
	// VC++ tends to do this in its "external tools" config
	FirstToken.TrimStartInline();

	OutProjectFilePath.Reset();
	OutProjectName.Reset();

	if ((FirstToken.Len() && !FirstToken.StartsWith(TEXT("-"))) || bHasProjectOption)
	{
		// The first command line argument could be the project file if it exists or the game name if not launching with a project file
		FString ProjectFilePath = ProjectFilePathOption.IsEmpty() ? MoveTemp(FirstToken) : MoveTemp(ProjectFilePathOption);
		if (FPaths::GetExtension(ProjectFilePath) == FProjectDescriptor::GetExtension())
		{
			OutProjectName = FPaths::GetBaseFilename(ProjectFilePath);
			OutProjectFilePath = MoveTemp(ProjectFilePath);
			return true;
		}
		if (FPaths::IsRelative(ProjectFilePath) && !FPlatformProperties::IsMonolithicBuild() && !FPlatformProperties::IsMergedModulesBuild())
		{
			// Full game name is assumed to be the first token
			OutProjectName = MoveTemp(ProjectFilePath);
			// Derive the project path from the game name. All games must have a uproject file, even if they are in the root folder.
			OutProjectFilePath = FPaths::Combine(*FPaths::RootDir(), *OutProjectName, *FString(OutProjectName + TEXT(".") + FProjectDescriptor::GetExtension()));
			return true;
		}
	}
	return false;
}

#if WITH_EDITOR
static bool ReadInstalledProjectPath(FString& OutProjectFilePath)
{
	FString ProjectFilePath;
	if (FApp::IsInstalled() && FFileHelper::LoadFileToString(ProjectFilePath, *(FPaths::RootDir() / TEXT("Engine/Build/InstalledProjectBuild.txt"))))
	{
		ProjectFilePath.TrimStartAndEndInline();
		if (ProjectFilePath.Len() > 0)
		{
			OutProjectFilePath = FPaths::RootDir() / ProjectFilePath;
			FPaths::NormalizeFilename(OutProjectFilePath);
			return true;
		}
	}
	return false;
}
#endif

FString SetStartupProject(const FString& InProjectFilePath, const FString& InProjectName)
{
	FString ProjectFilePath = InProjectFilePath;
	FString ProjectName = InProjectName;
	bool bHasProject = !ProjectFilePath.IsEmpty();

	if (GIsGameAgnosticExe)
	{
		FApp::SetProjectName(TEXT(""));

#if WITH_EDITOR
		if (!bHasProject && ReadInstalledProjectPath(ProjectFilePath))
		{
			ProjectName = FPaths::GetBaseFilename(ProjectFilePath);
			bHasProject = true;
		}
#endif
		if (bHasProject)
		{
			// Only set the game name if this is NOT a program...
			if (!FPlatformProperties::IsProgram())
			{
				FApp::SetProjectName(*ProjectName);
			}
			FPaths::SetProjectFilePath(ProjectFilePath);
		}
#if UE_GAME
		else
		{
			// Try to use the executable name as the game name.
			ProjectName = FPlatformProcess::ExecutableName();
			int32 FirstCharToRemove = INDEX_NONE;
			if (ProjectName.FindChar(TCHAR('-'), FirstCharToRemove))
			{
				ProjectName.LeftInline(FirstCharToRemove, EAllowShrinking::No);
			}
			FApp::SetProjectName(*ProjectName);

			// Check it's not UnrealGame, otherwise assume a uproject file relative to the game project directory
			if (ProjectName != TEXT("UnrealGame"))
			{
				ProjectFilePath = FPaths::Combine(TEXT(".."), TEXT(".."), TEXT(".."), *ProjectName, *FString(ProjectName + TEXT(".") + FProjectDescriptor::GetExtension()));
				FPaths::SetProjectFilePath(ProjectFilePath);
			}
		}
#endif

		static bool bPrinted = false;
		if (!bPrinted)
		{
			bPrinted = true;
			if (FApp::HasProjectName())
			{
				UE_LOGF(LogInit, Display, "Running engine for game: %ls", FApp::GetProjectName());
			}
			else if (FPlatformProperties::RequiresCookedData())
			{
				UE_LOGF(LogInit, Fatal, "Non-agnostic games on cooked platforms require a uproject file be specified.");
			}
			else
			{
				UE_LOGF(LogInit, Display, "Running engine without a game");
			}
		}
	}
	else
	{
		if (bHasProject)
		{
			// Non-agnostic exes that require cooked data cannot load projects, so make sure that the name is the project name
			if (FPlatformProperties::RequiresCookedData() && ProjectName != FApp::GetProjectName())
			{
				UE_LOGF(LogInit, Fatal, "Non-agnostic games cannot load projects on cooked platforms - expected [%ls], found [%ls]", FApp::GetProjectName(), *ProjectName);
			}
			// Only set the game name if this is NOT a program...
			if (!FPlatformProperties::IsProgram())
			{
				FApp::SetProjectName(*ProjectName);
			}
			FPaths::SetProjectFilePath(ProjectFilePath);
		}

		// In a non-game agnostic exe, the game name should already be assigned by now.
		if (!FApp::HasProjectName())
		{
			UE_LOGF(LogInit, Fatal, "Could not set game name!");
		}
	}

	return ProjectFilePath;
}

EProjectToken ExtractProjectToken(TArray<FString>& Tokens, TArray<FString>& QuotedTokens)
{
	for (int32 Index = 0; Index < Tokens.Num(); ++Index)
	{
		// Path returned by FPaths::GetProjectFilePath() is normalized, so may have symlinks and ~ resolved and may differ from the original path to .uproject passed in the command line
		FString NormalizedToken = Tokens[Index];
		FPaths::NormalizeFilename(NormalizedToken);

		const bool bIsGameName = FApp::HasProjectName() && Tokens[Index] == FApp::GetProjectName();
		const bool bIsProjectPath = FPaths::IsProjectFilePathSet() && NormalizedToken == FPaths::GetProjectFilePath();
		const bool bIsProjectShortName = FPaths::IsProjectFilePathSet() && Tokens[Index] == FPaths::GetCleanFilename(FPaths::GetProjectFilePath());

		if (bIsGameName || bIsProjectPath || bIsProjectShortName)
		{
			Tokens.RemoveAt(Index);
			QuotedTokens.RemoveAt(Index);
			return bIsGameName ? EProjectToken::GameName : bIsProjectPath ? EProjectToken::ProjectPath : EProjectToken::ProjectShortName;
		}
	}
	return EProjectToken::None;
}

void ApplyProjectToken(EProjectToken Token, TArray<FString>& Tokens, const TArray<FString>& QuotedTokens)
{
	if (Token == EProjectToken::None)
	{
		return;
	}

	FCommandLine::Set(*FString::Join(QuotedTokens, TEXT(" ")));

	// Remove spurious project file tokens (which can happen on some platforms that combine commandlines).
	// This handles extra .uprojects, but if you run with MyGame MyGame, we can't tell if the second MyGame is a map or not.
	Tokens.RemoveAll([](const FString& Other)
	{
		return Other[0] != TCHAR('-') && FPaths::GetExtension(Other) == FProjectDescriptor::GetExtension();
	});

	if (Token != EProjectToken::GameName)
	{
		FString RelativeProjectFilePath = FFileManagerGeneric::DefaultConvertToRelativePath(*FPaths::GetProjectFilePath());
		if (RelativeProjectFilePath != FPaths::GetProjectFilePath())
		{
			FPaths::SetProjectFilePath(RelativeProjectFilePath);
		}
	}
}

bool FindMissingProjectFile(const FString& PathOnCommandLine)
{
	if (FPlatformProperties::IsProgram() || !FPaths::IsProjectFilePathSet())
	{
		return false;
	}
	SCOPED_BOOT_TIMING("Fix up the relative project path");

	const FString ProjectFilePath = FPaths::GetProjectFilePath();
	if (FPaths::FileExists(ProjectFilePath))
	{
		return false;
	}
	// Displayed in several ways, it is a very important error message.
	FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Project file not found: %s\n"), *ProjectFilePath);
	UE_LOGF(LogInit, Display, "Project file not found: %ls", *ProjectFilePath);
	UE_LOGF(LogInit, Display, "\tAttempting to find via project info helper.");

	const FString FoundProjectFile = FUProjectDictionary::GetDefault().GetRelativeProjectPathForGame(FApp::GetProjectName(), FPlatformProcess::BaseDir());
	if (FoundProjectFile.IsEmpty())
	{
		return false;
	}
	UE_LOGF(LogInit, Display, "\tFound project file %ls.", *FoundProjectFile);
	FPaths::SetProjectFilePath(FoundProjectFile);

	// The arguments that follow the project file only parse when the command line names the file that was found.
	FString CommandLine(FCommandLine::Get());
	CommandLine.ReplaceInline(*PathOnCommandLine, *FoundProjectFile, ESearchCase::CaseSensitive);
	FCommandLine::Set(*CommandLine);
	return true;
}

FBinariesRoots GetBinariesRoots()
{
	FBinariesRoots Roots{ FPlatformMisc::EngineDir() };
	if (FApp::HasProjectName())
	{
		Roots.Project = FPlatformMisc::ProjectDir();
#if !IS_PROGRAM && !IS_MONOLITHIC
		FPlatformMisc::GetEngineAndProjectAbsoluteDirsFromExecutable(Roots.Project, Roots.Engine);
#endif
	}
	return Roots;
}

void LoadProjectPreInitModule(const FString& ProjectBinariesRoot)
{
#if !IS_MONOLITHIC
	if (!FApp::HasProjectName())
	{
		return;
	}

	// The module is named "App" + "-ModuleName" + "-Platform-Config", so "-Platform-Config" is split off the executable name.
	const FString ExecutableName = FPlatformProcess::ExecutableName();
	const FStringView BaseExecutableName = FPathViews::GetBaseFilename(ExecutableName);
	FStringView BasePrefix = BaseExecutableName;
	FString BaseSuffix;
	if (FApp::GetBuildConfiguration() != EBuildConfiguration::Development)
	{
		for (int32 Dashes = 0, LastDash = INDEX_NONE; Dashes < 2 && BasePrefix.FindLastChar(TEXT('-'), LastDash); ++Dashes)
		{
			BasePrefix.LeftInline(LastDash);
		}
		BaseSuffix = BaseExecutableName.RightChop(BasePrefix.Len());
	}

	// Module file names carry the platform prefix ("lib" on Unix)
	const TCHAR* ModulePrefix = FPlatformProcess::GetModulePrefix();
	const TCHAR* ModuleExtension = FPlatformProcess::GetModuleExtension();
	const TCHAR* BinariesSubdirectory = FPlatformProcess::GetBinariesSubdirectory();
	const TCHAR* Configuration = LexToString(FApp::GetBuildConfiguration());
	const FString PathPrefix = FPaths::Combine(FPathViews::GetPath(ExecutableName), ModulePrefix + FString(BasePrefix));

	const FString FileNames[] =
	{
#if UE_MERGED_MODULES
		// The Common module is a merged binary that holds the important modules of the project.
		FString::Printf(TEXT("%s-Common%s.%s"), *PathPrefix, *BaseSuffix, ModuleExtension),
		FString::Printf(TEXT("%s%s-Common-%s-%s.%s"), ModulePrefix, *ExecutableName, BinariesSubdirectory, Configuration, ModuleExtension),
#else
		FString::Printf(TEXT("%s-%sPreInit%s.%s"), *PathPrefix, FApp::GetProjectName(), *BaseSuffix, ModuleExtension),
		FString::Printf(TEXT("%s%s-%sPreInit-%s-%s.%s"), ModulePrefix, *FApp::GetName(), FApp::GetProjectName(), BinariesSubdirectory, Configuration, ModuleExtension),
#endif
	};

	// UE-230629: the tag asserts on the main thread of Mac programs with an application.
#if !(PLATFORM_MAC && WITH_APPLICATION_CORE)
	FTaskTagScope Scope(ETaskTag::EStaticInit);
#endif

	for (const FString& FileName : FileNames)
	{
		const FString ModulePath = FPaths::Combine(ProjectBinariesRoot, "Binaries", BinariesSubdirectory, FileName);
		if (FPaths::FileExists(ModulePath))
		{
			FPlatformProcess::GetDllHandle(*ModulePath);
			break;
		}
	}
#endif
}

bool LoadStartupProject(const FStartupProject& Project)
{
	bool bLoaded = true;
	if (FPaths::IsProjectFilePathSet()
#if IS_PROGRAM || !WITH_ENGINE
		// Programs and targets without Engine don't need uproject files to exist, but if they exist we should load them
		&& FPaths::FileExists(FPaths::GetProjectFilePath())
#endif
		)
	{
		SCOPED_BOOT_TIMING("IProjectManager::Get().LoadProjectFile");
		IProjectManager& ProjectManager = IProjectManager::Get();
		bLoaded = ProjectManager.LoadProjectFile(FPaths::GetProjectFilePath());

		if (ProjectManager.IsEnterpriseProject() && FPaths::DirectoryExists(FPaths::EnterpriseDir()))
		{
			FModuleManager::Get().AddBinariesDirectory(*FPaths::Combine(FPaths::EnterpriseDir(), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory()), false);
		}

		if (!Project.ReplacementModuleName.IsEmpty())
		{
			ProjectManager.SubstituteModule(Project.OriginalModuleName, Project.ReplacementModuleName);
		}
	}

#if !IS_PROGRAM
	if (FApp::HasProjectName())
	{
		const FString BinariesDirectory = FPaths::Combine(Project.BinariesRoot.IsEmpty() ? FPlatformMisc::ProjectDir() : *Project.BinariesRoot, TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory());
		FPlatformProcess::AddDllDirectory(*BinariesDirectory);
		FModuleManager::Get().SetGameBinariesDirectory(*BinariesDirectory);
	}
#endif
	return bLoaded;
}

bool LoadModulesForPhase(ELoadingPhase::Type Phase)
{
	return IProjectManager::Get().LoadModulesForProject(Phase) && IPluginManager::Get().LoadModulesForEnabledPlugins(Phase);
}

} // namespace UE::Projects
