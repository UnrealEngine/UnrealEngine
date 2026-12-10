// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// A mirrored changelist and the Lore revision that holds it
	/// </summary>
	/// <param name="Change">Perforce changelist number</param>
	/// <param name="Signature">Lore revision signature</param>
	/// <param name="Number">Lore revision number on the branch</param>
	public readonly record struct LoreIndexEntry(int Change, string Signature, long Number);

	/// <summary>
	/// Maps Perforce changelists to the Lore revisions that mirror them, for one branch.
	///
	/// Built by paging branch history newest-first and kept current incrementally; lookups are in memory. History costs about 1 ms per
	/// revision once the revision objects are in the local store, but 35-50 ms per revision the first time (measured on a large game mainline,
	/// 2026-10-02), so the initial build covers about a day and older changelists are added on demand with <see cref="ExtendAsync"/>.
	/// "CL N" resolves to the newest mirrored revision whose changelist is at or below N, because the mirror skips changelists whose files
	/// are all filtered out. Revision ids are cached only as a performance aid: if the branch's history no longer contains the newest
	/// indexed revision (the mirror rewrote it), the index is rebuilt.
	///
	/// A refresh far behind the branch reads only down to the changelist being synced and leaves a gap above the older entries, read
	/// later with <see cref="FillGapAsync"/>. A changelist in the gap has no answer until then (the entry below the gap would be the
	/// wrong revision). There's at most one gap; it's saved with the entries, in the same file.
	/// </summary>
	public sealed class LoreRevisionIndex
	{
		/// <summary>
		/// Reads history: (count, revision to start from or null for the latest, cancellation) -> revisions newest first
		/// </summary>
		public delegate Task<List<LoreRevision>> HistoryReader(int count, string? fromRevision, CancellationToken cancellationToken);

		/// <summary>
		/// Reads the branch's revision with this number: (number, cancellation) -> the revision, or null if it can't be read
		/// </summary>
		public delegate Task<LoreRevision?> NumberReader(long number, CancellationToken cancellationToken);

		class IndexFile
		{
			public int Version { get; set; } = CurrentVersion;
			public string? OlderHistory { get; set; }
			public List<object[]> Entries { get; set; } = new List<object[]>();

			// Signature of the newest entry below the gap, and the revision to read the gap from
			public string? GapBelow { get; set; }
			public string? GapResume { get; set; }
		}

		// Revisions found by number in history not read yet: changelist, signature, number, changelist of the next revision. In a file of
		// their own, as builds that don't know them save the index without them.
		class FoundFile
		{
			public List<object[]> Found { get; set; } = new List<object[]>();
		}

		sealed class WalkResult
		{
			// Whether the stop condition matched
			public bool Stopped { get; set; }

			// The revision the walk stopped at, if it mirrors a changelist
			public LoreIndexEntry? StoppedAt { get; set; }

			// Parent of the revision the walk stopped at
			public string? StoppedParent { get; set; }

			// Next revision to walk if the walk ended without stopping (null at the start of history)
			public string? NextRevision { get; set; }
		}

		const int CurrentVersion = 2;

		// Written only for an index with a gap, which builds that read version 2 would take for contiguous
		const int GapVersion = 3;

		readonly HistoryReader _readHistory;
		readonly NumberReader? _readByNumber;
		readonly FileReference? _file;
		readonly ILogger _logger;

		// Revisions found by number in history not read yet (the gap, or below the oldest entry), each with the changelist of the next
		// revision: it answers for the changelists from its own up to that one
		List<(LoreIndexEntry Entry, int NextChange)> _found = new List<(LoreIndexEntry, int)>();
		const int MaxFound = 64;

		// Ascending by revision number; at most one entry per changelist (the newest revision carrying it)
		List<LoreIndexEntry> _entries = new List<LoreIndexEntry>();

		// Newest revision not yet walked below the indexed range (the parent of the oldest revision walked); null at the start of history
		string? _olderHistory;

		// Index in _entries of the oldest entry above the gap (-1: no gap), and the revision to read the gap from (the parent of that entry's
		// revision, or of the oldest revision read into the gap so far)
		int _gapIndex = -1;
		string? _gapResume;

		/// <summary>
		/// Revisions requested per history call
		/// </summary>
		public int PageSize { get; init; } = 500;

		/// <summary>
		/// Revisions requested by a walk's first history call; each later call asks for twice as many, up to <see cref="PageSize"/>. Lore
		/// fetches every revision a call asks for before answering (about 200 ms each the first time on a machine), and most walks stop
		/// within the first few revisions.
		/// </summary>
		public int FirstPageSize { get; init; } = 10;

		/// <summary>
		/// Number of revisions to index when building from scratch (about a day of a busy mainline)
		/// </summary>
		public int InitialDepth { get; init; } = 2500;

		/// <summary>
		/// Maximum number of new revisions to walk in an incremental refresh before giving up and rebuilding
		/// </summary>
		public int MaxIncrementalDepth { get; init; } = 20000;

		/// <summary>
		/// A refresh with a target changelist that's more than this many revisions behind the branch reads only down to the target, leaving
		/// a gap (see <see cref="FillGapAsync"/>)
		/// </summary>
		public int MaxCatchUpDepth { get; init; } = 300;

		/// <summary>
		/// A changelist estimated more than this many revisions into history not read yet is looked up by revision number (see
		/// <see cref="FindByNumberAsync"/>) rather than by reading the history down to it
		/// </summary>
		public int MinNumberSearchDepth { get; init; } = 100;

		// Revisions walked between saves when extending into older history
		const int ExtendChunkDepth = 2500;

		/// <summary>
		/// Number of indexed changelists
		/// </summary>
		public int Count => _entries.Count;

		/// <summary>
		/// Newest indexed entry, if any
		/// </summary>
		public LoreIndexEntry? Newest => (_entries.Count > 0) ? _entries[^1] : null;

		/// <summary>
		/// Oldest indexed entry, if any
		/// </summary>
		public LoreIndexEntry? Oldest => (_entries.Count > 0) ? _entries[0] : null;

		/// <summary>
		/// All indexed entries, oldest first
		/// </summary>
		public IReadOnlyList<LoreIndexEntry> Entries => _entries;

		/// <summary>
		/// Whether the branch has history older than the oldest indexed revision that <see cref="ExtendAsync"/> can still add
		/// </summary>
		public bool HasOlderHistory => _olderHistory != null;

		/// <summary>
		/// Whether part of the branch's history between indexed entries hasn't been read yet (see <see cref="FillGapAsync"/>)
		/// </summary>
		public bool HasGap => _gapIndex >= 0;

		/// <summary>
		/// Index in <see cref="Entries"/> of the oldest entry above the gap, if there is one: the entries before it are older than the gap
		/// </summary>
		public int? GapStart => (_gapIndex >= 0) ? _gapIndex : null;

		/// <summary>
		/// Whether a changelist falls in the gap, between the newest entry below it and the oldest above it
		/// </summary>
		public bool IsInGap(int change) => _gapIndex >= 0 && change > _entries[_gapIndex - 1].Change && change < _entries[_gapIndex].Change;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="readHistory">Reads branch history</param>
		/// <param name="file">File to persist the index in, or null to keep it in memory only</param>
		/// <param name="logger">Logger</param>
		/// <param name="readByNumber">Reads a revision by number, or null to only read history</param>
		public LoreRevisionIndex(HistoryReader readHistory, FileReference? file, ILogger logger, NumberReader? readByNumber = null)
		{
			_readHistory = readHistory;
			_readByNumber = readByNumber;
			_file = file;
			_logger = logger;
		}

		/// <summary>
		/// Creates an index that reads history for a branch through a Lore instance (typically a bare monitor instance)
		/// </summary>
		public static LoreRevisionIndex Create(LoreCli monitor, string branch, FileReference? file, ILogger logger)
		{
			async Task<LoreRevision?> ReadByNumberAsync(long number, CancellationToken cancellationToken)
			{
				try
				{
					(LoreRevision revision, _) = await monitor.GetRevisionInfoAsync($"{branch}@{number}", false, cancellationToken);
					return revision;
				}
				catch (LoreException ex)
				{
					logger.LogDebug("Lore revision {Branch}@{Number} couldn't be read: {Message}", branch, number, ex.Message);
					return null;
				}
			}

			// The first page starts at the branch's latest revision on the server; later pages continue from a known signature
			return new LoreRevisionIndex((count, fromRevision, cancellationToken) => monitor.GetHistoryAsync(count, (fromRevision == null) ? branch : null, fromRevision, cancellationToken, remote: fromRevision == null), file, logger, ReadByNumberAsync);
		}

		/// <summary>
		/// Loads the persisted index, if there is one. A missing or unreadable file leaves the index empty.
		/// </summary>
		public async Task LoadAsync(CancellationToken cancellationToken)
		{
			if (_file == null || !FileReference.Exists(_file))
			{
				return;
			}

			try
			{
				byte[] data = await FileReference.ReadAllBytesAsync(_file, cancellationToken);
				IndexFile? indexFile = JsonSerializer.Deserialize<IndexFile>(data);
				if (indexFile == null || (indexFile.Version != CurrentVersion && indexFile.Version != GapVersion))
				{
					return;
				}

				List<LoreIndexEntry> entries = new List<LoreIndexEntry>(indexFile.Entries.Count);
				foreach (object[] item in indexFile.Entries)
				{
					if (item.Length == 3 && item[0] is JsonElement change && item[1] is JsonElement signature && item[2] is JsonElement number)
					{
						entries.Add(new LoreIndexEntry(change.GetInt32(), signature.GetString() ?? String.Empty, number.GetInt64()));
					}
				}
				int gapIndex = -1;
				if (indexFile.GapBelow != null || indexFile.GapResume != null)
				{
					int below = entries.FindIndex(x => x.Signature == indexFile.GapBelow);
					if (below < 0 || below + 1 >= entries.Count || indexFile.GapResume == null)
					{
						// Without its gap the entries would answer for changelists they don't cover
						_logger.LogWarning("Lore revision index {File} has an inconsistent gap; rebuilding", _file);
						return;
					}
					gapIndex = below + 1;
				}
				_entries = entries;
				_olderHistory = indexFile.OlderHistory;
				_gapIndex = gapIndex;
				_gapResume = (gapIndex >= 0) ? indexFile.GapResume : null;
				_found = await ReadFoundAsync(cancellationToken);
			}
			catch (Exception ex) when (ex is IOException or JsonException or InvalidOperationException or FormatException)
			{
				_logger.LogWarning(ex, "Unable to read Lore revision index {File}; rebuilding", _file);
				_entries = new List<LoreIndexEntry>();
				_olderHistory = null;
				_found = new List<(LoreIndexEntry, int)>();
				ClearGap();
			}
		}

		FileReference? FoundFilePath => (_file == null) ? null : new FileReference(_file.FullName + ".found");

		async Task<List<(LoreIndexEntry, int)>> ReadFoundAsync(CancellationToken cancellationToken)
		{
			List<(LoreIndexEntry, int)> found = new List<(LoreIndexEntry, int)>();
			FileReference? file = FoundFilePath;
			if (file == null || !FileReference.Exists(file))
			{
				return found;
			}
			try
			{
				FoundFile? foundFile = JsonSerializer.Deserialize<FoundFile>(await FileReference.ReadAllBytesAsync(file, cancellationToken));
				foreach (object[] item in foundFile?.Found ?? new List<object[]>())
				{
					if (item.Length == 4 && item[0] is JsonElement change && item[1] is JsonElement signature && item[2] is JsonElement number && item[3] is JsonElement nextChange)
					{
						found.Add((new LoreIndexEntry(change.GetInt32(), signature.GetString() ?? String.Empty, number.GetInt64()), nextChange.GetInt32()));
					}
				}
			}
			catch (Exception ex) when (ex is IOException or JsonException or InvalidOperationException or FormatException)
			{
				_logger.LogDebug(ex, "Couldn't read {File}; revisions found by number are looked up again.", file);
			}
			return found;
		}

		// Shared like the index: merged with what another process saved meanwhile, and a save that loses a race is skipped
		async Task SaveFoundAsync(CancellationToken cancellationToken)
		{
			FileReference? file = FoundFilePath;
			if (file == null)
			{
				return;
			}
			foreach ((LoreIndexEntry entry, int nextChange) in await ReadFoundAsync(cancellationToken))
			{
				if (!_found.Any(x => x.Entry.Signature == entry.Signature))
				{
					_found.Insert(0, (entry, nextChange));
				}
			}
			while (_found.Count > MaxFound)
			{
				_found.RemoveAt(0);
			}
			FoundFile foundFile = new FoundFile { Found = _found.Select(x => new object[] { x.Entry.Change, x.Entry.Signature, x.Entry.Number, x.NextChange }).ToList() };
			FileReference tempFile = new FileReference($"{file.FullName}.{Guid.NewGuid():N}.tmp");
			try
			{
				DirectoryReference.CreateDirectory(file.Directory);
				await FileReference.WriteAllBytesAsync(tempFile, JsonSerializer.SerializeToUtf8Bytes(foundFile), cancellationToken);
				FileReference.Move(tempFile, file, true);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				_logger.LogDebug(ex, "Couldn't save {File} ({Message}).", file, ex.Message);
				FileUtils.ForceDeleteFile(tempFile);
			}
		}

		/// <summary>
		/// Brings the index up to date with the branch's latest revision. Returns the number of changelists added.
		/// </summary>
		public Task<int> RefreshAsync(CancellationToken cancellationToken) => RefreshAsync(null, cancellationToken);

		/// <summary>
		/// Brings the index up to date with the branch's latest revision. Returns the number of changelists added.
		/// </summary>
		/// <param name="targetChange">Changelist about to be looked up, eg. the one being synced. If the index is more than
		/// <see cref="MaxCatchUpDepth"/> revisions behind, only the revisions down to it are read (down to the latest one if it's already
		/// indexed), and the rest is left as a gap.</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public async Task<int> RefreshAsync(int? targetChange, CancellationToken cancellationToken)
		{
			LoreIndexEntry? newest = Newest;
			if (newest == null)
			{
				await RebuildAsync(cancellationToken);
				return _entries.Count;
			}

			// Walk back from the latest revision until we reach the newest indexed one, or the target when far behind (revision numbers
			// count the revisions along the branch, so the first one read says how far)
			string newestSignature = newest.Value.Signature;
			int newestChange = newest.Value.Change;
			long newestNumber = newest.Value.Number;
			long? latestNumber = null;
			bool StopAt(LoreRevision revision)
			{
				latestNumber ??= revision.Number;
				if (revision.Signature == newestSignature)
				{
					return true;
				}
				if (targetChange == null || latestNumber.Value - newestNumber <= MaxCatchUpDepth || !revision.Changelist.HasValue || revision.Changelist.Value <= newestChange)
				{
					return false;
				}
				if (revision.Changelist.Value <= targetChange.Value || targetChange.Value <= newestChange)
				{
					return true;
				}

				// Far above the target: it's looked up by number in the gap left below (FindByNumberAsync) rather than read down to
				double estimate = newestNumber + (revision.Number - newestNumber) * ((double)(targetChange.Value - newestChange) / Math.Max(1, revision.Changelist.Value - newestChange));
				return _readByNumber != null && revision.Number - estimate > MinNumberSearchDepth;
			}

			List<LoreIndexEntry> added = new List<LoreIndexEntry>();
			WalkResult walk = await WalkHistoryAsync(null, MaxIncrementalDepth, added.Add, StopAt, cancellationToken);
			if (!walk.Stopped)
			{
				_logger.LogInformation("Lore branch history no longer contains indexed revision {Revision} (CL {Change}); rebuilding the revision index", newestSignature, newest.Value.Change);
				await RebuildAsync(cancellationToken);
				return _entries.Count;
			}

			bool joined = walk.StoppedAt?.Signature == newestSignature;
			if (!joined)
			{
				added.Add(walk.StoppedAt!.Value);
				if (walk.StoppedParent == null)
				{
					// History starts above the indexed entries, so they aren't in it
					_logger.LogInformation("Lore branch history no longer contains indexed revision {Revision} (CL {Change}); rebuilding the revision index", newestSignature, newest.Value.Change);
					await RebuildAsync(cancellationToken);
					return _entries.Count;
				}
				StartGap(walk.StoppedParent);
				_logger.LogInformation("Lore revision index: read the {Count} newest revisions, down to CL {Change}; the {Gap:N0} older ones since CL {Newest} are read later.", added.Count, walk.StoppedAt!.Value.Change, walk.StoppedAt!.Value.Number - newestNumber - 1, newestChange);
			}

			if (added.Count > 0)
			{
				added.Reverse();
				foreach (LoreIndexEntry entry in added)
				{
					AddNewest(entry);
				}
				await SaveAsync(cancellationToken);
			}
			return added.Count;
		}

		// Starts a gap above the current entries, to be read from the given revision. With a gap there already, the entries below it go
		// (one gap at most), and that gap becomes the start of the unread older history.
		void StartGap(string resume)
		{
			if (_gapIndex >= 0)
			{
				_entries = _entries.GetRange(_gapIndex, _entries.Count - _gapIndex);
				_olderHistory = _gapResume;
			}
			_gapIndex = _entries.Count;
			_gapResume = resume;
		}

		void ClearGap()
		{
			_gapIndex = -1;
			_gapResume = null;
		}

		/// <summary>
		/// Reads the gap a refresh left (see <see cref="RefreshAsync(int?, CancellationToken)"/>), newest first, until it's closed, it covers
		/// <paramref name="change"/>, or <paramref name="maxDepth"/> revisions have been read. Saved after each chunk, so a walk that fails
		/// or is cancelled keeps what it read.
		/// </summary>
		/// <param name="change">Changelist to cover, or null to read the whole gap</param>
		/// <param name="maxDepth">Most revisions to read</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public async Task FillGapAsync(int? change, int maxDepth, CancellationToken cancellationToken)
		{
			Stopwatch timer = Stopwatch.StartNew();
			int walked = 0;
			while (_gapIndex >= 0 && walked < maxDepth && (change == null || IsInGap(change.Value)))
			{
				LoreIndexEntry below = _entries[_gapIndex - 1];
				string resume = _gapResume!;
				int depth = Math.Min(ExtendChunkDepth, maxDepth - walked);

				// Stops at the entries below the gap (by changelist too: the mirror never goes back), or at the changelist to cover
				List<LoreIndexEntry> found = new List<LoreIndexEntry>();
				WalkResult walk = await WalkHistoryAsync(resume, depth, found.Add, revision => revision.Signature == below.Signature || (revision.Changelist.HasValue && (revision.Changelist.Value <= below.Change || (change != null && revision.Changelist.Value <= change.Value))), cancellationToken, walked, timer);
				bool joined = walk.Stopped && walk.StoppedAt != null && walk.StoppedAt.Value.Change <= below.Change;
				if (walk.Stopped && walk.StoppedAt != null && (!joined || (walk.StoppedAt.Value.Change == below.Change && walk.StoppedAt.Value.Number > below.Number)))
				{
					// The revision covering the changelist; or a newer revision of the changelist below the gap, which holds its complete state
					found.Add(walk.StoppedAt.Value);
				}
				found.Reverse();

				List<LoreIndexEntry> older = _entries.GetRange(0, _gapIndex);
				List<LoreIndexEntry> newer = _entries.GetRange(_gapIndex, _entries.Count - _gapIndex);
				_entries = new List<LoreIndexEntry>(older.Count + found.Count + newer.Count);
				foreach (LoreIndexEntry entry in older)
				{
					AddNewest(entry);
				}
				int gapIndex = _entries.Count;
				foreach (LoreIndexEntry entry in found.Concat(newer))
				{
					AddNewest(entry);
				}

				if (joined)
				{
					ClearGap();
				}
				else if (walk.Stopped)
				{
					_gapIndex = gapIndex;
					_gapResume = walk.StoppedParent;
				}
				else if (walk.NextRevision == null || walk.NextRevision == resume)
				{
					// History ended without reaching the entries below the gap, so they aren't in it
					_logger.LogInformation("Lore branch history below CL {Change} doesn't reach indexed CL {Below}; dropping the older entries", _entries[gapIndex].Change, below.Change);
					_entries = _entries.GetRange(gapIndex, _entries.Count - gapIndex);
					_olderHistory = null;
					ClearGap();
				}
				else
				{
					_gapIndex = gapIndex;
					_gapResume = walk.NextRevision;
				}
				await SaveAsync(cancellationToken);
				walked += depth;
			}
		}

		/// <summary>
		/// Rebuilds the index from the latest revision back <see cref="InitialDepth"/> revisions
		/// </summary>
		public async Task RebuildAsync(CancellationToken cancellationToken)
		{
			_logger.LogInformation("Building the index of which Lore revision mirrors each changelist (about {Depth:N0} revisions; can take minutes the first time on a machine)...", InitialDepth);
			List<LoreIndexEntry> collected = new List<LoreIndexEntry>();
			WalkResult walk = await WalkHistoryAsync(null, InitialDepth, collected.Add, null, cancellationToken);

			collected.Reverse();
			_entries = new List<LoreIndexEntry>(collected.Count);
			foreach (LoreIndexEntry entry in collected)
			{
				AddNewest(entry);
			}
			_olderHistory = walk.NextRevision;
			_found = new List<(LoreIndexEntry, int)>();
			ClearGap();
			await SaveAsync(cancellationToken);
			if (FoundFilePath != null && FileReference.Exists(FoundFilePath))
			{
				FileUtils.ForceDeleteFile(FoundFilePath);
			}
		}

		/// <summary>
		/// Extends the index into older history until it covers <paramref name="change"/> (an indexed changelist at or below it), the start
		/// of history is reached, or <paramref name="maxDepth"/> more revisions have been walked. Returns whether the changelist is covered.
		/// </summary>
		public async Task<bool> ExtendAsync(int change, int maxDepth, CancellationToken cancellationToken)
		{
			if (_entries.Count == 0)
			{
				await RebuildAsync(cancellationToken);
			}
			if (_entries.Count > 0 && _entries[0].Change <= change)
			{
				return !IsInGap(change);
			}
			if (_olderHistory == null)
			{
				return false;
			}

			_logger.LogInformation("Extending the Lore revision index {Target}{From} (can take minutes for older changelists)...", (change > 0) ? $"back to CL {change}" : "into older history", (_entries.Count > 0) ? $" from CL {_entries[0].Change}" : "");

			// Saved after each chunk, so a walk that fails or is cancelled keeps what it read
			Stopwatch timer = Stopwatch.StartNew();
			int walked = 0;
			while (walked < maxDepth && _olderHistory != null)
			{
				int depth = Math.Min(ExtendChunkDepth, maxDepth - walked);
				string? chunkStart = _olderHistory;
				List<LoreIndexEntry> older = new List<LoreIndexEntry>();
				WalkResult walk = await WalkHistoryAsync(_olderHistory, depth, older.Add, revision => revision.Changelist.HasValue && revision.Changelist.Value <= change, cancellationToken, walked, timer);
				if (walk.Stopped && walk.StoppedAt != null)
				{
					// Include the revision we stopped at; it is the one that covers the changelist
					older.Add(walk.StoppedAt.Value);
				}

				older.Reverse();
				List<LoreIndexEntry> merged = new List<LoreIndexEntry>(older.Count + _entries.Count);
				List<LoreIndexEntry> current = _entries;
				string? aboveGap = (_gapIndex >= 0) ? current[_gapIndex].Signature : null;
				_entries = merged;
				foreach (LoreIndexEntry entry in older)
				{
					AddNewest(entry);
				}
				foreach (LoreIndexEntry entry in current)
				{
					AddNewest(entry);
				}
				if (aboveGap != null)
				{
					_gapIndex = _entries.FindIndex(x => x.Signature == aboveGap);
				}
				_olderHistory = walk.Stopped ? walk.StoppedParent : walk.NextRevision;
				await SaveAsync(cancellationToken);

				walked += depth;
				if (walk.Stopped || _olderHistory == chunkStart)
				{
					break;
				}
			}
			return _entries.Count > 0 && _entries[0].Change <= change && !IsInGap(change);
		}

		/// <summary>
		/// Looks up a changelist in history not read yet (the gap, or below the oldest entry) by revision number rather than by reading the
		/// history down to it: revision numbers count the revisions along the branch and the mirror writes changelists in order, so the newest
		/// revision at or below the changelist takes a few lookups (interpolating, halving when that doesn't narrow it enough), each about a
		/// second to a few, where history costs about 200 ms per revision the first time. Each lookup is checked against those rules and
		/// anything unexpected gives up, so history answers instead. Not used close to read history, where reading it is as quick.
		/// Returns whether the changelist was found.
		/// </summary>
		public async Task<bool> FindByNumberAsync(int change, CancellationToken cancellationToken)
		{
			if (_readByNumber == null || _entries.Count < 2 || IsNewerThanMirror(change) || TryGetAtOrBefore(change, out _))
			{
				return false;
			}

			Stopwatch timer = Stopwatch.StartNew();
			int lookups = 0;

			// The mirrored revision at this number or the nearest below it, down to (not including) a number known already: (true, entry), or
			// (true, null) if none of those has a changelist; (false, _) if a revision can't be read, isn't the one asked for, or too many in a
			// row have no changelist
			async Task<(bool Ok, LoreIndexEntry? Entry)> ReadMirroredAsync(long number, long known)
			{
				for (long next = number; next > known && next > number - 8; next--)
				{
					lookups++;
					LoreRevision? revision = await _readByNumber(next, cancellationToken);
					if (revision == null || revision.Number != next)
					{
						return (false, null);
					}
					if (revision.Changelist.HasValue)
					{
						return (true, new LoreIndexEntry(revision.Changelist.Value, revision.Signature, revision.Number));
					}
				}
				return (number - known <= 8) ? (true, null) : (false, null);
			}

			bool GiveUp(string reason)
			{
				_logger.LogInformation("Lore revision index: couldn't look up CL {Change} by revision number ({Reason}); reading history instead.", change, reason);
				return false;
			}

			// Changelists per revision across the indexed range, to estimate how far down a changelist is
			double changesPerRevision = (double)(_entries[^1].Change - _entries[0].Change) / Math.Max(1, _entries[^1].Number - _entries[0].Number);

			LoreIndexEntry low;
			LoreIndexEntry high;
			if (IsInGap(change))
			{
				low = _entries[_gapIndex - 1];
				high = _entries[_gapIndex];
				double estimate = low.Number + (high.Number - low.Number) * ((double)(change - low.Change) / Math.Max(1, high.Change - low.Change));
				if (high.Number - estimate <= MinNumberSearchDepth)
				{
					return false;
				}
			}
			else if (change < _entries[0].Change && _olderHistory != null)
			{
				high = _entries[0];
				if ((high.Change - change) / Math.Max(changesPerRevision, 0.001) <= MinNumberSearchDepth)
				{
					return false;
				}

				// Nothing known below: step down twice as far each time until a revision is at or below the changelist
				LoreIndexEntry? below = null;
				for (long step = MinNumberSearchDepth; below == null; step *= 2)
				{
					long number = Math.Max(1, high.Number - step);
					(bool ok, LoreIndexEntry? probe) = await ReadMirroredAsync(number, 0);
					if (!ok || probe == null || probe.Value.Change > high.Change)
					{
						return GiveUp("unexpected revision below the index");
					}
					if (probe.Value.Change <= change)
					{
						below = probe;
					}
					else if (number == 1)
					{
						return false;
					}
					else
					{
						high = probe.Value;
					}
				}
				low = below.Value;
			}
			else
			{
				return false;
			}

			// Narrow down to adjacent mirrored revisions: low at or below the changelist, high above it. Numbers from low up to lowNumber are
			// known to have no other changelist.
			long lowNumber = low.Number;
			bool halve = false;
			while (high.Number - lowNumber > 1)
			{
				if (lookups > 100)
				{
					return GiveUp("too many lookups");
				}
				long span = high.Number - lowNumber;
				long guess = halve ? lowNumber + (span / 2) : lowNumber + (long)(span * ((double)(change - low.Change) / Math.Max(1, high.Change - low.Change)));
				guess = Math.Clamp(guess, lowNumber + 1, high.Number - 1);

				(bool ok, LoreIndexEntry? probe) = await ReadMirroredAsync(guess, lowNumber);
				if (!ok)
				{
					return GiveUp($"revision {guess} couldn't be read as expected");
				}
				if (probe == null)
				{
					lowNumber = guess;
				}
				else if (probe.Value.Change < low.Change || probe.Value.Change > high.Change)
				{
					return GiveUp($"revision {probe.Value.Number} has CL {probe.Value.Change}, out of order");
				}
				else if (probe.Value.Change <= change)
				{
					low = probe.Value;
					lowNumber = guess;
				}
				else
				{
					high = probe.Value;
				}
				halve = (high.Number - lowNumber) * 2 > span;
			}

			_found.RemoveAll(x => x.Entry.Signature == low.Signature);
			_found.Add((low, high.Change));
			await SaveFoundAsync(cancellationToken);
			_logger.LogInformation("Lore revision index: CL {Change} is revision {Number} (CL {Mirrored}), found by revision number in {Time:n1}s ({Lookups} lookups).", change, low.Number, low.Change, timer.Elapsed.TotalSeconds, lookups);
			return true;
		}

		/// <summary>
		/// Walks history newest-first from <paramref name="fromRevision"/> (or the latest revision), reporting mirrored revisions, until
		/// <paramref name="stopAt"/> matches, <paramref name="maxDepth"/> revisions have been walked, or history ends.
		/// </summary>
		async Task<WalkResult> WalkHistoryAsync(string? fromRevision, int maxDepth, Action<LoreIndexEntry> onEntry, Func<LoreRevision, bool>? stopAt, CancellationToken cancellationToken, int progressBase = 0, Stopwatch? progressTimer = null)
		{
			WalkResult result = new WalkResult();
			string? nextRevision = fromRevision;
			bool first = true;
			int depth = 0;
			int? oldestChange = null;
			Stopwatch timer = progressTimer ?? Stopwatch.StartNew();
			HashSet<string> seen = new HashSet<string>(StringComparer.Ordinal);
			int pageSize = Math.Min(FirstPageSize, PageSize);
			while (depth < maxDepth)
			{
				if (!first && nextRevision == null)
				{
					break;
				}
				first = false;

				int count = Math.Min(pageSize, maxDepth - depth);
				pageSize = Math.Min(pageSize * 2, PageSize);
				List<LoreRevision> page = await _readHistory(count, nextRevision, cancellationToken);

				bool progressed = false;
				foreach (LoreRevision revision in page)
				{
					if (!seen.Add(revision.Signature))
					{
						continue;
					}
					progressed = true;

					if (stopAt != null && stopAt(revision))
					{
						result.Stopped = true;
						int? stopChange = revision.Changelist;
						result.StoppedAt = stopChange.HasValue ? new LoreIndexEntry(stopChange.Value, revision.Signature, revision.Number) : null;
						result.StoppedParent = (revision.Parents.Count > 0) ? revision.Parents[0] : null;
						return result;
					}

					int? change = revision.Changelist;
					if (change.HasValue)
					{
						onEntry(new LoreIndexEntry(change.Value, revision.Signature, revision.Number));
						oldestChange = change.Value;
					}
					nextRevision = (revision.Parents.Count > 0) ? revision.Parents[0] : null;
					depth++;
					if (depth >= maxDepth)
					{
						break;
					}
				}

				if (!progressed)
				{
					break;
				}

				// A full page means more history to read: long walks (first use on a machine, a sync far back) take minutes
				if (page.Count >= count && count == PageSize && depth < maxDepth)
				{
					_logger.LogInformation("  indexing Lore history: {Count:N0} revisions read{Back} ({Time:n0}s)...", progressBase + depth,(oldestChange != null) ? $", back to CL {oldestChange}" : "", timer.Elapsed.TotalSeconds);
				}
			}
			result.NextRevision = nextRevision;
			return result;
		}

		void AddNewest(LoreIndexEntry entry)
		{
			// Several revisions can carry the same changelist (the mirror's initial import splits a large changelist into batches);
			// the newest one holds the complete state.
			if (_entries.Count > 0 && _entries[^1].Change == entry.Change)
			{
				if (entry.Number > _entries[^1].Number)
				{
					_entries[^1] = entry;
				}
			}
			else if (_entries.Count == 0 || _entries[^1].Change < entry.Change)
			{
				_entries.Add(entry);
			}
			else
			{
				_logger.LogDebug("Ignoring out-of-order changelist {Change} at revision {Number} (newest indexed is CL {Newest})", entry.Change, entry.Number, _entries[^1].Change);
			}
		}

		async Task SaveAsync(CancellationToken cancellationToken)
		{
			if (_file == null)
			{
				return;
			}

			IndexFile indexFile = new IndexFile { OlderHistory = _olderHistory };
			if (_gapIndex >= 0)
			{
				indexFile.Version = GapVersion;
				indexFile.GapBelow = _entries[_gapIndex - 1].Signature;
				indexFile.GapResume = _gapResume;
			}
			foreach (LoreIndexEntry entry in _entries)
			{
				indexFile.Entries.Add(new object[] { entry.Change, entry.Signature, entry.Number });
			}

			// The index is shared by every workspace of the repository (one monitor instance, D5), so two tabs, or the GUI and the command
			// line, can save it at once: each writes its own temp file, and a save that loses the race (the file is being replaced or read) is
			// skipped, as the index in memory is still right and the next save writes it
			FileReference tempFile = new FileReference($"{_file.FullName}.{Guid.NewGuid():N}.tmp");
			try
			{
				DirectoryReference.CreateDirectory(_file.Directory);
				await FileReference.WriteAllBytesAsync(tempFile, JsonSerializer.SerializeToUtf8Bytes(indexFile), cancellationToken);
				FileReference.Move(tempFile, _file, true);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				_logger.LogDebug(ex, "Couldn't save the changelist index {File} ({Message}); the next update saves it.", _file, ex.Message);
				FileUtils.ForceDeleteFile(tempFile);
			}
		}

		/// <summary>
		/// Finds the revision mirroring exactly this changelist
		/// </summary>
		public bool TryGetExact(int change, out LoreIndexEntry entry)
		{
			int index = FindAtOrBefore(change);
			if (index >= 0 && _entries[index].Change == change)
			{
				entry = _entries[index];
				return true;
			}
			if (TryGetFound(change, out entry) && entry.Change == change)
			{
				return true;
			}
			entry = default;
			return false;
		}

		bool TryGetFound(int change, out LoreIndexEntry entry)
		{
			foreach ((LoreIndexEntry found, int nextChange) in _found)
			{
				if (found.Change <= change && change < nextChange)
				{
					entry = found;
					return true;
				}
			}
			entry = default;
			return false;
		}

		/// <summary>
		/// Finds the newest indexed revision whose changelist is at or below <paramref name="change"/>. Fails if the changelist is older
		/// than everything indexed, or in the gap; call <see cref="ExtendAsync"/> or <see cref="FillGapAsync"/> first for those.
		/// </summary>
		public bool TryGetAtOrBefore(int change, out LoreIndexEntry entry)
		{
			int index = IsInGap(change) ? -1 : FindAtOrBefore(change);
			if (index >= 0)
			{
				entry = _entries[index];
				return true;
			}
			return TryGetFound(change, out entry);
		}

		/// <summary>
		/// Whether a changelist is newer than everything mirrored so far (the mirror hasn't caught up yet)
		/// </summary>
		public bool IsNewerThanMirror(int change) => _entries.Count > 0 && change > _entries[^1].Change;

		int FindAtOrBefore(int change)
		{
			int lo = 0;
			int hi = _entries.Count - 1;
			int result = -1;
			while (lo <= hi)
			{
				int mid = lo + ((hi - lo) / 2);
				if (_entries[mid].Change <= change)
				{
					result = mid;
					lo = mid + 1;
				}
				else
				{
					hi = mid - 1;
				}
			}
			return result;
		}
	}
}
