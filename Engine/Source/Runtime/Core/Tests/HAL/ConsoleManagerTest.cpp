// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "HAL/ConsoleManager.h"

#include "Misc/OutputDeviceNull.h"
#include "Misc/ScopeExit.h"
#include "Tests/TestHarnessAdapter.h"

// TODO: Try to move these into the test
static TAutoConsoleVariable<int32> CVarDebugEarlyDefault(
	TEXT("con.DebugEarlyDefault"),
	21,
	TEXT("used internally to test the console variable system"),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarDebugEarlyCheat(
	TEXT("con.DebugEarlyCheat"),
	22,
	TEXT("used internally to test the console variable system"),
	ECVF_Cheat);

TEST_CASE_NAMED(FConsoleManagerTest, "System::Core::HAL::ConsoleManager", "[ApplicationContextMask][Core]")
{
	// FConsoleManager ManagerImpl{};
	// IConsoleManager& Manager = ManagerImpl;

	IConsoleManager& Manager = IConsoleManager::Get();
	FConsoleManager& ManagerImpl = static_cast<FConsoleManager&>(Manager);

	// HACK: Temporarily disable any thread propagation callback. This causes setting a variable to be deferred which
	// the write-read test below to become a race condition. The proper solution here is to create a temporary
	// FConsoleManager instance so we aren't mucking with the real runtime instance. However,
	// IConsoleObject::OnCVarChange looks up the global IConsoleManager::Singleton, instead of using our temporary
	// instance. Changing console objects to contain a pointer to their manager instead of doing a global lookup would
	// solve that problem, at the expense of making objects 8 bytes larger.
	IConsoleThreadPropagation* Prop = ManagerImpl.GetThreadPropagationCallback();
	Manager.RegisterThreadPropagation(0, nullptr);
	ON_SCOPE_EXIT { Manager.RegisterThreadPropagation(0, Prop); };

	// we only test the main thread side of ECVF_RenderThreadSafe so we expect the same results
	for (EConsoleVariableFlags Flags : {ECVF_Default, ECVF_RenderThreadSafe})
	{
		int32 RefD = 2;
		float RefE = 2.1f;

		IConsoleVariable* VarA = Manager.RegisterConsoleVariable(TEXT("TestNameA"), 1, TEXT("TestHelpA"), Flags);
		IConsoleVariable* VarB = Manager.RegisterConsoleVariable(TEXT("TestNameB"), 1.2f, TEXT("TestHelpB"), Flags);
		IConsoleVariable* VarD = Manager.RegisterConsoleVariableRef(TEXT("TestNameD"), RefD, TEXT("TestHelpD"), Flags);
		IConsoleVariable* VarE = Manager.RegisterConsoleVariableRef(TEXT("TestNameE"), RefE, TEXT("TestHelpE"), Flags);

		SECTION("Console Variable Sinks")
		{
			// Sinks are initiallially queued
			Manager.CallAllConsoleVariableSinks();

			uint32 SinkCounter = 0;
			auto SinkCallback = [&SinkCounter]() { ++SinkCounter; };
			FConsoleCommandDelegate SinkDelegate = FConsoleCommandDelegate::CreateLambda(SinkCallback);
			FConsoleVariableSinkHandle SinkHandle = Manager.RegisterConsoleVariableSink_Handle(SinkDelegate);
			ON_SCOPE_EXIT { Manager.UnregisterConsoleVariableSink_Handle(SinkHandle); };

			IConsoleVariable* Var = Manager.RegisterConsoleVariable(TEXT("TestNameX"), 1, TEXT("TestHelpX"), Flags);
			ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(Var, false); };

			Manager.CallAllConsoleVariableSinks();
			CHECK(SinkCounter == 0);

			Var->Set(2);

			// this should trigger the callback
			Manager.CallAllConsoleVariableSinks();
			CHECK(SinkCounter == 1);

			// this should not trigger the callback
			Manager.CallAllConsoleVariableSinks();
			CHECK(SinkCounter == 1);
		}

		uint32 ChangeCounter = 0;
		auto ChangeCallback = [&ChangeCounter](IConsoleVariable* Var)
		{
			CHECK(Var);
			if (Var)
			{
				float Value = Var->GetFloat();
				CHECK(FMath::IsNearlyEqual(Value, 3.1f, UE_KINDA_SMALL_NUMBER));
				++ChangeCounter;
			}
		};
		FConsoleVariableDelegate ChangeDelegate = FConsoleVariableDelegate::CreateLambda(ChangeCallback);
		VarB->SetOnChangedCallback(ChangeDelegate);
		CHECK(ChangeCounter == 0);

		SECTION("Register variables")
		{
			// at the moment ECVF_SetByConstructor has to be 0 or we set ECVF_Default to ECVF_SetByConstructor
			CHECK((VarA->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor);

			CHECK(VarA == Manager.FindConsoleVariable(TEXT("TestNameA")));
			CHECK(VarB == Manager.FindConsoleVariable(TEXT("TestNameB")));
			CHECK(VarD == Manager.FindConsoleVariable(TEXT("TestNameD")));
			CHECK(VarE == Manager.FindConsoleVariable(TEXT("TestNameE")));
		}

		SECTION("Get variable values")
		{
			CHECK(VarA->GetInt() == 1);
			CHECK(VarA->GetFloat() == (float)1);
			CHECK(VarA->GetString() == FString("1"));

			CHECK(VarB->GetInt() == 1);
			CHECK(FMath::IsNearlyEqual(VarB->GetFloat(), 1.2f, UE_KINDA_SMALL_NUMBER));
			CHECK(VarB->GetString() == FString("1.2"));

			CHECK(RefD == 2);
			CHECK(VarD->GetInt() == 2);
			CHECK(VarD->GetFloat() == (float)2);
			CHECK(VarD->GetString() == FString("2"));

			CHECK(FMath::IsNearlyEqual(RefE, 2.1f, UE_KINDA_SMALL_NUMBER));
			CHECK(VarE->GetInt() == (int32)RefE);
			CHECK(VarE->GetFloat() == RefE);
			CHECK(VarE->GetString() == FString("2.1"));
		}

		SECTION("Set variable values (string)")
		{
			VarA->Set(TEXT("3.1"), ECVF_SetByConsoleVariablesIni);
			VarB->Set(TEXT("3.1"), ECVF_SetByConsoleVariablesIni);
			VarD->Set(TEXT("3.1"), ECVF_SetByConsoleVariablesIni);
			VarE->Set(TEXT("3.1"), ECVF_SetByConsoleVariablesIni);
			CHECK(ChangeCounter == 1);

			CHECK(VarA->GetString() == FString("3"));
			CHECK(VarB->GetString() == FString("3.1"));
			CHECK(VarD->GetString() == FString("3"));
			CHECK(VarE->GetString() == FString("3.1"));
			CHECK(RefD == 3);
			CHECK(RefE == 3.1f);

			VarB->Set(TEXT("3.1"), ECVF_SetByConsoleVariablesIni);
			CHECK(ChangeCounter == 2);
		}

		if ((Flags & ECVF_RenderThreadSafe) == 0)
		{
			// string is not supported with the flag ECVF_RenderThreadSafe
			IConsoleVariable* VarC = Manager.RegisterConsoleVariable(TEXT("TestNameC"), TEXT("1.23"), TEXT("TestHelpC"), Flags);
			CHECK(VarC == Manager.FindConsoleVariable(TEXT("TestNameC")));
			CHECK(VarC->GetInt() == 1);
			// note: exact comparison fails in Win32 release
			CHECK(FMath::IsNearlyEqual(VarC->GetFloat(), 1.23f, UE_KINDA_SMALL_NUMBER));
			CHECK(VarC->GetString() == FString("1.23"));
			VarC->Set(TEXT("3.1"), ECVF_SetByConsole);
			CHECK(VarC->GetString() == FString("3.1"));

			Manager.UnregisterConsoleObject(TEXT("TestNameC"), false);
			CHECK(!Manager.FindConsoleVariable(TEXT("TestNameC")));
		}

		Manager.UnregisterConsoleObject(VarA);
		Manager.UnregisterConsoleObject(VarB, false);
		Manager.UnregisterConsoleObject(TEXT("TestNameD"), false);
		Manager.UnregisterConsoleObject(TEXT("TestNameE"), false);

		SECTION("Unregister variables")
		{
			CHECK(!Manager.FindConsoleVariable(TEXT("TestNameA")));
			CHECK(!Manager.FindConsoleVariable(TEXT("TestNameB")));
			CHECK(!Manager.FindConsoleVariable(TEXT("TestNameD")));
			CHECK(!Manager.FindConsoleVariable(TEXT("TestNameE")));
		}

		SECTION("Re-register variables but maintain state")
		{
			IConsoleVariable* SecondVarA = Manager.RegisterConsoleVariable(TEXT("TestNameA"), 1234, TEXT("TestHelpSecondA"), Flags);
			CHECK(SecondVarA == VarA);
			CHECK(SecondVarA->GetInt() == 3);
			CHECK(Manager.FindConsoleVariable(TEXT("TestNameA")));

			Manager.UnregisterConsoleObject(TEXT("TestNameA"), false);
			CHECK(!Manager.FindConsoleVariable(TEXT("TestNameA")));
		}

		SECTION("Priority")
		{
			IConsoleVariable* VarX = Manager.RegisterConsoleVariable(TEXT("TestNameX"), 1, TEXT("TestHelpX"), Flags);
			ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(VarX, false); };

			CHECK(((uint32)VarX->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor);

			VarX->Set(TEXT("3.1"), ECVF_SetByConsoleVariablesIni);
			CHECK(((uint32)VarX->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsoleVariablesIni);

			// lower should fail
			VarX->Set(TEXT("111"), ECVF_SetByScalability);
			CHECK(VarX->GetString() == FString("3"));
			CHECK(((uint32)VarX->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsoleVariablesIni);

			// higher should work
			VarX->Set(TEXT("222"), ECVF_SetByCommandline);
			CHECK(VarX->GetString() == FString("222"));
			CHECK(((uint32)VarX->GetFlags() & ECVF_SetByMask) == ECVF_SetByCommandline);

			// lower should fail
			VarX->Set(TEXT("333"), ECVF_SetByConsoleVariablesIni);
			CHECK(VarX->GetString() == FString("222"));
			CHECK(((uint32)VarX->GetFlags() & ECVF_SetByMask) == ECVF_SetByCommandline);

			// higher should work
			VarX->Set(TEXT("444"), ECVF_SetByConsole);
			CHECK(VarX->GetString() == FString("444"));
			CHECK(((uint32)VarX->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole);
		}
	}

	SECTION("Only ConsoleVariables.ini sets a cheat cvar that registers late")
	{
		const uint32 PlaceholderFlags = (uint32)ECVF_Unregistered | (uint32)ECVF_CreatedFromIni;
		Manager.RegisterConsoleVariable(TEXT("con.TestLateCheatConsoleVariablesIni"), TEXT("5"), TEXT("IAmNoRealVariable"), PlaceholderFlags | (uint32)ECVF_SetByConsoleVariablesIni);
		Manager.RegisterConsoleVariable(TEXT("con.TestLateCheatSystemSettingsIni"), TEXT("5"), TEXT("IAmNoRealVariable"), PlaceholderFlags | (uint32)ECVF_SetBySystemSettingsIni);

		IConsoleVariable* FromConsoleVariablesIni = Manager.RegisterConsoleVariable(TEXT("con.TestLateCheatConsoleVariablesIni"), 1, TEXT(""), ECVF_Cheat);
		ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(FromConsoleVariablesIni, false /*bKeepState*/); };
		IConsoleVariable* FromSystemSettingsIni = Manager.RegisterConsoleVariable(TEXT("con.TestLateCheatSystemSettingsIni"), 1, TEXT(""), ECVF_Cheat);
		ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(FromSystemSettingsIni, false /*bKeepState*/); };

		CHECK(FromConsoleVariablesIni->GetInt() == 5);
		CHECK(FromSystemSettingsIni->GetInt() == 1);
	}

	// We don't load config in Low Level Tests
	if constexpr (!WITH_LOW_LEVEL_TESTS)
	{
		SECTION("ECVF_Cheat")
		{
			IConsoleVariable* VarC = Manager.RegisterConsoleVariable(TEXT("con.DebugLateDefault"), 23, TEXT(""), ECVF_Default);
			ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(VarC, true); };

			IConsoleVariable* VarD = Manager.RegisterConsoleVariable(TEXT("con.DebugLateCheat"), 24, TEXT(""), ECVF_Cheat);
			ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(VarD, true); };

			// in BaseEngine.ini we set all 4 cvars to "True" but only the non cheat one should pick up the value
			CHECK(CVarDebugEarlyDefault.GetValueOnGameThread() == 1);
			CHECK(CVarDebugEarlyCheat.GetValueOnGameThread() == 22);
			CHECK(VarC->GetInt() == 1);
			CHECK(VarD->GetInt() == 24);
		}
	}

	SECTION("Deprecated console variables should not assert in dump commands")
	{
		constexpr TCHAR OldName[] = TEXT("TestVar.Old");
		constexpr TCHAR NewName[] = TEXT("TestVar.New");

		FAutoConsoleVariable NewVar(NewName, false, TEXT(""));
		FAutoConsoleVariableDeprecated OldVar(OldName, NewName, TEXT("0.0"));
		ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(OldName, false); };

		FOutputDeviceNull OutNull;
		ManagerImpl.DumpObjects(TEXT("-ShowHelp"), OutNull, false);
		ManagerImpl.DumpObjects(TEXT("-ShowHelp -Deprecated"), OutNull, false);
	}

	SECTION("Deprecated console commands should not assert in dump commands")
	{
		constexpr TCHAR OldName[] = TEXT("TestCmd.Old");
		constexpr TCHAR NewName[] = TEXT("TestCmd.New");

		FAutoConsoleCommand NewCmd(NewName, TEXT(""), FConsoleCommandDelegate());
		FAutoConsoleCommandDeprecated OldCmd(OldName, NewName, TEXT("0.0"));
		ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(OldName, false); };

		FOutputDeviceNull OutNull;
		ManagerImpl.DumpObjects(TEXT("-ShowHelp"), OutNull, true);
		ManagerImpl.DumpObjects(TEXT("-ShowHelp -Deprecated"), OutNull, true);
	}
};

