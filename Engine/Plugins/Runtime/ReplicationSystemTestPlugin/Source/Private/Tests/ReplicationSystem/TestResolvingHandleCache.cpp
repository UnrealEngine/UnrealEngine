// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"

#include "Iris/ReplicationSystem/ReplicationConnections.h"
#include "Iris/ReplicationSystem/ReplicationReader.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"

#include "HAL/IConsoleManager.h"

namespace UE::Net::Private
{

// The reader's unresolved handle caches use FReplicationReader::GetProcessTimeMS(). These tests replace the clock behind it with a
// fake FPlatformTime::Seconds() that starts at each platform's base, and check that the hot cache still cools.
class FTestResolvingHandleCacheFixture : public FReplicationSystemServerClientTestFixture
{
	typedef FReplicationSystemServerClientTestFixture Super;

protected:
	// FPlatformTime::Seconds() at startup: Apple and Windows add 2^24 s to their counters, Android returns uptime (here 57 days).
	static constexpr double AppleSecondsBase = 16777216.0 + 3600.0;
	static constexpr double WindowsSecondsBase = 16777216.0 + 86400.0;
	static constexpr double AndroidSecondsBase = 5000000.0;
	static constexpr double LinuxSecondsBase = 1000.0;

	// 2^32 ms, where GetProcessTimeMS() wraps.
	static constexpr double WrapSeconds = 4294967.296;

	inline static double FakeSeconds = 0.0;

	static double GetFakeSeconds()
	{
		return FakeSeconds;
	}

	virtual void SetUp() override
	{
		Super::SetUp();

		Client = CreateClient();
		Reader = Client->GetReplicationSystem()->GetReplicationSystemInternal()->GetConnections().GetConnection(Client->LocalConnectionId)->ReplicationReader;
	}

	void StartClockAt(double Seconds)
	{
		FakeSeconds = Seconds;
		Reader->SetSecondsSourceForTesting(&GetFakeSeconds);
	}

	// Dirty the referencing object so the client reads a packet, which runs ResolveAndDispatchUnresolvedReferences().
	void AdvanceClockAndSend(double Seconds)
	{
		FakeSeconds += Seconds;
		++ServerObject->IntA;
		Server->UpdateAndSend({Client});
	}

