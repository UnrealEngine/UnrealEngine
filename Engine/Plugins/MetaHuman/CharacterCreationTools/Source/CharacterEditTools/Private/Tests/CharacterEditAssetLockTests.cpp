// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

// Core
#include "Misc/AutomationTest.h"
#include "Templates/UnrealTemplate.h"

// CoreUObject
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// CharacterEditTools
#include "Tools/CharacterEditAssetLock.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditAssetLockTest, "CharacterCreationTools.CharacterEditTools.AssetLock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditAssetLockTest::RunTest(const FString& Parameters)
{
	// Any object stands in for the asset; the lock only holds it weakly.
	TStrongObjectPtr<UPackage> Asset(NewObject<UPackage>(nullptr, MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/CharacterEditAssetLockTest")), RF_Transient));
	const TSharedRef<FCharacterEditAssetLock> Lock = MakeShared<FCharacterEditAssetLock>(Asset.Get());

	TestTrue(TEXT("The lock reports its asset"), Lock->GetAsset() == Asset.Get());
	TestFalse(TEXT("A new lock is free"), Lock->IsHeld());

	{
		FCharacterEditOperation First = FCharacterEditOperation::TryBegin(Lock, TEXT("first"));
		TestTrue(TEXT("A free lock can be taken"), First.IsAcquired());
		TestEqual(TEXT("The lock names its holder"), Lock->GetHolderName(), FString(TEXT("first")));

		const FCharacterEditOperation Second = FCharacterEditOperation::TryBegin(Lock, TEXT("second"));
		TestFalse(TEXT("A held lock refuses another operation"), Second.IsAcquired());
		TestEqual(TEXT("A refused operation leaves the holder unchanged"), Lock->GetHolderName(), FString(TEXT("first")));

		FCharacterEditOperation Moved = MoveTemp(First);
		TestTrue(TEXT("Moving an operation keeps the lock held"), Lock->IsHeld() && Moved.IsAcquired());

		Moved.Release();
		TestFalse(TEXT("Release frees the lock"), Lock->IsHeld());
		const FCharacterEditOperation Third = FCharacterEditOperation::TryBegin(Lock, TEXT("third"));
		Moved.Release();
		TestTrue(TEXT("Releasing an operation again leaves the lock to the operation that took it since"),
			Third.IsAcquired() && Lock->IsHeld() && Lock->GetHolderName() == TEXT("third"));
	}

	{
		const FCharacterEditOperation Scoped = FCharacterEditOperation::TryBegin(Lock, TEXT("scoped"));
		TestTrue(TEXT("The lock can be taken again once released"), Scoped.IsAcquired());
	}
	TestFalse(TEXT("Destroying an operation frees the lock"), Lock->IsHeld());

	Asset->MarkAsGarbage();
	TestNull(TEXT("The lock forgets an asset that has gone"), Lock->GetAsset());
	return true;
}

#endif
