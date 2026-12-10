// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Serialization;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync;

/// <summary>
/// How much of the sync filter to hand to the Perforce server as a limit map, so that the server leaves out files that would only be
/// discarded locally
/// </summary>
[JsonConverter(typeof(JsonStringEnumConverter))]
public enum LimitMapMode
{
	/// <summary>
	/// Do not use a limit map. The default.
	/// </summary>
	Off,

	/// <summary>
	/// Send the rules that were measured to be cheap for the server and leave the rest to the local filter. Rules with a wildcard
	/// directory before the end (such as <c>.../Platform/...</c> or <c>/Plugins/.../Content/...</c>) are not sent.
	/// </summary>
	Conservative,

	/// <summary>
	/// Send every rule that can be translated exactly, including the ones with wildcard directories. Fewer files come back, but
	/// the server may spend more time finding them.
	/// </summary>
	Aggressive,
}

/// <summary>
/// A limit map prepared for one sync, or the reason there is none
/// </summary>
/// <summary>
/// What checking whether a server applies limit maps found
/// </summary>
/// <param name="ServerAndPort">The server that was checked</param>
/// <param name="Supported">Whether the server applies limit maps</param>
/// <param name="Reason">Why limit maps can't be used with it, if they can't</param>
/// <param name="CheckedUtc">When it was checked</param>
public sealed record LimitMapServerStatus(string ServerAndPort, bool Supported, string? Reason, DateTime CheckedUtc);

public sealed class LimitMapPlan
{
	/// <summary>
	/// The mode that was asked for
	/// </summary>
	public LimitMapMode Mode { get; }

	/// <summary>
	/// The variables to send with the preview commands (<c>limitMap0</c>, <c>limitMap1</c>, ...)
	/// </summary>
	public IReadOnlyList<KeyValuePair<string, string>> Variables { get; }

	/// <summary>
	/// How the filter was translated
	/// </summary>
	public LimitMapResult? Translation { get; }

	/// <summary>
	/// Why the map is not being used, or null if it is
	/// </summary>
	public string? NotUsedReason { get; private set; }

	/// <summary>
	/// How long it took to build and verify the map
	/// </summary>
	public TimeSpan SetupTime { get; set; }

	readonly IPerforceServerVariables? _connection;

	internal LimitMapPlan(LimitMapMode mode, IReadOnlyList<KeyValuePair<string, string>> variables, LimitMapResult? translation, IPerforceServerVariables? connection, string? notUsedReason)
	{
		Mode = mode;
		Variables = variables;
		Translation = translation;
		_connection = connection;
		NotUsedReason = notUsedReason;
	}

	/// <summary>
	/// Whether previews should be sent with the map
	/// </summary>
	public bool IsActive => NotUsedReason == null && Variables.Count > 0 && _connection != null;

	/// <summary>
	/// Stops using the map for the rest of the sync, for example after the server rejected a command that carried it
	/// </summary>
	public void Disable(string reason)
	{
		NotUsedReason ??= reason;
	}

	/// <summary>
	/// Sends the map with the commands run on the connection until the returned scope is disposed. Returns null if the map is not in use.
	/// </summary>
	public IDisposable? Apply()
	{
		return IsActive ? _connection!.SetServerVariables(Variables) : null;
	}
}

/// <summary>
/// Builds and checks the limit map for a sync. A limit map is an optimization the server can silently get wrong (an old server may ignore
/// it, and a malformed entry makes it match nothing), so it is only used after small queries show that this server applies it correctly.
/// </summary>
public static class LimitMapSupport
{
	/// <summary>
	/// Number of entries the server was tested with. Larger maps are not tried.
	/// </summary>
	public const int MaxEntries = 300;

	/// <summary>
	/// Limits for a connection that runs p4.exe, which gets one -z option per entry: p4 refuses a command with more than 256 global
	/// options ("Too many options on command!"), and Windows limits a command line to 32,767 characters.
	/// </summary>
	public const int MaxEntriesForCommandLine = 200;

	/// <inheritdoc cref="MaxEntriesForCommandLine"/>
	public const int MaxTotalLengthForCommandLine = 16000;

	const int MaxInclusionProbes = 3;

	const int MaxBaseProbes = 3;

	static readonly ConcurrentDictionary<string, LimitMapServerStatus> s_serverStatuses = new(StringComparer.OrdinalIgnoreCase);

