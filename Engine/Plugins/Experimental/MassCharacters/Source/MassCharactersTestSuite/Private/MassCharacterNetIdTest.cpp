// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharactersTestFixtures.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "MassNetClientSubsystem.h"
#include "MassNetProxy.h"
#include "MassNetServerSubsystem.h"
#include "MassNetworkFragments.h"

UE_DISABLE_OPTIMIZATION_SHIP

/** NetID hand-off between entities and proxies, which pawn and entity correlation keys on. */
namespace UE::MassCharacters::Tests::NetId
{

// Far above anything the process-wide NetID counter issues during a test run.
constexpr uint32 ServerEntityNetID = 0xFFFFFF11;
constexpr uint32 StaleNetID = 0xFFFFFF12;
constexpr int32 ExpectedOnce = 1;

struct FNetIdTestBase : FCharacterTestBase
{
protected:
	FMassEntityHandle CreateEntityWithNetID(const FMassNetworkID NetID)
	{
		FMassNetworkIDFragment NetIDFragment;
		NetIDFragment.NetID = NetID;
		const FInstancedStruct InitialFragments[] =
		{
			FInstancedStruct::Make(NetIDFragment)
		};
		return CreateEntity({}, InitialFragments);
	}

	/** Invalid when the entity has no NetID fragment. */
	FMassNetworkID GetNetID(const FMassEntityHandle Entity) const
	{
		const FMassNetworkIDFragment* const NetIDFragment = GetFragment<FMassNetworkIDFragment>(Entity);
		return NetIDFragment ? NetIDFragment->NetID : FMassNetworkID();
	}
};

struct FNetIdServerTestBase : FNetIdTestBase
{
	FNetIdServerTestBase()
	{
		WorldNetMode = NM_DedicatedServer;
	}
};


struct FNetIdClientProxyAttachedCopiesNetIDTest : FNetIdTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = CreateEntityWithNetID(FMassNetworkID());
		UMassNetGenericProxy* const Proxy = MakeClientProxy(Entity);
		AITEST_NOT_NULL("Setup: the proxy is expected to be created", Proxy);
		Proxy->EntityNetID = FMassNetworkID(ServerEntityNetID);

		ClientSubsystem->OnClientProxyAttached.Broadcast(Proxy);
		AITEST_TRUE("The proxy's NetID is expected to land in the client entity", GetNetID(Entity) == FMassNetworkID(ServerEntityNetID));

		UMassNetGenericProxy* const ProxyWithoutNetID = MakeClientProxy(Entity);
		AITEST_NOT_NULL("Setup: the second proxy is expected to be created", ProxyWithoutNetID);
		ClientSubsystem->OnClientProxyAttached.Broadcast(ProxyWithoutNetID);
		AITEST_TRUE("A proxy without a NetID is expected to leave the entity's NetID alone"
			, GetNetID(Entity) == FMassNetworkID(ServerEntityNetID));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FNetIdClientProxyAttachedCopiesNetIDTest
	, "System.Mass.Characters.NetId.ClientProxyAttachedCopiesNetID", WorldTestFlags);


struct FNetIdServerAllocationCopiesNetIDTest : FNetIdServerTestBase
{
	virtual bool InstantTest() override
	{
		// The server assigns the NetID when the fragment is added, so the test reads it back.
		const FMassEntityHandle Entity = CreateEntityWithNetID(FMassNetworkID());
		const FMassNetworkID AssignedNetID = GetNetID(Entity);
		AITEST_TRUE("Setup: the server is expected to assign a NetID", AssignedNetID.IsValid() && AssignedNetID != FMassNetworkID(StaleNetID));
		UMassNetGenericProxy* const Proxy = MakeServerProxy();
		AITEST_NOT_NULL("Setup: the proxy is expected to be created", Proxy);
		Proxy->EntityNetID = FMassNetworkID(StaleNetID);

		ServerSubsystem->OnServerProxyAllocated.Broadcast(Entity, Proxy);

		AITEST_TRUE("The entity's NetID is expected to land in its proxy", Proxy->EntityNetID == AssignedNetID);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FNetIdServerAllocationCopiesNetIDTest
	, "System.Mass.Characters.NetId.ServerAllocationCopiesNetID", WorldTestFlags);


struct FNetIdServerAllocationWithoutNetIDWarnsTest : FNetIdServerTestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("proxy allocated before its FMassNetworkIDFragment NetID was assigned")
			, EAutomationExpectedErrorFlags::Contains, ExpectedOnce);

		const FMassEntityHandle EntityWithoutNetID = CreateEntity();
		UMassNetGenericProxy* const Proxy = MakeServerProxy();
		AITEST_NOT_NULL("Setup: the proxy is expected to be created", Proxy);
		Proxy->EntityNetID = FMassNetworkID(StaleNetID);

		ServerSubsystem->OnServerProxyAllocated.Broadcast(EntityWithoutNetID, Proxy);

		AITEST_TRUE("A proxy whose entity has no NetID is expected to keep the NetID it had"
			, Proxy->EntityNetID == FMassNetworkID(StaleNetID));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FNetIdServerAllocationWithoutNetIDWarnsTest
	, "System.Mass.Characters.NetId.ServerAllocationWithoutNetIDWarns", WorldTestFlags);

} // namespace UE::MassCharacters::Tests::NetId

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
