// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReplicationSystemServerClientTestFixture.h"
#include "Iris/IrisConfig.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/Metrics/NetMetrics.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "HAL/IConsoleManager.h"

// These tests drive the client-side replication "connection blockage" analytics FNetConnectionBlockageAnalytics
// Relies on FAsyncLoadingSimulator which only exists under UE_NET_ASYNCLOADING_DEBUG, so the whole suite is compiled
// out otherwise (e.g. in Test / shipping).

namespace UE::Net::Private
{

#if UE_NET_ASYNCLOADING_DEBUG

static const TCHAR* CVarNameForceAsyncLoadEnable = TEXT("net.Iris.AsyncLoading.ForceEnable");
static const TCHAR* CVarNameForceObjectsToStall = TEXT("net.Iris.AsyncLoading.ForceObjectsToStall");

// Sets a bool CVar for the duration of a scope and restores the previous value on exit.
struct FScopedBoolCVar
{
	FScopedBoolCVar(const TCHAR* Name, bool bNewValue)
	{
		Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		if (ensureMsgf(Variable != nullptr, TEXT("Expected console variable %s to exist"), Name))
		{
			bPreviousValue = Variable->GetBool();
			Variable->Set(bNewValue, ECVF_SetByCode);
		}
	}

	~FScopedBoolCVar()
	{
		if (Variable)
		{
			Variable->Set(bPreviousValue, ECVF_SetByCode);
		}
	}

	IConsoleVariable* Variable = nullptr;
	bool bPreviousValue = false;
};

// An owner blocked on an unresolved must-be-mapped reference is recorded as a blocked object, then recorded as
// resolved once the stall is lifted and the reference can be mapped.
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestMustBeMappedBlockageIsRecorded)
{
	FScopedBoolCVar ForceAsyncLoadEnable(CVarNameForceAsyncLoadEnable, true);
	FScopedBoolCVar ForceObjectsToStall(CVarNameForceObjectsToStall, true);

	FReplicationSystemTestClient* Client = CreateClient();
	Client->GetReplicationSystem()->SetCollectConnectionBlockageMetrics(true);

	UTestReplicatedIrisObjectWithObjectReference* Owner = Server->CreateObject<UTestReplicatedIrisObjectWithObjectReference>();

	// Treat the owner as if its references are stuck async loading.
	FAsyncLoadingSimulator::AddStalledObject(Client->GetReplicationBridge(), Owner->NetRefHandle);

	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true /*bDeliver*/);
	Server->PostSendUpdate();

	UObject* BlockedClientOwner = Client->GetReplicationBridge()->GetReplicatedObject(Owner->NetRefHandle);
	UE_NET_ASSERT_EQ(BlockedClientOwner, nullptr);

	FNetConnectionBlockageAnalytics Analytics;
	Client->GetReplicationSystem()->ConsumeNetConnectionBlockageAnalytics(Analytics, true);

	// Check that the Blockage has been recorded by Analytics correctly and it is Unresolved
	UE_NET_ASSERT_TRUE(Analytics.HasData());
	UE_NET_ASSERT_EQ(Analytics.BlockedObjectCount, 1);
	UE_NET_ASSERT_EQ(Analytics.UnresolvedCount, 1);
	UE_NET_ASSERT_EQ(Analytics.TopBlockages.Num(), 1);
	UE_NET_ASSERT_TRUE(Analytics.TopBlockages[0].bWasBlockedByMustBeMapped);
	UE_NET_ASSERT_FALSE(Analytics.TopBlockages[0].bWasBlockedByCreationParents);
	UE_NET_ASSERT_FALSE(Analytics.TopBlockages[0].bResolved);

	FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->GetReplicationBridge());

	// Tick again so that we can resolve the reference and complete the Owner's instantiation
	Client->NetUpdate();
	Client->PostSendUpdate();
	UObject* OwnerAfterResolve = Client->GetReplicationBridge()->GetReplicatedObject(Owner->NetRefHandle);
	UE_NET_ASSERT_NE(OwnerAfterResolve, nullptr);

	// The now-resolved blockage is recorded as resolved in analytics
	FNetConnectionBlockageAnalytics ResolvedAnalytics;
	Client->GetReplicationSystem()->ConsumeNetConnectionBlockageAnalytics(ResolvedAnalytics, false);

	UE_NET_ASSERT_TRUE(ResolvedAnalytics.HasData());
	UE_NET_ASSERT_EQ(ResolvedAnalytics.BlockedObjectCount, 1);
	UE_NET_ASSERT_EQ(ResolvedAnalytics.UnresolvedCount, 0);
	UE_NET_ASSERT_EQ(ResolvedAnalytics.TopBlockages.Num(), 1);
	UE_NET_ASSERT_TRUE(ResolvedAnalytics.TopBlockages[0].bResolved);
	UE_NET_ASSERT_TRUE(ResolvedAnalytics.TopBlockages[0].bWasBlockedByMustBeMapped);

	Client->GetReplicationSystem()->SetCollectConnectionBlockageMetrics(false);
}

