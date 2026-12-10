// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Cooker/CookGenerationHelper.h"
#include "Cooker/CookTypes.h"
#include "CookPackageSplitter.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "UObject/Package.h"

namespace UE::Cook::CookPackageSplitter::Tests
{

ICookPackageSplitter::FGenerationManifest MakeManifest(const TCHAR* RelativePath, bool bCookSaveGeneratorPackage)
{
	ICookPackageSplitter::FGenerationManifest Manifest;
	Manifest.GeneratedPackages.Emplace_GetRef().RelativePath = RelativePath;
	Manifest.bCookSaveGeneratorPackage = bCookSaveGeneratorPackage;
	return Manifest;
}

/** Splitter that implements the context version, the deprecated version, or both, and counts the calls. */
class FTestSplitter : public ICookPackageSplitter
{
public:
	bool bSetManifestFromContext = false;
	bool bImplementsDeprecated = false;
	int32 NumContextCalls = 0;
	int32 NumDeprecatedCalls = 0;
	bool bContextIsDLCPluginOnly = false;
	FString ContextDLCPluginName;
	UPackage* ContextOwnerPackage = nullptr;
	UObject* ContextOwnerObject = nullptr;

	virtual void ReportGenerationManifest(FGenerationManifestContext& Context) override
	{
		++NumContextCalls;
		bContextIsDLCPluginOnly = Context.IsDLCPluginOnly();
		ContextDLCPluginName = Context.GetDLCPluginName();
		ContextOwnerPackage = Context.GetOwnerPackage();
		ContextOwnerObject = Context.GetOwnerObject();
		if (bSetManifestFromContext)
		{
			Context.SetGenerationManifest(MakeManifest(TEXT("FromContext"), false));
		}
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	virtual FGenerationManifest ReportGenerationManifest(const UPackage* OwnerPackage, const UObject* OwnerObject) override
	{
		++NumDeprecatedCalls;
		return bImplementsDeprecated ? MakeManifest(TEXT("FromDeprecated"), false) : FGenerationManifest();
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
};

} // namespace UE::Cook::CookPackageSplitter::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageSplitterGenerationManifestContextTest,
	"System.Core.Cooker.CookPackageSplitter.GenerationManifestContext",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCookPackageSplitterGenerationManifestContextTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook::CookPackageSplitter;
	using namespace UE::Cook::CookPackageSplitter::Tests;

	auto MakeData = []()
	{
		FGenerationManifestContextData Data;
		Data.OwnerPackage = GetTransientPackage();
		Data.OwnerObject = GetTransientPackage();
		Data.bDLCPluginOnly = true;
		Data.DLCPluginName = TEXT("MyPlugin");
		return Data;
	};

	{
		FTestSplitter Splitter;
		Splitter.bSetManifestFromContext = true;
		FGenerationManifestContextData Data = MakeData();
		ICookPackageSplitter::FGenerationManifest Manifest = ReportGenerationManifest(Splitter, Data);
		TestEqual(TEXT("Context only: the context version is called once"), Splitter.NumContextCalls, 1);
		TestEqual(TEXT("Context only: the deprecated version is not called"), Splitter.NumDeprecatedCalls, 0);
		TestTrue(TEXT("Context only: the manifest set on the context is used"),
			Manifest.GeneratedPackages.Num() == 1 && Manifest.GeneratedPackages[0].RelativePath == TEXT("FromContext"));
		TestFalse(TEXT("Context only: bCookSaveGeneratorPackage from the context is kept"), Manifest.bCookSaveGeneratorPackage);
		TestTrue(TEXT("Context getters: IsDLCPluginOnly"), Splitter.bContextIsDLCPluginOnly);
		TestEqual(TEXT("Context getters: GetDLCPluginName"), Splitter.ContextDLCPluginName, FString(TEXT("MyPlugin")));
		TestTrue(TEXT("Context getters: GetOwnerPackage"), Splitter.ContextOwnerPackage == GetTransientPackage());
		TestTrue(TEXT("Context getters: GetOwnerObject"), Splitter.ContextOwnerObject == GetTransientPackage());
	}

