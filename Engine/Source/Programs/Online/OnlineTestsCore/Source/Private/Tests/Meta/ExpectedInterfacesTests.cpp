// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Checks the lane's [OnlineServicesTests <Service>] ExpectedInterfaces list against the service: every listed interface
// must exist (a missing one fails here, and fails each test that needs it instead of being skipped). Interfaces the
// service has but the list leaves out are reported, not failed: their tests run anyway.

#include "OnlineCatchHelper.h"

#define EXPECTEDINTERFACES_TAG "[selftest][expectedinterfaces]"

ONLINE_TEST_CASE("The service has every interface in its ExpectedInterfaces list", EXPECTEDINTERFACES_TAG)
{
	TArray<FString> Expected;
	if (!OnlineAutoReg::GetExpectedInterfaces(GetService(), Expected))
	{
		SKIP("No ExpectedInterfaces list for this service");
	}

	UE::Online::IOnlineServicesPtr Services = GetServices();
	REQUIRE(Services);

	const TArray<FString> Known = OnlineAutoReg::GetKnownInterfaceNames();
	for (const FString& Name : Expected)
	{
		CAPTURE(Name);
		CHECK(Known.ContainsByPredicate([&Name](const FString& KnownName) { return KnownName.Equals(Name, ESearchCase::IgnoreCase); }));
		CHECK(OnlineAutoReg::HasInterface(Services, Name));
	}

	TArray<FString> NotListed;
	for (const FString& Name : Known)
	{
		const bool bListed = Expected.ContainsByPredicate([&Name](const FString& ExpectedName) { return ExpectedName.Equals(Name, ESearchCase::IgnoreCase); });
		if (!bListed && OnlineAutoReg::HasInterface(Services, Name))
		{
			NotListed.Add(Name);
		}
	}
	if (!NotListed.IsEmpty())
	{
		WARN(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s has interfaces its ExpectedInterfaces list leaves out: %s"), *GetService(), *FString::Join(NotListed, TEXT(", ")))));
	}

	Services.Reset();
	DestroyCurrentServiceModule();
}
