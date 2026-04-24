// Copyright Epic Games, Inc. All Rights Reserved.

#include "LearningTraining.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if PLATFORM_LINUX || PLATFORM_MAC
#include "HAL/PlatformProcess.h"
#endif

void FLearningTrainingModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
	RegisterPythonPackages();
}

void FLearningTrainingModule::ShutdownModule()
{
	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.
}

void FLearningTrainingModule::RegisterPythonPackages()
{
	const FString ExperimentalPluginsPath = FPaths::Combine(FPaths::EnginePluginsDir(), TEXT("Experimental"));
	const FString PipInstallPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("PipInstall"));

#if PLATFORM_WINDOWS
	const FString SitePackagesPath = PipInstallPath / TEXT("Lib") / TEXT("site-packages");
#else
	// On Linux/Mac, pip uses lib/pythonX.Y/site-packages. Discover the version dynamically.
	FString SitePackagesPath;
	const FString LibPath = PipInstallPath / TEXT("lib");
	TArray<FString> PythonDirs;
	IFileManager::Get().FindFiles(PythonDirs, *(LibPath / TEXT("python*")), false, true);
	if (PythonDirs.Num() > 0)
	{
		SitePackagesPath = LibPath / PythonDirs[0] / TEXT("site-packages");
	}
	else
	{
		SitePackagesPath = LibPath / TEXT("python3") / TEXT("site-packages");
	}
#endif
	const FString PyPluginsSitePackageFile = FPaths::ConvertRelativePathToFull(SitePackagesPath / TEXT("learning_core.pth"));
	
	TArray<FString> PluginSitePackagePaths;
	PluginSitePackagePaths.Add(FPaths::ConvertRelativePathToFull(FPaths::Combine(ExperimentalPluginsPath, TEXT("LearningCore/Content/Python"))));
	PluginSitePackagePaths.Add(FPaths::ConvertRelativePathToFull(FPaths::Combine(ExperimentalPluginsPath, TEXT("NNERuntimeBasicCpu/Content/Python"))));
	
	FFileHelper::SaveStringArrayToFile(PluginSitePackagePaths, *PyPluginsSitePackageFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

IMPLEMENT_MODULE(FLearningTrainingModule, LearningTraining)