TEST_CASE_NAMED(FConsoleManagerTaggedInsertTest, "System::Core::HAL::ConsoleManagerTaggedInsert", "[ApplicationContextMask][Core]")
{
	IConsoleManager& Manager = IConsoleManager::Get();
	FConsoleManager& ManagerImpl = static_cast<FConsoleManager&>(Manager);

	// see FConsoleManagerTest: keep sets immediate so values can be read back
	IConsoleThreadPropagation* Prop = ManagerImpl.GetThreadPropagationCallback();
	Manager.RegisterThreadPropagation(0, nullptr);
	ON_SCOPE_EXIT { Manager.RegisterThreadPropagation(0, Prop); };

	IConsoleVariable* Var = Manager.RegisterConsoleVariable(TEXT("TestTaggedInsert"), 0, TEXT(""), ECVF_Default);
	ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(Var, false); };

	uint32 ChangeCount = 0;
	Var->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([&ChangeCount](IConsoleVariable*) { ++ChangeCount; }));

	const FName TagA(TEXT("TestTagA"));
	const FName TagB(TEXT("TestTagB"));
	const FName TagC(TEXT("TestTagC"));
	const FName TagTop(TEXT("TestTagTop"));
	const FName TagMissing(TEXT("TestTagMissing"));

	auto Insert = [Var](const TCHAR* Value, FName Tag, IConsoleVariable::FSetContext::ETagMode TagMode, FName AnchorTag)
	{
		IConsoleVariable::FSetContext Context(ECVF_SetByDeviceProfile, Tag);
		Context.TagMode = TagMode;
		Context.AnchorTag = AnchorTag;
		Var->Set(Value, Context);
	};

	// sections can run one after another in the same pass, so each starts from A=1 beneath Top=9
	auto ResetHistory = [Var, &ChangeCount, TagA, TagTop]()
	{
		Var->Unset(ECVF_SetByDeviceProfile);
		Var->Unset(ECVF_SetByConsole);
		Var->Set(TEXT("1"), ECVF_SetByDeviceProfile, TagA);
		Var->Set(TEXT("9"), ECVF_SetByDeviceProfile, TagTop);
		ChangeCount = 0;
	};

	ResetHistory();
	CHECK(Var->GetInt() == 9);

	SECTION("Insert below the highest value does not change the cvar")
	{
		ResetHistory();
		Insert(TEXT("2"), TagB, IConsoleVariable::FSetContext::ETagMode::InsertBelow, TagTop);
		CHECK(Var->GetInt() == 9);
		CHECK(ChangeCount == 0);

		// order is A, B, Top
		Var->Unset(ECVF_SetByDeviceProfile, TagTop);
		CHECK(Var->GetInt() == 2);
		Var->Unset(ECVF_SetByDeviceProfile, TagB);
		CHECK(Var->GetInt() == 1);
	}

	SECTION("Insert above a lower value keeps the higher value in effect")
	{
		ResetHistory();
		Insert(TEXT("2"), TagB, IConsoleVariable::FSetContext::ETagMode::InsertAbove, TagA);
		CHECK(Var->GetInt() == 9);

		Var->Unset(ECVF_SetByDeviceProfile, TagTop);
		CHECK(Var->GetInt() == 2);
	}

	SECTION("A value anchored to itself is updated in place in either insert mode")
	{
		for (const IConsoleVariable::FSetContext::ETagMode TagMode : { IConsoleVariable::FSetContext::ETagMode::InsertBelow, IConsoleVariable::FSetContext::ETagMode::InsertAbove })
		{
			ResetHistory();
			Insert(TEXT("5"), TagA, TagMode, TagA);
			CHECK(Var->GetInt() == 9);
			CHECK(ChangeCount == 0);

			// order is still A, Top
			Var->Unset(ECVF_SetByDeviceProfile, TagTop);
			CHECK(Var->GetInt() == 5);
		}
	}

	SECTION("Insert above the highest value applies it")
	{
		ResetHistory();
		Insert(TEXT("3"), TagC, IConsoleVariable::FSetContext::ETagMode::InsertAbove, TagTop);
		CHECK(Var->GetInt() == 3);
		CHECK(ChangeCount == 1);
	}

	SECTION("Insert moves an existing value for the tag")
	{
		ResetHistory();
		Insert(TEXT("4"), TagA, IConsoleVariable::FSetContext::ETagMode::InsertAbove, TagTop);
		CHECK(Var->GetInt() == 4);

		Var->Unset(ECVF_SetByDeviceProfile, TagA);
		CHECK(Var->GetInt() == 9);
		Var->Unset(ECVF_SetByDeviceProfile, TagTop);
		CHECK(Var->GetInt() == 0);
	}

	SECTION("Moving the value in effect below another hands the cvar to the new highest value")
	{
		ResetHistory();
		Insert(TEXT("4"), TagTop, IConsoleVariable::FSetContext::ETagMode::InsertBelow, TagA);
		CHECK(Var->GetInt() == 1);
		CHECK(ChangeCount == 1);

		// order is Top, A
		Var->Unset(ECVF_SetByDeviceProfile, TagA);
		CHECK(Var->GetInt() == 4);
	}

	SECTION("A missing anchor behaves like a plain set")
	{
		ResetHistory();
		Insert(TEXT("5"), TagB, IConsoleVariable::FSetContext::ETagMode::InsertBelow, TagMissing);
		CHECK(Var->GetInt() == 5);
	}

	SECTION("Without an anchor tag, an insert behaves like a plain set even beside untagged values")
	{
		ResetHistory();
		Var->Set(TEXT("5"), ECVF_SetByDeviceProfile);
		CHECK(Var->GetInt() == 5);

		Insert(TEXT("2"), TagB, IConsoleVariable::FSetContext::ETagMode::InsertBelow, NAME_None);
		CHECK(Var->GetInt() == 2);
	}

	SECTION("An inserted value that is not the highest is still unset with its tag")
	{
		ResetHistory();
		Insert(TEXT("2"), TagB, IConsoleVariable::FSetContext::ETagMode::InsertBelow, TagTop);
		Manager.UnsetAllConsoleVariablesWithTag(TagB);
		Var->Unset(ECVF_SetByDeviceProfile, TagTop);
		CHECK(Var->GetInt() == 1);
	}

	SECTION("Priorities that keep a single value behave like a plain set")
	{
		ResetHistory();
		IConsoleVariable::FSetContext Context(ECVF_SetByConsole, TagB);
		Context.TagMode = IConsoleVariable::FSetContext::ETagMode::InsertBelow;
		Context.AnchorTag = TagTop;
		Var->Set(TEXT("7"), Context);
		CHECK(Var->GetInt() == 7);
	}

	SECTION("Moving a scalability group's value in effect below another reveals the next value without callbacks, as an unset does")
	{
		IConsoleVariable* GroupVar = Manager.RegisterConsoleVariable(TEXT("TestTaggedInsertGroup"), 0, TEXT(""), ECVF_ScalabilityGroup);
		ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(GroupVar, false); };

		uint32 GroupChangeCount = 0;
		GroupVar->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([&GroupChangeCount](IConsoleVariable*) { ++GroupChangeCount; }));

		GroupVar->Set(TEXT("1"), ECVF_SetByScalability, TagA);
		GroupVar->Set(TEXT("9"), ECVF_SetByScalability, TagTop);
		GroupChangeCount = 0;

		IConsoleVariable::FSetContext Context(ECVF_SetByScalability, TagTop);
		Context.TagMode = IConsoleVariable::FSetContext::ETagMode::InsertBelow;
		Context.AnchorTag = TagA;
		GroupVar->Set(TEXT("4"), Context);
		CHECK(GroupVar->GetInt() == 1);
		CHECK(GroupChangeCount == 0);

		GroupVar->Unset(ECVF_SetByScalability, TagA);
		CHECK(GroupVar->GetInt() == 4);
		CHECK(GroupChangeCount == 0);
	}

	SECTION("FName variables follow the same ordering")
	{
		FName NameValue = NAME_None;
		IConsoleVariable* NameVar = Manager.RegisterConsoleVariableRef(TEXT("TestTaggedInsertName"), NameValue, TEXT(""), ECVF_Default);
		ON_SCOPE_EXIT { Manager.UnregisterConsoleObject(NameVar, false); };

		uint32 NameChangeCount = 0;
		NameVar->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([&NameChangeCount](IConsoleVariable*) { ++NameChangeCount; }));

		NameVar->Set(TEXT("Low"), ECVF_SetByDeviceProfile, TagA);
		NameVar->Set(TEXT("High"), ECVF_SetByDeviceProfile, TagTop);
		NameChangeCount = 0;

		IConsoleVariable::FSetContext Context(ECVF_SetByDeviceProfile, TagB);
		Context.TagMode = IConsoleVariable::FSetContext::ETagMode::InsertBelow;
		Context.AnchorTag = TagTop;
		NameVar->Set(TEXT("Middle"), Context);
		CHECK(NameVar->GetString() == FString(TEXT("High")));
		CHECK(NameChangeCount == 0);

		IConsoleVariable::FSetContext MoveContext(ECVF_SetByDeviceProfile, TagTop);
		MoveContext.TagMode = IConsoleVariable::FSetContext::ETagMode::InsertBelow;
		MoveContext.AnchorTag = TagA;
		NameVar->Set(TEXT("High"), MoveContext);
		CHECK(NameVar->GetString() == FString(TEXT("Middle")));
		CHECK(NameValue == FName(TEXT("Middle")));
	}
}

#endif
