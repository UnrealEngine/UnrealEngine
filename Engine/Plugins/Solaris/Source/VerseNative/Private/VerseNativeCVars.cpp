// Copyright Epic Games, Inc. All Rights Reserved.
#include "VerseNativeCVars.h"

namespace Verse
{
TAutoConsoleVariable<bool> CVarLogEpicAuthoredVerseAPICalls(TEXT("Verse.LogEpicAPICalls"), true, TEXT("If true, log Epic API Verse functions that are called during runtime, send the report to analytics"));

TAutoConsoleVariable<bool> CVarCheckWorldContextForVerseTasks(TEXT("Verse.CheckWorldContextForVerseTasks"), true, TEXT("If true, Verse tasks will suspend unless a valid outer object for the task's content scope exists. This prevents leaking Verse tasks from executing any further Verse code after the server has begun shutting down."));

TAutoConsoleVariable<bool> CVarCheckAutoRTFMForTaskGroups(TEXT("Verse.CheckAutoRTFMForTaskGroups"), true, TEXT("If true, Verse task groups will enable additional validation for AutoRTFM transactions."));

TAutoConsoleVariable<int> CVarPredictsEnabled(
    TEXT("Verse.Predicts.Enabled"),
	0,
	TEXT("Enable <predicts> runtime functionality."));

TAutoConsoleVariable<float> CVarPredictsClientLoadRetryDelaySeconds(
	TEXT("Verse.Predicts.ClientLoadRetryDelaySeconds"),
	1.0f,
	TEXT("Seconds to wait before retrying a client replication payload with unavailable data. 0 retries on the next tick."));

TAutoConsoleVariable<float> CVarPredictsClientPerTickBudgetSeconds(
	TEXT("Verse.Predicts.ClientPerTickBudgetSeconds"),
	0.010f,
	TEXT("<predicts> code execution time budget in seconds per engine tick, shared by all <predicts> calls in the tick, including those made by every Cadence sub-tick and resimulation step."));

TAutoConsoleVariable<int32> CVarPredictsClientCallMaxLoopIterations(
	TEXT("Verse.Predicts.ClientCallMaxLoopIterations"),
	1000000,
	TEXT("Script loop-iteration budget for each top-level client <predicts> execution, shared by nested calls."));

TAutoConsoleVariable<float> CVarPredictsCircuitBreakerCapacity(
	TEXT("Verse.Predicts.CircuitBreakerCapacity"),
	10.0f,
	TEXT("Abort bucket level that trips the per-client <predicts> circuit breaker."));

TAutoConsoleVariable<float> CVarPredictsCircuitBreakerLeakRate(
	TEXT("Verse.Predicts.CircuitBreakerLeakRate"),
	0.1f,
	TEXT("Abort bucket level drained per second for the per-client <predicts> circuit breaker."));

TAutoConsoleVariable<int32> CVarPredictsClientErrorReportMaxUncompressedSize(
	TEXT("Verse.Predicts.ClientErrorReportMaxUncompressedSize"),
	256 * 1024,
	TEXT("Maximum uncompressed size (bytes) accepted for one client <predicts> runtime-error report."));

TAutoConsoleVariable<int32> CVarPredictsClientErrorReportMaxTextSize(
	TEXT("Verse.Predicts.ClientErrorReportMaxTextSize"),
	64 * 1024,
	TEXT("Maximum total text size (bytes) accepted for one client <predicts> runtime-error report. The message and the rendered callstack share this single budget."));

bool GPredictsTransportUseDataStreams = false;
FAutoConsoleVariableRef CVarPredictsTransportUseDataStreams(
	TEXT("Verse.Predicts.Transport.UseDataStreams"),
	GPredictsTransportUseDataStreams,
	TEXT("Server: replicate <predicts> state to clients that connect from now on over the VersePredicts Iris data streams instead of the reliable RPC. ")
	TEXT("A client takes whatever transport its server chose, so only the server's value matters."));

int32 GPredictsDefinitionsMaxEnqueuedBytes = 16 * 1024 * 1024;
FAutoConsoleVariableRef CVarPredictsDefinitionsMaxEnqueuedBytes(
	TEXT("Verse.Predicts.Definitions.MaxEnqueuedBytes"),
	GPredictsDefinitionsMaxEnqueuedBytes,
	TEXT("Unacknowledged <predicts> definition bytes a client's data stream may hold on the server before the connection is closed, and received bytes the client may hold before dispatching them. Read when the stream opens."));

int32 GPredictsFieldLaneMaxInlineValueBytes = 4096;
FAutoConsoleVariableRef CVarPredictsFieldLaneMaxInlineValueBytes(
	TEXT("Verse.Predicts.FieldLane.MaxInlineValueBytes"),
	GPredictsFieldLaneMaxInlineValueBytes,
	TEXT("Server: a <predicts> field value encoded larger than this is sent reliably on the definitions stream, outside the object's frames, instead of on the field stream. ")
	TEXT("Smaller values go on the field stream, split across packets when they don't fit one."));

bool GPredictsFieldLaneCompress = true;
FAutoConsoleVariableRef CVarPredictsFieldLaneCompress(
	TEXT("Verse.Predicts.FieldLane.Compress"),
	GPredictsFieldLaneCompress,
	TEXT("Server: LZ4-compress <predicts> field packets and the field records sent on the definitions stream. A compressed packet carries more records in the same bytes. ")
	TEXT("A client reads either form, so only the server's value matters."));

bool GPredictsFieldLaneCoalesceFrames = false;
FAutoConsoleVariableRef CVarPredictsFieldLaneCoalesceFrames(
	TEXT("Verse.Predicts.FieldLane.CoalesceFrames"),
	GPredictsFieldLaneCoalesceFrames,
	TEXT("Server: 0 (default) queues every replication pass's changes of an object for a data-stream client and sends them in order, one per object per packet, up to Verse.Predicts.FieldLane.MaxQueuedFrames; ")
	TEXT("a lost one is sent again with the values no newer pass changed. ")
	TEXT("1 sends each object's newest state when the field stream falls behind and skips the older ones; a lost one makes the object wait for a full record."));

int32 GPredictsFieldLaneMaxQueuedFrames = 30;
FAutoConsoleVariableRef CVarPredictsFieldLaneMaxQueuedFrames(
	TEXT("Verse.Predicts.FieldLane.MaxQueuedFrames"),
	GPredictsFieldLaneMaxQueuedFrames,
	TEXT("Server, with Verse.Predicts.FieldLane.CoalesceFrames 0: most replication passes' changes queued for one object of one client; past it the two oldest are merged into one."));

int32 GPredictsFieldLaneDebugSkipPassPeriod = 0;
FAutoConsoleVariableRef CVarPredictsFieldLaneDebugSkipPassPeriod(
	TEXT("Verse.Predicts.FieldLane.Debug.SkipPassPeriod"),
	GPredictsFieldLaneDebugSkipPassPeriod,
	TEXT("Server, for tests: out of every this many replication passes, the last Verse.Predicts.FieldLane.Debug.SkipPassCount send no field values to data-stream clients, ")
	TEXT("so their changes reach the client merged into the next pass's, as when the field stream falls behind. 0 skips none."),
	ECVF_Cheat);

int32 GPredictsFieldLaneDebugSkipPassCount = 1;
FAutoConsoleVariableRef CVarPredictsFieldLaneDebugSkipPassCount(
	TEXT("Verse.Predicts.FieldLane.Debug.SkipPassCount"),
	GPredictsFieldLaneDebugSkipPassCount,
	TEXT("Server, for tests: how many passes of each Verse.Predicts.FieldLane.Debug.SkipPassPeriod send no field values."),
	ECVF_Cheat);

float GPredictsFieldLaneDebugSkipPassChance = 0.0f;
FAutoConsoleVariableRef CVarPredictsFieldLaneDebugSkipPassChance(
	TEXT("Verse.Predicts.FieldLane.Debug.SkipPassChance"),
	GPredictsFieldLaneDebugSkipPassChance,
	TEXT("Server, for tests: chance, 0 to 1, that a replication pass sends no field values to a data-stream client, drawn from a fixed seed per client."),
	ECVF_Cheat);

}