// A child whose parent never instantiates on the client is recorded as blocked on its creation parent.
// Uses a parent blocked on a must-be-mapped reference to create this scenario
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestCreationParentBlockageIsRecorded)
{
	FScopedBoolCVar ForceAsyncLoadEnable(CVarNameForceAsyncLoadEnable, true);
	FScopedBoolCVar ForceObjectsToStall(CVarNameForceObjectsToStall, true);

	FReplicationSystemTestClient* Client = CreateClient();
	Client->GetReplicationSystem()->SetCollectConnectionBlockageMetrics(true);

	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	UTestReplicatedIrisObjectWithObjectReference* Parent = Server->CreateObject<UTestReplicatedIrisObjectWithObjectReference>();

	UTestReplicatedIrisObject* Child = Server->CreateObject(0, 0);
	Bridge->AddCreationDependencyLink(Parent->NetRefHandle, Child->NetRefHandle);

	// Stall the parent so it never instantiates
	FAsyncLoadingSimulator::AddStalledObject(Client->GetReplicationBridge(), Parent->NetRefHandle);

	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true /*bDeliver*/);
	Server->PostSendUpdate();

	UE_NET_ASSERT_FALSE(Client->IsResolvableNetRefHandle(Child->NetRefHandle));

	FNetConnectionBlockageAnalytics Analytics;
	Client->GetReplicationSystem()->ConsumeNetConnectionBlockageAnalytics(Analytics, true);

	UE_NET_ASSERT_TRUE(Analytics.HasData());

	// The parent (blocked on must-be-mapped) and the child (blocked on its missing creation parent) are both recorded;
	// find the child's entry and confirm it shows the creation-parent reason only.
	const FNetConnectionBlockageEntry* ChildEntry = Analytics.TopBlockages.FindByPredicate( [Child](const FNetConnectionBlockageEntry& Entry) { return Entry.BlockedObjectNetRefHandle == Child->NetRefHandle; });
	UE_NET_ASSERT_NE(ChildEntry, nullptr);
	UE_NET_ASSERT_TRUE(ChildEntry->bWasBlockedByCreationParents);
	UE_NET_ASSERT_FALSE(ChildEntry->bWasBlockedByMustBeMapped);
	UE_NET_ASSERT_FALSE(ChildEntry->bResolved);

	FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->GetReplicationBridge());

	Client->NetUpdate();
	Client->PostSendUpdate();

	// Check that the now-resolved blockage is recorded as resolved in analytics
	FNetConnectionBlockageAnalytics ResolvedAnalytics;
	Client->GetReplicationSystem()->ConsumeNetConnectionBlockageAnalytics(ResolvedAnalytics, false);

	const FNetConnectionBlockageEntry* ResolvedChildEntry = ResolvedAnalytics.TopBlockages.FindByPredicate( [Child](const FNetConnectionBlockageEntry& Entry) { return Entry.BlockedObjectNetRefHandle == Child->NetRefHandle; });
	UE_NET_ASSERT_NE(ResolvedChildEntry, nullptr);
	UE_NET_ASSERT_TRUE(ResolvedAnalytics.HasData());
	UE_NET_ASSERT_TRUE(ResolvedChildEntry->bWasBlockedByCreationParents);
	UE_NET_ASSERT_FALSE(ResolvedChildEntry->bWasBlockedByMustBeMapped);
	UE_NET_ASSERT_TRUE(ResolvedChildEntry->bResolved);

	Client->GetReplicationSystem()->SetCollectConnectionBlockageMetrics(false);
}

