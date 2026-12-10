// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A journey's list-row projection: the cheap read of <c>journey.json</c> that the history view lists, without
/// reconstructing the full <see cref="Journey"/> or reading its <c>output.log</c> / <c>boarding-pass.json</c>.
/// Carries only the row's data — no output, legs, package facets, or flight-plan context.
/// </summary>
record JourneySummary(string Id, string DisplayName, JourneyState Status, DateTimeOffset CreatedAt);

/// <summary>
/// Scans the on-disk journey history (D-A-24): enumerates <c>journeys/&lt;id&gt;/</c> and reads each
/// <c>journey.json</c> into a <see cref="JourneySummary"/>. Fault-isolated (mirrors <see cref="ManifestLoader"/>) —
/// a missing / corrupt / partial record, a duplicate id, or a fault while listing the directory is skipped with a
/// logged warning while the rest scan; one bad folder never fails the whole scan, and a listing fault returns the
/// summaries gathered so far. Cancellation propagates as a canceled Task. A record persisted
/// <see cref="JourneyState.Running"/> whose id is not live per the caller-supplied liveness check has no live process
/// backing it and is reported <see cref="JourneyState.Failed"/> (D-A-27). The journeys root is
/// <see cref="JourneyPaths.JourneysRoot"/>.
/// </summary>
sealed class JourneyHistoryStore
{
	readonly IAppDirectories<UnrealOnboardPlugin> _appDirectories;
	readonly ILogger<JourneyHistoryStore> _logger;

	public JourneyHistoryStore(IAppDirectories<UnrealOnboardPlugin> appDirectories, ILogger<JourneyHistoryStore> logger)
	{
		_appDirectories = appDirectories;
		_logger = logger;
	}

	/// <summary>
	/// Reads every journey folder's <c>journey.json</c> into a <see cref="JourneySummary"/>, off the UI thread.
	/// <paramref name="isLive"/> is evaluated per record, as the stale-Running rule is applied, so a journey that
	/// starts during the scan is seen as live rather than misread from a pre-scan snapshot; a persisted
	/// <see cref="JourneyState.Running"/> record whose id is not live is reported <see cref="JourneyState.Failed"/>.
	/// </summary>
	public Task<IReadOnlyList<JourneySummary>> ScanAsync(Func<string, bool> isLive, CancellationToken ct)
		=> Task.Run(() => Scan(isLive, ct), ct);

	/// <summary>
	/// Reads a single journey's <c>journey.json</c> into a summary — the targeted per-id refresh the coordinator runs
	/// on a state change (the runner rewrites the record on every transition, so it is current). Returns null quietly
	/// when the folder / record does not exist yet: a still-<see cref="JourneyState.Queued"/> journey has no folder
	/// until it runs (D-A-17), so that absence is the normal pre-run state, not a fault. A corrupt / unreadable record
	/// is skipped with a logged warning, mirroring the full scan. <paramref name="isLive"/> is evaluated at read-time.
	/// </summary>
	public JourneySummary? TryReadSummary(string journeyId, Func<string, bool> isLive)
		=> TryReadSummary(JourneyPaths.JourneyDir(_appDirectories, journeyId), isLive, logOnMissing: false);

	/// <summary>
	/// Reads a single journey's full <see cref="JourneyRecord"/> (journey.json) for on-open reconstruction — metadata,
	/// times, status, the package identifier, and the run's last durable flight-plan context
	/// (<see cref="JourneyRecord.FlightPlan"/>, the context's own flat contents). Null (missing / corrupt / unreadable) so
	/// the caller surfaces a clear error rather than crashing. Applies the same stale-Running -> Failed rule (D-A-27) as
	/// the summary read, so the reconstructed record matches its history row.
	/// </summary>
	public JourneyRecord? TryReadRecord(string journeyId, Func<string, bool> isLive)
		=> TryReadRecord(JourneyPaths.JourneyDir(_appDirectories, journeyId), isLive, logOnMissing: false);

