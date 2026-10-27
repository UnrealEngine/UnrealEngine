// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VersePredictsTypes.h"
#include "VersePredictsNetTypes.h"

class AVersePredictsClientConnection;
class UWorld;

struct PredictsHooks
{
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
	static void ClientOnFieldsReceived(const UObject* WorldContext, UObject& Object, TArrayView<FPredictsReceivedField> Fields, uint64 ServerFrame);
};
