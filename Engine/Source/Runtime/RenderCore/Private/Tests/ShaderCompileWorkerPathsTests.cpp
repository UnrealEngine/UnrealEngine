// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ShaderCompileWorkerPaths.h"

namespace UE::Shaders::Private
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderCompileWorkerNativeCodeTest, "System.RenderCore.ShaderCompileWorkerPaths.NativeCode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FShaderCompileWorkerNativeCodeTest::RunTest(const FString& Parameters)
{
	const FString Project = TEXT("C:/Work/Project");
	const FString Engine = TEXT("C:/Work/Engine");
	const FString EngineModule = TEXT("C:/Work/Engine/Binaries/Win64/UnrealEditor-Core.dll");

	TestFalse(TEXT("An engine module"),
		IsUnderDirectoryOutsideEngine(EngineModule, Project, Engine));

	TestTrue(TEXT("A module in the project directory"),
		IsUnderDirectoryOutsideEngine(TEXT("C:/Work/Project/Binaries/Win64/UnrealEditor-Game.dll"), Project, Engine));

	TestTrue(TEXT("A module of a plugin in the project directory"),
		IsUnderDirectoryOutsideEngine(TEXT("C:/Work/Project/Plugins/Tool/Binaries/Win64/UnrealEditor-Tool.dll"), Project, Engine));

	TestFalse(TEXT("A module in a directory which only starts with the project directory's name"),
		IsUnderDirectoryOutsideEngine(TEXT("C:/Work/ProjectTwo/Binaries/Win64/UnrealEditor-Game.dll"), Project, Engine));

	// A project which contains its engine
	const FString OuterProject = TEXT("C:/Work");
	TestFalse(TEXT("An engine module when the engine is inside the project directory"),
		IsUnderDirectoryOutsideEngine(EngineModule, OuterProject, Engine));

	TestTrue(TEXT("A project module when the engine is inside the project directory"),
		IsUnderDirectoryOutsideEngine(TEXT("C:/Work/Binaries/Win64/UnrealEditor-Game.dll"), OuterProject, Engine));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderCompileWorkerLocationsTest, "System.RenderCore.ShaderCompileWorkerPaths.Locations",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FShaderCompileWorkerLocationsTest::RunTest(const FString& Parameters)
{
	IFileManager& FileManager = IFileManager::Get();
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("ShaderCompileWorkerPaths") / FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		FileManager.DeleteDirectory(*Root, false, true);
	};

	const FString EngineDir = Root / TEXT("Engine");
	const FString ProjectDir = Root / TEXT("Project");
	const FString LaunchDir = Root / TEXT("Launch");

	// The engine's worker is not checked for existence, so its path gives the executable name on this platform
	const FString EngineWorker = FindWorkerExecutablePaths(EngineDir, ProjectDir, nullptr).Default;
	const FString ExecutableName = FPaths::GetCleanFilename(EngineWorker);
	TestEqual(TEXT("The engine's worker is in the engine binaries directory"),
		EngineWorker, EngineDir / TEXT("Binaries") / FPlatformProcess::GetBinariesSubdirectory() / ExecutableName);

	TestTrue(TEXT("No project worker is reported when the project has none"),
		FindWorkerExecutablePaths(EngineDir, ProjectDir, nullptr).Project.IsEmpty());

	const FString ProjectWorker = ProjectDir / TEXT("Binaries") / FPlatformProcess::GetBinariesSubdirectory() / ExecutableName;
	const FString LaunchWorker = LaunchDir / ExecutableName;
	if (!TestTrue(TEXT("The stand-in worker files were written"),
		FFileHelper::SaveStringToFile(TEXTVIEW("stand-in"), *ProjectWorker) && FFileHelper::SaveStringToFile(TEXTVIEW("stand-in"), *LaunchWorker)))
	{
		return false;
	}

	// A project's worker is kept apart from the default, so that taking it up stays a separate decision
	const FWorkerExecutablePaths WithProject = FindWorkerExecutablePaths(EngineDir, ProjectDir, nullptr);
	TestEqual(TEXT("The default stays the engine's worker when the project has one"), WithProject.Default, EngineWorker);
	TestEqual(TEXT("The project's worker is reported"), WithProject.Project, ProjectWorker);

	if (!TestTrue(TEXT("The stand-in engine worker file was written"), FFileHelper::SaveStringToFile(TEXTVIEW("stand-in"), *EngineWorker)))
	{
		return false;
	}
	TestTrue(TEXT("The engine's worker is not reported as a project's when the engine directory is the project directory"),
		FindWorkerExecutablePaths(EngineDir, EngineDir, nullptr).Project.IsEmpty());

	const FWorkerExecutablePaths WithLaunchDir = FindWorkerExecutablePaths(EngineDir, ProjectDir, &LaunchDir);
	TestEqual(TEXT("The launch directory's worker is the default when asked for"), WithLaunchDir.Default, LaunchWorker);
	TestTrue(TEXT("The launch directory's worker takes the place of the project's"), WithLaunchDir.Project.IsEmpty());

	return true;
}

} // namespace UE::Shaders::Private

#endif // WITH_DEV_AUTOMATION_TESTS
