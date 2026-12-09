// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EngineDefines.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR && ENABLE_VISUAL_LOG && !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "Scripting/NavigationEditorSubsystem.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;

namespace UE::Navigation::BuildSubsystemTests
{

// A directory, held as an absolute path, removed with its files when the scope ends.
struct FScopedExportDirectory
{
	explicit FScopedExportDirectory(const FString& InPath)
		: Path(FPaths::ConvertRelativePathToFull(InPath))
	{
		IFileManager::Get().DeleteDirectory(*Path, /*RequireExists*/ false, /*Tree*/ true);
	}

	~FScopedExportDirectory()
	{
		IFileManager::Get().DeleteDirectory(*Path, /*RequireExists*/ false, /*Tree*/ true);
	}

	FString Path;
};

} // namespace UE::Navigation::BuildSubsystemTests

using UE::Navigation::BuildSubsystemTests::FScopedExportDirectory;

//----------------------------------------------------------------------//
// ExportNavigationData
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_ExportNavigationData,
	"System.Navigation.Scripting.Build.ExportNavigationDataWritesOneFilePerNavmesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_ExportNavigationData::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;
	Environment.NavSys->Build();

	int32 NumNavMeshes = 0;
	for (const ANavigationData* NavData : Environment.NavSys->NavDataSet)
	{
		NumNavMeshes += Cast<ARecastNavMesh>(NavData) != nullptr ? 1 : 0;
	}
	if (!TestTrue(TEXT("The environment registers at least one navmesh"), NumNavMeshes > 0))
	{
		return false;
	}

	const FScopedExportDirectory Directory(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("NavigationEditorSubsystemExport")));
	TArray<FString> Written;
	const FString Error = CaptureScriptError([World, &Directory, &Written]()
	{
		Written = UNavigationEditorSubsystem::ExportNavigationData(World, Directory.Path);
	});
	TestTrue(TEXT("Exporting raises nothing"), Error.IsEmpty());
	TestEqual(TEXT("One file per navmesh is returned"), Written.Num(), NumNavMeshes);
	for (const FString& File : Written)
	{
		TestTrue(FString::Printf(TEXT("%s exists"), *File), IFileManager::Get().FileExists(*File));
		TestTrue(TEXT("The file is under the requested directory"), FPaths::IsUnderDirectory(File, Directory.Path));
		TestTrue(TEXT("The file is an .obj"), File.EndsWith(TEXT(".obj")));
	}

	// a relative directory resolves under the project directory
	const FScopedExportDirectory RelativeTarget(FPaths::Combine(FPaths::ProjectDir(), TEXT("NavigationEditorSubsystemExportRelative")));
	TArray<FString> WrittenRelative;
	const FString RelativeError = CaptureScriptError([World, &WrittenRelative]()
	{
		WrittenRelative = UNavigationEditorSubsystem::ExportNavigationData(World, TEXT("NavigationEditorSubsystemExportRelative"));
	});
	TestTrue(TEXT("A relative directory raises nothing"), RelativeError.IsEmpty());
	TestEqual(TEXT("A relative export writes one file per navmesh"), WrittenRelative.Num(), NumNavMeshes);
	for (const FString& File : WrittenRelative)
	{
		TestFalse(TEXT("The returned path is absolute"), FPaths::IsRelative(File));
		TestTrue(TEXT("The relative directory resolved under the project directory"), FPaths::IsUnderDirectory(File, RelativeTarget.Path));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_ExportNavigationDataRaises,
	"System.Navigation.Scripting.Build.ExportNavigationDataRaises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_ExportNavigationDataRaises::RunTest(const FString& Parameters)
{
	{
		const FString Error = CaptureScriptError([]()
		{
			UNavigationEditorSubsystem::ExportNavigationData(nullptr);
		});
		TestTrue(TEXT("A null world raises"), Error.Contains(TEXT("World must not be null")));
	}
	{
		const FScopedBlankWorld Blank(TEXT("NavigationEditorSubsystemExportBlankWorld"));
		UWorld* World = Blank.World;
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::ExportNavigationData(World);
		});
		TestTrue(TEXT("No navigation system raises"), Error.Contains(TEXT("has no navigation system")));
	}

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;

	// a file where the directory should be
	const FScopedExportDirectory Directory(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("NavigationEditorSubsystemExportBlocked")));
	if (!TestTrue(TEXT("The export directory is created"), IFileManager::Get().MakeDirectory(*Directory.Path, /*Tree*/ true)))
	{
		return false;
	}
	const FString BlockingFile = FPaths::Combine(Directory.Path, TEXT("file"));
	if (TestTrue(TEXT("The blocking file is written"), FFileHelper::SaveStringToFile(TEXT("x"), *BlockingFile)))
	{
		const FString Error = CaptureScriptError([World, &BlockingFile]()
		{
			UNavigationEditorSubsystem::ExportNavigationData(World, BlockingFile);
		});
		TestTrue(TEXT("An uncreatable directory raises"), Error.Contains(TEXT("cannot be created")));
	}

	// no navigation data with a generator left in the set
	Environment.NavSys->UnregisterNavData(Environment.NavMesh);
	const FString Error = CaptureScriptError([World]()
	{
		UNavigationEditorSubsystem::ExportNavigationData(World);
	});
	TestTrue(TEXT("No generator raises"), Error.Contains(TEXT("No navigation data has a generator")));

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR && ENABLE_VISUAL_LOG && !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
