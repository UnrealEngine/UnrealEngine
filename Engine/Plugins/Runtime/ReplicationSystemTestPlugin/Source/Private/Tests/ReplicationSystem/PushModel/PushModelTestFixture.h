// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"
#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Iris/IrisConfigInternal.h"
#include "Iris/ReplicationState/PropertyReplicationState.h"
#include "Iris/ReplicationSystem/Polling/ObjectPoller.h"
#include "Iris/ReplicationSystem/ReplicationProtocol.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

class IConsoleVariable;

namespace UE::Net::Private
{

class FNetRefHandleManager;

/**
 * Server/client fixture for push model tests. Starts with one client, AddClient creates more.
 * Derived fixtures override ConfigureBeforeServerCreation to modify server params or console variables.
 */
class FTestPushModelFixture : public FReplicationSystemServerClientTestFixture
{
public:
	FReplicationSystemTestServer* GetServer() const { return Server; }
	FReplicationSystemTestClient* GetClient() const { return Client; }
	FReplicationSystemTestClient* AddClient() { return CreateClient(); }

	/** NetUpdate and send one packet to each client. Returns true if any packet was sent. */
	bool UpdateAndSend(bool bDeliver = true);

	/** Returns true if all pending data was sent within MaxIterations updates. */
	[[nodiscard]] bool UpdateAndSendUntilIdle(uint32 MaxIterations = 256);

	/** NetUpdate, invoke Probe while the poll and quantize state of the frame is still valid, then send to each client. */
	void UpdateAndSendWithProbe(TFunctionRef<void()> Probe);

	/** Returns the client instance of a replicated server object, or nullptr. */
	UObject* GetClientInstance(const UObject* ServerObject, FReplicationSystemTestClient* InClient = nullptr) const;

	template<typename T>
	T* GetClientObject(const UObject* ServerObject, FReplicationSystemTestClient* InClient = nullptr) const
	{
		return Cast<T>(GetClientInstance(ServerObject, InClient));
	}

	FNetRefHandleManager& GetNetRefHandleManager() const;
	FNetRefHandle GetHandle(const UObject* ServerObject) const;
	FInternalNetRefIndex GetInternalIndex(const UObject* ServerObject) const;
	EReplicationInstanceProtocolTraits GetInstanceTraits(const UObject* ServerObject) const;
	bool IsPolledOnlyWhenDirty(const UObject* ServerObject) const;

	/** Only valid between NetUpdate and PostSendUpdate. */
	bool IsDirtyObjectToQuantize(const UObject* ServerObject) const;

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
	int32 GetPushModelValidationReportedMemberCount() const;
#endif

	/**
	 * Reads the polled value of a member from the fragment owned by FragmentOwner, which is either ServerObject or one of its components.
	 * Only property replication fragments are searched.
	 */
	template<typename T>
	bool GetPolledValue(const UObject* ServerObject, const UObject* FragmentOwner, const TCHAR* MemberName, T& OutValue) const
	{
		const FPropertyReplicationState* State = nullptr;
		uint32 MemberIndex = 0;
		if (!FindPolledMember(ServerObject, FragmentOwner, MemberName, State, MemberIndex))
		{
			return false;
		}

		State->GetPropertyValue(MemberIndex, &OutValue);
		return true;
	}

	/** Polls the objects with a new poller and returns its stats. Only valid between NetUpdate and PostSendUpdate. */
	FObjectPoller::FPreUpdateAndPollStats PollObjects(const FNetBitArrayView& ObjectsConsideredForPolling);

	/** Polls a single object the way the replication bridge does when flushing state data, which can happen during PreUpdate. */
	void ForcePollObject(const UObject* ServerObject);

	/** Sets a console variable for the remainder of the test. */
	void SetConsoleVariable(const TCHAR* Name, const TCHAR* Value);

	static void CollectGarbageNow();

	static void MarkComponentRawObjectRefDirty(UTestReplicatedIrisPushModelComponentWithObjectReference* Component);
	static void MarkComponentWeakObjectRefDirty(UTestReplicatedIrisPushModelComponentWithObjectReference* Component);

protected:
	virtual void ConfigureBeforeServerCreation() {}

	virtual void SetUp() override;
	virtual void TearDown() override;

private:
	bool FindPolledMember(const UObject* ServerObject, const UObject* FragmentOwner, const TCHAR* MemberName, const FPropertyReplicationState*& OutState, uint32& OutMemberIndex) const;

	struct FConsoleVariableRestoreInfo
	{
		IConsoleVariable* ConsoleVariable = nullptr;
		FString PreviousValue;
	};

	TArray<FConsoleVariableRestoreInfo> ConsoleVariablesToRestore;
	FReplicationSystemTestClient* Client = nullptr;
};

class FTestPushModelParallelFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

class FTestPushModelNoPerPropertyDirtyTrackingFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

class FTestPushModelNoPreFilterFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

class FTestPushModelParallelNoPreFilterFixture : public FTestPushModelParallelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

/** Propagates polling of root objects to all of their subobjects, including clean push based ones. */
class FTestPushModelFullSubObjectPropagationFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

/** Forces the slot dirty tracker and its multi-owner push model, so that these tests keep covering them if the defaults change. */
class FTestPushModelSlotDirtyTrackerFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

class FTestPushModelSlotDirtyTrackerParallelFixture : public FTestPushModelSlotDirtyTrackerFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

/** Collects push model dirtiness through the FGlobalDirtyNetObjectTracker map instead of the default slot dirty tracker. */
class FTestPushModelGlobalDirtyTrackerFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

/** Uses the slot dirty tracker, but objects whose push based state has several owners poll all their state. */
class FTestPushModelNoMultiOwnerPushModelFixture : public FTestPushModelFixture
{
protected:
	virtual void ConfigureBeforeServerCreation() override;
};

/** Enables garbage elimination for the lifetime of the scope so that references to destroyed objects are nulled by GC. */
class FGarbageEliminationScope
{
public:
	FGarbageEliminationScope();
	~FGarbageEliminationScope();

private:
	bool bWasGarbageEliminationEnabled;
};

}

#if UE_NET_WITH_LOW_LEVEL_TESTS
/**
 * Defines a test case using TestFixture which invokes BodyFunction(FTestPushModelFixture&). Allows the same test to run with different fixtures.
 * Requires low level tests since the assertions are used outside of fixture member functions.
 */
#define UE_NET_TEST_PUSHMODEL(TestFixture, TestCase, BodyFunction) UE_NET_TEST_FIXTURE(TestFixture, TestCase) { BodyFunction(*this); }
#endif
