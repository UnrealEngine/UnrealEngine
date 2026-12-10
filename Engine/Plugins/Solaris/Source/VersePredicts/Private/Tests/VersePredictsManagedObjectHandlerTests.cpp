// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePredictsTypes.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsManagedObjectHandlerValidityTest, "Verse.Predicts.ManagedObjectHandler.ValidityCallbacks",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsManagedObjectHandlerValidityTest::RunTest(const FString& Parameters)
{
	FVersePredictsManagedObjectHandler Handler;
	Handler.ServerClaimObject = [](UObject*) { return true; };
	Handler.ClientSetObjectID = [](UObject*, FVersePredictsManagedObjectClient&) {};
	TestTrue(TEXT("a handler without a validity callback may use ClientSetObjectID alone"), Handler.IsValid());

	Handler.ClientIsObjectValid = [](const UObject*, FVersePredictsManagedObjectClient&) { return true; };
	TestFalse(TEXT("a validity callback with a managed ID requires ClientFindObjectWithID"), Handler.IsValid());

	Handler.ClientFindObjectWithID = [](FVersePredictsManagedObjectClient&) -> UObject* { return nullptr; };
	TestTrue(TEXT("a validity callback with a managed ID is supported"), Handler.IsValid());

	Handler.ClientIsObjectValidWithoutID = [](const UObject*) { return true; };
	TestFalse(TEXT("both validity callbacks cannot be set"), Handler.IsValid());

	Handler.ClientIsObjectValid = nullptr;
	TestTrue(TEXT("an object-only validity callback is supported"), Handler.IsValid());

	Handler.ClientFindObjectWithID = nullptr;
	TestFalse(TEXT("an object-only validity callback requires ClientFindObjectWithID"), Handler.IsValid());

	Handler.ClientIsObjectValidWithoutID = nullptr;
	TestTrue(TEXT("validity callbacks remain optional"), Handler.IsValid());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
