// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestToolset.h"

#if WITH_MODULAR_TEST_RUNNER

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "E2E/MTFE2ETest.h"
#include "ModularTest.h"
#include "ModularTestDiscovery.h"
#include "ModularTestRunner.h"
#include "ModularTestSuite.h"
#include "UObject/UnrealType.h"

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

#else 

TArray<FModularTestFrameworkPluginInfo> UModularTestToolset::ListPlugins(const FString&) { return {}; }
FModularTestFrameworkPluginLayout UModularTestToolset::GetPluginLayout(const FString&) { return {}; }
void UModularTestToolset::RefreshTests(const FString&) {}
FModularTestFrameworkClassApi UModularTestToolset::GetModularTestSuiteApi() { return {}; }
FModularTestFrameworkClassApi UModularTestToolset::GetModularTestApi() { return {}; }
FModularTestFrameworkClassApi UModularTestToolset::GetE2ETestApi() { return {}; }

#endif // WITH_MODULAR_TEST_RUNNER
