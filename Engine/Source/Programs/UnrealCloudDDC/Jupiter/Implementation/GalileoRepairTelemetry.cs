// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Diagnostics.Metrics;
using Jupiter.Common;

namespace Jupiter.Implementation;

/// <summary>
/// Counts Galileo comparisons and executed repair writes on the application-owned meter.
/// </summary>
internal sealed class GalileoRepairTelemetry
{
	private readonly Counter<long> _mismatches;
	private readonly Counter<long> _attempts;
	private readonly Counter<long> _completed;

	public GalileoRepairTelemetry(Meter meter)
	{
		_mismatches = meter.CreateCounter<long>("galileo.comparison.mismatches", "{comparison}", "Completed Galileo comparisons with mismatching data.");
		_attempts = meter.CreateCounter<long>("galileo.repair.attempts", "{repair}", "Galileo repair writes started in background callbacks.");
		_completed = meter.CreateCounter<long>("galileo.repair.completed", "{repair}", "Galileo repair writes completed successfully or with an exception.");
	}

	public void RecordMismatch(string kind, NamespaceId ns) => _mismatches.Add(1,
		new KeyValuePair<string, object?>("kind", kind), new KeyValuePair<string, object?>("namespace", ns.ToString()));

	public void RecordAttempt(string kind, NamespaceId ns) => _attempts.Add(1,
		new KeyValuePair<string, object?>("kind", kind), new KeyValuePair<string, object?>("namespace", ns.ToString()));

	// Success means the awaited write returned normally, not independently verified convergence.
	public void RecordCompleted(string kind, NamespaceId ns, bool success) => _completed.Add(1,
		new KeyValuePair<string, object?>("kind", kind), new KeyValuePair<string, object?>("namespace", ns.ToString()),
		new KeyValuePair<string, object?>("outcome", success ? "success" : "failure"));
}
