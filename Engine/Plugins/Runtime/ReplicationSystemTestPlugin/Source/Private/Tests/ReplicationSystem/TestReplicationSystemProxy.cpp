// Copyright Epic Games, Inc. All Rights Reserved.

#include "ReplicationSystemProxyTestFixture.h"
#include "Iris/ReplicationSystem/ReplicationFragmentUtil.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"

namespace UE::Net::Private
{

UE_NET_TEST_FIXTURE(FReplicationSystemProxyTestFixture, ReplicateAndDestroySingleObject)
{
	// Add a backend server
	FReplicationSystemTestServer* Server = CreateServer();

	// Add a proxy server
	FReplicationSystemTestProxy* Proxy = CreateProxy();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Make connections
	ConnectProxyToBackendServer(Proxy, Server);
	ConnectClientToProxy(Client, Proxy);

	// Spawn object on server
	UTestReplicatedIrisObject* ServerObject = Server->CreateObject();

	// Send and deliver packet, server -> proxy
	UpdateAndSendServerToAllProxies(Server);

	// Verify that created server handle now also exists on the proxy
	FReplicationSystemTestClient* ProxyClient = GetProxyClientForBackendServer(Server, Proxy);
	UTestReplicatedIrisObject* ProxyTestObject = ProxyClient->GetObjectAs<UTestReplicatedIrisObject>(ServerObject->NetRefHandle);
	UE_NET_ASSERT_NE(ProxyTestObject, nullptr);

	// Let the proxy replicate the object to its clients
	Proxy->GetFrontendServer()->GetReplicationBridge()->BeginReplication(ProxyTestObject);

	// Send and deliver packet, proxy -> client
	UpdateAndSendProxyToAllClients(Proxy);

	// Verify that created server handle now also exists on client
	UE_NET_ASSERT_TRUE(Client->IsResolvableNetRefHandle(ServerObject->NetRefHandle));

	// Destroy the spawned object on server
	Server->DestroyObject(ServerObject);

	// Send and deliver packet, server -> proxy
	UpdateAndSendServerToAllProxies(Server);

	// Verify that object now is destroyed on proxy as well
	UE_NET_ASSERT_FALSE(ProxyClient->IsValidNetRefHandle(ServerObject->NetRefHandle));

	// Have the proxy destroy the object on its clients
	Proxy->GetFrontendServer()->GetReplicationBridge()->StopReplicatingNetRefHandle(ServerObject->NetRefHandle, EEndReplicationFlags::Destroy);

	// Send and deliver packet, proxy -> client
	UpdateAndSendProxyToAllClients(Proxy);

	// Verify that object now is destroyed on client as well
	UE_NET_ASSERT_FALSE(Client->IsValidNetRefHandle(ServerObject->NetRefHandle));
}

// Test objects and simple properties replicating from two backend servers through one proxy to one client.
UE_NET_TEST_FIXTURE(FReplicationSystemProxyTestFixture, TestTwoServers)
{
	// Add two backend servers
	constexpr uint32 InitialNetRefHandleIndexServer1 = 1000;
	FReplicationSystemTestServer* Server1 = CreateServer(InitialNetRefHandleIndexServer1);

	constexpr uint32 InitialNetRefHandleIndexServer2 = 2000;
	FReplicationSystemTestServer* Server2 = CreateServer(InitialNetRefHandleIndexServer2);

	// Add a proxy server
	FReplicationSystemTestProxy* Proxy = CreateProxy();

	// Add a client
	FReplicationSystemTestClient* Client = CreateClient();

	// Make connections
	ConnectProxyToBackendServer(Proxy, Server1);
	ConnectProxyToBackendServer(Proxy, Server2);
	ConnectClientToProxy(Client, Proxy);

	// Spawn one object on each server
	UTestReplicatedIrisObject* ServerObject1 = Server1->CreateObject();
	UTestReplicatedIrisObject* ServerObject2 = Server2->CreateObject();
	
	const int32 IntServer1 = 10;
	const int32 IntServer2 = 20;

	ServerObject1->IntA = IntServer1;
	ServerObject2->IntA = IntServer2;
	
	// Send and deliver packet, servers -> proxy
	UpdateAndSendServerToAllProxies(Server1);
	UpdateAndSendServerToAllProxies(Server2);

	// Verify that objects have been spawned on the proxy
	FReplicationSystemTestClient* ProxyBackendClient1 = GetProxyClientForBackendServer(Server1, Proxy);
	FReplicationSystemTestClient* ProxyBackendClient2 = GetProxyClientForBackendServer(Server2, Proxy);
	UTestReplicatedIrisObject* ProxyObject1 = ProxyBackendClient1->GetObjectAs<UTestReplicatedIrisObject>(ServerObject1->NetRefHandle);
	UTestReplicatedIrisObject* ProxyObject2 = ProxyBackendClient2->GetObjectAs<UTestReplicatedIrisObject>(ServerObject2->NetRefHandle);
	UE_NET_ASSERT_NE(ProxyObject1, nullptr);
	UE_NET_ASSERT_NE(ProxyObject2, nullptr);
	UE_NET_ASSERT_NE(ProxyObject1, ProxyObject2);

	// Verify that the values are correct on the proxy
	UE_NET_ASSERT_EQ(ProxyObject1->IntA, IntServer1);
	UE_NET_ASSERT_EQ(ProxyObject2->IntA, IntServer2);

	// Let the proxy replicate the object to its clients
	Proxy->GetFrontendServer()->GetReplicationBridge()->BeginReplication(ProxyObject1);
	Proxy->GetFrontendServer()->GetReplicationBridge()->BeginReplication(ProxyObject2);

	// Send and deliver packet, proxy -> client
	UpdateAndSendProxyToAllClients(Proxy);

	// Verify that objects have been spawned on client
	UTestReplicatedIrisObject* ClientObject1 = Client->GetObjectAs<UTestReplicatedIrisObject>(ServerObject1->NetRefHandle);
	UTestReplicatedIrisObject* ClientObject2 = Client->GetObjectAs<UTestReplicatedIrisObject>(ServerObject2->NetRefHandle);
	UE_NET_ASSERT_NE(ClientObject1, nullptr);
	UE_NET_ASSERT_NE(ClientObject2, nullptr);
	UE_NET_ASSERT_NE(ClientObject1, ClientObject2);

	// Verify that the values are correct on the client
	UE_NET_ASSERT_EQ(ClientObject1->IntA, IntServer1);
	UE_NET_ASSERT_EQ(ClientObject2->IntA, IntServer2);
}

} // end namespace UE::Net::Private


