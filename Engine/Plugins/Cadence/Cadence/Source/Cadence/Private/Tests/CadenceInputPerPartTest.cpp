// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceInputPerPart.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

/** cadence.Input.PerPartActions: the Verse pointer actions by default, the listed names once set, and an ini value through the sink. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputPerPartActionsTest, "Cadence.Input.PerPartActions",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputPerPartActionsTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* PerPartActions = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.PerPartActions"));
	if (PerPartActions == nullptr)
	{
		AddError(TEXT("cadence.Input.PerPartActions exists"));
		return false;
	}
	/** Set at the variable's current priority so later setters at that priority are not locked out. */
	const EConsoleVariableFlags Priority = (EConsoleVariableFlags)(PerPartActions->GetFlags() & ECVF_SetByMask);
	const FString Saved = PerPartActions->GetString();
	ON_SCOPE_EXIT
	{
		PerPartActions->Set(*Saved, Priority);
		IConsoleManager::Get().CallAllConsoleVariableSinks();
	};

	auto MakeAction = [](const TCHAR* Name)
	{
		UInputAction* Action = NewObject<UInputAction>(GetTransientPackage(), Name);
		Action->ValueType = EInputActionValueType::Axis3D;
		return Action;
	};
	const UInputAction* PointerSelect = MakeAction(TEXT("IA_PointerSelect"));
	const UInputAction* PointerZoom = MakeAction(TEXT("IA_PointerZoom"));
	const UInputAction* PointerRotate = MakeAction(TEXT("IA_PointerRotate"));
	const UInputAction* Stick = MakeAction(TEXT("IA_CadenceTestStick"));

	TestFalse(TEXT("no action is not a per-part action"), CadenceIsPerPartAction(nullptr));

	/** The default is what the variable holds while nothing has set it: an ini or a hotfix may list other actions on this machine. */
	if (Priority == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("the default names the Verse pointer actions"), Saved, FString(TEXT("IA_PointerSelect,IA_PointerZoom,IA_PointerRotate")));
	}
	PerPartActions->Set(TEXT("IA_PointerSelect,IA_PointerZoom,IA_PointerRotate"), Priority);
	TestTrue(TEXT("IA_PointerSelect is raised per part"), CadenceIsPerPartAction(PointerSelect));
	TestTrue(TEXT("IA_PointerZoom is raised per part"), CadenceIsPerPartAction(PointerZoom));
	TestTrue(TEXT("IA_PointerRotate is raised per part"), CadenceIsPerPartAction(PointerRotate));
	TestFalse(TEXT("an action that is not listed is weighted"), CadenceIsPerPartAction(Stick));

	PerPartActions->Set(TEXT(" IA_CadenceTestStick ,"), Priority);
	TestTrue(TEXT("a listed action is raised per part"), CadenceIsPerPartAction(Stick));
	TestFalse(TEXT("an action taken off the list is weighted"), CadenceIsPerPartAction(PointerSelect));

	PerPartActions->Set(TEXT(""), Priority);
	TestFalse(TEXT("an empty list weighs every level action"), CadenceIsPerPartAction(Stick));

	/** What registering does with an ini value: set it while no change callback is attached. */
	{
		const FConsoleVariableMulticastDelegate SavedCallbacks = PerPartActions->OnChangedDelegate();
		PerPartActions->OnChangedDelegate().Clear();
		PerPartActions->Set(TEXT("IA_CadenceTestStick"), Priority);
		PerPartActions->OnChangedDelegate() = SavedCallbacks;
	}
	TestFalse(TEXT("a value set with no change callback attached is not parsed yet"), CadenceIsPerPartAction(Stick));
	/** What the engine does once the ini settings are in, and at the start of each frame after a change. */
	IConsoleManager::Get().CallAllConsoleVariableSinks();
	TestTrue(TEXT("the sink parses a value that came from an ini"), CadenceIsPerPartAction(Stick));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
