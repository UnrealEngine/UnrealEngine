// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CQTest.h"
#include "DataConsoleVariableRegistrar.h"
#include "DataConsoleVariableTestHelpers.h"

using namespace DataDrivenConsoleVariables::Tests;

TEST_CLASS(FDataConsoleVariableRegistrarTests, "Plugins.DataDrivenConsoleVariables")
{
	// Uses a local instance rather than GDataConsoleVariableRegistrar, so the tests cannot disturb the variables the editor has already registered.
	FDataConsoleVariableRegistrar Registrar;

	// Console variables a test registered directly, bypassing the registrar.
	TArray<FString> ExternalVariableNames;

	AFTER_EACH()
	{
		Registrar.UnregisterAll();

		for (const FString& ExternalVariableName : ExternalVariableNames)
		{
			IConsoleManager::Get().UnregisterConsoleObject(*ExternalVariableName, /*bKeepState=*/false);
		}

		ExternalVariableNames.Reset();
	}

	// Registers a console variable that the registrar does not own, cleaned up by teardown.
	void RegisterExternalVariable(const FString& Name, int32 DefaultValue)
	{
		IConsoleManager::Get().RegisterConsoleVariable(*Name, DefaultValue, TEXT("Pre-existing variable."), ECVF_Default);
		ExternalVariableNames.Add(Name);
	}

	TEST_METHOD(SyncAsset_RegistersEachSupportedType_WithItsDefaultValue)
	{
		const FString BoolName = MakeVariableName(TEXT("Bool"));
		const FString IntName = MakeVariableName(TEXT("Int"));
		const FString FloatName = MakeVariableName(TEXT("Float"));
		const FString StringName = MakeVariableName(TEXT("String"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({
			MakeBoolDefinition(BoolName, true),
			MakeIntDefinition(IntName, 42),
			MakeFloatDefinition(FloatName, 1.5f),
			MakeStringDefinition(StringName, TEXT("hello")) });

		Registrar.SyncAsset(*Asset);

		IConsoleVariable* BoolVariable = FindVariable(BoolName);
		IConsoleVariable* IntVariable = FindVariable(IntName);
		IConsoleVariable* FloatVariable = FindVariable(FloatName);
		IConsoleVariable* StringVariable = FindVariable(StringName);

		ASSERT_THAT(IsNotNull(BoolVariable));
		ASSERT_THAT(IsNotNull(IntVariable));
		ASSERT_THAT(IsNotNull(FloatVariable));
		ASSERT_THAT(IsNotNull(StringVariable));

		ASSERT_THAT(IsTrue(BoolVariable->GetBool()));
		ASSERT_THAT(AreEqual(42, IntVariable->GetInt()));
		ASSERT_THAT(IsNear(1.5f, FloatVariable->GetFloat(), UE_KINDA_SMALL_NUMBER));
		ASSERT_THAT(AreEqual(FString(TEXT("hello")), StringVariable->GetString()));
	}

	TEST_METHOD(SyncAsset_TrimsSurroundingWhitespaceFromNames)
	{
		const FString Name = MakeVariableName(TEXT("Trimmed"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({ MakeIntDefinition(FString(TEXT("  ")) + Name + TEXT("  "), 7) });

		Registrar.SyncAsset(*Asset);

		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(7, Variable->GetInt()));
	}

	TEST_METHOD(SyncAsset_SkipsDefinitionWithEmptyName)
	{
		const FString ValidName = MakeVariableName(TEXT("AlongsideEmpty"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({
			MakeIntDefinition(TEXT("   "), 1),
			MakeIntDefinition(ValidName, 2) });

		// Skipping the invalid definition is expected to warn.
		TestRunner->SetSuppressLogWarnings();

		Registrar.SyncAsset(*Asset);

		// The invalid entry is skipped without preventing the rest of the asset from registering.
		IConsoleVariable* Variable = FindVariable(ValidName);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(2, Variable->GetInt()));
	}

	TEST_METHOD(SyncAsset_SkipsDuplicateNameWithinTheSameAsset)
	{
		const FString Name = MakeVariableName(TEXT("DuplicateWithinAsset"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({
			MakeIntDefinition(Name, 1),
			MakeIntDefinition(Name, 2) });

		// Skipping the duplicate is expected to warn.
		TestRunner->SetSuppressLogWarnings();

		Registrar.SyncAsset(*Asset);

		// First definition wins, the duplicate must not overwrite it.
		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(1, Variable->GetInt()));
	}

	TEST_METHOD(SyncAsset_SkipsNameAlreadyOwnedByAnotherAsset)
	{
		const FString Name = MakeVariableName(TEXT("DuplicateAcrossAssets"));

		TStrongObjectPtr<UDataConsoleVariableAsset> FirstAsset = MakeAsset({ MakeIntDefinition(Name, 1) });
		TStrongObjectPtr<UDataConsoleVariableAsset> SecondAsset = MakeAsset({ MakeIntDefinition(Name, 2) });

		Registrar.SyncAsset(*FirstAsset);

		// Skipping the second asset's colliding name is expected to warn.
		TestRunner->SetSuppressLogWarnings();

		Registrar.SyncAsset(*SecondAsset);

		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(1, Variable->GetInt()));

		// The losing asset owns nothing, so unregistering it must leave the winner's variable alone.
		Registrar.UnregisterAsset(*SecondAsset);
		ASSERT_THAT(IsTrue(IsRegistered(Name)));
	}

	TEST_METHOD(SyncAsset_SkipsNameAlreadyOwnedByTheConsoleManager)
	{
		const FString Name = MakeVariableName(TEXT("PreexistingConsoleObject"));

		RegisterExternalVariable(Name, 99);

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({ MakeIntDefinition(Name, 1) });

		// Skipping the name owned by the console manager is expected to warn.
		TestRunner->SetSuppressLogWarnings();

		Registrar.SyncAsset(*Asset);

		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(99, Variable->GetInt()));

		// The registrar never took ownership, so its teardown must not remove someone else's variable.
		Registrar.UnregisterAll();
		ASSERT_THAT(IsTrue(IsRegistered(Name)));
	}

	TEST_METHOD(SyncAsset_IsIdempotent)
	{
		const FString Name = MakeVariableName(TEXT("Idempotent"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({ MakeIntDefinition(Name, 5) });

		Registrar.SyncAsset(*Asset);
		Registrar.SyncAsset(*Asset);
		Registrar.SyncAsset(*Asset);

		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(5, Variable->GetInt()));

		// A single unregister must be enough to fully release the name.
		Registrar.UnregisterAsset(*Asset);
		ASSERT_THAT(IsFalse(IsRegistered(Name)));
	}

	TEST_METHOD(SyncAsset_RemovesVariablesDroppedFromTheAsset)
	{
		const FString KeptName = MakeVariableName(TEXT("Kept"));
		const FString DroppedName = MakeVariableName(TEXT("Dropped"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({
			MakeIntDefinition(KeptName, 1),
			MakeIntDefinition(DroppedName, 2) });

		Registrar.SyncAsset(*Asset);
		ASSERT_THAT(IsTrue(IsRegistered(DroppedName)));

		Asset->ConsoleVariables.RemoveAt(1);
		Registrar.SyncAsset(*Asset);

		ASSERT_THAT(IsTrue(IsRegistered(KeptName)));
		ASSERT_THAT(IsFalse(IsRegistered(DroppedName)));
	}

	TEST_METHOD(SyncAsset_HandlesRename)
	{
		const FString OldName = MakeVariableName(TEXT("BeforeRename"));
		const FString NewName = MakeVariableName(TEXT("AfterRename"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({ MakeIntDefinition(OldName, 3) });

		Registrar.SyncAsset(*Asset);
		ASSERT_THAT(IsTrue(IsRegistered(OldName)));

		Asset->ConsoleVariables[0].Name = NewName;
		Registrar.SyncAsset(*Asset);

		ASSERT_THAT(IsFalse(IsRegistered(OldName)));

		IConsoleVariable* Variable = FindVariable(NewName);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(3, Variable->GetInt()));
	}

	TEST_METHOD(SyncAsset_HandlesRetype)
	{
		const FString Name = MakeVariableName(TEXT("Retyped"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({ MakeIntDefinition(Name, 3) });

		Registrar.SyncAsset(*Asset);

		IConsoleVariable* BeforeVariable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(BeforeVariable));
		ASSERT_THAT(AreEqual(3, BeforeVariable->GetInt()));

		Asset->ConsoleVariables[0] = MakeStringDefinition(Name, TEXT("now a string"));
		Registrar.SyncAsset(*Asset);

		IConsoleVariable* AfterVariable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(AfterVariable));
		ASSERT_THAT(AreEqual(FString(TEXT("now a string")), AfterVariable->GetString()));
	}

	TEST_METHOD(UnregisterAsset_ReleasesNameForAnotherAsset)
	{
		const FString Name = MakeVariableName(TEXT("Reclaimed"));

		TStrongObjectPtr<UDataConsoleVariableAsset> FirstAsset = MakeAsset({ MakeIntDefinition(Name, 1) });
		TStrongObjectPtr<UDataConsoleVariableAsset> SecondAsset = MakeAsset({ MakeIntDefinition(Name, 2) });

		Registrar.SyncAsset(*FirstAsset);
		Registrar.UnregisterAsset(*FirstAsset);
		ASSERT_THAT(IsFalse(IsRegistered(Name)));

		// Without the name being released from the owned set, this would be skipped as a duplicate.
		Registrar.SyncAsset(*SecondAsset);

		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(2, Variable->GetInt()));
	}

	TEST_METHOD(UnregisterAsset_IgnoresAssetThatWasNeverRegistered)
	{
		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({ MakeIntDefinition(MakeVariableName(TEXT("NeverSynced")), 1) });

		Registrar.UnregisterAsset(*Asset);

		ASSERT_THAT(IsFalse(IsRegistered(MakeVariableName(TEXT("NeverSynced")))));
	}

	TEST_METHOD(UnregisterAssetByPath_RemovesVariablesWithoutTheAssetObject)
	{
		const FString Name = MakeVariableName(TEXT("UnregisteredByPath"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({ MakeIntDefinition(Name, 8) });

		Registrar.SyncAsset(*Asset);
		ASSERT_THAT(IsTrue(IsRegistered(Name)));

		const FSoftObjectPath AssetPath(Asset.Get());
		Registrar.UnregisterAssetByPath(AssetPath);

		ASSERT_THAT(IsFalse(IsRegistered(Name)));
	}

	TEST_METHOD(UnregisterAssetByPath_IgnoresUnknownPath)
	{
		const FString Name = MakeVariableName(TEXT("UnaffectedByUnknownPath"));

		TStrongObjectPtr<UDataConsoleVariableAsset> Asset = MakeAsset({ MakeIntDefinition(Name, 1) });

		Registrar.SyncAsset(*Asset);

		Registrar.UnregisterAssetByPath(FSoftObjectPath(TEXT("/Game/DoesNotExist.DoesNotExist")));

		ASSERT_THAT(IsTrue(IsRegistered(Name)));
	}

	TEST_METHOD(UnregisterAll_RemovesVariablesFromEveryAsset)
	{
		const FString FirstName = MakeVariableName(TEXT("AllFirst"));
		const FString SecondName = MakeVariableName(TEXT("AllSecond"));

		TStrongObjectPtr<UDataConsoleVariableAsset> FirstAsset = MakeAsset({ MakeIntDefinition(FirstName, 1) });
		TStrongObjectPtr<UDataConsoleVariableAsset> SecondAsset = MakeAsset({ MakeIntDefinition(SecondName, 2) });

		Registrar.SyncAsset(*FirstAsset);
		Registrar.SyncAsset(*SecondAsset);

		Registrar.UnregisterAll();

		ASSERT_THAT(IsFalse(IsRegistered(FirstName)));
		ASSERT_THAT(IsFalse(IsRegistered(SecondName)));

		// Names are released too, so the same assets can be registered again afterwards.
		Registrar.SyncAsset(*FirstAsset);
		ASSERT_THAT(IsTrue(IsRegistered(FirstName)));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
