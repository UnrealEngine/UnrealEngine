// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraUserRedirectionParameterStore.h"

#include "NiagaraTypes.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Niagara::ParameterStoreTests
{
	static const FVector TestPosition(1000000.0, -2500.5, 42.25);
	static const FVector StalePosition(-7.5, 300.0, -1000000.0);

	static FNiagaraVariable MakePositionVar(const FName Name)
	{
		return FNiagaraVariable(FNiagaraTypeDefinition::GetPositionDef(), Name);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionAddTest, "System.Plugins.Niagara.ParameterStore.Position Set With Add Round Trips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionAddTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	FNiagaraUserRedirectionParameterStore Store;
	TestTrue(TEXT("Set with bAdd created the parameter"), Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), true));
	TestNotEqual(TEXT("Parameter was added under the User namespace"), Store.IndexOf(MakePositionVar(TEXT("User.Foo"))), (int32)INDEX_NONE);

	const FVector* ShortNameValue = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Short name reads back a value"), ShortNameValue))
	{
		TestEqual(TEXT("Short name reads back what was written"), *ShortNameValue, TestPosition);
	}

	const FVector* NamespacedValue = Store.GetPositionParameterValue(FName(TEXT("User.Foo")));
	if (TestNotNull(TEXT("Namespaced name reads back a value"), NamespacedValue))
	{
		TestEqual(TEXT("Namespaced name reads back what was written"), *NamespacedValue, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionNoRedirectTest, "System.Plugins.Niagara.ParameterStore.Position Set Before Redirect Survives Add",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionNoRedirectTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// A write that lands before anything registers a redirect has to key the position data the way the later add will, or the add zeroes it.
	FNiagaraUserRedirectionParameterStore Store;
	TestFalse(TEXT("Set without add did not create the parameter"), Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false));
	Store.AddParameter(MakePositionVar(TEXT("Foo")), true, false, nullptr);

	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Value written before the redirect existed reads back"), Value))
	{
		TestEqual(TEXT("Adding the parameter did not zero the earlier write"), *Value, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionNoAddReadBackTest, "System.Plugins.Niagara.ParameterStore.Position Set Without Add Reads Back",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionNoAddReadBackTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// The setter keys an unresolved short name the way a later add will, so the getter has to look there as well.
	FNiagaraUserRedirectionParameterStore Store;
	Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false);

	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Short name reads back a write that added nothing"), Value))
	{
		TestEqual(TEXT("Short name reads back what was written"), *Value, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionNoAddRemoveTest, "System.Plugins.Niagara.ParameterStore.Position Set Without Add Is Removable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionNoAddRemoveTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// Removing by the caller's own name has to reach position data that was keyed under the namespaced name.
	FNiagaraUserRedirectionParameterStore Store;
	Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false);
	Store.RemoveParameter(MakePositionVar(TEXT("Foo")));

	TestNull(TEXT("Removal cleared the position data"), Store.GetPositionParameterValue(FName(TEXT("Foo"))));

	Store.AddParameter(MakePositionVar(TEXT("Foo")), true, false, nullptr);
	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Re-adding the parameter seeds position data"), Value))
	{
		TestEqual(TEXT("Re-adding the parameter zeroes it rather than restoring the removed value"), *Value, FVector::ZeroVector);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionOrphanDataTest, "System.Plugins.Niagara.ParameterStore.Position Orphan Data Does Not Shadow A Write",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionOrphanDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// Copies and old saved data can carry position data under a short name that owns no parameter, which must not win over a later write.
	FNiagaraParameterStore PlainStore;
	PlainStore.SetPositionParameterValue(StalePosition, FName(TEXT("Foo")), false);

	FNiagaraUserRedirectionParameterStore Store;
	Store = PlainStore;
	TestEqual(TEXT("Orphan data brought no parameter with it"), Store.IndexOf(MakePositionVar(TEXT("Foo"))), (int32)INDEX_NONE);

	Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false);
	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Short name reads back a value"), Value))
	{
		TestEqual(TEXT("Short name reads the latest write, not the orphan"), *Value, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionNamespacedSetTest, "System.Plugins.Niagara.ParameterStore.Position Namespaced Set Matches Short Name",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionNamespacedSetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	FNiagaraUserRedirectionParameterStore Store;
	Store.SetPositionParameterValue(TestPosition, FName(TEXT("User.Bar")), true);

	// IndexOf resolves short names through the redirect table, so the parameter set is what shows whether a duplicate was created.
	TArray<FNiagaraVariable> StoredParameters;
	Store.GetParameters(StoredParameters);
	if (TestEqual(TEXT("Namespaced set created exactly one parameter"), StoredParameters.Num(), 1))
	{
		TestEqual(TEXT("Parameter is stored under the namespaced name"), StoredParameters[0].GetName(), FName(TEXT("User.Bar")));
	}

	const FVector* ShortNameValue = Store.GetPositionParameterValue(FName(TEXT("Bar")));
	if (TestNotNull(TEXT("Short name reads back a namespaced write"), ShortNameValue))
	{
		TestEqual(TEXT("Short name agrees with the namespaced write"), *ShortNameValue, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionLegacyNameTest, "System.Plugins.Niagara.ParameterStore.Position Legacy Non Namespaced Parameter",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionLegacyNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// Copying in a plain store can leave parameters that never went through the User namespacing, and those have no redirect to find.
	FNiagaraParameterStore PlainStore;
	PlainStore.AddParameter(MakePositionVar(TEXT("Foo")), true, false, nullptr);

	FNiagaraUserRedirectionParameterStore Store;
	Store = PlainStore;
	TestNotEqual(TEXT("Non namespaced parameter survived the copy"), Store.IndexOf(MakePositionVar(TEXT("Foo"))), (int32)INDEX_NONE);

	TestTrue(TEXT("Set wrote to the existing non namespaced parameter"), Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false));
	TestEqual(TEXT("Set did not add a namespaced duplicate"), Store.IndexOf(MakePositionVar(TEXT("User.Foo"))), (int32)INDEX_NONE);

	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Non namespaced parameter reads back"), Value))
	{
		TestEqual(TEXT("Non namespaced parameter reads back what was written"), *Value, TestPosition);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
