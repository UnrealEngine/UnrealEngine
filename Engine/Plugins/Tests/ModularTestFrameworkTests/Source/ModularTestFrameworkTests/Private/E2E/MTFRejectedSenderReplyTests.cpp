// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFRejectedSenderReplyTests.h"

#include "E2E/MTFStateChannels.h"
#include "ModularTest.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFRejectedSenderReplyTests)

void UMTFWire_E2E_RejectedSenderReplyIgnored::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
#if !UE_BUILD_SHIPPING
	const int32 IgnoredBefore = UE::MTF::GetIgnoredReplyStateCountForTest();
	bool bChannelPushNoted = true;
	TEST_REQUIRE_TRUE(TEXT("a wire session is active"), UE::MTF::InjectRejectedSenderOpReplyForTest(bChannelPushNoted));
	TEST_ASSERT_TRUE(TEXT("the reply state of the rejected sender was ignored"), UE::MTF::GetIgnoredReplyStateCountForTest() > IgnoredBefore);
	TEST_ASSERT_FALSE(TEXT("the reply of the rejected sender did not mark a worker channel push"), bChannelPushNoted);
#endif
}
