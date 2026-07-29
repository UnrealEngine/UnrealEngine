// Copyright Epic Games, Inc. All Rights Reserved.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "ReplicationSystemServerClientTestFixture.h"
#include "ReplicatedTestObjectFactory.h"

#include "HAL/IConsoleManager.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/NetObjectFactoryRegistry.h"

//#include "UObject/CoreNetTypes.h"

namespace UE::Net::Private
{

class FNetObjectFactoryTestFixture : public FNetworkAutomationTestSuiteFixture
{
public:

	virtual void SetUp() override
	{
		Super::SetUp();
	}
	virtual void TearDown() override
	{
		Super::TearDown();
	}

private:
	typedef FNetworkAutomationTestSuiteFixture Super;
};

UE_NET_TEST_FIXTURE(FNetObjectFactoryTestFixture, NetFactoryRegistration)
{
	const FName FactoryA = TEXT("NetFactoryA");
	const FName FactoryB = TEXT("NetFactoryB");
	const FName FactoryC = TEXT("NetFactoryC");

	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), FactoryA);
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), FactoryB);
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), FactoryC);

	const FNetObjectFactoryId Id_A = FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryA);
	const FNetObjectFactoryId Id_B = FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryB);
	const FNetObjectFactoryId Id_C = FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryC);

	// Valid the initial factories
	{
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_A));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_B));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_C));
	}

	// Unregister a factory
	{
		FNetObjectFactoryRegistry::UnregisterFactory(FactoryB);

		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryB) == InvalidNetObjectFactoryId);

		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_A));
		UE_NET_ASSERT_FALSE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_B));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_C));

		UE_NET_ASSERT_TRUE(Id_A == FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryA));
		UE_NET_ASSERT_TRUE(Id_C == FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryC));
	}

	// Register yet another factory
	const FName FactoryD = TEXT("NetFactoryD");
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), FactoryD);
	const FNetObjectFactoryId Id_D = FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryD);

	// Validate the new factory
	{
		UE_NET_ASSERT_TRUE(Id_D != InvalidNetObjectFactoryId);
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_D));
	}

	// Validate the old factories
	{
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_A));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_C));

		UE_NET_ASSERT_TRUE(Id_A == FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryA));
		UE_NET_ASSERT_TRUE(Id_C == FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryC));
	}

	// These aren't API validatations but simply show that you need to clear your cached ID when unregistering a factory.
	{
		UE_NET_ASSERT_TRUE(Id_B == Id_D);
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(Id_B));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::GetFactoryIdFromName(FactoryB) == InvalidNetObjectFactoryId);
	}

	// Create a replication system to test the factory spawning path
	TUniquePtr<FReplicationSystemTestServer> Server(new FReplicationSystemTestServer(GetName()));

	// Destroy the server
	Server.Reset();

	// Unregister all the factories registered in this unit test
	FNetObjectFactoryRegistry::UnregisterFactory(FactoryA);
	//B is already unregistered FNetObjectFactoryRegistry::UnregisterFactory(FactoryB);
	FNetObjectFactoryRegistry::UnregisterFactory(FactoryC);
	FNetObjectFactoryRegistry::UnregisterFactory(FactoryD);
}

UE_NET_TEST_FIXTURE(FNetObjectFactoryTestFixture, NetFactoryIdsAreDeterministicWhenLocked)
{
	// Register NameSorted factories in reverse lexical order, and a Pinned factory last, to prove
	// the locked table does not depend on registration order.
	const FName SortedLateName = TEXT("NetFactoryTest_Zulu");
	const FName SortedEarlyName = TEXT("NetFactoryTest_Alpha");
	const FName PinnedName = TEXT("NetFactoryTest_Pinned");

	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), SortedLateName);
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), SortedEarlyName);
	FNetObjectFactoryRegistry::RegisterFactory(UReplicatedTestObjectFactory::StaticClass(), PinnedName, ENetObjectFactoryOrder::Pinned);

	// Locking canonicalizes the table: holes compacted, pinned entries first in registration
	// order, everything else in lexical name order, ids matching indices.
	FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(false);

	// Validate the canonical invariants over the whole table
	{
		const TConstArrayView<FNetObjectFactoryRegistry::FFactoryData> Factories = FNetObjectFactoryRegistry::GetRegisteredFactories();

		bool bSeenNameSorted = false;
		FName PreviousSortedName;
		for (int32 Index = 0; Index < Factories.Num(); ++Index)
		{
			const FNetObjectFactoryRegistry::FFactoryData& Data = Factories[Index];

			UE_NET_ASSERT_FALSE(Data.Name.IsNone());
			UE_NET_ASSERT_TRUE(Data.Id == static_cast<FNetObjectFactoryId>(Index));

			if (Data.Order == ENetObjectFactoryOrder::Pinned)
			{
				// Pinned entries form the table prefix
				UE_NET_ASSERT_FALSE(bSeenNameSorted);
			}
			else
			{
				if (bSeenNameSorted)
				{
					UE_NET_ASSERT_TRUE(PreviousSortedName.Compare(Data.Name) < 0);
				}
				bSeenNameSorted = true;
				PreviousSortedName = Data.Name;
			}
		}
	}

	// Validate the relative order of this test's factories
	{
		const FNetObjectFactoryId PinnedId = FNetObjectFactoryRegistry::GetFactoryIdFromName(PinnedName);
		const FNetObjectFactoryId SortedEarlyId = FNetObjectFactoryRegistry::GetFactoryIdFromName(SortedEarlyName);
		const FNetObjectFactoryId SortedLateId = FNetObjectFactoryRegistry::GetFactoryIdFromName(SortedLateName);

		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(PinnedId));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(SortedEarlyId));
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::IsValidFactoryId(SortedLateId));

		UE_NET_ASSERT_TRUE(PinnedId < SortedEarlyId);
		UE_NET_ASSERT_TRUE(SortedEarlyId < SortedLateId);

		// A name that is not registered must also miss through the locked-table lookup path
		UE_NET_ASSERT_TRUE(FNetObjectFactoryRegistry::GetFactoryIdFromName(TEXT("NetFactoryTest_DoesNotExist")) == InvalidNetObjectFactoryId);
	}

	// Reopen registration and clean up the factories registered by this unit test
	FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(true);
	FNetObjectFactoryRegistry::UnregisterFactory(SortedLateName);
	FNetObjectFactoryRegistry::UnregisterFactory(SortedEarlyName);
	FNetObjectFactoryRegistry::UnregisterFactory(PinnedName);

	// The lock above reassigned every id, and unregistering leaves holes ahead of the surviving
	// factories. Round-trip the lock so the table is canonicalized again and later fixtures build
	// bridges against the same table they started the suite with.
	FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(false);
	FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(true);
}

} // end namespace UE::Net::Private