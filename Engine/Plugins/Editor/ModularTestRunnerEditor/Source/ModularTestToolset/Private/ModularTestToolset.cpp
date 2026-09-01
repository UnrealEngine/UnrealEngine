// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestToolset.h"

#if WITH_MODULAR_TEST_RUNNER

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "E2E/MTFE2ETest.h"
#include "ModularTest.h"
#include "ModularTestDiscovery.h"
#include "ModularTestRunner.h"
#include "ModularTestSuite.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

namespace
{
	FModularTestFrameworkClassApi BuildClassApi(UClass* Class)
	{
		FModularTestFrameworkClassApi Result;
		if (!Class)
		{
			return Result;
		}

		Result.Class = Class;

		constexpr EFunctionFlags RequiredFlags = FUNC_BlueprintEvent | FUNC_Native;

		for (TFieldIterator<UFunction> FunctionIterator(Class, EFieldIterationFlags::IncludeSuper); FunctionIterator; ++FunctionIterator)
		{
			const UFunction* Func = *FunctionIterator;
			if ((Func->FunctionFlags & RequiredFlags) != RequiredFlags)
			{
				continue;
			}

			FModularTestFrameworkOverridableMethod Method;
			Method.Name = Func->GetName();
			Method.Description = Func->GetMetaData(TEXT("ToolTip"));

			Method.ReturnType = TEXT("void");
			for (TFieldIterator<FProperty> PropertyIterator(Func); PropertyIterator; ++PropertyIterator)
			{
				if (PropertyIterator->HasAllPropertyFlags(CPF_ReturnParm))
				{
					Method.ReturnType = PropertyIterator->GetCPPType();
					break;
				}
			}

			Result.OverridableMethods.Add(MoveTemp(Method));
		}

		return Result;
	}

	enum class EMTFClassResolution : uint8
	{
		Found,
		NotFound,
		Ambiguous
	};

	// TryFindTypeSlow misses short names carrying the U/A type prefix, so fall back to a stripped-prefix linear scan.
	EMTFClassResolution ResolveMTFClassByName(const FString& ClassPathOrName, UClass*& OutClass, TArray<FString>& OutAmbiguousPaths)
	{
		OutClass = nullptr;
		OutAmbiguousPaths.Reset();

		if (UClass* Found = UClass::TryFindTypeSlow<UClass>(ClassPathOrName))
		{
			OutClass = Found;
			return EMTFClassResolution::Found;
		}

		FString UnprefixedName = ClassPathOrName;
		if (UnprefixedName.Len() > 1 && (UnprefixedName[0] == TEXT('U') || UnprefixedName[0] == TEXT('A')))
		{
			UnprefixedName.RemoveAt(0);
		}

		TArray<UClass*> Matches;
		for (TObjectIterator<UClass> ClassIterator; ClassIterator; ++ClassIterator)
		{
			if (ClassIterator->GetName() == UnprefixedName)
			{
				Matches.Add(*ClassIterator);
			}
		}

		if (Matches.Num() == 1)
		{
			OutClass = Matches[0];
			return EMTFClassResolution::Found;
		}

		if (Matches.Num() > 1)
		{
			for (UClass* Match : Matches)
			{
				OutAmbiguousPaths.Add(Match->GetPathName());
			}
			return EMTFClassResolution::Ambiguous;
		}

		return EMTFClassResolution::NotFound;
	}

	bool IsValidPythonIdentifier(const FString& Name)
	{
		if (Name.IsEmpty() || FChar::IsDigit(Name[0]))
		{
			return false;
		}

		for (const TCHAR Character : Name)
		{
			if (!FChar::IsAlnum(Character) && Character != TEXT('_'))
			{
				return false;
			}
		}

		return true;
	}

	// Guards the double-quoted Python string literal generated for get_display_name().
	bool IsSafeDisplayName(const FString& DisplayName)
	{
		return !DisplayName.Contains(TEXT("\"")) && !DisplayName.Contains(TEXT("\\")) && !DisplayName.Contains(TEXT("\n")) && !DisplayName.Contains(TEXT("\r"));
	}

	// The framework does not couple file names to class names, so only internal consistency matters here.
	FString ToSnakeCase(const FString& PascalCaseName)
	{
		FString Result;

		for (int32 Index = 0; Index < PascalCaseName.Len(); ++Index)
		{
			const TCHAR Character = PascalCaseName[Index];
			const bool bPrecededByLowerOrDigit = Index > 0
				&& (FChar::IsLower(PascalCaseName[Index - 1]) || FChar::IsDigit(PascalCaseName[Index - 1]));

			if (FChar::IsUpper(Character) && bPrecededByLowerOrDigit)
			{
				Result.AppendChar(TEXT('_'));
			}

			Result.AppendChar(FChar::ToLower(Character));
		}

		return Result;
	}

