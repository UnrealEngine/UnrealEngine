// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestDiscovery.h"

#if WITH_MODULAR_TEST_RUNNER

#include "Interfaces/IPluginManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ModularTestConfigRegistry.h"
#include "ModularTestRegistry.h"
#include "ModularTestRunner.h"
#include "ModularTest.h"
#include "ModularTestLog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#if WITH_EDITOR
#include "IPythonScriptPlugin.h"
#include "IPythonAdditionalPaths.h"
#include "Misc/AutomationTest.h"
#include "Hash/xxhash.h"
#include "IAutomationControllerModule.h"
#include "IAutomationControllerManager.h"
#endif

namespace ModularTestDiscovery::Private
{

bool IsValidTestClass(UClass* Class)
{
	if (!Class
		|| !Class->IsChildOf(UModularTest::StaticClass())
		|| Class->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists))
	{
		return false;
	}
#if WITH_EDITOR
	if (Class->GetName().EndsWith(TEXT("_REINST"))) // Python pattern (suffix)
	{
		return false;
	}
	if (Class->GetName().StartsWith(TEXT("REINST_"))) // Blueprint pattern (prefix)
	{
		return false;
	}
	if (Class->ClassGeneratedBy && Class->GetName().StartsWith(TEXT("SKEL_")))
	{
		return false;
	}
#endif
	return true;
}

#if WITH_EDITOR

static bool IsPythonGeneratedClass(UClass* Class)
{
	static const FName PythonGeneratedClassName(TEXT("PythonGeneratedClass"));
	return Class && Class->GetClass()->GetFName() == PythonGeneratedClassName;
}

// Reinstancer skips classes the new exec didn't redeclare; trash them here.
static void TrashOrphanedPythonClasses(const TArray<TWeakObjectPtr<UClass>>& PreExecSnapshot)
{
	const ERenameFlags TrashRenameFlags = REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional;

	for (const TWeakObjectPtr<UClass>& WeakClass : PreExecSnapshot)
	{
		UClass* Class = WeakClass.Get();
		if (!Class)
		{
			continue;
		}

		if (Class->HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			continue;
		}

		const FString TrashName = MakeUniqueObjectName(Class->GetOuter(), Class->GetClass(), *FString::Printf(TEXT("%ls_REINST"), *Class->GetName())).ToString();

		// CDO retains its public flags and original name otherwise; StaticFindObject would still hand it out.
		if (UObject* CDO = Class->GetDefaultObject(false))
		{
			CDO->ClearFlags(RF_Public | RF_Standalone);
			CDO->SetFlags(RF_NewerVersionExists);
			CDO->Rename(nullptr, GetTransientPackage(), TrashRenameFlags);
		}

		Class->ClassFlags |= CLASS_NewerVersionExists;
		Class->SetFlags(RF_NewerVersionExists);
		Class->ClearFlags(RF_Public | RF_Standalone);
		Class->Rename(*TrashName, nullptr, TrashRenameFlags);

		UE_LOGF(LogModularTest, Display, "Trashed orphaned Python test class '%ls'.", *TrashName);
	}
}

static void SnapshotPythonClassesInPackage(UPackage* Package, TArray<TWeakObjectPtr<UClass>>& OutClasses)
{
	if (!Package)
	{
		return;
	}

	ForEachObjectWithPackage(Package, [&OutClasses](UObject* Object)
	{
		UClass* MaybeClass = Cast<UClass>(Object);
		if (IsPythonGeneratedClass(MaybeClass))
		{
			OutClasses.Add(MaybeClass);
		}
		return true;
	});
}

static FString DerivePackageNameFromPyFile(const FString& PyFile, IPythonScriptPlugin* PythonPlugin)
{
	FString PackageName;
	bool bConverted = FPackageName::TryConvertFilenameToLongPackageName(PyFile, PackageName);
	if (!bConverted && PythonPlugin)
	{
		bConverted = PythonPlugin->GetAdditionalPathsInterface().TryConvertFilenameToAdditionalPathMountPoint(PyFile, PackageName);
	}

	if (!bConverted)
	{
		return FString();
	}

	PackageName = FPaths::ChangeExtension(PackageName, TEXT(""));
	PackageName += TEXT("_PY");
	return PackageName;
}

