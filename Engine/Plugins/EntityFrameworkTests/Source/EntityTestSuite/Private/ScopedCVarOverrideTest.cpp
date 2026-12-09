// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTestUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR && WITH_AUTOMATION_WORKER

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityNetTestCVarOverrideTest, "SceneGraph.Replication(EditorOnly).Fixture.ScopedCVarOverrides", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityNetTestCVarOverrideTest::RunTest(const FString& Parameters)
{
	const TCHAR* IntName = TEXT("test.EntityNetTestCVarOverride.Int");
	const TCHAR* FloatName = TEXT("test.EntityNetTestCVarOverride.Float");
	IConsoleManager& Manager = IConsoleManager::Get();
	IConsoleVariable* IntVariable = Manager.RegisterConsoleVariable(IntName, 1, TEXT("Scoped override test variable."));
	float FloatValue = 1.25f;
	IConsoleVariable* FloatVariable = Manager.RegisterDelegatedConsoleVariable(FloatName, FloatValue,
		[&FloatValue]() { return FloatValue; }, [&FloatValue](const float& Value) { FloatValue = Value; }, TEXT("Scoped override test variable."));
	ON_SCOPE_EXIT
	{
		Manager.UnregisterConsoleObject(FloatVariable, false);
		Manager.UnregisterConsoleObject(IntVariable, false);
	};

	FSetupEntityNetTests Fixture;
	Fixture.BeforeEach();
	Fixture.AddTempCVar(IntName, 2);
	Fixture.AddTempCVar(IntName, 3);
	TestEqual(TEXT("The last override is active"), IntVariable->GetInt(), 3);
	Fixture.AfterEach();
	TestEqual(TEXT("Teardown restores the original value"), IntVariable->GetInt(), 1);
	TestTrue(TEXT("Teardown restores constructor priority"), (IntVariable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor);
	IntVariable->Set(4, ECVF_SetByTemp);
	TestEqual(TEXT("The next temporary setter takes effect"), IntVariable->GetInt(), 4);

	IntVariable->Set(5, ECVF_SetByConsole);
	{
		UE::Net::FScopedCVarOverrideInt Override(IntName, 6);
		TestEqual(TEXT("The override wins over a pre-existing console value"), IntVariable->GetInt(), 6);
	}
	TestEqual(TEXT("The pre-existing console value survives"), IntVariable->GetInt(), 5);
	TestTrue(TEXT("The pre-existing console priority survives"), (IntVariable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole);

	FloatVariable->Set(2.5f, ECVF_SetByCode);
	{
		UE::Net::FScopedCVarOverrideFloat Override(FloatName, 3.75f);
		TestEqual(TEXT("The float setter receives the override"), FloatValue, 3.75f);
	}
	TestEqual(TEXT("The float setter receives the original value"), FloatValue, 2.5f);
	TestTrue(TEXT("The float CVar recovers its priority without history"), (FloatVariable->GetFlags() & ECVF_SetByMask) == ECVF_SetByCode);
	return true;
}

#endif // WITH_EDITOR && WITH_AUTOMATION_WORKER
