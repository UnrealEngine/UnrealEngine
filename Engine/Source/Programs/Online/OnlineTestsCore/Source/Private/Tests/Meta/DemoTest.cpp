// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnlineCatchHelper.h"
#include "Misc/ScopeExit.h"


#define DEMOTEST_TAG "[Demo]"  
#define DEMOTEST_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, DEMOTEST_TAG __VA_ARGS__)


DEMOTEST_TEST_CASE("Adding and subtracting numbers completes successfully")
{
	int32 a = 5;
	int32 b = 7;
	int32 c = 12;

	CHECK(a + b == 12);
}


DEMOTEST_TEST_CASE("Verify OSS selector working")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null only: checks the selected services instance is the Null provider");
	}

	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };

	// Declared after ON_SCOPE_EXIT, so it is released before the services instance is destroyed.
	UE::Online::IOnlineServicesPtr Services = GetServices();
	REQUIRE(Services.IsValid());
	CHECK(Services->GetServicesProvider() == UE::Online::EOnlineServices::Null);

	CHECK(GetService() == TEXT("Null"));
}
