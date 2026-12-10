// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestCommon/Initialization.h"
#include "TestCommon/CoreUtilities.h"
#include "TestCommon/CoreUObjectUtilities.h"
#include "TestCommon/EngineUtilities.h"
#include "TestCommon/EditorUtilities.h"

#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Sanitizer/RaceDetector.h"

#if UE_ENABLE_ICU && !UE_LLT_USE_PLATFORM_FILE_STUB
#include "Internationalization/TextLocalizationManagerGlobals.h"
#endif

static IPlatformFile* DefaultPlatformFile;

void InitAllThreadPoolsEx(bool bMultiThreaded)
{
	InitAllThreadPools(bMultiThreaded);
#if WITH_EDITOR
	InitEditorThreadPools(bMultiThreaded);
#endif // WITH_EDITOR
}

void InitStats()
{
#if STATS
	FThreadStats::StartThread();
#endif // #if STATS
}

void UsePlatformFileStubIfRequired()
{
#if UE_LLT_USE_PLATFORM_FILE_STUB
	if (IPlatformFile* WrapperFile = FPlatformFileManager::Get().GetPlatformFile(TEXT("LowLevelTestsRunner")))
	{
		IPlatformFile* CurrentPlatformFile = &FPlatformFileManager::Get().GetPlatformFile();
		WrapperFile->Initialize(CurrentPlatformFile, TEXT(""));
		FPlatformFileManager::Get().SetPlatformFile(*WrapperFile);
	}
#endif // UE_LLT_USE_PLATFORM_FILE_STUB
}

void SaveDefaultPlatformFile()
{
	DefaultPlatformFile = &FPlatformFileManager::Get().GetPlatformFile();
}

void UseDefaultPlatformFile()
{
	FPlatformFileManager::Get().SetPlatformFile(*DefaultPlatformFile);
}

void SetProjectNameAndDirectory()
{
	// Use target name instead of project file being passed in as this will be more accruate to finding the program's config
	// and project files. Resolves issues with UE_PROJECT_NAME being set to the parent project instead of the program's project.
	// This will likely break if we ever have one LLT project file have mutliple targets eg: LyraGameEOS vs LyraGame
#ifdef UE_TARGET_NAME
	FCString::Strncpy(GInternalProjectName, TEXT(UE_STRINGIZE(UE_TARGET_NAME)), UE_ARRAY_COUNT(GInternalProjectName));
#endif

	// There may be cases on some platforms that you need to verify files are in the filesystem, 
	// and this call was needed to correctly initialize the system.
	FPaths::ProjectDir();

	FString ProjectFileOrName;
	FString ProjectDirOverride;

	bool bIsProjectNamePassed = false;

	FParse::Value(FCommandLine::Get(), TEXT("-project="), ProjectFileOrName);
	if (!ProjectFileOrName.IsEmpty())
	{
		bIsProjectNamePassed = !ProjectFileOrName.EndsWith(TEXT(".uproject"));
	}

	FParse::Value(FCommandLine::Get(), TEXT("-projectdir="), ProjectDirOverride);
	if (!ProjectDirOverride.IsEmpty())
	{
		if (!ProjectDirOverride.EndsWith(TEXT("/")))
		{
			ProjectDirOverride.Append(TEXT("/"));
		}
	}

	if (!bIsProjectNamePassed && ProjectDirOverride.IsEmpty() && !ProjectFileOrName.IsEmpty())
	{
		ProjectDirOverride = FPaths::GetPath(ProjectFileOrName);
	}
	
	if (!ProjectDirOverride.IsEmpty())
	{
		FPaths::NormalizeDirectoryName(ProjectDirOverride);
		if (!ProjectDirOverride.EndsWith(TEXT("/")))
		{
			ProjectDirOverride.Append(TEXT("/"));
		}
		FGenericPlatformMisc::SetOverrideProjectDir(ProjectDirOverride);
	}
}

void InitAll(bool bAllowLogging, bool bMultithreaded)
{
#if !IS_MONOLITHIC
#if !defined(UE_PROJECT_NAME)
	FCString::Strncpy(GInternalProjectName, TEXT("LowLevelTests"), UE_ARRAY_COUNT(GInternalProjectName));
#else
	FCString::Strncpy(GInternalProjectName, TEXT(UE_STRINGIZE(UE_PROJECT_NAME)), UE_ARRAY_COUNT(GInternalProjectName));
#endif 
#endif
	FApp::SetProjectName(GInternalProjectName);

#if USING_INSTRUMENTATION
	UE::Sanitizer::RaceDetector::Initialize();
	UE::Sanitizer::RaceDetector::ToggleRaceDetection(true);
#endif
	SaveDefaultPlatformFile();
	UsePlatformFileStubIfRequired();

	PreInitPreStartup(bMultithreaded);
	PreInitPostStartup();

	GIsRunning = true;
}

