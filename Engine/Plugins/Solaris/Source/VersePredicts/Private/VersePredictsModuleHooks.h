// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VersePredictsTypes.h"
#include "VersePredictsNetTypes.h"

class AVersePredictsClientConnection;
class UNetConnection;
class UWorld;
struct FAnalyticsEventAttribute;

struct PredictsHooks
{
#if WITH_ENGINE
	/// Appends the server counters, plus the `<predicts>` function and var counts declared by the still-loaded UVerseClasses of every object the server registered since the module started, inherited ones included and a var <override> not counted again (so an unpublished VK Edit session reports its surface too), then resets the counters. Registration waits for a player join, so a game NetDriver restarted before players connect (a forked server) sends nothing and the final one reports everything counted since, level load included. The class counts are not reset: a process that runs several NetDrivers reports them again.
	static void ServerAppendNetAnalytics(TArray<FAnalyticsEventAttribute>& OutAttributes);

	/** Client: the live predicts connection of NodeID whose net connection is ParentConnection or one of its splitscreen children, or nullptr. */
	static AVersePredictsClientConnection* ClientFindStreamConnection(const UNetConnection& ParentConnection, int32 NodeID);
	/** Every live client connection whose player is on ParentConnection. */
	static void ClientForEachStreamConnection(const UNetConnection& ParentConnection, TFunctionRef<void(AVersePredictsClientConnection&)> Func);
#endif
	static void OnClientConnectionReady(FVersePredictsNode CallerNode, AVersePredictsClientConnection* Connection);
	static void CallAfterNextTick(float Delay, FVersePredictsNode NodeID, TFunction<void()> Func);
	static void RemoveStaleClients(VersePredictsNet::FNodeSet DeadNodes);
	static void PreReplication(VersePredictsNet::FReplicationContext& RepContext);
	static void PostReplication(VersePredictsNet::FReplicationContext& RepContext);
	static void ReportClientRuntimeError(
		FVersePredictsNode ClientNode,
		UWorld* World,
		VersePredictsNet::FClientErrorReport&& Report);
	static bool ClientHasFieldsReceivedListener();
	/// Trips the client node's circuit breaker for as long as its connection lasts after that connection stopped reading a server data stream it can no longer follow, and reports it to the server.
	static void ClientOnDataStreamDesync(FVersePredictsNode ClientNode);
	static void ClientOnFieldsReceived(const UObject* WorldContext, UObject& Object, TArrayView<FPredictsReceivedField> Fields, uint64 ServerFrame);

	/** Each field IVersePredictsModule::RegisterNativeReplicatedField registered for Class or a super class, a subclass's registration first. */
	static void ForEachNativeReplicatedField(const UClass& Class, TFunctionRef<void(const FAnsiString& FieldName, FName PropertyName)> Func);

	/** Server: marks every replicated <predicts> var of ObjectCellID dirty for one client. Used when a lost packet is reported and we need to resynchronize lost data. */
	static void ServerMarkAllFieldsDirty(FVersePredictsNode ClientNode, FVersePredictsID ObjectCellID);

	/** Server: what each client still has to be sent, and its pending relevancy changes; nullptr when this process isn't a predicts server. */
	static const VersePredictsNet::FDirtyCells* ServerDirtyCells();
	static const VersePredictsNet::FNetRelevancyState* ServerNetRelevancy();

	/** The server's replication, or nullptr when this process isn't a predicts server or has no clients yet. */
	static class FVersePredictsReplication* GetServerReplication();
};