	// Re-derived here because the equivalent check elsewhere has internal linkage and isn't reachable from this module.
	bool IsTestCompanionPlugin(const IPlugin& Plugin)
	{
		if (!Plugin.GetDescriptor().bExplicitlyLoaded)
		{
			return false;
		}

		for (const FPluginReferenceDescriptor& DepRef : Plugin.GetDescriptor().Plugins)
		{
			if (DepRef.bEnabled && DepRef.Name == TEXT("ModularTestFramework"))
			{
				return true;
			}
		}

		return false;
	}
}

TArray<FModularTestFrameworkPluginInfo> UModularTestToolset::ListPlugins(const FString& NameFilter)
{
	TArray<FModularTestFrameworkPluginInfo> Result;

	const TMap<FString, FModularTestConfig> AllConfigs = FModularTestDiscovery::FindAllTestConfigs();
	IPluginManager& PluginManager = IPluginManager::Get();

	const bool bHasFilter = !NameFilter.IsEmpty();

	for (const TPair<FString, FModularTestConfig>& Pair : AllConfigs)
	{
		const FString& OwningName = Pair.Key;
		const FModularTestConfig& Config = Pair.Value;

		if (bHasFilter && !OwningName.Contains(NameFilter, ESearchCase::IgnoreCase))
		{
			continue;
		}

		FModularTestFrameworkPluginInfo Info;
		Info.OwningPluginName = OwningName;

		for (const FModularTestConfigEntry& ConfigEntry : Config.Entries)
		{
			Info.TestCompanionNames.Add(ConfigEntry.TestPlugin.ToString());
		}

		if (const TSharedPtr<IPlugin> OwningPlugin = PluginManager.FindPlugin(OwningName))
		{
			Info.OwningPluginBaseDir = OwningPlugin->GetBaseDir();
		}

		Result.Add(MoveTemp(Info));
	}

	return Result;
}

FModularTestFrameworkPluginLayout UModularTestToolset::GetPluginLayout(const FString& TestCompanionPluginName)
{
	FModularTestFrameworkPluginLayout Layout;
	Layout.PluginName = TestCompanionPluginName;

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TestCompanionPluginName);
	if (!Plugin.IsValid())
	{
		return Layout;
	}

	Layout.bFound = true;
	Layout.BaseDir = Plugin->GetBaseDir();
	Layout.UPluginPath = Plugin->GetDescriptorFileName();
	Layout.ContentDir = FPaths::Combine(Layout.BaseDir, TEXT("Content"));
	Layout.PythonTestsDir = FPaths::Combine(Layout.ContentDir, TEXT("Python"), TEXT("Tests"));
	Layout.VerseTestsDir = FPaths::Combine(Layout.ContentDir, TEXT("Tests"));

	return Layout;
}

void UModularTestToolset::RefreshTests(const FString& TestCompanionPluginName)
{
	FModularTestRunParams RunParams;

	if (TestCompanionPluginName.IsEmpty())
	{
		RunParams.bRunAll = true;
	}
	else
	{
		RunParams.PluginNames = { FModularTestUnresolvedPluginRef(TestCompanionPluginName) };
	}

	FModularTestRunner::RegisterWithAutomation(MoveTemp(RunParams));
}

FModularTestFrameworkClassApi UModularTestToolset::GetModularTestSuiteApi()
{
	return BuildClassApi(UModularTestSuite::StaticClass());
}

FModularTestFrameworkClassApi UModularTestToolset::GetModularTestApi()
{
	return BuildClassApi(UModularTest::StaticClass());
}

FModularTestFrameworkClassApi UModularTestToolset::GetE2ETestApi()
{
	return BuildClassApi(UMTFE2ETest::StaticClass());
}

FModularTestFrameworkClassApi UModularTestToolset::GetTestClassApi(const FString& ClassPathOrName)
{
	UClass* Class = nullptr;
	TArray<FString> AmbiguousPaths;
	const EMTFClassResolution Resolution = ResolveMTFClassByName(ClassPathOrName, Class, AmbiguousPaths);

	if (Resolution == EMTFClassResolution::NotFound)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Class '%s' not found."), *ClassPathOrName));
		return {};
	}

	if (Resolution == EMTFClassResolution::Ambiguous)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is ambiguous; matches: %s"), *ClassPathOrName, *FString::Join(AmbiguousPaths, TEXT(", "))));
		return {};
	}

	if (!Class->IsChildOf(UModularTest::StaticClass()) && !Class->IsChildOf(UModularTestSuite::StaticClass()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a UModularTest or UModularTestSuite subclass."), *ClassPathOrName));
		return {};
	}

	return BuildClassApi(Class);
}

