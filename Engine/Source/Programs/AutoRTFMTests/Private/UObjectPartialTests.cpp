// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "AutoRTFMPartialTestPartials.h"
#include "Catch2Includes.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"

TEST_CASE("UObject.PartialTransactions")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();
	UAutoRTFMPartialTestObject::StaticClass()->GetDefaultObject();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /* bPerformFullPurge */ true);

	FAutoRTFMPartialTestState Counts;
	FAutoRTFMTestPartial::State = &Counts;
	ON_SCOPE_EXIT { FAutoRTFMTestPartial::State = nullptr; };

	SECTION("Commit and collect")
	{
		UAutoRTFMPartialTestObject* Object = nullptr;
		AutoRTFM::Testing::Commit([&] { Object = NewObject<UAutoRTFMPartialTestObject>(); });
		REQUIRE(Object != nullptr);
		REQUIRE(Object->GetPartial<FAutoRTFMTestPartial>().Data.Len() == 256);
		REQUIRE(Object->GetPartial<FAutoRTFMTestPartial>().Data == FString::ChrN(256, TEXT('P')));
		REQUIRE(Counts.Completed == 1);
		{
			Object->AddToRoot();
			ON_SCOPE_EXIT { Object->RemoveFromRoot(); };
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			REQUIRE(Counts.Destructors == 0);
		}
		Object = nullptr;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		REQUIRE(Counts.BeginDestroys == 1);
		REQUIRE(Counts.Destructors == 1);
	}

	SECTION("Abort after NewObject returns")
	{
		AutoRTFM::Testing::Abort([&]
		{
			UAutoRTFMPartialTestObject* Object = NewObject<UAutoRTFMPartialTestObject>();
			REQUIRE(Object->GetPartial<FAutoRTFMTestPartial>().Data.Len() == 256);
			REQUIRE(Object->GetPartial<FAutoRTFMTestPartial>().Data == FString::ChrN(256, TEXT('P')));
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Counts.Completed == 1);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		REQUIRE(Counts.BeginDestroys == 0);
		REQUIRE(Counts.Destructors == 0);
	}

	SECTION("Abort inside partial constructor")
	{
		Counts.bAbortInConstructor = true;
		AutoRTFM::Testing::Abort([&] { NewObject<UAutoRTFMPartialTestObject>(); });
		REQUIRE(Counts.Completed == 0);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		REQUIRE(Counts.BeginDestroys == 0);
		REQUIRE(Counts.Destructors == 0);
	}

	SECTION("Retry inside partial constructor")
	{
		Counts.bRetryInConstructor = true;
		UAutoRTFMPartialTestObject* Object = nullptr;
		AutoRTFM::Testing::Commit([&] { Object = NewObject<UAutoRTFMPartialTestObject>(); });
		REQUIRE(Counts.bRetried);
		REQUIRE(Object != nullptr);
		REQUIRE(Object->GetPartial<FAutoRTFMTestPartial>().Data.Len() == 256);
		REQUIRE(Object->GetPartial<FAutoRTFMTestPartial>().Data == FString::ChrN(256, TEXT('P')));
		REQUIRE(Counts.Completed == 1);
		{
			Object->AddToRoot();
			ON_SCOPE_EXIT { Object->RemoveFromRoot(); };
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			REQUIRE(Counts.Destructors == 0);
		}
		Object = nullptr;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		REQUIRE(Counts.BeginDestroys == 1);
		REQUIRE(Counts.Destructors == 1);
	}
}
