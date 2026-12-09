// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/Guid.h"
#include "NiagaraEditorModule.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDefinitionsSharedIdTest, "System.Plugins.Niagara.ParameterDefinitions.FirstOwnerKeepsSharedUniqueId", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDefinitionsSharedIdTest::RunTest(const FString& Parameters)
{
	const UObject* OwnerA = CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/A"));
	const UObject* OwnerB = CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/B"));
	const FGuid SharedId(1, 2, 3, 4);

	const TArray<FGuid> Resolved = FNiagaraEditorModule::ResolveDefinitionsUniqueIds({ OwnerA, OwnerB }, { SharedId, SharedId });
	if (!TestEqual(TEXT("One resolved id per owner"), Resolved.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("The first owner keeps the shared id"), Resolved[0], SharedId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDefinitionsLaterOwnerIdTest, "System.Plugins.Niagara.ParameterDefinitions.LaterOwnerOfSharedUniqueIdGetsNewId", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDefinitionsLaterOwnerIdTest::RunTest(const FString& Parameters)
{
	const UObject* OwnerA = CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/A"));
	const UObject* OwnerB = CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/B"));
	const FGuid SharedId(1, 2, 3, 4);

	const TArray<FGuid> Resolved = FNiagaraEditorModule::ResolveDefinitionsUniqueIds({ OwnerA, OwnerB }, { SharedId, SharedId });
	if (!TestEqual(TEXT("One resolved id per owner"), Resolved.Num(), 2))
	{
		return false;
	}
	TestNotEqual(TEXT("The second owner gets another id"), Resolved[1], SharedId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDefinitionsReplacementTest, "System.Plugins.Niagara.ParameterDefinitions.ReplacementUniqueIdIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDefinitionsReplacementTest::RunTest(const FString& Parameters)
{
	const UObject* OwnerA = CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/A"));
	const UObject* OwnerB = CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/B"));
	const UObject* OwnerC = CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/C"));
	const FGuid SharedId(1, 2, 3, 4);

	const TArray<FGuid> WithC = FNiagaraEditorModule::ResolveDefinitionsUniqueIds({ OwnerA, OwnerB, OwnerC }, { SharedId, SharedId, FGuid(5, 6, 7, 8) });
	const TArray<FGuid> WithoutC = FNiagaraEditorModule::ResolveDefinitionsUniqueIds({ OwnerA, OwnerB }, { SharedId, SharedId });
	if (!TestEqual(TEXT("One resolved id per owner with C"), WithC.Num(), 3) || !TestEqual(TEXT("One resolved id per owner without C"), WithoutC.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("A replacement depends on its owner and saved id, not on unrelated definitions"), WithC[1], WithoutC[1]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDefinitionsIdempotentTest, "System.Plugins.Niagara.ParameterDefinitions.ResolvedUniqueIdsAreKeptAfterResave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDefinitionsIdempotentTest::RunTest(const FString& Parameters)
{
	const TArray<const UObject*> Owners = { CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/A")), CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/B")) };
	const FGuid SharedId(1, 2, 3, 4);

	const TArray<FGuid> Resolved = FNiagaraEditorModule::ResolveDefinitionsUniqueIds(Owners, { SharedId, SharedId });
	TestEqual(TEXT("Resolving the resaved ids changes nothing"), FNiagaraEditorModule::ResolveDefinitionsUniqueIds(Owners, Resolved), Resolved);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDefinitionsMissingIdTest, "System.Plugins.Niagara.ParameterDefinitions.MissingUniqueIdIsDerived", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDefinitionsMissingIdTest::RunTest(const FString& Parameters)
{
	const UObject* OwnerA = CreatePackage(TEXT("/Temp/NiagaraDefinitionsUniqueIdTest/A"));

	// Checked first so that two missing ids do not count as equal.
	const TArray<FGuid> Resolved = FNiagaraEditorModule::ResolveDefinitionsUniqueIds({ OwnerA }, { FGuid() });
	const TArray<FGuid> ResolvedAgain = FNiagaraEditorModule::ResolveDefinitionsUniqueIds({ OwnerA }, { FGuid() });
	if (!TestEqual(TEXT("One resolved id"), Resolved.Num(), 1) || !TestEqual(TEXT("One resolved id again"), ResolvedAgain.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("A missing id is replaced"), Resolved[0].IsValid());
	TestEqual(TEXT("A missing id is replaced the same way every time"), ResolvedAgain[0], Resolved[0]);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