	{
		FTestSplitter Splitter;
		Splitter.bImplementsDeprecated = true;
		FGenerationManifestContextData Data = MakeData();
		ICookPackageSplitter::FGenerationManifest Manifest = ReportGenerationManifest(Splitter, Data);
		TestEqual(TEXT("Deprecated only: the deprecated version is called once"), Splitter.NumDeprecatedCalls, 1);
		TestTrue(TEXT("Deprecated only: its manifest is used"),
			Manifest.GeneratedPackages.Num() == 1 && Manifest.GeneratedPackages[0].RelativePath == TEXT("FromDeprecated"));
		TestFalse(TEXT("Deprecated only: its bCookSaveGeneratorPackage is kept"), Manifest.bCookSaveGeneratorPackage);
	}

	{
		FTestSplitter Splitter;
		Splitter.bSetManifestFromContext = true;
		Splitter.bImplementsDeprecated = true;
		FGenerationManifestContextData Data = MakeData();
		ICookPackageSplitter::FGenerationManifest Manifest = ReportGenerationManifest(Splitter, Data);
		TestEqual(TEXT("Both: the deprecated version is not called when the context version set a manifest"),
			Splitter.NumDeprecatedCalls, 0);
		TestTrue(TEXT("Both: the manifest set on the context is used"),
			Manifest.GeneratedPackages.Num() == 1 && Manifest.GeneratedPackages[0].RelativePath == TEXT("FromContext"));
	}

	{
		FTestSplitter Splitter;
		FGenerationManifestContextData Data = MakeData();
		ICookPackageSplitter::FGenerationManifest Manifest = ReportGenerationManifest(Splitter, Data);
		TestEqual(TEXT("Neither: the deprecated version is called as the fallback"), Splitter.NumDeprecatedCalls, 1);
		TestTrue(TEXT("Neither: the manifest is empty and saves the generator"),
			Manifest.GeneratedPackages.IsEmpty() && Manifest.bCookSaveGeneratorPackage);
	}

	{
		FTestSplitter Splitter;
		FGenerationManifestContextData Data = MakeData();
		Data.bDLCPluginOnly = false;
		Data.DLCPluginName.Reset();
		ReportGenerationManifest(Splitter, Data);
		TestFalse(TEXT("Context getters: IsDLCPluginOnly is false outside of plugin-only cooks"), Splitter.bContextIsDLCPluginOnly);
		TestTrue(TEXT("Context getters: GetDLCPluginName is empty without a DLC"), Splitter.ContextDLCPluginName.IsEmpty());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookByTheBookOptionsDLCPluginOnlyReplicationTest,
	"System.Core.Cooker.CookByTheBookOptions.DLCPluginOnlyReplication",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCookByTheBookOptionsDLCPluginOnlyReplicationTest::RunTest(const FString& Parameters)
{
	// CookWorkers receive the director's FCookByTheBookOptions through this serialization; splitters on a CookWorker
	// read IsDLCPluginOnly and GetDLCPluginName from it.
	for (bool bDlcPluginOnly : { true, false })
	{
		UE::Cook::FCookByTheBookOptions DirectorOptions;
		DirectorOptions.DlcName = TEXT("MyPlugin");
		DirectorOptions.bDlcPluginOnly = bDlcPluginOnly;

		FCbWriter Writer;
		Writer << DirectorOptions;
		FCbFieldIterator Field = Writer.Save();

		UE::Cook::FCookByTheBookOptions WorkerOptions;
		WorkerOptions.bDlcPluginOnly = !bDlcPluginOnly;
		TestTrue(TEXT("LoadFromCompactBinary succeeds"), LoadFromCompactBinary(Field, WorkerOptions));
		TestEqual(TEXT("bDlcPluginOnly is replicated"), WorkerOptions.bDlcPluginOnly, bDlcPluginOnly);
		TestEqual(TEXT("DlcName is replicated"), WorkerOptions.DlcName, FString(TEXT("MyPlugin")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
