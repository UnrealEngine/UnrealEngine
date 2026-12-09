// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/TextKey.h"
#include "LocalizableMessage.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalizableMessageTextIdRoundTripTest, "System.Plugins.LocalizableMessage.TextIdRoundTrip",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLocalizableMessageTextIdRoundTripTest::RunTest(const FString& Parameters)
{
	struct FCase
	{
		const TCHAR* Namespace;
		const TCHAR* Key;
	};

	// The format cannot express two ids, so neither is here: a namespace that ends in "\", and an id with no namespace
	// whose key starts with "~" and holds a comma.
	const FCase Cases[] = {
		{ TEXT(""), TEXT("Key") },
		{ TEXT(""), TEXT("Key,WithComma") },
		{ TEXT(""), TEXT("~Key") },
		{ TEXT("N"), TEXT("K") },
		{ TEXT("Namespace"), TEXT("Key") },
		{ TEXT("Name,space"), TEXT("Key") },
		{ TEXT("Namespace"), TEXT("Ke,y") },
		{ TEXT("Na,me,space"), TEXT("K,e,y") },
		{ TEXT("Name\\,space"), TEXT("Key\\,") },
		{ TEXT("~Namespace"), TEXT("~Key") },
		{ TEXT("Name\\space"), TEXT("Key\\") },
	};

	for (const FCase& Case : Cases)
	{
		const FString Id = FString::Printf(TEXT("Namespace [%s] key [%s]"), Case.Namespace, Case.Key);

		FString MessageKey;
		if (!TestTrue(Id + TEXT(" makes a message key"),
			UE::LocalizableMessageTextInterop::TextIdToMessageKey(FTextId(Case.Namespace, Case.Key), MessageKey)))
		{
			continue;
		}

		FTextId ReadBack;
		if (!TestTrue(Id + TEXT(" reads back from ") + MessageKey,
			UE::LocalizableMessageTextInterop::MessageKeyToTextId(MessageKey, ReadBack)))
		{
			continue;
		}

		TestEqualSensitive(Id + TEXT(" keeps its namespace"), *ReadBack.GetNamespace().ToString(), Case.Namespace);
		TestEqualSensitive(Id + TEXT(" keeps its key"), *ReadBack.GetKey().ToString(), Case.Key);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