FString UModularTestToolset::CreateTest(const FString& TestCompanionPluginName, const FString& SuiteClassPathOrName, const FString& NewTestClassName, const FString& DisplayName)
{
	if (!IsValidPythonIdentifier(NewTestClassName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a valid identifier."), *NewTestClassName));
		return FString();
	}

	if (!IsSafeDisplayName(DisplayName))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("DisplayName must not contain a quote, backslash, newline, or carriage return."));
		return FString();
	}

	const FModularTestFrameworkClassApi SuiteApi = GetTestClassApi(SuiteClassPathOrName);
	if (!SuiteApi.Class || !SuiteApi.Class->IsChildOf(UModularTestSuite::StaticClass()))
	{
		// GetTestClassApi already raised a "not found"/"not a subclass" error.
		return FString();
	}

	// A class of this name must not already resolve anywhere - that would recreate the short-name ambiguity GetTestClassApi exists to reject.
	UClass* ExistingClass = nullptr;
	TArray<FString> AmbiguousPaths;
	if (ResolveMTFClassByName(NewTestClassName, ExistingClass, AmbiguousPaths) != EMTFClassResolution::NotFound)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' already resolves to an existing class."), *NewTestClassName));
		return FString();
	}

	const FModularTestFrameworkPluginLayout Layout = GetPluginLayout(TestCompanionPluginName);
	if (!Layout.bFound)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Plugin '%s' not found."), *TestCompanionPluginName));
		return FString();
	}

	const TSharedPtr<IPlugin> CompanionPlugin = IPluginManager::Get().FindPlugin(TestCompanionPluginName);
	if (!CompanionPlugin.IsValid() || !IsTestCompanionPlugin(*CompanionPlugin))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a test companion plugin."), *TestCompanionPluginName));
		return FString();
	}

	// IsRunning() alone goes false before final suite teardown finishes; GetLiveRunStatus().bRunning stays true through that window.
	if (FModularTestRunner::GetLiveRunStatus().bRunning || FModularTestRunner::IsDiscovering())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("A test run or discovery is already in progress; try again after it completes."));
		return FString();
	}

	IFileManager::Get().MakeDirectory(*Layout.PythonTestsDir, /*Tree=*/true);

	const FString FileName = ToSnakeCase(NewTestClassName) + TEXT(".py");
	const FString FilePath = FPaths::Combine(Layout.PythonTestsDir, FileName);
	if (FPaths::FileExists(FilePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' already exists."), *FilePath));
		return FString();
	}

	FString DisplayNameOverride;
	if (!DisplayName.IsEmpty())
	{
		DisplayNameOverride = FString::Printf(
			TEXT("\n    @unreal.ufunction(override=True)\n    def get_display_name(self):\n        return \"%s\"\n"),
			*DisplayName);
	}

	const FString FileContents = FString::Printf(
		TEXT("# Copyright Epic Games, Inc. All Rights Reserved.\n\n")
		TEXT("import unreal\n\n")
		TEXT("@unreal.uclass()\n")
		TEXT("class %s(unreal.ModularTest):\n")
		TEXT("    @unreal.ufunction(override=True)\n")
		TEXT("    def get_test_suite(self):\n")
		TEXT("        return unreal.load_class(None, \"%s\")\n")
		TEXT("%s")
		TEXT("\n    @unreal.ufunction(override=True)\n")
		TEXT("    def run_test(self, suite):\n")
		TEXT("        pass  # TODO\n"),
		*NewTestClassName,
		*SuiteApi.Class->GetPathName(),
		*DisplayNameOverride);

	if (!FFileHelper::SaveStringToFile(FileContents, *FilePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to write '%s'."), *FilePath));
		return FString();
	}

	RefreshTests(TestCompanionPluginName);

	// RefreshTests resolves synchronously today (the default resolver completes inline); a class
	// that isn't resolvable immediately after it is a genuine failure, not a timing gap.
	UClass* ResolvedClass = nullptr;
	TArray<FString> ResolvedAmbiguousPaths;
	if (ResolveMTFClassByName(NewTestClassName, ResolvedClass, ResolvedAmbiguousPaths) == EMTFClassResolution::Found)
	{
		return FilePath;
	}

	const bool bDeleted = IFileManager::Get().Delete(*FilePath);
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("'%s' was written to '%s' but did not become resolvable after RefreshTests.%s"),
		*NewTestClassName, *FilePath, bDeleted ? TEXT("") : TEXT(" The file could not be deleted.")));
	return FString();
}

