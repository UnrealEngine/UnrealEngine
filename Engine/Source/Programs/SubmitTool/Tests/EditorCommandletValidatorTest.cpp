// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include "Logic/Validators/EditorCommandletValidator.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Models/SCFile.h"
#include "Parameters/SubmitToolParameters.h"

class FEditorCommandletValidatorTestHelper : public FEditorCommandletValidator
{
public:
	FEditorCommandletValidatorTestHelper(const FString& InDefinition = FString{})
		: FEditorCommandletValidator(
			FName(TEXT("TestEditorCommandlet")),
			FSubmitToolParameters{},
			MakeShared<FSubmitToolServiceProvider>(),
			InDefinition)
	{}

	void TestExtractArgumentValues(FString& InArguments, const FString& InKey, TSet<FString>& InOutValues, const TCHAR InDelimiter = TCHAR(',')) const
	{
		ExtractArgumentValues(InArguments, InKey, InOutValues, InDelimiter);
	}

	void TestAppendChangedFileArguments(const FString& InProjectFile, const TArray<FSCFileRef>& InFiles, FEditorParameters& InOutEditorParams) const
	{
		AppendChangedFileArguments(InProjectFile, InFiles, InOutEditorParams);
	}

	static bool TestTryGetPackageName(const FString& InProjectFile, const FString& InFilename, FString& OutPackageName)
	{
		return TryGetPackageName(InProjectFile, InFilename, OutPackageName);
	}
};

// A project with a plugin on disk, so package names resolve against real Content folders and plugin descriptors.
struct FEditorCommandletValidatorTestProject
{
	FEditorCommandletValidatorTestProject()
		: Root(FPaths::ConvertRelativePathToFull(FPlatformProcess::UserTempDir()) / TEXT("SubmitToolTests") / FGuid::NewGuid().ToString())
		, ProjectFile(Root / TEXT("MyGame/MyGame.uproject"))
	{
		FFileHelper::SaveStringToFile(TEXT("{}"), *ProjectFile);
		FFileHelper::SaveStringToFile(TEXT("{}"), *(Root / TEXT("MyGame/Plugins/MyPlugin/MyPlugin.uplugin")));
	}

	~FEditorCommandletValidatorTestProject()
	{
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	}

	FString Root;
	FString ProjectFile;
};


GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::ExtractArgumentValues::KeyNotPresent", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestHelper Helper;
	FString Args = TEXT("-SomeArg -OtherArg");
	TSet<FString> Values;
	Helper.TestExtractArgumentValues(Args, TEXT("-DisablePlugins="), Values);
	CHECK_EQUALS(TEXT("Arguments string is unchanged"), Args, FString(TEXT("-SomeArg -OtherArg")));
	CHECK_EQUALS(TEXT("No values extracted"), Values.Num(), 0);
}

GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::ExtractArgumentValues::SingleValueAtEnd", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestHelper Helper;
	FString Args = TEXT("-DisablePlugins=PluginA");
	TSet<FString> Values;
	Helper.TestExtractArgumentValues(Args, TEXT("-DisablePlugins="), Values);
	CHECK_EQUALS(TEXT("Arguments string is cleared"), Args, FString(TEXT("")));
	CHECK_EQUALS(TEXT("One value extracted"), Values.Num(), 1);
	CHECK_EQUALS(TEXT("Extracted value is correct"), Values.Contains(TEXT("PluginA")), true);
}

GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::ExtractArgumentValues::MultipleValuesAtEnd", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestHelper Helper;
	FString Args = TEXT("-DisablePlugins=A,B,C");
	TSet<FString> Values;
	Helper.TestExtractArgumentValues(Args, TEXT("-DisablePlugins="), Values);
	CHECK_EQUALS(TEXT("Arguments string is cleared"), Args, FString(TEXT("")));
	CHECK_EQUALS(TEXT("Three values extracted"), Values.Num(), 3);
	CHECK_EQUALS(TEXT("Value A present"), Values.Contains(TEXT("A")), true);
	CHECK_EQUALS(TEXT("Value B present"), Values.Contains(TEXT("B")), true);
	CHECK_EQUALS(TEXT("Value C present"), Values.Contains(TEXT("C")), true);
}

GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::ExtractArgumentValues::KeyInMiddleOfArguments", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestHelper Helper;
	FString Args = TEXT("-Args -DisablePlugins=A,B,C -OtherArg");
	TSet<FString> Values;
	Helper.TestExtractArgumentValues(Args, TEXT("-DisablePlugins="), Values);
	CHECK_EQUALS(TEXT("Key and values removed from arguments"), Args, FString(TEXT("-Args -OtherArg")));
	CHECK_EQUALS(TEXT("Three values extracted"), Values.Num(), 3);
	CHECK_EQUALS(TEXT("Value A present"), Values.Contains(TEXT("A")), true);
	CHECK_EQUALS(TEXT("Value B present"), Values.Contains(TEXT("B")), true);
	CHECK_EQUALS(TEXT("Value C present"), Values.Contains(TEXT("C")), true);
}

GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::ExtractArgumentValues::CustomDelimiter", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestHelper Helper;
	FString Args = TEXT("-EnablePlugins=X|Y|Z");
	TSet<FString> Values;
	Helper.TestExtractArgumentValues(Args, TEXT("-EnablePlugins="), Values, TEXT('|'));
	CHECK_EQUALS(TEXT("Arguments string is cleared"), Args, FString(TEXT("")));
	CHECK_EQUALS(TEXT("Three values extracted with custom delimiter"), Values.Num(), 3);
	CHECK_EQUALS(TEXT("Value X present"), Values.Contains(TEXT("X")), true);
	CHECK_EQUALS(TEXT("Value Y present"), Values.Contains(TEXT("Y")), true);
	CHECK_EQUALS(TEXT("Value Z present"), Values.Contains(TEXT("Z")), true);
}

GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::ExtractArgumentValues::MergesWithExistingValues", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestHelper Helper;
	FString Args = TEXT("-DisablePlugins=NewPlugin");
	TSet<FString> Values;
	Values.Add(TEXT("ExistingPlugin"));
	Helper.TestExtractArgumentValues(Args, TEXT("-DisablePlugins="), Values);
	CHECK_EQUALS(TEXT("Both old and new values present"), Values.Num(), 2);
	CHECK_EQUALS(TEXT("Existing value retained"), Values.Contains(TEXT("ExistingPlugin")), true);
	CHECK_EQUALS(TEXT("New value added"), Values.Contains(TEXT("NewPlugin")), true);
}

GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::TryGetPackageName::MountsFromNearestContentFolder", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestProject Project;
	const auto Resolve = [&Project](const TCHAR* InRelativePath, FString& OutPackageName)
	{
		return FEditorCommandletValidatorTestHelper::TestTryGetPackageName(Project.ProjectFile, Project.Root / InRelativePath, OutPackageName);
	};
	FString PackageName;

	CHECK_EQUALS(TEXT("Project content resolves"), Resolve(TEXT("MyGame/Content/Maps/MyMap.umap"), PackageName), true);
	CHECK_EQUALS_SENSITIVE(TEXT("Project content mounts under /Game"), PackageName, FString(TEXT("/Game/Maps/MyMap")));

	CHECK_EQUALS(TEXT("Plugin content resolves"), Resolve(TEXT("MyGame/Plugins/MyPlugin/Content/Meshes/MyMesh.uasset"), PackageName), true);
	CHECK_EQUALS_SENSITIVE(TEXT("Plugin content mounts under the plugin name"), PackageName, FString(TEXT("/MyPlugin/Meshes/MyMesh")));

	CHECK_EQUALS(TEXT("A nested folder named Content resolves"), Resolve(TEXT("MyGame/Plugins/MyPlugin/Content/UI/Content/Icon.uasset"), PackageName), true);
	CHECK_EQUALS_SENSITIVE(TEXT("A nested folder named Content stays in the package path"), PackageName, FString(TEXT("/MyPlugin/UI/Content/Icon")));

	CHECK_EQUALS(TEXT("A Content folder without a project or plugin does not resolve"),
		Resolve(TEXT("MyGame/Plugins/NoDescriptor/Content/Other.uasset"), PackageName), false);
	CHECK_EQUALS(TEXT("A file outside a Content folder does not resolve"), Resolve(TEXT("MyGame/Source/Stray.uasset"), PackageName), false);
}

GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::AppendChangedFileArguments::PassesEachFileOrReportsIt", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestProject Project;
	FEditorCommandletValidatorTestHelper Helper(TEXT("(PackagesArgument=\"-Packages=\",ConfigFilesArgument=\"-Inis=\")"));

	const FString Map = Project.Root / TEXT("MyGame/Content/Maps/MyMap.umap");
	const FString Mesh = Project.Root / TEXT("MyGame/Plugins/MyPlugin/Content/Meshes/MyMesh.uasset");
	const FString Tags = Project.Root / TEXT("MyGame/Config/Tags/MyTags.ini");
	const FString Plugin = Project.Root / TEXT("MyGame/Plugins/MyPlugin/MyPlugin.uplugin");
	const FString Deleted = Project.Root / TEXT("MyGame/Content/Maps/Removed.umap");
	const FString Stray = Project.Root / TEXT("MyGame/Plugins/NoDescriptor/Content/Other.uasset");
	const FString Plus = Project.Root / TEXT("MyGame/Content/Maps/Map+Variant.umap");

	TArray<FSCFileRef> Files;
	Files.Add(MakeShared<FSCFile>(Map, FString(), ESCFileState::Edit));
	Files.Add(MakeShared<FSCFile>(Mesh, FString(), ESCFileState::Add));
	Files.Add(MakeShared<FSCFile>(Tags, FString(), ESCFileState::Edit));
	Files.Add(MakeShared<FSCFile>(Plugin, FString(), ESCFileState::Edit));
	Files.Add(MakeShared<FSCFile>(Deleted, FString(), ESCFileState::Delete));
	Files.Add(MakeShared<FSCFile>(Stray, FString(), ESCFileState::Edit));
	Files.Add(MakeShared<FSCFile>(Plus, FString(), ESCFileState::Edit));

	FEditorParameters EditorParams;
	EditorParams.EditorArguments = TEXT("MyGame -Run=Commandlet");
	Helper.TestAppendChangedFileArguments(Project.ProjectFile, Files, EditorParams);

	CHECK_EQUALS_SENSITIVE(TEXT("Packages and ini files are appended"), EditorParams.EditorArguments,
		FString::Printf(TEXT("MyGame -Run=Commandlet -Packages=\"/Game/Maps/MyMap+/MyPlugin/Meshes/MyMesh\" -Inis=\"%s\""), *Tags));
	CHECK_EQUALS(TEXT("Every file that cannot be passed is reported"), EditorParams.FilesNotPassed.Num(), 4);
	CHECK_EQUALS(TEXT("The plugin descriptor is reported"), EditorParams.FilesNotPassed.Contains(Plugin), true);
	CHECK_EQUALS(TEXT("The deleted file is reported"), EditorParams.FilesNotPassed.Contains(Deleted), true);
	CHECK_EQUALS(TEXT("The unresolved file is reported"), EditorParams.FilesNotPassed.Contains(Stray), true);
	CHECK_EQUALS(TEXT("The file with a '+' is reported"), EditorParams.FilesNotPassed.Contains(Plus), true);
}

GROUP_TEST_CASE("EditorCommandletValidatorTest", "SubmitTool::Logic::Validators::FEditorCommandletValidator::AppendChangedFileArguments::NothingWithoutPackagesArgument", "[SubmitTool][Logic][Validators][FEditorCommandletValidator]")
{
	FEditorCommandletValidatorTestProject Project;
	FEditorCommandletValidatorTestHelper Helper;

	TArray<FSCFileRef> Files;
	Files.Add(MakeShared<FSCFile>(Project.Root / TEXT("MyGame/Content/Maps/MyMap.umap"), FString(), ESCFileState::Edit));
	Files.Add(MakeShared<FSCFile>(Project.Root / TEXT("MyGame/Content/Maps/Removed.umap"), FString(), ESCFileState::Delete));

	FEditorParameters EditorParams;
	EditorParams.EditorArguments = TEXT("MyGame -Run=Commandlet -P4Changelist=1");
	Helper.TestAppendChangedFileArguments(Project.ProjectFile, Files, EditorParams);

	CHECK_EQUALS(TEXT("Arguments are unchanged"), EditorParams.EditorArguments, FString(TEXT("MyGame -Run=Commandlet -P4Changelist=1")));
	CHECK_EQUALS(TEXT("No file is reported"), EditorParams.FilesNotPassed.Num(), 0);
}

#endif
