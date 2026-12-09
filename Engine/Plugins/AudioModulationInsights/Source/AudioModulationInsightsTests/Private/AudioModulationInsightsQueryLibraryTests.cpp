// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioInsightsQuerySubsystem.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "Editor.h"
#include "Framework/Docking/TabManager.h"
#include "IAudioInsightsEditorModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/NamePermissionList.h"
#include "UObject/Class.h"
#include "UObject/Script.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace AudioModulationInsights::QueryLibraryTestsPrivate
{
	// The library header is private to its module, so the class is found by path and its functions by name
	const TCHAR* const LibraryClassPath = TEXT("/Script/AudioModulationInsightsEditor.AudioModulationInsightsQueryLibrary");

	const FName FindModulatorsName = "FindModulators";
	const FName GetModulatorHistoryName = "GetModulatorHistory";
	const FName FindModulationDestinationsName = "FindModulationDestinations";
	const FName GetModulationDestinationHistoryName = "GetModulationDestinationHistory";

	// Owns the tab permission list entry that hides the Audio Insights tab, so the tests remove only their own entry
	const FName TestPermissionOwner = "AudioModulationInsightsQueryLibraryTests";

	// Library functions are static, so they are called on the class default object.
	UObject* FindLibraryObject()
	{
		const UClass* const LibraryClass = FindObject<UClass>(nullptr, LibraryClassPath);

		return LibraryClass ? LibraryClass->GetDefaultObject() : nullptr;
	}

	// Calls the UFunction through ProcessEvent so RaiseScriptError has a script frame to report into. Returns the raised message, empty if none.
	FString CallCapturingScriptError(UObject* InObject, const FName InFunctionName, TFunctionRef<void(UFunction&, uint8*)> InSetParams)
	{
		UFunction* const Function = InObject->FindFunctionChecked(InFunctionName);

		TArray<uint8> Params;
		Params.SetNumZeroed(FMath::Max<int32>(Function->ParmsSize, 1));

		Function->InitializeStruct(Params.GetData());
		InSetParams(*Function, Params.GetData());

		FString Error;
		{
			FScopedClaimScriptException Claim;
			const FDelegateHandle Handle = FBlueprintCoreDelegates::OnScriptException.AddLambda([&Error](const UObject*, const FFrame&, const FBlueprintExceptionInfo& InInfo)
			{
				Error = InInfo.GetDescription().ToString();
			});

			InObject->ProcessEvent(Function, Params.GetData());

			FBlueprintCoreDelegates::OnScriptException.Remove(Handle);
		}

		Function->DestroyStruct(Params.GetData());

		return Error;
	}

	void SetSubsystemParam(UFunction& InFunction, uint8* InParams, UAudioInsightsQuerySubsystem* InSubsystem)
	{
		const FObjectProperty* const Property = CastFieldChecked<FObjectProperty>(InFunction.FindPropertyByName(TEXT("Subsystem")));
		Property->SetObjectPropertyValue_InContainer(InParams, InSubsystem);
	}

	void SetTimeRangeParams(UFunction& InFunction, uint8* InParams, const double InStartTime, const double InEndTime)
	{
		CastFieldChecked<FDoubleProperty>(InFunction.FindPropertyByName(TEXT("StartTime")))->SetPropertyValue_InContainer(InParams, InStartTime);
		CastFieldChecked<FDoubleProperty>(InFunction.FindPropertyByName(TEXT("EndTime")))->SetPropertyValue_InContainer(InParams, InEndTime);
	}

	void SetFilterDeviceIdParam(UFunction& InFunction, uint8* InParams, const int64 InDeviceId)
	{
		const FStructProperty* const FilterProperty  = CastFieldChecked<FStructProperty>(InFunction.FindPropertyByName(TEXT("Filter")));
		const FInt64Property* const DeviceIdProperty = CastFieldChecked<FInt64Property>(FilterProperty->Struct->FindPropertyByName(TEXT("DeviceId")));

		DeviceIdProperty->SetPropertyValue_InContainer(FilterProperty->ContainerPtrToValuePtr<void>(InParams), InDeviceId);
	}

	bool IsErrorFrom(const FString& InError, const FName InFunctionName, const TCHAR* InReason)
	{
		return InError.StartsWith(InFunctionName.ToString() + TEXT(": ")) && InError.Contains(InReason);
	}
} // namespace AudioModulationInsights::QueryLibraryTestsPrivate