#if WITH_ENGINE && UE_LLT_USE_PLATFORM_FILE_STUB
// The platform file stub hides every ini from the config system, so GConfig has no [Audio]
// section when the audio device manager pre-initializes on IniSystemReady - it would log a
// cascade of "Audio:<key> is not defined" warnings and fall back to built-in formats. Seed
// those exact fallback values so the pre-init reads valid config instead; audio behavior is
// unchanged. Mirrors FAudioFormatSettings::ReadConfiguration and RegisterAudioInfoFactories.
static void SeedBuiltinAudioConfig()
{
	const TArray<FString> AllWaveFormats = { TEXT("BINKA"), TEXT("ADPCM"), TEXT("PCM"), TEXT("OPUS"), TEXT("RADA") };
	const TArray<FString> AudioInfoModules = { TEXT("OpusAudioDecoder"), TEXT("VorbisAudioDecoder"), TEXT("AdpcmAudioDecoder"), TEXT("BinkAudioDecoder"), TEXT("RadAudioDecoder") };

	GConfig->SetArray(TEXT("Audio"), TEXT("AllWaveFormats"), AllWaveFormats, GEngineIni);
	GConfig->SetArray(TEXT("Audio"), TEXT("AudioInfoModules"), AudioInfoModules, GEngineIni);
	GConfig->SetString(TEXT("Audio"), TEXT("FallbackFormat"), TEXT("ADPCM"), GEngineIni);
	GConfig->SetString(TEXT("Audio"), TEXT("PlatformFormat"), TEXT("ADPCM"), GEngineIni);
	GConfig->SetString(TEXT("Audio"), TEXT("PlatformStreamingFormat"), TEXT("ADPCM"), GEngineIni);
}
#endif // WITH_ENGINE && UE_LLT_USE_PLATFORM_FILE_STUB

void PreInitPreStartup(bool bMultithreaded)
{
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::StartOfEnginePreInit);

	InitOutputDevices();

#if !IS_MONOLITHIC
	FModuleManager::Get().AddExtraBinarySearchPaths();
#endif // !IS_MONOLITHIC

#if WITH_COREUOBJECT
	InitializeNewAsyncIO();
#endif // WITH_COREUOBJECT

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::FileSystemReady);

	InitTaskGraph(bMultithreaded);
	InitAllThreadPoolsEx(bMultithreaded);

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::TaskGraphSystemReady);

	InitStats();

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::StatSystemReady);

	InitConfig();

#if WITH_ENGINE && UE_LLT_USE_PLATFORM_FILE_STUB
	SeedBuiltinAudioConfig();
#endif

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::IniSystemReady);

#if UE_ENABLE_ICU && !UE_LLT_USE_PLATFORM_FILE_STUB
	// Initialize internationalization like FEngineLoop::PreInit does, otherwise ICU backed functionality
	// such as FRegexPattern/FRegexMatcher is unusable in standalone test runs.
	// ICU loads its data files from disk, so this can't be done when the platform file is stubbed.
	BeginInitTextLocalization();
#endif

#if WITH_COREUOBJECT
	LoadUObjectModule();
#endif

#if WITH_ENGINE
	LoadEngineModules();
#endif // WITH_ENGINE

#if WITH_EDITOR && WITH_ENGINE
	LoadEditorModules();
#endif // WITH_EDITOR && WITH_ENGINE

#if WITH_COREUOBJECT
	InitPackageLocalizationManager();
#endif // WITH_COREUOBJECT

#if WITH_EDITOR && WITH_ENGINE
	InitRendering();
#endif // WITH_EDITOR && WITH_ENGINE

	InitDerivedDataCache();

#if WITH_EDITOR && WITH_ENGINE
	InitSlate();
	InitSlateNullRenderer();
#endif // WITH_EDITOR && WITH_ENGINE
}

void PreInitPostStartup()
{
#if WITH_COREUOBJECT
	InitializeUObjectSystem();
#endif // WITH_COREUOBJECT

#if WITH_EDITOR && WITH_ENGINE
	InitEditor();
#endif
}

void CleanupLocalization()
{
	FTextLocalizationManager::TearDown();
	FInternationalization::TearDown();
}

void CleanupAll()
{
	RequestEngineExit(TEXT("Exiting"));

#if WITH_EDITOR && WITH_ENGINE
	CleanupEditor();
	CleanupSlate();
#endif
#if WITH_COREUOBJECT
	CleanupCoreUObject();
#endif

	FModuleManager::Get().UnloadModulesAtShutdown();

	CleanupAllThreadPools();
	
#if WITH_EDITOR && WITH_ENGINE
	CleanRendering();
#endif // WITH_EDITOR && WITH_ENGINE

	CleanupTaskGraph();

	CleanupLocalization();

#if USING_INSTRUMENTATION
	UE::Sanitizer::RaceDetector::Shutdown();
#endif
}