// Covers MTF-driven and controller-driven runs; a direct StartTestByName has a 1-tick window where all three signals read false.
static bool IsAutomationDispatchBusy()
{
	if (FAutomationTestFramework::Get().GetCurrentTest() != nullptr)
	{
		return true;
	}

	if (FModularTestRunner::IsDiscovering() || FModularTestRunner::IsRunning())
	{
		return true;
	}

	IAutomationControllerModule* ControllerModule = FModuleManager::GetModulePtr<IAutomationControllerModule>("AutomationController");
	if (!ControllerModule)
	{
		return false;
	}

	IAutomationControllerManagerPtr Controller = ControllerModule->GetAutomationController();
	if (!Controller.IsValid())
	{
		return false;
	}

	return Controller->GetTestState() == EAutomationControllerModuleState::Running;
}

#endif

}

static bool ParseSingleEntry(const TSharedPtr<FJsonObject>& JsonObject, const FString& SourceLabel, int32 EntryIndex, FModularTestConfigEntry& OutEntry)
{
	if (!JsonObject.IsValid())
	{
		UE_LOGF(LogModularTest, Error, "%ls: TestConfig[%d] must be an object", *SourceLabel, EntryIndex);
		return false;
	}

	static const TSet<FString> AllowedFields = { TEXT("TestPlugin"), TEXT("Suites"), TEXT("TagFilter"), TEXT("Then") };

	for (const TPair<FString, TSharedPtr<FJsonValue>> Pair : JsonObject->Values)
	{
		if (AllowedFields.Contains(Pair.Key))
		{
			continue;
		}

		UE_LOGF(LogModularTest, Error, "%ls: TestConfig[%d] has unknown field \"%ls\" (allowed: TestPlugin, Suites, TagFilter, Then)", *SourceLabel, EntryIndex, *Pair.Key);
		return false;
	}

	{
		FString TmpTestPlugin;
		JsonObject->TryGetStringField(TEXT("TestPlugin"), TmpTestPlugin);
		OutEntry.TestPlugin = FModularTestUnresolvedPluginRef(MoveTemp(TmpTestPlugin));
	}

	if (OutEntry.TestPlugin.IsEmpty())
	{
		UE_LOGF(LogModularTest, Error, "%ls: TestConfig[%d] missing required field \"TestPlugin\"", *SourceLabel, EntryIndex);
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* SuitesArray = nullptr;
	if (JsonObject->TryGetArrayField(TEXT("Suites"), SuitesArray) && SuitesArray)
	{
		for (const TSharedPtr<FJsonValue>& SuiteValue : *SuitesArray)
		{
			FString SuiteName;
			if (SuiteValue->TryGetString(SuiteName))
			{
				OutEntry.Suites.Add(MoveTemp(SuiteName));
			}
		}
	}

	const TSharedPtr<FJsonValue> TagFilterValue = JsonObject->TryGetField(TEXT("TagFilter"));
	if (TagFilterValue.IsValid() && TagFilterValue->Type != EJson::Null)
	{
		FString TagFilterString;
		if (!TagFilterValue->TryGetString(TagFilterString))
		{
			UE_LOGF(LogModularTest, Error, "%ls: TestConfig[%d].TagFilter must be a string expression (e.g. \"[Smoke] AND NOT [Slow]\")", *SourceLabel, EntryIndex);
			return false;
		}
		OutEntry.TagFilter = MoveTemp(TagFilterString);
	}

	return true;
}

static bool ParseEntryAndThenForTest(const TSharedPtr<FJsonObject>& JsonObject, const FString& SourceLabel, const FModularTestUnresolvedPluginRef& ParentCompanion, const TArray<FModularTestUnresolvedPluginRef>& AncestorCompanions, FModularTestConfig& OutConfig)
{
	FModularTestConfigEntry Entry;
	if (!ParseSingleEntry(JsonObject, SourceLabel, OutConfig.Entries.Num(), Entry))
	{
		return false;
	}

	Entry.DependsOnCompanion = ParentCompanion;

	if (AncestorCompanions.Contains(Entry.TestPlugin))
	{
		UE_LOGF(LogModularTest, Error, "%ls: TestConfig \"Then\" nesting forms a cycle on TestPlugin '%ls'.", *SourceLabel, *Entry.TestPlugin.ToString());
		return false;
	}

	for (const FModularTestConfigEntry& Existing : OutConfig.Entries)
	{
		if (Existing.TestPlugin == Entry.TestPlugin)
		{
			UE_LOGF(LogModularTest, Error, "%ls: TestConfig duplicates TestPlugin '%ls' (including across \"Then\" nesting); runner lookup is keyed by TestPlugin, so each value must appear at most once.", *SourceLabel, *Entry.TestPlugin.ToString());
			return false;
		}
	}

	const FModularTestUnresolvedPluginRef ThisCompanion = Entry.TestPlugin;
	OutConfig.Entries.Add(MoveTemp(Entry));

	const TArray<TSharedPtr<FJsonValue>>* ThenArray = nullptr;
	if (!JsonObject->TryGetArrayField(TEXT("Then"), ThenArray) || !ThenArray)
	{
		return true;
	}

	TArray<FModularTestUnresolvedPluginRef> ChildAncestors = AncestorCompanions;
	ChildAncestors.Add(ThisCompanion);

	for (const TSharedPtr<FJsonValue>& ChildValue : *ThenArray)
	{
		const TSharedPtr<FJsonObject>* ChildObject = nullptr;
		if (!ChildValue->TryGetObject(ChildObject) || !ChildObject || !(*ChildObject).IsValid())
		{
			UE_LOGF(LogModularTest, Error, "%ls: TestConfig \"Then\" under '%ls' must contain only objects.", *SourceLabel, *ThisCompanion.ToString());
			return false;
		}

		if (!ParseEntryAndThenForTest(*ChildObject, SourceLabel, ThisCompanion, ChildAncestors, OutConfig))
		{
			return false;
		}
	}

	return true;
}

bool FModularTestDiscovery::ParseEntriesArrayForTest(const TArray<TSharedPtr<FJsonValue>>& Values, const FString& SourceLabel, FModularTestConfig& OutConfig)
{
	OutConfig.SourceLabel = SourceLabel;
	OutConfig.Entries.Reset();

	for (const TSharedPtr<FJsonValue>& Value : Values)
	{
		const TSharedPtr<FJsonObject>* EntryObject = nullptr;
		if (!Value->TryGetObject(EntryObject) || !EntryObject || !(*EntryObject).IsValid())
		{
			UE_LOGF(LogModularTest, Error, "%ls: TestConfig[%d] must be an object", *SourceLabel, OutConfig.Entries.Num());
			OutConfig.Entries.Reset();
			return false;
		}

		if (!ParseEntryAndThenForTest(*EntryObject, SourceLabel, FModularTestUnresolvedPluginRef(), TArray<FModularTestUnresolvedPluginRef>(), OutConfig))
		{
			OutConfig.Entries.Reset();
			return false;
		}
	}

	return OutConfig.IsValid();
}

bool FModularTestDiscovery::ParseTestConfigValueForTest(const TSharedPtr<FJsonValue>& Value, const FString& SourceLabel, FModularTestConfig& OutConfig)
{
	if (!Value.IsValid())
	{
		UE_LOGF(LogModularTest, Error, "%ls: TestConfig field is missing or null", *SourceLabel);
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* ArrayValues = nullptr;
	if (Value->TryGetArray(ArrayValues) && ArrayValues)
	{
		return ParseEntriesArrayForTest(*ArrayValues, SourceLabel, OutConfig);
	}

	const TSharedPtr<FJsonObject>* AsObject = nullptr;
	if (Value->TryGetObject(AsObject) && AsObject && (*AsObject).IsValid())
	{
		TArray<TSharedPtr<FJsonValue>> SyntheticArray;
		SyntheticArray.Add(MakeShared<FJsonValueObject>(*AsObject));
		return ParseEntriesArrayForTest(SyntheticArray, SourceLabel, OutConfig);
	}

	UE_LOGF(LogModularTest, Error, "%ls: TestConfig must be an object (single entry) or array (multiple entries)", *SourceLabel);
	return false;
}

TOptional<FModularTestConfig> FModularTestDiscovery::LoadTestConfigFromFile(const FString& AbsPath)
{
	FString JsonString;
	if (!FFileHelper::LoadFileToString(JsonString, *AbsPath))
	{
		UE_LOGF(LogModularTest, Error, "%ls: could not be opened", *AbsPath);
		return {};
	}

	TSharedPtr<FJsonValue> RootValue;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
	if (!FJsonSerializer::Deserialize(Reader, RootValue) || !RootValue.IsValid())
	{
		UE_LOGF(LogModularTest, Error, "%ls: JSON parse failed", *AbsPath);
		return {};
	}

	const TArray<TSharedPtr<FJsonValue>>* ArrayValues = nullptr;
	if (!RootValue->TryGetArray(ArrayValues) || !ArrayValues)
	{
		UE_LOGF(LogModularTest, Error, "%ls: standalone .testconfig.json must be a JSON array (object shorthand is only allowed inside a .uplugin)", *AbsPath);
		return {};
	}

	FModularTestConfig Config;
	if (!ParseEntriesArrayForTest(*ArrayValues, AbsPath, Config))
	{
		return {};
	}

	return Config;
}

namespace ModularTestDiscovery::Private
{

TOptional<FModularTestConfig> ParseTestConfigFromPlugin(const FString& PluginName)
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	if (!Plugin.IsValid())
	{
		return {};
	}

	TSharedPtr<FJsonObject> Json;

#if WITH_EDITOR
	Json = Plugin->GetDescriptorJson();
#else
	FString JsonString;
	if (FFileHelper::LoadFileToString(JsonString, *Plugin->GetDescriptorFileName()))
	{
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
		FJsonSerializer::Deserialize(Reader, Json);
	}
#endif

	if (!Json.IsValid())
	{
		return {};
	}

	const TSharedPtr<FJsonValue> TestConfigValue = Json->TryGetField(TEXT("TestConfig"));
	if (!TestConfigValue.IsValid())
	{
		return {};
	}

	const FString SourceLabel = Plugin->GetDescriptorFileName();

	FModularTestConfig Config;
	if (!FModularTestDiscovery::ParseTestConfigValueForTest(TestConfigValue, SourceLabel, Config))
	{
		return {};
	}

	return Config;
}

}

TMap<FString, FModularTestConfig> FModularTestDiscovery::FindAllTestConfigs()
{
	FModularTestConfigRegistry& Registry = FModularTestConfigRegistry::Get();
	Registry.EnsureBuilt();
	return Registry.AllByParent();
}

TOptional<FModularTestConfig> FModularTestDiscovery::FindTestConfigFor(const FString& TargetName)
{
	FModularTestConfigRegistry& Registry = FModularTestConfigRegistry::Get();

	if (const FModularTestConfig* Config = Registry.FindByParentPlugin(TargetName))
	{
		return *Config;
	}

	return ModularTestDiscovery::Private::ParseTestConfigFromPlugin(TargetName);
}

void FModularTestDiscovery::DiscoverCppTests(const FString& TestCompanionPluginName, const FString& PluginUnderTestName, const TArray<UClass*>& AllTestClasses)
{
	TSharedPtr<IPlugin> CompanionPlugin = IPluginManager::Get().FindPlugin(TestCompanionPluginName);
	if (!CompanionPlugin.IsValid())
	{
		return;
	}

	TSet<FString> CompanionModuleNames;
	CompanionModuleNames.Reserve(CompanionPlugin->GetDescriptor().Modules.Num());
	for (const FModuleDescriptor& Module : CompanionPlugin->GetDescriptor().Modules)
	{
		CompanionModuleNames.Add(Module.Name.ToString());
	}

	for (UClass* TestClass : AllTestClasses)
	{
		if (!ModularTestDiscovery::Private::IsValidTestClass(TestClass) || !TestClass->HasAnyClassFlags(CLASS_Native))
		{
			continue;
		}

		FString ClassModuleName = TestClass->GetPackage()->GetName();
		ClassModuleName.RemoveFromStart(TEXT("/Script/"));

		if (CompanionModuleNames.Contains(ClassModuleName))
		{
			FModularTestRegistry::Get().AddDiscoveredTest(PluginUnderTestName, TestCompanionPluginName, TSubclassOf<UModularTest>(TestClass));
			UE_LOGF(LogModularTest, Display, "Discovered C++ test: %ls in %ls", *TestClass->GetName(), *TestCompanionPluginName);
		}
	}
}

void FModularTestDiscovery::DiscoverBlueprintTests(const FString& TestCompanionPluginName, const FString& PluginUnderTestName)
{
	TSharedPtr<IPlugin> CompanionPlugin = IPluginManager::Get().FindPlugin(TestCompanionPluginName);
	if (!CompanionPlugin.IsValid() || !CompanionPlugin->CanContainContent())
	{
		return;
	}

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

	const FString ContentPath = FString::Printf(TEXT("/%s"), *TestCompanionPluginName);

	AssetRegistry.ScanPathsSynchronous({ ContentPath });

	// Get all class names derived from UModularTest (includes BP-generated classes).
	// Works for both cooked and uncooked builds.
	TSet<FTopLevelAssetPath> DerivedClassNames;
	AssetRegistry.GetDerivedClassNames(
		{ UModularTest::StaticClass()->GetClassPathName() },
		TSet<FTopLevelAssetPath>(),
		DerivedClassNames);

	for (const FTopLevelAssetPath& ClassPath : DerivedClassNames)
	{
		FNameBuilder PackageNameBuilder;
		ClassPath.GetPackageName().ToString(PackageNameBuilder);
		FStringView PackageName(PackageNameBuilder);

		if (FPackageName::IsScriptPackage(PackageName))
		{
			continue;
		}
		if (!PackageName.StartsWith(ContentPath))
		{
			continue;
		}

		UClass* TestClass = FindObject<UClass>(ClassPath);
		if (!TestClass)
		{
			TestClass = LoadObject<UClass>(nullptr, *ClassPath.ToString());
		}

		if (!TestClass)
		{
			continue;
		}

		if (TestClass->GetClass()->GetFName() == TEXT("PythonGeneratedClass"))
		{
			continue;
		}

		if (ModularTestDiscovery::Private::IsValidTestClass(TestClass))
		{
			FModularTestRegistry::Get().AddDiscoveredTest(PluginUnderTestName, TestCompanionPluginName, TSubclassOf<UModularTest>(TestClass));
			UE_LOGF(LogModularTest, Display, "Discovered content test (%ls): %ls in %ls", *TestClass->GetClass()->GetName(), *TestClass->GetName(), *TestCompanionPluginName);
		}
	}
}

void FModularTestDiscovery::DiscoverPythonTests(const FString& TestCompanionPluginName, const FString& PluginUnderTestName)
{
	TArray<FString> PyFiles = FindPythonTestFiles(TestCompanionPluginName);
	if (PyFiles.Num() == 0)
	{
		return;
	}

#if WITH_EDITOR
	IPythonScriptPlugin* PythonPlugin = nullptr;
	if (FModuleManager::Get().IsModuleLoaded(TEXT("PythonScriptPlugin")))
	{
		PythonPlugin = IPythonScriptPlugin::Get();
		if (PythonPlugin)
		{
			PythonPlugin->ForceEnablePythonAtRuntime();
			if (!PythonPlugin->IsPythonAvailable())
			{
				if (PythonPlugin->IsPythonConfigured())
				{
					UE_LOGF(LogModularTest, Error, "Python force-enable failed. Cannot run Python tests from '%ls'.", *TestCompanionPluginName);
				}
				else
				{
					UE_LOGF(LogModularTest, Display, "Python not yet configured; skipping Python test discovery for '%ls'.", *TestCompanionPluginName);
				}
				PythonPlugin = nullptr;
			}
		}
	}

	if (PythonPlugin)
	{
		UE_LOGF(LogModularTest, Display, "Executing %d Python test file(s) from '%ls'.", PyFiles.Num(), *TestCompanionPluginName);

		TSet<FString> CurrentFiles;
		CurrentFiles.Reserve(PyFiles.Num());
		for (const FString& PyFile : PyFiles)
		{
			CurrentFiles.Add(PyFile);
		}

		TSharedPtr<IPlugin> ScopePlugin = IPluginManager::Get().FindPlugin(TestCompanionPluginName);

		TArray<FString> ScopeRoots;
		if (ScopePlugin.IsValid())
		{
			ScopeRoots.Add(FPaths::ConvertRelativePathToFull(FPaths::Combine(ScopePlugin->GetContentDir(), TEXT("Python"), TEXT("Tests"))));
		}

		TArray<FString> AdditionalPaths;
		PythonPlugin->GetAdditionalPathsInterface().GetAdditionalPaths(*TestCompanionPluginName, AdditionalPaths);
		for (const FString& AdditionalPath : AdditionalPaths)
		{
			ScopeRoots.Add(FPaths::ConvertRelativePathToFull(FPaths::Combine(AdditionalPath, TEXT("Tests"))));
		}

		const bool bDispatchBusy = ModularTestDiscovery::Private::IsAutomationDispatchBusy();

		// Without scope roots we would walk other plugins' fingerprints; with dispatch busy a class swap would crash dispatch.
		if (ScopeRoots.Num() > 0 && !bDispatchBusy)
		{
			TArray<FString> TrackedFiles;
			FModularTestRegistry::Get().GetTrackedPythonFiles(TrackedFiles);
			for (const FString& TrackedFile : TrackedFiles)
			{
				if (CurrentFiles.Contains(TrackedFile))
				{
					continue;
				}

				const FString TrackedFileFull = FPaths::ConvertRelativePathToFull(TrackedFile);
				bool bInScope = false;
				for (const FString& ScopeRoot : ScopeRoots)
				{
					if (TrackedFileFull.StartsWith(ScopeRoot, ESearchCase::IgnoreCase))
					{
						bInScope = true;
						break;
					}
				}

				if (!bInScope)
				{
					continue;
				}

				const FString StalePackageName = ModularTestDiscovery::Private::DerivePackageNameFromPyFile(TrackedFile, PythonPlugin);
				UPackage* StalePackage = !StalePackageName.IsEmpty() ? FindObject<UPackage>(nullptr, *StalePackageName) : nullptr;

				TArray<TWeakObjectPtr<UClass>> StaleClasses;
				ModularTestDiscovery::Private::SnapshotPythonClassesInPackage(StalePackage, StaleClasses);

				if (StaleClasses.Num() > 0)
				{
					UE_LOGF(LogModularTest, Display, "Python test file '%ls' was deleted; trashing %d orphaned class(es).", *TrackedFile, StaleClasses.Num());
					ModularTestDiscovery::Private::TrashOrphanedPythonClasses(StaleClasses);
				}

				FModularTestRegistry::Get().ForgetPythonFile(TrackedFile);
			}
		}

		TArray<FString> ExpectedPackageNames;

		for (const FString& PyFile : PyFiles)
		{
			const FString PackageName = ModularTestDiscovery::Private::DerivePackageNameFromPyFile(PyFile, PythonPlugin);
			UPackage* ExistingPackage = !PackageName.IsEmpty() ? FindObject<UPackage>(nullptr, *PackageName) : nullptr;

			bool bHasValidClasses = false;
			TArray<TWeakObjectPtr<UClass>> PreExecSnapshot;
			if (ExistingPackage)
			{
				ForEachObjectWithPackage(ExistingPackage, [&bHasValidClasses, &PreExecSnapshot](UObject* Object)
				{
					UClass* MaybeClass = Cast<UClass>(Object);
					if (!MaybeClass)
					{
						return true;
					}

					if (ModularTestDiscovery::Private::IsValidTestClass(MaybeClass))
					{
						bHasValidClasses = true;
					}

					if (ModularTestDiscovery::Private::IsPythonGeneratedClass(MaybeClass))
					{
						PreExecSnapshot.Add(MaybeClass);
					}

					return true;
				});
			}

			const FFileStatData StatData = IFileManager::Get().GetStatData(*PyFile);

			// A vanished file should not trigger re-exec; skip the I/O and keep the prior classes if any.
			if (!StatData.bIsValid)
			{
				UE_LOGF(LogModularTest, Warning, "Python test file '%ls' stat failed; keeping previously discovered classes.", *PyFile);
				if (bHasValidClasses && !PackageName.IsEmpty())
				{
					ExpectedPackageNames.Add(PackageName);
				}
				continue;
			}

			FPythonFileFingerprint Fingerprint;
			Fingerprint.ModifiedTime = StatData.ModificationTime;
			Fingerprint.Size = StatData.FileSize;

			TArray<uint8> FileBytes;
			if (Fingerprint.Size > 0)
			{
				if (!FFileHelper::LoadFileToArray(FileBytes, *PyFile))
				{
					UE_LOGF(LogModularTest, Warning, "Python test file '%ls' read failed; keeping previously discovered classes.", *PyFile);
					if (bHasValidClasses && !PackageName.IsEmpty())
					{
						ExpectedPackageNames.Add(PackageName);
					}
					continue;
				}

				Fingerprint.ContentHash = FXxHash64::HashBuffer(FileBytes.GetData(), FileBytes.Num()).Hash;
			}

			const bool bChanged = FModularTestRegistry::Get().HasPythonFileChanged(PyFile, Fingerprint);
			if (!bChanged && bHasValidClasses)
			{
				ExpectedPackageNames.Add(PackageName);
				continue;
			}

			// Swapping classes under a queued/running test would crash the dispatch loop; defer the swap.
			if (bChanged && bDispatchBusy && bHasValidClasses)
			{
				UE_LOGF(LogModularTest, Warning, "Automation dispatch busy; deferring Python re-discovery for '%ls'.", *PyFile);
				if (!PackageName.IsEmpty())
				{
					ExpectedPackageNames.Add(PackageName);
				}
				continue;
			}

			if (bChanged && ExistingPackage)
			{
				UE_LOGF(LogModularTest, Display, "Re-discovering Python test file '%ls'.", *PyFile);
			}

			FPythonCommandEx PythonCommand;
			PythonCommand.Command = PyFile;
			PythonCommand.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
			PythonCommand.FileExecutionScope = EPythonFileExecutionScope::Public;

			const bool bSuccess = PythonPlugin->ExecPythonCommandEx(PythonCommand);
			if (!bSuccess)
			{
				UE_LOGF(LogModularTest, Error, "Failed to execute Python test: %ls - %ls", *PyFile, *PythonCommand.CommandResult);
			}
			for (const FPythonLogOutputEntry& LogEntry : PythonCommand.LogOutput)
			{
				UE_LOGF(LogModularTest, Display, "[Python] %ls", *LogEntry.Output);
			}

			// Skip on failed exec: reinstancer didn't run, so trashing would destroy still-valid prior classes.
			if (bSuccess)
			{
				ModularTestDiscovery::Private::TrashOrphanedPythonClasses(PreExecSnapshot);
				FModularTestRegistry::Get().RecordPythonFile(PyFile, Fingerprint);
			}

			if (!PackageName.IsEmpty())
			{
				ExpectedPackageNames.Add(PackageName);
			}
		}

		// Find UModularTest subclasses in the expected packages
		int32 PythonTestCount = 0;
		for (const FString& PackageName : ExpectedPackageNames)
		{
			UPackage* Package = FindObject<UPackage>(nullptr, *PackageName);
			if (!Package)
			{
				continue;
			}

			ForEachObjectWithPackage(Package, [&PythonTestCount, &PluginUnderTestName, &TestCompanionPluginName](UObject* Object)
			{
				UClass* Class = Cast<UClass>(Object);
				if (ModularTestDiscovery::Private::IsValidTestClass(Class))
				{
					FModularTestRegistry::Get().AddDiscoveredTest(PluginUnderTestName, TestCompanionPluginName, TSubclassOf<UModularTest>(Class));
					UE_LOGF(LogModularTest, Display, "Discovered Python test: %ls in %ls", *Class->GetName(), *TestCompanionPluginName);
					++PythonTestCount;
				}
				return true;
			});
		}
		UE_LOGF(LogModularTest, Display, "Registered %d Python test class(es) from '%ls'.", PythonTestCount, *TestCompanionPluginName);
	}
	else
#endif
	{
		UE_LOGF(LogModularTest, Warning, "Found %d Python test file(s) in '%ls' but Python is not available - skipping.", PyFiles.Num(), *TestCompanionPluginName);
	}
}

TArray<FString> FModularTestDiscovery::FindPythonTestFiles(const FString& TestCompanionPluginName)
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TestCompanionPluginName);
	if (!Plugin.IsValid())
	{
		return {};
	}

	TArray<FString> Result;
	auto FindPythonTestsForPath =
		[&Result](const FString& TestsDir)
		{
			TArray<FString> LocalResult;
			IFileManager::Get().FindFiles(LocalResult, *(TestsDir / TEXT("*.py")), true, false);

			for (FString& FilePath : LocalResult)
			{
				FilePath = TestsDir / FilePath;
			}

			Result.Append(MoveTemp(LocalResult));
		};

	FindPythonTestsForPath(FPaths::Combine(Plugin->GetContentDir(), TEXTVIEW("Python"), TEXTVIEW("Tests")));

#if WITH_EDITOR
	if (FModuleManager::Get().IsModuleLoaded(TEXT("PythonScriptPlugin")))
	{
		TArray<FString> AdditionalPaths;
		IPythonScriptPlugin::Get()->GetAdditionalPathsInterface().GetAdditionalPaths(*TestCompanionPluginName, AdditionalPaths);
		for (const FString& AdditionalPath : AdditionalPaths)
		{
			FindPythonTestsForPath(FPaths::Combine(AdditionalPath, TEXTVIEW("Tests")));
		}
	}
#endif

	return Result;
}

#endif // WITH_MODULAR_TEST_RUNNER