	void TestHotCacheCools(double SecondsBase, double SecondsAfterStart)
	{
		TGuardConsoleVariable<bool> UseCache(TEXT("net.Iris.UseResolvingHandleCache"), true);
		TGuardConsoleVariable<int32> HotLifetime(TEXT("net.Iris.HotResolvingLifetimeMS"), 1000);
		TGuardConsoleVariable<int32> ColdRetry(TEXT("net.Iris.ColdResolvingRetryTimeMS"), 200);

		StartClockAt(SecondsBase);
		FakeSeconds += SecondsAfterStart;

		// Reference an object that is not replicated to the client, so the handle stays unresolved.
		UTestReplicatedIrisObject* ServerReferencedObject = Server->CreateObject(0, 0);
		Server->ReplicationSystem->AddToGroup(Server->ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerReferencedObject->NetRefHandle);

		ServerObject = Server->CreateObject<UTestReplicatedIrisObjectWithObjectReference>();
		ServerObject->RawObjectPtrRef = ServerReferencedObject;
		Server->UpdateAndSend({Client});

		UE_NET_ASSERT_EQ(Reader->GetNumTrackedUnresolvedHandleToDependents(), 1U);
		UE_NET_ASSERT_EQ(Reader->GetNumHotUnresolvedHandles(), 1U);
		UE_NET_ASSERT_EQ(Reader->GetNumColdUnresolvedHandles(), 0U);

		// Still within the hot lifetime.
		AdvanceClockAndSend(0.5);
		UE_NET_ASSERT_EQ(Reader->GetNumHotUnresolvedHandles(), 1U);
		UE_NET_ASSERT_EQ(Reader->GetNumColdUnresolvedHandles(), 0U);

		// Past the hot lifetime: the handle moves to the cold cache.
		AdvanceClockAndSend(0.7);
		UE_NET_ASSERT_EQ(Reader->GetNumHotUnresolvedHandles(), 0U);
		UE_NET_ASSERT_EQ(Reader->GetNumColdUnresolvedHandles(), 1U);

		// Once the object replicates, the cold retry resolves the reference and it leaves both caches. The referencing object is
		// not dirtied here, so its state dispatch cannot resolve the reference instead.
		Server->ReplicationSystem->RemoveFromGroup(Server->ReplicationSystem->GetNotReplicatedNetObjectGroup(), ServerReferencedObject->NetRefHandle);
		FakeSeconds += 0.3;
		Server->UpdateAndSend({Client});

		const UTestReplicatedIrisObjectWithObjectReference* ClientObject = Client->GetObjectAs<UTestReplicatedIrisObjectWithObjectReference>(ServerObject->NetRefHandle);
		UE_NET_ASSERT_NE(ClientObject, nullptr);
		UE_NET_ASSERT_NE(ClientObject->RawObjectPtrRef.Get(), nullptr);
		UE_NET_ASSERT_EQ(ClientObject->RawObjectPtrRef.Get(), Client->GetReplicationBridge()->GetReplicatedObject(ServerReferencedObject->NetRefHandle));
		UE_NET_ASSERT_EQ(Reader->GetNumTrackedUnresolvedHandleToDependents(), 0U);
		UE_NET_ASSERT_EQ(Reader->GetNumHotUnresolvedHandles(), 0U);
		UE_NET_ASSERT_EQ(Reader->GetNumColdUnresolvedHandles(), 0U);
	}

	FReplicationSystemTestClient* Client = nullptr;
	FReplicationReader* Reader = nullptr;
	UTestReplicatedIrisObjectWithObjectReference* ServerObject = nullptr;
};

UE_NET_TEST_FIXTURE(FTestResolvingHandleCacheFixture, ProcessTimeIsIndependentOfPlatformSecondsBase)
{
	for (const double SecondsBase : {LinuxSecondsBase, AndroidSecondsBase, AppleSecondsBase, WindowsSecondsBase})
	{
		StartClockAt(SecondsBase);
		UE_NET_ASSERT_EQ(Reader->GetProcessTimeMS(), 0U);

		FakeSeconds = SecondsBase + 1.5;
		UE_NET_ASSERT_EQ(Reader->GetProcessTimeMS(), 1500U);

		// Wraps past 2^32 ms instead of saturating. The extra half millisecond keeps truncation off the boundary.
		FakeSeconds = SecondsBase + WrapSeconds + 1.5005;
		UE_NET_ASSERT_EQ(Reader->GetProcessTimeMS(), 1500U);
	}
}

UE_NET_TEST_FIXTURE(FTestResolvingHandleCacheFixture, HotCacheCoolsWithAppleSecondsBase)
{
	TestHotCacheCools(AppleSecondsBase, 0.0);
}

UE_NET_TEST_FIXTURE(FTestResolvingHandleCacheFixture, HotCacheCoolsWithWindowsSecondsBase)
{
	TestHotCacheCools(WindowsSecondsBase, 0.0);
}

UE_NET_TEST_FIXTURE(FTestResolvingHandleCacheFixture, HotCacheCoolsWithAndroidSecondsBase)
{
	TestHotCacheCools(AndroidSecondsBase, 0.0);
}

UE_NET_TEST_FIXTURE(FTestResolvingHandleCacheFixture, HotCacheCoolsAcrossProcessTimeWrap)
{
	// The handle enters the hot cache 0.3 s before GetProcessTimeMS() wraps and must still cool 1.2 s later.
	TestHotCacheCools(AndroidSecondsBase, WrapSeconds - 0.3);
}

}