	IReadOnlyList<JourneySummary> Scan(Func<string, bool> isLive, CancellationToken ct)
	{
		List<JourneySummary> summaries = new List<JourneySummary>();
		DirectoryReference root = JourneyPaths.JourneysRoot(_appDirectories);
		if (!DirectoryReference.Exists(root))
		{
			return summaries;
		}

		// Enumeration is lazy — the OS listing runs on each MoveNext, so a mid-scan listing fault (a folder
		// deleted/locked by another process, a permissions change) is caught here and degrades to the summaries
		// gathered so far, matching the per-folder skip-and-log. Cancellation is not in the filter, so it propagates
		// as a canceled Task rather than a swallowed warning. Duplicate ids (a copied/restored folder) are skipped so
		// the downstream by-id consumer never collides — mirrors ManifestLoader's seenIds convention.
		HashSet<string> seenIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
		using IEnumerator<DirectoryReference> folders = DirectoryReference.EnumerateDirectories(root).GetEnumerator();
		try
		{
			while (true)
			{
				ct.ThrowIfCancellationRequested();
				if (!folders.MoveNext())
				{
					break;
				}
				DirectoryReference journeyDir = folders.Current;
				if (TryReadSummary(journeyDir, isLive, logOnMissing: true) is not JourneySummary summary)
				{
					continue;
				}
				if (seenIds.Add(summary.Id))
				{
					summaries.Add(summary);
				}
				else
				{
					_logger.LogWarning("Skipping journey folder '{Folder}': duplicate id '{Id}'.", journeyDir.GetDirectoryName(), summary.Id);
				}
			}
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			_logger.LogWarning(ex, "Journey history listing faulted mid-scan; returning the {Count} summaries gathered so far.", summaries.Count);
		}
		return summaries;
	}

	// Reads one folder's journey.json into a summary — the row projection over the full record read below.
	JourneySummary? TryReadSummary(DirectoryReference journeyDir, Func<string, bool> isLive, bool logOnMissing)
		=> TryReadRecord(journeyDir, isLive, logOnMissing) is JourneyRecord record
			? new JourneySummary(record.Id, record.DisplayName, record.Status, record.CreatedAt)
			: null;

	// Reads one folder's journey.json into the full record, applying the stale-Running -> Failed rule (D-A-27) so both
	// the summary projection and on-open reconstruction see the corrected status. A missing / unreadable / corrupt /
	// partial record is skipped (null return) so the rest of the scan continues. logOnMissing distinguishes a full scan
	// (a folder with no record is odd, so warn) from a per-id read of a still-queued journey (no record yet is normal,
	// so quiet). Since the record's structural fields are required, a truncated file throws JsonException on
	// deserialize — caught here alongside read faults.
	JourneyRecord? TryReadRecord(DirectoryReference journeyDir, Func<string, bool> isLive, bool logOnMissing)
	{
		FileReference recordFile = JourneyPaths.Record(journeyDir);
		if (!FileReference.Exists(recordFile))
		{
			if (logOnMissing)
			{
				_logger.LogWarning("Skipping journey folder '{Folder}': no journey.json.", journeyDir.GetDirectoryName());
			}
			return null;
		}

		JourneyRecord? record;
		try
		{
			string json = File.ReadAllText(recordFile.FullName);
			record = JsonSerializer.Deserialize<JourneyRecord>(json, UnrealOnboardJson.Options);
		}
		catch (Exception ex) when (ex is JsonException or IOException or UnauthorizedAccessException)
		{
			_logger.LogWarning(ex, "Skipping journey folder '{Folder}': journey.json is corrupt or unreadable.", journeyDir.GetDirectoryName());
			return null;
		}

		if (record is null)
		{
			_logger.LogWarning("Skipping journey folder '{Folder}': journey.json deserialized to null.", journeyDir.GetDirectoryName());
			return null;
		}
		// Stale-Running -> Failed (D-A-27): persisted Running with no live process backing its id is a crashed run.
		// Liveness is evaluated here, at read-time, so a journey that started mid-scan is not misread as stale.
		return record.Status == JourneyState.Running && !isLive(record.Id)
			? record with { Status = JourneyState.Failed }
			: record;
	}
}
