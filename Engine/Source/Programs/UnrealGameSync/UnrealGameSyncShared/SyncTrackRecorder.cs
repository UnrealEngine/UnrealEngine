// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using EpicGames.Perforce;

namespace UnrealGameSync;

/// <summary>
/// One command's numbers, as recorded by <see cref="SyncTrackRecorder"/>
/// </summary>
public sealed record SyncTrackEntry(string Step, string Command, TimeSpan? Lapse, double CpuSeconds, double SendSeconds, long SentToClientMb, long ReceivedFromClientMb, long FilesSent, long FileDataSentMb);

/// <summary>
/// Names of the sync steps that Perforce commands are counted towards, matching the headings of the sync summary
/// </summary>
public static class SyncTrackSteps
{
	/// <summary>Commands run before any other step starts</summary>
	public const string Preparing = "Preparing";

	/// <summary>Re-checking the workspace after the sync filter changed</summary>
	public const string FilterChange = "Checking your workspace against changed filters";

	/// <summary>The sync previews, and applying the sync filter to their results</summary>
	public const string WorkingOut = "Working out what to sync";

	/// <summary>The file transfer</summary>
	public const string Syncing = "Syncing files";

	/// <summary>Looking up the last change that touched code, after the transfer</summary>
	public const string LastCodeChange = "Finding the last code change";

	/// <summary>Project and user post-sync tools</summary>
	public const string PostSyncTools = "Post-sync tools";

	/// <summary>Downloading and unpacking precompiled binaries</summary>
	public const string PrecompiledBinaries = "Precompiled binaries";
}

/// <summary>
/// Collects the server's performance data for the commands of one sync, grouped by the step of the sync they ran in. Commands
/// can finish on several connections at once (the parallel file transfer), so recording is thread safe.
/// </summary>
public sealed class SyncTrackRecorder
{
	readonly Lock _lock = new();
	readonly List<SyncTrackEntry> _entries = [];
	volatile string _step = SyncTrackSteps.Preparing;

	/// <summary>
	/// Marks the start of a step; commands that finish from now on are counted towards it
	/// </summary>
	public void SetStep(string step) => _step = step;

	/// <summary>
	/// Handler to set as the connection's track handler
	/// </summary>
	public void Record(PerforceTrack track)
	{
		SyncTrackEntry entry = new(
			_step,
			track.Command ?? "?",
			track.Lapse,
			(track.Usage?.TotalCpuMs ?? 0) / 1000.0,
			track.Rpc?.SendSeconds ?? 0,
			track.Rpc?.SizeOutMb ?? 0,
			track.Rpc?.SizeInMb ?? 0,
			track.FileTotals?.SendFiles ?? 0,
			track.FileTotals?.SendMb ?? 0);

		lock (_lock)
		{
			_entries.Add(entry);
		}
	}

	/// <summary>
	/// A copy of everything recorded so far
	/// </summary>
	public IReadOnlyList<SyncTrackEntry> Entries
	{
		get
		{
			lock (_lock)
			{
				return [.. _entries];
			}
		}
	}

	/// <summary>
	/// Totals per step, in the order the steps first appeared
	/// </summary>
	public IReadOnlyList<(string Step, int Commands, long SentToClientMb, long FileDataSentMb, double ServerSeconds, double CpuSeconds, double SendSeconds)> Totals()
	{
		return Entries
			.GroupBy(x => x.Step)
			.Select(g => (g.Key, g.Count(), g.Sum(x => x.SentToClientMb), g.Sum(x => x.FileDataSentMb), g.Sum(x => x.Lapse?.TotalSeconds ?? 0), g.Sum(x => x.CpuSeconds), g.Sum(x => x.SendSeconds)))
			.ToList();
	}
}