	/// <summary>
	/// What the last check of each server in this session found, for display. The check still runs before every sync.
	/// </summary>
	public static IReadOnlyList<LimitMapServerStatus> GetServerStatuses()
	{
		return [.. s_serverStatuses.Values.OrderBy(x => x.ServerAndPort, StringComparer.OrdinalIgnoreCase)];
	}

	static string? RecordServerStatus(IPerforceConnection perforce, string? reason)
	{
		string server = perforce.Settings.ServerAndPort ?? "(default server)";
		s_serverStatuses[server] = new LimitMapServerStatus(server, reason == null, reason, DateTime.UtcNow);
		return reason;
	}

	/// <summary>
	/// Files read when looking for one whose name can be put in a limit map entry, to check that the server applies limit maps
	/// </summary>
	const int MaxProbeCandidates = 5;

	/// <summary>
	/// Exclusions tried when looking for one this user can see files in, to check that the map hides something
	/// </summary>
	const int MaxExclusionProbes = 5;

	/// <summary>
	/// Prepares the limit map for a sync: translates the filter, then proves against the server that the map is applied
	/// </summary>
	/// <param name="perforce">Connection to the server. Must be able to send server variables.</param>
	/// <param name="mode">Which rules to send</param>
	/// <param name="syncFilter">The combined sync filter lines</param>
	/// <param name="branchPath">The project's folder within the workspace (ProjectInfo.BranchPath), which the filter's rooted rules are relative to</param>
	/// <param name="logger">Logger</param>
	/// <param name="cancellationToken">Cancellation token</param>
	/// <returns>The plan. Check <see cref="LimitMapPlan.IsActive"/> before using it.</returns>
	public static async Task<LimitMapPlan> PrepareAsync(IPerforceConnection perforce, LimitMapMode mode, IReadOnlyList<string> syncFilter, string branchPath, ILogger logger, CancellationToken cancellationToken)
	{
		System.Diagnostics.Stopwatch timer = System.Diagnostics.Stopwatch.StartNew();
		LimitMapPlan plan;
		try
		{
			plan = await PrepareInternalAsync(perforce, mode, syncFilter, branchPath, logger, cancellationToken);
		}
		catch (PerforceException ex)
		{
			// The map is optional, so a failed check means the sync runs without it rather than failing
			plan = new LimitMapPlan(mode, [], null, null, $"checking the limit map failed ({ex.Message})");
		}
		plan.SetupTime = timer.Elapsed;
		return plan;
	}

	static async Task<LimitMapPlan> PrepareInternalAsync(IPerforceConnection perforce, LimitMapMode mode, IReadOnlyList<string> syncFilter, string branchPath, ILogger logger, CancellationToken cancellationToken)
	{
		if (mode == LimitMapMode.Off)
		{
			return new LimitMapPlan(mode, [], null, null, "turned off");
		}

		if (perforce is not IPerforceServerVariables serverVariables)
		{
			return new LimitMapPlan(mode, [], null, null, "this Perforce connection cannot send server variables");
		}

		List<string> view;
		try
		{
			// The local filter ignores case, and map entries carry the filter's spelling, so they only match the same files on a server
			// that ignores case too
			if ((await perforce.GetInfoAsync(InfoOptions.ShortOutput, cancellationToken)).IsCaseSensitive)
			{
				return new LimitMapPlan(mode, [], null, null, "the server compares file names case-sensitively, unlike the local filter");
			}
			view = (await perforce.GetClientAsync(null, cancellationToken)).View;
		}
		catch (PerforceException ex)
		{
			return new LimitMapPlan(mode, [], null, null, $"the server or workspace details could not be read ({ex.Message})");
		}

		LimitMapOptions options = new() { MaxEntries = MaxEntries, AllowWildcardDirectories = (mode == LimitMapMode.Aggressive), BranchPath = branchPath };
		if (perforce is PerforceConnection)
		{
			options.MaxEntries = MaxEntriesForCommandLine;
			options.MaxTotalLength = MaxTotalLengthForCommandLine;
		}
		LimitMapResult translation = LimitMapBuilder.Build(syncFilter, view, options);
		foreach ((string rule, string reason) in translation.Skipped)
		{
			logger.LogDebug("Limit map: leaving '{Rule}' to the local filter ({Reason}).", rule, reason);
		}
		if (translation.Entries.Count == 0)
		{
			return new LimitMapPlan(mode, [], translation, null, translation.DisabledReason ?? "no filter rule could be translated");
		}

		List<KeyValuePair<string, string>> variables = translation.Entries.Select((x, idx) => new KeyValuePair<string, string>($"limitMap{idx}", x)).ToList();

		// The connection checks names and values before sending anything; a map it would refuse is not used at all
		try
		{
			serverVariables.SetServerVariables(variables).Dispose();
		}
		catch (ArgumentException ex)
		{
			return new LimitMapPlan(mode, [], translation, null, $"the connection cannot send the limit map ({ex.Message})");
		}

		string? failure = await VerifyAsync(perforce, serverVariables, translation, variables, logger, cancellationToken);
		if (failure != null)
		{
			return new LimitMapPlan(mode, [], translation, null, failure);
		}

		logger.LogDebug("Limit map: {NumEntries} entries ({NumSkipped} rules left to the local filter), verified against the server.", variables.Count, translation.Skipped.Count);
		return new LimitMapPlan(mode, variables, translation, serverVariables, null);
	}