// A single object blocked by MustBeMapped and CreationParents records both contributing reasons on one entry
UE_NET_TEST_FIXTURE(FReplicationSystemServerClientTestFixture, TestBlockageByBothReasonsIsRecorded)
{
	FScopedBoolCVar ForceAsyncLoadEnable(CVarNameForceAsyncLoadEnable, true);
	FScopedBoolCVar ForceObjectsToStall(CVarNameForceObjectsToStall, true);

	FReplicationSystemTestClient* Client = CreateClient();
	Client->GetReplicationSystem()->SetCollectConnectionBlockageMetrics(true);

	UReplicatedTestObjectBridge* Bridge = Server->GetReplicationBridge();

	UTestReplicatedIrisObjectWithObjectReference* Parent = Server->CreateObject<UTestReplicatedIrisObjectWithObjectReference>();

	UTestReplicatedIrisObjectWithObjectReference* Owner = Server->CreateObject<UTestReplicatedIrisObjectWithObjectReference>();
	Bridge->AddCreationDependencyLink(Parent->NetRefHandle, Owner->NetRefHandle);

	// Block the Parent and Owner so the Owner will be blocked on CreationParent and MustBeMapped
	FAsyncLoadingSimulator::AddStalledObject(Client->GetReplicationBridge(), Parent->NetRefHandle);
	FAsyncLoadingSimulator::AddStalledObject(Client->GetReplicationBridge(), Owner->NetRefHandle);

	Server->NetUpdate();
	Server->SendAndDeliverTo(Client, true /*bDeliver*/);
	Server->PostSendUpdate();

	UObject* ClientOwner = Client->GetReplicationBridge()->GetReplicatedObject(Owner->NetRefHandle);
	UE_NET_ASSERT_EQ(ClientOwner, nullptr);

	FNetConnectionBlockageAnalytics Analytics;
	Client->GetReplicationSystem()->ConsumeNetConnectionBlockageAnalytics(Analytics, true);

	UE_NET_ASSERT_TRUE(Analytics.HasData());

	// Both the parent and the owner are blocked; find the owner's entry and confirm it shows both reasons.
	const FNetConnectionBlockageEntry* OwnerEntry = Analytics.TopBlockages.FindByPredicate( [Owner](const FNetConnectionBlockageEntry& Entry) { return Entry.BlockedObjectNetRefHandle == Owner->NetRefHandle; });

	UE_NET_ASSERT_NE(OwnerEntry, nullptr);
	UE_NET_ASSERT_TRUE(OwnerEntry->bWasBlockedByMustBeMapped);
	UE_NET_ASSERT_TRUE(OwnerEntry->bWasBlockedByCreationParents);
	UE_NET_ASSERT_FALSE(OwnerEntry->bResolved);

	FAsyncLoadingSimulator::RemoveAllStalledObjects(Client->GetReplicationBridge());

	Client->NetUpdate();
	Client->PostSendUpdate();

	// Check that the now-resolved blockage is recorded as resolved in analytics
	FNetConnectionBlockageAnalytics ResolvedAnalytics;
	Client->GetReplicationSystem()->ConsumeNetConnectionBlockageAnalytics(ResolvedAnalytics, false);

	const FNetConnectionBlockageEntry* ResolvedOwnerEntry = ResolvedAnalytics.TopBlockages.FindByPredicate( [Owner](const FNetConnectionBlockageEntry& Entry) { return Entry.BlockedObjectNetRefHandle == Owner->NetRefHandle; });

	UE_NET_ASSERT_NE(ResolvedOwnerEntry, nullptr);
	UE_NET_ASSERT_TRUE(ResolvedAnalytics.HasData());
	UE_NET_ASSERT_TRUE(ResolvedOwnerEntry->bWasBlockedByCreationParents);
	UE_NET_ASSERT_TRUE(ResolvedOwnerEntry->bWasBlockedByMustBeMapped);
	UE_NET_ASSERT_TRUE(ResolvedOwnerEntry->bResolved);

	Client->GetReplicationSystem()->SetCollectConnectionBlockageMetrics(false);
}

#endif // UE_NET_ASYNCLOADING_DEBUG

} // namespace UE::Net::Private
