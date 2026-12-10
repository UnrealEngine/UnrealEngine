// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Cooker/SelectorFileArtifact.h"
#include "HAL/ThreadSafeCounter.h"
#include "Logging/LogVerbosity.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "UObject/NameTypes.h"
#include "UObject/TopLevelAssetPath.h"

namespace SelectorFileArtifactTest_Private
{
	/** Counts LogSelectorFileArtifact warnings; automation doesn't fail a test on unexpected warnings. */
	class FScopedHarvestWarningCounter : public FOutputDevice
	{
	public:
		FScopedHarvestWarningCounter()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FScopedHarvestWarningCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* Data, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if ((Verbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Warning && Category == FName(TEXT("LogSelectorFileArtifact")))
			{
				WarningCount.Increment();
			}
		}

		// Unbuffered, so warnings are counted before the harvest call returns.
		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		int32 GetWarningCount() const
		{
			return WarningCount.GetValue();
		}

	private:
		FThreadSafeCounter WarningCount;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSelectorFileArtifactHarvestClassesTest, "System.Core.Cooker.SelectorFileArtifact.HarvestClassesFromJson",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSelectorFileArtifactHarvestClassesTest::RunTest(const FString& Parameters)
{
	using namespace SelectorFileArtifactTest_Private;
	using namespace UE::Cook;

	const FTopLevelAssetPath Texture2DPath(TEXT("/Script/Engine.Texture2D"));

	{
		AddExpectedMessagePlain(TEXT("Selector file 'GFP:MalformedTest' is not valid JSON; skipping."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

		TSet<FTopLevelAssetPath> Classes;
		FSelectorFileArtifact::HarvestClassesFromJson(TEXT("GFP:MalformedTest"), TEXT(R"json({ "policies": [ { "searchClasses": [ "/Script/Engine.Texture2D" )json"), Classes);
		TestEqual(TEXT("Malformed document contributes no classes"), Classes.Num(), 0);
	}

	{
		// A short name must be skipped before it reaches FTopLevelAssetPath, whose ensure would fail this test.
		AddExpectedMessagePlain(TEXT("Selector file 'GFP:ShortNameTest' names class 'StaticMesh'"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedMessagePlain(TEXT("Selector file 'GFP:ShortNameTest' names class 'Class'Texture2D''"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

		const FString Json = TEXT(R"json({ "policies": [ { "searchClasses": [ "StaticMesh", "/Script/Engine.Texture2D" ], "filters": [ { "classes": [ "Class'Texture2D'" ] } ] } ] })json");

		TSet<FTopLevelAssetPath> Classes;
		FSelectorFileArtifact::HarvestClassesFromJson(TEXT("GFP:ShortNameTest"), Json, Classes);
		TestEqual(TEXT("Only the full object path is harvested"), Classes.Num(), 1);
		TestTrue(TEXT("Full object path next to a short name is still harvested"), Classes.Contains(Texture2DPath));
	}

	{
		// FName creation fatally asserts on a name this long, so reaching FTopLevelAssetPath would crash the test.
		AddExpectedMessagePlain(TEXT("Selector file 'GFP:LongNameTest' names a class of 1100 characters"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

		const FString LongClassPath = TEXT("/Script/Engine.") + FString::ChrN(1100 - 15, TEXT('A'));
		const FString Json = FString::Printf(TEXT(R"json({ "policies": [ { "searchClasses": [ "%s", "/Script/Engine.Texture2D" ] } ] })json"), *LongClassPath);

		TSet<FTopLevelAssetPath> Classes;
		FSelectorFileArtifact::HarvestClassesFromJson(TEXT("GFP:LongNameTest"), Json, Classes);
		TestEqual(TEXT("Over-long class name is skipped"), Classes.Num(), 1);
		TestTrue(TEXT("Full object path next to an over-long name is still harvested"), Classes.Contains(Texture2DPath));
	}

	{
		// Numbers and booleans would otherwise be stringified and warned about as short class names.
		TSet<FTopLevelAssetPath> Classes;
		{
			FScopedHarvestWarningCounter WarningCounter;
			FSelectorFileArtifact::HarvestClassesFromJson(TEXT("GFP:NonStringTest"), TEXT(R"json({ "policies": [ { "searchClasses": [ 1, true, null, {} ] } ] })json"), Classes);
			TestEqual(TEXT("Non-string class entries log no warnings"), WarningCounter.GetWarningCount(), 0);
		}
		TestEqual(TEXT("Non-string class entries contribute no classes"), Classes.Num(), 0);
	}

	return true;
}

#endif // WITH_AUTOMATION_TESTS