	/// <summary>
	/// Checks that the server applies limit maps (part A) and that this map hides nothing the filter keeps and does hide something (part B).
	/// Returns the reason the map should not be used, or null once both are shown.
	/// </summary>
	static async Task<string?> VerifyAsync(IPerforceConnection perforce, IPerforceServerVariables serverVariables, LimitMapResult translation, List<KeyValuePair<string, string>> variables, ILogger logger, CancellationToken cancellationToken)
	{
		List<string> entries = translation.Entries;

		// Runs 'files -m<maxFiles>' with the given map (or none), returning the files found or the server's error
		async Task<(string? Error, List<string> Files)> ListAsync(string path, List<KeyValuePair<string, string>>? map, int maxFiles, FilesOptions options = FilesOptions.None)
		{
			using IDisposable? scope = (map != null) ? serverVariables.SetServerVariables(map) : null;
			PerforceResponseList<FilesRecord> responses = await perforce.TryFilesAsync(options, maxFiles, path, cancellationToken);

			List<string> files = new List<string>();
			foreach (PerforceResponse<FilesRecord> response in responses)
			{
				if (response.Succeeded)
				{
					if (response.Info == null)
					{
						files.Add(response.Data.DepotFile);
					}
				}
				else if (response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
				{
					return (response.Error.ToString(), files);
				}
			}
			return (null, files);
		}

		// A. Does this server apply limit maps at all? Older servers accept the variables and ignore them, returning everything. That is
		// safe (the local filter still applies) but the map would only slow the transfer down, which is file by file while a map is in use.
		// Take the first file this user can see anywhere, hide it with a two-entry map, and check it no longer comes back. Nothing here
		// depends on the user's filter or view, so the check is the same everywhere. A few candidates are read in case the first name
		// can't be put in an entry.
		(string? error, List<string> visible) = await ListAsync("//...", null, MaxProbeCandidates, FilesOptions.ExcludeDeleted);
		if (error != null)
		{
			return RecordServerStatus(perforce, $"a query for //... failed ({error})");
		}
		string? probeFile = visible.FirstOrDefault(IsSafeProbeFile);
		if (probeFile == null)
		{
			return RecordServerStatus(perforce, "no file suitable for checking that the server applies limit maps was found");
		}
		List<KeyValuePair<string, string>> probeMap = [new KeyValuePair<string, string>("limitMap0", "//..."), new KeyValuePair<string, string>("limitMap1", "-" + probeFile)];
		(error, List<string> probed) = await ListAsync(probeFile, probeMap, 1);
		if (error != null)
		{
			return RecordServerStatus(perforce, $"the server rejected the limit map ({error})");
		}
		if (probed.Count > 0)
		{
			return RecordServerStatus(perforce, $"the server returned {probeFile} although a limit map excluded it; the server (or the native Perforce library) does not apply limit maps");
		}
		RecordServerStatus(perforce, null);
		logger.LogDebug("Limit map: the server applies limit maps (it left out {File}).", probeFile);

		// B. Does this map hide anything it shouldn't? A map that hides too much fails silently: the hidden files are never synced. A map
		// that hides nothing is only wasted. Cheap samples of each, with the real map:

		// B1. It must not match nothing (a malformed entry silently matches nothing): a mapped depot path still has files. A few are tried,
		// since the user may not be able to see anything under the first.
		List<string> found = [];
		foreach (string mappedBase in translation.Bases.Take(MaxBaseProbes))
		{
			(error, found) = await ListAsync(mappedBase + "...", variables, 1);
			if (error != null)
			{
				return $"the server rejected the limit map ({error})";
			}
			if (found.Count > 0)
			{
				break;
			}
		}
		if (found.Count == 0)
		{
			return "the limit map matched no files at all, so it was not used";
		}

		// B2. What the filter includes must still come back. A path this user can't see (for example one protections deny) shows nothing
		// either way, so it is skipped rather than treated as a failure.
		int checkedIncludes = 0;
		for (int idx = 1; idx < entries.Count && checkedIncludes < MaxInclusionProbes; idx++)
		{
			if (entries[idx].StartsWith('-') || !IsCheapProbe(entries[idx]))
			{
				continue;
			}

			(error, found) = await ListAsync(entries[idx], null, 1);
			if (error != null || found.Count == 0)
			{
				continue;
			}

			checkedIncludes++;
			(error, List<string> mapped) = await ListAsync(entries[idx], variables, 1);
			if (error != null)
			{
				return $"the server rejected the limit map ({error})";
			}
			if (mapped.Count == 0)
			{
				return $"the limit map hides {found[0]}, which the sync filter includes";
			}
		}

		// B3. An exclusion must actually hide something (an entry the server ignores would leave the map doing nothing). Use the first of
		// a few cheap exclusions this user can see files in; if there is none, there is nothing to check.
		int triedExclusions = 0;
		for (int idx = 1; idx < entries.Count && triedExclusions < MaxExclusionProbes; idx++)
		{
			string entry = entries[idx];
			if (!entry.StartsWith('-') || !IsCheapProbe(entry[1..]) || IsPartlyRestored(entries, idx))
			{
				continue;
			}

			triedExclusions++;
			(error, found) = await ListAsync(entry[1..], null, 1);
			if (error != null || found.Count == 0)
			{
				continue;
			}

			(error, List<string> mapped) = await ListAsync(entry[1..], variables, 1);
			if (error != null)
			{
				return $"the server rejected the limit map ({error})";
			}
			if (mapped.Count > 0)
			{
				return $"the limit map does not hide {mapped[0]} although it excludes {entry[1..]}, so it would only slow the transfer down";
			}
			logger.LogDebug("Limit map: it hides {Path} as expected.", entry[1..]);
			break;
		}

		return null;
	}

	/// <summary>
	/// Whether an include after the given exclusion could bring back some of its files (one under the same folder, one for a folder that
	/// contains it, or one with a wildcard that could match anywhere), so finding files under the exclusion with the map would not mean the
	/// exclusion failed
	/// </summary>
	internal static bool IsPartlyRestored(IReadOnlyList<string> entries, int exclusionIdx)
	{
		static string Folder(string path) => path.EndsWith("...", StringComparison.Ordinal) ? path[..^3] : path;
		string folder = Folder(entries[exclusionIdx][1..]);
		return entries.Skip(exclusionIdx + 1).Any(x => !x.StartsWith('-') && (!IsCheapProbe(x)
			|| x.StartsWith(folder, StringComparison.OrdinalIgnoreCase)
			|| folder.StartsWith(Folder(x), StringComparison.OrdinalIgnoreCase)));
	}

	/// <summary>
	/// Paths that are safe and quick to probe with a 'files' query: no mid-path wildcards or masks that make the server scan everything
	/// </summary>
	internal static bool IsCheapProbe(string path)
	{
		if (path.Contains('*', StringComparison.Ordinal))
		{
			return false;
		}
		int firstWildcard = path.IndexOf("...", StringComparison.Ordinal);
		return firstWildcard == -1 || firstWildcard + 3 == path.Length;
	}

	/// <summary>
	/// Whether a depot file can be named on its own in a probe map entry. Spaces are fine: an entry takes them literally, with no quoting
	/// (quotes make it match nothing). Control characters and other whitespace make an entry silently match nothing, escaped characters
	/// and wildcards change what it names, and a double quote, backslash or trailing space can't be passed on safely.
	/// </summary>
	internal static bool IsSafeProbeFile(string depotFile)
	{
		if (!depotFile.StartsWith("//", StringComparison.Ordinal) || depotFile.Contains("...", StringComparison.Ordinal) || depotFile.EndsWith(' '))
		{
			return false;
		}
		foreach (char c in depotFile)
		{
			if (c < ' ' || c > '~' || c == '"' || c == '*' || c == '%' || c == '@' || c == '#' || c == '\\')
			{
				return false;
			}
		}
		return true;
	}
}
