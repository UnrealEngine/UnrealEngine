// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Slate/SObjectTableRow.h"

#if WITH_DEV_AUTOMATION_TESTS

// Every boolean argument of SObjectTableRow::FArguments has a default, matching the row members.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectTableRowArgumentDefaultsTest,
		"System.Engine.UMG.Slate.ObjectTableRow.ArgumentDefaults",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FObjectTableRowArgumentDefaultsTest::RunTest(const FString& Parameters)
{
	using FArgs = SObjectTableRow<UObject*>::FArguments;

	// Construct the arguments on zeroed memory: a member without a default keeps the zero.
	alignas(FArgs) uint8 Storage[sizeof(FArgs)];
	FMemory::Memzero(Storage, sizeof(Storage));
	FArgs* Args = new (Storage) FArgs();

	TestTrue(TEXT("bAllowKeepPreselectedItems defaults to true, like the row member"), Args->_bAllowKeepPreselectedItems);
	TestTrue(TEXT("bAllowDragging defaults to true"), Args->_bAllowDragging);
	TestFalse(TEXT("bAllowDragDrop defaults to false"), Args->_bAllowDragDrop);

	Args->~FArgs();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