BEGIN_DEFINE_SPEC(FAudioModulationInsightsQueryLibrarySpec, "Audio.ModulationInsights.Queries.Library", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	UAudioInsightsQuerySubsystem* Subsystem = nullptr;
	UObject* Library = nullptr;
	bool bAudioInsightsTabOpen = false;

	bool SkipWhereEditorHidesTab();
END_DEFINE_SPEC(FAudioModulationInsightsQueryLibrarySpec)

// Every query refuses before its other checks where the editor hides the tab (UEFN)
bool FAudioModulationInsightsQueryLibrarySpec::SkipWhereEditorHidesTab()
{
	if (FGlobalTabmanager::Get()->GetTabPermissionList()->PassesFilter(IAudioInsightsEditorModule::AudioInsightsTabId))
	{
		return false;
	}

	AddInfo(TEXT("Skipped: this editor hides the Audio Insights tab."));

	return true;
}

void FAudioModulationInsightsQueryLibrarySpec::Define()
{
	using namespace AudioModulationInsights::QueryLibraryTestsPrivate;

	BeforeEach([this]()
	{
		Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAudioInsightsQuerySubsystem>() : nullptr;
		TestNotNull(TEXT("subsystem"), Subsystem);

		Library = FindLibraryObject();
		TestNotNull(TEXT("query library"), Library);

		// The script-error tests raise these on purpose and check the captured message themselves, so the logged warnings are not test warnings
		AddExpectedMessagePlain(TEXT("Audio Insights trace analysis is not running"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedMessagePlain(TEXT("must not be later than EndTime"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedMessagePlain(TEXT("No audio device has id"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedMessagePlain(TEXT("Subsystem must be the Audio Insights query subsystem"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedMessagePlain(TEXT("Audio Insights isn't available in this editor"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	});

	Describe("where the editor hides the Audio Insights tab", [this]()
	{
		BeforeEach([this]()
		{
			// Hiding the tab closes it when it's open, which stops its trace
			bAudioInsightsTabOpen = FGlobalTabmanager::Get()->FindExistingLiveTab(IAudioInsightsEditorModule::AudioInsightsTabId).IsValid();
			if (bAudioInsightsTabOpen)
			{
				AddInfo(TEXT("Skipped: hiding the open Audio Insights tab would close it."));

				return;
			}

			FGlobalTabmanager::Get()->GetTabPermissionList()->AddDenyListItem(TestPermissionOwner, IAudioInsightsEditorModule::AudioInsightsTabId);
		});

		AfterEach([]()
		{
			FGlobalTabmanager::Get()->GetTabPermissionList()->UnregisterOwner(TestPermissionOwner);
		});

		It("raises from every query before any other check", [this]()
		{
			if (Subsystem == nullptr || Library == nullptr || bAudioInsightsTabOpen)
			{
				return;
			}

			const FName Queries[] = { FindModulatorsName, GetModulatorHistoryName, FindModulationDestinationsName, GetModulationDestinationHistoryName };

			for (const FName Query : Queries)
			{
				const FString Error = CallCapturingScriptError(Library, Query, [this](UFunction& InFunction, uint8* InParams)
				{
					SetSubsystemParam(InFunction, InParams, Subsystem);
					SetFilterDeviceIdParam(InFunction, InParams, -2);

					if (InFunction.FindPropertyByName(TEXT("StartTime")))
					{
						SetTimeRangeParams(InFunction, InParams, 2.0, 1.0);
					}
				});

				TestTrue(FString::Printf(TEXT("%s raises"), *Query.ToString()), IsErrorFrom(Error, Query, TEXT("isn't available")));
			}
		});
	});

	It("raises from every query while analysis is not running", [this]()
	{
		if (Subsystem == nullptr || Library == nullptr)
		{
			return;
		}

		if (Subsystem->IsAnalysisActive())
		{
			AddInfo(TEXT("Skipped: trace analysis is running."));

			return;
		}

		if (SkipWhereEditorHidesTab())
		{
			return;
		}

		const FName Queries[] = { FindModulatorsName, GetModulatorHistoryName, FindModulationDestinationsName, GetModulationDestinationHistoryName };

		for (const FName Query : Queries)
		{
			const FString Error = CallCapturingScriptError(Library, Query, [this](UFunction& InFunction, uint8* InParams)
			{
				SetSubsystemParam(InFunction, InParams, Subsystem);
			});

			TestTrue(FString::Printf(TEXT("%s raises"), *Query.ToString()), IsErrorFrom(Error, Query, TEXT("is not running")));
		}
	});

	It("raises for a reversed time range before checking the device and analysis", [this]()
	{
		if (Subsystem == nullptr || Library == nullptr || SkipWhereEditorHidesTab())
		{
			return;
		}

		const FName Queries[] = { GetModulatorHistoryName, GetModulationDestinationHistoryName };

		for (const FName Query : Queries)
		{
			const FString Error = CallCapturingScriptError(Library, Query, [this](UFunction& InFunction, uint8* InParams)
			{
				SetSubsystemParam(InFunction, InParams, Subsystem);
				SetTimeRangeParams(InFunction, InParams, 2.0, 1.0);
				SetFilterDeviceIdParam(InFunction, InParams, -2);
			});

			TestTrue(FString::Printf(TEXT("%s reversed range raises"), *Query.ToString()), IsErrorFrom(Error, Query, TEXT("must not be later")));
		}
	});

	It("raises for an unknown filter device before checking analysis", [this]()
	{
		if (Subsystem == nullptr || Library == nullptr || SkipWhereEditorHidesTab())
		{
			return;
		}

		const FName Queries[] = { FindModulatorsName, GetModulatorHistoryName, FindModulationDestinationsName, GetModulationDestinationHistoryName };

		for (const FName Query : Queries)
		{
			const FString Error = CallCapturingScriptError(Library, Query, [this](UFunction& InFunction, uint8* InParams)
			{
				SetSubsystemParam(InFunction, InParams, Subsystem);
				SetFilterDeviceIdParam(InFunction, InParams, -2);
			});

			TestTrue(FString::Printf(TEXT("%s unknown device raises"), *Query.ToString()), IsErrorFrom(Error, Query, TEXT("No audio device")));
		}
	});

	It("raises for a null subsystem", [this]()
	{
		if (Library == nullptr)
		{
			return;
		}

		const FName Queries[] = { FindModulatorsName, GetModulatorHistoryName, FindModulationDestinationsName, GetModulationDestinationHistoryName };

		for (const FName Query : Queries)
		{
			const FString Error = CallCapturingScriptError(Library, Query, [](UFunction&, uint8*) {});

			TestTrue(FString::Printf(TEXT("%s null subsystem raises"), *Query.ToString()), IsErrorFrom(Error, Query, TEXT("not null")));
		}
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