FString UModularTestToolset::CreateTestSuite(const FString& TestCompanionPluginName, const FString& NewSuiteClassName, const FString& DisplayName)
{
	if (!IsValidPythonIdentifier(NewSuiteClassName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a valid identifier."), *NewSuiteClassName));
		return FString();
	}

	if (!IsSafeDisplayName(DisplayName))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("DisplayName must not contain a quote, backslash, newline, or carriage return."));
		return FString();
	}

	// A class of this name must not already resolve anywhere - that would recreate the short-name ambiguity GetTestClassApi exists to reject.
	UClass* ExistingClass = nullptr;
	TArray<FString> AmbiguousPaths;
	if (ResolveMTFClassByName(NewSuiteClassName, ExistingClass, AmbiguousPaths) != EMTFClassResolution::NotFound)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' already resolves to an existing class."), *NewSuiteClassName));
		return FString();
	}

	const FModularTestFrameworkPluginLayout Layout = GetPluginLayout(TestCompanionPluginName);
	if (!Layout.bFound)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Plugin '%s' not found."), *TestCompanionPluginName));
		return FString();
	}

	const TSharedPtr<IPlugin> CompanionPlugin = IPluginManager::Get().FindPlugin(TestCompanionPluginName);
	if (!CompanionPlugin.IsValid() || !IsTestCompanionPlugin(*CompanionPlugin))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a test companion plugin."), *TestCompanionPluginName));
		return FString();
	}

	// IsRunning() alone goes false before final suite teardown finishes; GetLiveRunStatus().bRunning stays true through that window.
	if (FModularTestRunner::GetLiveRunStatus().bRunning || FModularTestRunner::IsDiscovering())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("A test run or discovery is already in progress; try again after it completes."));
		return FString();
	}

	IFileManager::Get().MakeDirectory(*Layout.PythonTestsDir, /*Tree=*/true);

	const FString FileName = ToSnakeCase(NewSuiteClassName) + TEXT(".py");
	const FString FilePath = FPaths::Combine(Layout.PythonTestsDir, FileName);
	if (FPaths::FileExists(FilePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' already exists."), *FilePath));
		return FString();
	}

	FString DisplayNameOverride;
	if (!DisplayName.IsEmpty())
	{
		DisplayNameOverride = FString::Printf(
			TEXT("\n    @unreal.ufunction(override=True)\n    def get_display_name(self):\n        return \"%s\"\n"),
			*DisplayName);
	}

	const FString FileContents = FString::Printf(
		TEXT("# Copyright Epic Games, Inc. All Rights Reserved.\n\n")
		TEXT("import unreal\n\n")
		TEXT("@unreal.uclass()\n")
		TEXT("class %s(unreal.ModularTestSuite):\n")
		TEXT("%s")
		TEXT("    pass  # TODO\n"),
		*NewSuiteClassName,
		*DisplayNameOverride);

	if (!FFileHelper::SaveStringToFile(FileContents, *FilePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to write '%s'."), *FilePath));
		return FString();
	}

	RefreshTests(TestCompanionPluginName);

	// RefreshTests resolves synchronously today (the default resolver completes inline); a class
	// that isn't resolvable immediately after it is a genuine failure, not a timing gap.
	UClass* ResolvedClass = nullptr;
	TArray<FString> ResolvedAmbiguousPaths;
	if (ResolveMTFClassByName(NewSuiteClassName, ResolvedClass, ResolvedAmbiguousPaths) == EMTFClassResolution::Found)
	{
		return FilePath;
	}

	const bool bDeleted = IFileManager::Get().Delete(*FilePath);
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("'%s' was written to '%s' but did not become resolvable after RefreshTests.%s"),
		*NewSuiteClassName, *FilePath, bDeleted ? TEXT("") : TEXT(" The file could not be deleted.")));
	return FString();
}

#else

TArray<FModularTestFrameworkPluginInfo> UModularTestToolset::ListPlugins(const FString&) { return {}; }
FModularTestFrameworkPluginLayout UModularTestToolset::GetPluginLayout(const FString&) { return {}; }
void UModularTestToolset::RefreshTests(const FString&) {}
FModularTestFrameworkClassApi UModularTestToolset::GetModularTestSuiteApi() { return {}; }
FModularTestFrameworkClassApi UModularTestToolset::GetModularTestApi() { return {}; }
FModularTestFrameworkClassApi UModularTestToolset::GetE2ETestApi() { return {}; }
FModularTestFrameworkClassApi UModularTestToolset::GetTestClassApi(const FString&) { return {}; }
FString UModularTestToolset::CreateTest(const FString&, const FString&, const FString&, const FString&) { return FString(); }
FString UModularTestToolset::CreateTestSuite(const FString&, const FString&, const FString&) { return FString(); }

#endif // WITH_MODULAR_TEST_RUNNER
