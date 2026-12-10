// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;

namespace Gauntlet;

/// <summary>
/// One finished phase-level retry loop: a test phase run again after a failure, as opposed to a retried RPC call.
/// Reported in the "Phase Retries" section of <see cref="RpcRetryTelemetry.BuildSummary"/>.
/// </summary>
/// <param name="Label">What was retried, e.g. "Push All Changes". Groups the summary lines.</param>
/// <param name="RetryCount">Retries performed. Does not count the first attempt.</param>
/// <param name="MaxRetries">Retries that were permitted.</param>
/// <param name="Outcome">How the loop ended, with the same meanings as for RPC retries.</param>
/// <param name="TotalDelay">Time scheduled between attempts.</param>
/// <param name="Cause">Why the retried attempts failed, e.g. a cook error signature. Null when not known.</param>
public sealed record PhaseRetryEvent(
	string Label,
	int RetryCount,
	int MaxRetries,
	RpcRetryOutcome Outcome,
	TimeSpan TotalDelay,
	string? Cause);
