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

}
