// Copyright Epic Games, Inc. All Rights Reserved.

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
	TestEqual(TEXT("A new lock has never been used"), Lock->GetLastUseTime(), 0.0);
	Lock->MarkUsed();
	TestTrue(TEXT("MarkUsed records when the asset was last used"), Lock->GetLastUseTime() > 0.0);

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
		Moved.Release();
		TestTrue(TEXT("Releasing twice is safe"), Lock->GetHolderName().IsEmpty());
	}

	{
		const FCharacterEditOperation Scoped = FCharacterEditOperation::TryBegin(Lock, TEXT("scoped"));
		TestTrue(TEXT("The lock can be taken again once released"), Scoped.IsAcquired());
	}
	TestFalse(TEXT("Destroying an operation frees the lock"), Lock->IsHeld());

	{
		const TSharedRef<FCharacterEditAssetLock> Fresh = MakeShared<FCharacterEditAssetLock>(Asset.Get());
		FCharacterEditOperation Operation = FCharacterEditOperation::TryBegin(Fresh, TEXT("timed"));
		TestEqual(TEXT("Taking the lock alone records no use"), Fresh->GetLastUseTime(), 0.0);
		Operation.Release();
		TestTrue(TEXT("Finishing an operation records a use"), Fresh->GetLastUseTime() > 0.0);
	}

	Asset->MarkAsGarbage();
	TestNull(TEXT("The lock forgets an asset that has gone"), Lock->GetAsset());
	return true;
}

#endif
