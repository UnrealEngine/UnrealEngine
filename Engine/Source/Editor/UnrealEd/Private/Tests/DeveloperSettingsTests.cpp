// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/RendererSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "Settings/EditorProjectSettings.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::DeveloperSettingsTests
{
	// A real console-variable-bound project setting. Its own PostEditChangeProperty returns early on a change without a
	// property, like most settings classes, so the export there has to come from UDeveloperSettings.
	const TCHAR* const PropertyName = TEXT("bEnableViewportSMInstanceSelection");
	const TCHAR* const CVarName = TEXT("TypedElements.EnableViewportSMInstanceSelection");

	struct FBoundSetting
	{
		ULevelEditorProjectSettings* Settings = nullptr;
		FBoolProperty* Property = nullptr;
		IConsoleVariable* CVar = nullptr;
	};

	// Returns false, with the reason added to the test, when the setting can't be exercised here.
	bool FindBoundSetting(FAutomationTestBase& Test, FBoundSetting& OutSetting)
	{
		OutSetting.Settings = GetMutableDefault<ULevelEditorProjectSettings>();
		OutSetting.Property = FindFProperty<FBoolProperty>(ULevelEditorProjectSettings::StaticClass(), PropertyName);
		OutSetting.CVar = IConsoleManager::Get().FindConsoleVariable(CVarName);
		if (!Test.TestNotNull(TEXT("Setting property"), OutSetting.Property) || !Test.TestNotNull(TEXT("Console variable"), OutSetting.CVar))
		{
			return false;
		}
		// The settings export at project-setting priority, which can't override a value set more strongly.
		if ((OutSetting.CVar->GetFlags() & ECVF_SetByMask) > ECVF_SetByProjectSetting)
		{
			Test.AddInfo(FString::Printf(TEXT("%s is set at a higher priority than project settings; skipping."), CVarName));
			return false;
		}
		return true;
	}

	void SetAndNotify(const FBoundSetting& Setting, bool bValue)
	{
		Setting.Property->SetPropertyValue_InContainer(Setting.Settings, bValue);
		FPropertyChangedEvent ChangedEvent(Setting.Property);
		Setting.Settings->PostEditChangeProperty(ChangedEvent);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeveloperSettingsExportOnUnnamedChangeTest,
	"Editor.DeveloperSettings.ConsoleVariables.ExportedOnChangeWithoutProperty",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeveloperSettingsExportOnUnnamedChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::DeveloperSettingsTests;

	FBoundSetting Setting;
	if (!FindBoundSetting(*this, Setting))
	{
		return true;
	}

	const bool bOriginal = Setting.Property->GetPropertyValue_InContainer(Setting.Settings);
	ON_SCOPE_EXIT
	{
		SetAndNotify(Setting, bOriginal);
	};

	// What setting several properties at once from script does: change the value, then notify without a property.
	Setting.Property->SetPropertyValue_InContainer(Setting.Settings, !bOriginal);
	Setting.Settings->PostEditChange();
	TestEqual(TEXT("Console variable follows a change notification without a property"), Setting.CVar->GetBool(), !bOriginal);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeveloperSettingsExportOnUndoTest,
	"Editor.DeveloperSettings.ConsoleVariables.ExportedOnUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeveloperSettingsExportOnUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::DeveloperSettingsTests;

	if (!GEditor || !GEditor->Trans)
	{
		AddInfo(TEXT("No transaction buffer; skipping."));
		return true;
	}
	FBoundSetting Setting;
	if (!FindBoundSetting(*this, Setting))
	{
		return true;
	}

	const bool bOriginal = Setting.Property->GetPropertyValue_InContainer(Setting.Settings);
	const bool bWasTransactional = Setting.Settings->HasAnyFlags(RF_Transactional);
	Setting.Settings->SetFlags(RF_Transactional);
	ON_SCOPE_EXIT
	{
		if (!bWasTransactional)
		{
			Setting.Settings->ClearFlags(RF_Transactional);
		}
		SetAndNotify(Setting, bOriginal);
	};

	const FGuid PreviousTransactionId = GEditor->Trans->GetUndoContext(/*bCheckWhetherUndoPossible=*/false).TransactionId;
	{
		const FScopedTransaction Transaction(INVTEXT("Change CVar-bound setting"));
		Setting.Settings->Modify();
		SetAndNotify(Setting, !bOriginal);
	}
	if (!TestNotEqual(TEXT("Change was recorded"), GEditor->Trans->GetUndoContext(false).TransactionId, PreviousTransactionId))
	{
		return true;
	}
	TestEqual(TEXT("Console variable follows the change"), Setting.CVar->GetBool(), !bOriginal);

	GEditor->UndoTransaction(/*bCanRedo=*/false);
	TestEqual(TEXT("Undo restores the setting"), Setting.Property->GetPropertyValue_InContainer(Setting.Settings), bOriginal);
	TestEqual(TEXT("Console variable follows the undo"), Setting.CVar->GetBool(), bOriginal);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeveloperSettingsExportAfterSubclassAdjustsTest,
	"Editor.DeveloperSettings.ConsoleVariables.ExportedAfterSubclassAdjustsValue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeveloperSettingsExportAfterSubclassAdjustsTest::RunTest(const FString& Parameters)
{
	// URendererSettings rounds the resolution up to a power of two after Super::PostEditChangeProperty, which is
	// where UDeveloperSettings exports, so the console variable must still end up with the rounded value.
	if (FApp::CanEverRender() && !FApp::IsUnattended())
	{
		AddInfo(TEXT("Rounding the resolution can open a dialog outside unattended runs; skipping."));
		return true;
	}

	URendererSettings* Settings = GetMutableDefault<URendererSettings>();
	FIntProperty* Property = FindFProperty<FIntProperty>(URendererSettings::StaticClass(), GET_MEMBER_NAME_CHECKED(URendererSettings, ReflectionCaptureResolution));
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ReflectionCaptureResolution"));
	if (!TestNotNull(TEXT("Setting property"), Property) || !TestNotNull(TEXT("Console variable"), CVar))
	{
		return true;
	}
	if ((CVar->GetFlags() & ECVF_SetByMask) > ECVF_SetByProjectSetting)
	{
		AddInfo(TEXT("r.ReflectionCaptureResolution is set at a higher priority than project settings; skipping."));
		return true;
	}

	const int32 Original = Property->GetPropertyValue_InContainer(Settings);
	ON_SCOPE_EXIT
	{
		Property->SetPropertyValue_InContainer(Settings, Original);
		Settings->PostEditChange();
	};

	Property->SetPropertyValue_InContainer(Settings, 100);
	Settings->PostEditChange();
	TestEqual(TEXT("Setting is rounded to a power of two"), Property->GetPropertyValue_InContainer(Settings), 128);
	TestEqual(TEXT("Console variable has the rounded value"), CVar->GetInt(), 128);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
