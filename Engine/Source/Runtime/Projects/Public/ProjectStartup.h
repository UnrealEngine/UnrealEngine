// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ModuleDescriptor.h"

#define UE_API PROJECTS_API

// What a process does at startup with its project and plugins, in the order it does it. Plugin discovery is the first
// IPluginManager::Get(), and IPluginManager::ConfigureEnabledPlugins enables and mounts them.
namespace UE::Projects
{

struct FStartupProject
{
	// Root of the project's Binaries directory, used by targets that have game binaries. Empty is the project directory.
	FString BinariesRoot;
	// A project module to replace with another one, when ReplacementModuleName is set.
	FString OriginalModuleName;
	FString ReplacementModuleName;
};

// The command line token that names the project.
enum class EProjectToken
{
	GameName,
	ProjectPath,
	ProjectShortName,
	None
};

// Finds the project in a command line: -project=, or a first token that is a project file or a game name.
UE_API bool ParseProjectFromCommandLine(const TCHAR* CommandLine, FString& OutProjectFilePath, FString& OutProjectName);

// Sets the project name and the project file path of the process. An empty path falls back to the installed project
// in the editor and to the executable name in game targets. Returns the path as given, before FPaths normalized it.
UE_API FString SetStartupProject(const FString& ProjectFilePath, const FString& ProjectName);

// Removes the token that names the project from both arrays, which hold the same command line without and with quotes.
UE_API EProjectToken ExtractProjectToken(TArray<FString>& Tokens, TArray<FString>& QuotedTokens);

// Sets the command line of the process to the quoted tokens, drops the remaining project file tokens and makes the
// project file path relative. Does nothing for EProjectToken::None.
UE_API void ApplyProjectToken(EProjectToken Token, TArray<FString>& Tokens, const TArray<FString>& QuotedTokens);

// When the project file that is set does not exist, finds the project through the .uprojectdirs files and replaces
// PathOnCommandLine with it in the command line. Returns true when the command line changed. Does nothing in programs.
UE_API bool FindMissingProjectFile(const FString& PathOnCommandLine);

// The directories that hold the Binaries directories of the engine and of the project. Project is empty without a
// project. They differ from the engine and project directories when a modular game runs from a staged layout.
struct FBinariesRoots
{
	FString Engine;
	FString Project;
};
UE_API FBinariesRoots GetBinariesRoots();

// Loads the project's PreInit module if it exists, or its Common module in a merged modules build. The PreInit module
// holds what a project has to set up very early, such as pak decryption. Does nothing in monolithic targets.
UE_API void LoadProjectPreInitModule(const FString& ProjectBinariesRoot);

// Loads the project file if one is set, and tells the module manager where the project's binaries are.
// Returns false when the project file is invalid, after the project manager has reported why.
UE_API bool LoadStartupProject(const FStartupProject& Project = {});

// Loads the modules of the project and of the enabled plugins for a phase. Phases are loaded in order.
// Returns false when a module failed to load, after that has been reported.
UE_API bool LoadModulesForPhase(ELoadingPhase::Type Phase);

} // namespace UE::Projects

#undef UE_API
