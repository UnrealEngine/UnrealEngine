// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationScriptingTestUtils.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Blueprint/ScriptExceptionCapture.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#if WITH_RECAST
#include "NavMesh/RecastNavMesh.h"
#include "NavigationEditorTestEnvironment.h"
#endif

namespace UE::Navigation::ScriptingTestUtils
{

const FNavigationBounds* FindVolumeBounds(TNotNull<const UNavigationSystemV1*> NavSys, TNotNull<const ANavMeshBoundsVolume*> Volume)
{
	for (const FNavigationBounds& Bounds : NavSys->GetNavigationBounds())
	{
		if (Bounds.UniqueID == Volume->GetUniqueID())
		{
			return &Bounds;
		}
	}
	return nullptr;
}

void ReleaseAllBuildLocks(TNotNull<UNavigationSystemV1*> NavSys)
{
	constexpr uint8 AllBuildLocks = ENavigationBuildLock::NoUpdateInEditor | ENavigationBuildLock::NoUpdateInPIE
		| ENavigationBuildLock::InitialLock | ENavigationBuildLock::Custom | ENavigationBuildLock::AsyncLoadLock;
	NavSys->RemoveNavigationBuildLock(AllBuildLocks, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
}

FScopedBlankWorld::FScopedBlankWorld(const TCHAR* Name)
	: World(UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, Name))
{
	World->SetNavigationSystem(nullptr);
}

FScopedBlankWorld::~FScopedBlankWorld()
{
	World->DestroyWorld(/*bInformEngineOfWorld*/ false);
	World->RemoveFromRoot();
}

FScopedCleanedUpWorld::FScopedCleanedUpWorld(const EWorldType::Type WorldType, const TCHAR* Name)
	: World(UWorld::CreateWorld(WorldType, /*bInformEngineOfWorld*/ false, Name))
{
	World->CleanupWorld();
}

namespace Private
{
// releases a world the guards do not destroy: unrooted, with its objects marked for kill
void ReleaseUndestroyedWorld(TNotNull<UWorld*> World)
{
	World->RemoveFromRoot();
	World->MarkObjectsPendingKill();
}
} // namespace Private

FScopedCleanedUpWorld::~FScopedCleanedUpWorld()
{
	Private::ReleaseUndestroyedWorld(World);
}

FScopedUninitializedWorld::FScopedUninitializedWorld(const TCHAR* Name)
	: World(UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false, Name, /*InWorldPackage*/ nullptr
		, /*bAddToRoot*/ true, /*InShaderPlatform*/ SP_NumPlatforms, /*InIVS*/ nullptr, /*bInSkipInitWorld*/ true))
{
}

FScopedUninitializedWorld::~FScopedUninitializedWorld()
{
	Private::ReleaseUndestroyedWorld(World);
}

EPythonTestOutcome RunPython(FAutomationTestBase& Test, const FString& Script)
{
	if (GEngine == nullptr || !FModuleManager::Get().IsModuleLoaded(TEXT("PythonScriptPlugin")))
	{
		Test.AddInfo(TEXT("skipped: Python unavailable"));
		return EPythonTestOutcome::Skipped;
	}

	// absolute: Python resolves a relative path against its own working directory, not the engine's
	const FString BasePath = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir())
		/ TEXT("NavigationScripting_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString ScriptPath = BasePath + TEXT(".py");
	const FString SourcePath = BasePath + TEXT(".src.py");
	const FString ResultPath = BasePath + TEXT(".result");

	// the result file carries "ok" or the traceback, so a raise inside Script is reported here rather than only in the log;
	// Script is read from its own file and compiled inside the try, so no quoting in it can break the wrapper and a syntax error
	// is a failure too; BaseException covers exit()
	FString Wrapped = TEXT("import traceback\nimport unreal\n");
	Wrapped += FString::Printf(TEXT("with open(r'%s', encoding='utf-8') as _source:\n    _script = _source.read()\n"), *SourcePath);
	Wrapped += TEXT("try:\n    exec(compile(_script, 'navigation_scripting_test', 'exec'))\n    _result = 'ok'\n");
	Wrapped += TEXT("except BaseException:\n    _result = traceback.format_exc()\n");
	Wrapped += FString::Printf(TEXT("with open(r'%s', 'w') as _file:\n    _file.write(_result)\n"), *ResultPath);

	if (!FFileHelper::SaveStringToFile(Script, *SourcePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		|| !FFileHelper::SaveStringToFile(Wrapped, *ScriptPath))
	{
		Test.AddError(FString::Printf(TEXT("Could not write the Python script files %s.*"), *BasePath));
		IFileManager::Get().Delete(*SourcePath);
		return EPythonTestOutcome::Failed;
	}

	GEngine->Exec(nullptr, *FString::Printf(TEXT("py \"%s\""), *ScriptPath));

	FString Result;
	const bool bHasResult = FFileHelper::LoadFileToString(Result, *ResultPath);
	IFileManager::Get().Delete(*ScriptPath);
	IFileManager::Get().Delete(*SourcePath);
	IFileManager::Get().Delete(*ResultPath);

	if (!bHasResult)
	{
		// the plugin is loaded but Python is not initialized: the command sits in the plugin's deferred queue, replayed only if
		// Python initializes later in this process
		Test.AddInfo(TEXT("skipped: Python did not run"));
		return EPythonTestOutcome::Skipped;
	}
	if (Result != TEXT("ok"))
	{
		Test.AddError(FString::Printf(TEXT("Python failed:\n%s"), *Result));
		return EPythonTestOutcome::Failed;
	}
	return EPythonTestOutcome::Passed;
}

FString CaptureScriptError(TFunction<void()>&& Func)
{
	FScopedScriptExceptionCapture Capture;
	FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Func));
	return Capture.GetCapturedMessage();
}

} // namespace UE::Navigation::ScriptingTestUtils

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
