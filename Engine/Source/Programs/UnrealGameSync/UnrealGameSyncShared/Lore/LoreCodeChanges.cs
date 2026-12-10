// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// Finds the last code change at or before a changelist from the mirror's history, with the rule UGS applies in Perforce mode: the
	/// newest change that touches the sync paths and contains a code file (anywhere). Perforce mode gets the changes from <c>p4 changes</c>
	/// and their files from <c>p4 describe</c>; here each mirrored revision's delta is read once (<c>lore revision info --delta</c>, about
	/// 0.3 s) and the outcome is cached in the shared store, so a revision is only ever looked at once per configuration.
	/// </summary>
	public sealed class LoreCodeChangeFinder
	{
		/// <summary>
		/// Reads the repository-relative paths of the files a revision changed (both sides of a move)
		/// </summary>
		public delegate Task<IReadOnlyList<string>> DeltaReader(string signature, CancellationToken cancellationToken);

		class CacheFile
		{
			public int Version { get; set; } = 1;
			public string ConfigHash { get; set; } = String.Empty;
			public Dictionary<string, bool> Revisions { get; set; } = new Dictionary<string, bool>();
		}

		const int MaxCachedRevisions = 50000;

		readonly DeltaReader _readDelta;
		readonly FileFilter _syncPathFilter;
		readonly Func<string, bool> _isCodeFile;
		readonly string _depotPrefix;
		readonly string _configHash;
		readonly FileReference? _cacheFile;
		readonly ILogger _logger;
		Dictionary<string, bool>? _cache;
		bool _cacheChanged;

		/// <summary>
		/// Number of revision deltas read by the last <see cref="FindAsync"/>
		/// </summary>
		public int DeltasRead { get; private set; }

		/// <summary>
		/// Most revision deltas one search reads before giving up (revisions already classified are free). Reading a delta takes from 0.3 s
		/// to several seconds, and a branch with little code (or a sync below a long run of content changes) could otherwise read thousands.
		/// </summary>
		public int MaxDeltasRead { get; init; } = 200;

		/// <summary>
		/// Longest one search runs before giving up
		/// </summary>
		public TimeSpan MaxSearchTime { get; init; } = TimeSpan.FromSeconds(90);

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="readDelta">Reads a revision's changed files</param>
		/// <param name="relativeSyncPaths">Sync paths relative to the stream root (eg. "/Engine/...", "/*"), from WorkspaceUpdate.GetRelativeSyncPaths</param>
		/// <param name="depotPrefix">The stream (eg. //Depot/Main): code rules are matched against depot paths, as in Perforce mode</param>
		/// <param name="codeRules">The project's code filter rules (Perforce.CodeFilter)</param>
		/// <param name="cacheDir">Folder for the cache of classified revisions, or null for none</param>
		/// <param name="cacheName">Name for the cache file; the configuration's hash is appended, as the outcome depends on it</param>
		/// <param name="logger">Logger</param>
		public LoreCodeChangeFinder(DeltaReader readDelta, IEnumerable<string> relativeSyncPaths, string depotPrefix, IEnumerable<string> codeRules, DirectoryReference? cacheDir, string cacheName, ILogger logger)
		{
			_readDelta = readDelta;
			_depotPrefix = depotPrefix.TrimEnd('/');
			_logger = logger;

			List<string> syncPaths = relativeSyncPaths.ToList();
			_syncPathFilter = new FileFilter(FileFilterType.Exclude);
			foreach (string syncPath in syncPaths)
			{
				_syncPathFilter.Include(syncPath);
			}

			// Same classification as Utility.EnumerateChangeDetails
			List<string> rules = codeRules.ToList();
			if (rules.Count > 0)
			{
				FileFilter filter = new FileFilter(PerforceUtils.CodeExtensions.Select(x => $"*{x}"));
				foreach (string rule in rules)
				{
					filter.AddRule(rule);
				}
				_isCodeFile = filter.Matches;
			}
			else
			{
				_isCodeFile = PerforceChangeDetails.IsCodeFile;
			}

			StringBuilder config = new StringBuilder();
			config.AppendLine($"Stream: {_depotPrefix}");
			foreach (string syncPath in syncPaths)
			{
				config.AppendLine($"Sync: {syncPath}");
			}
			foreach (string rule in rules)
			{
				config.AppendLine($"Rule: {rule}");
			}
			_configHash = Sha1Hash.Compute(Encoding.UTF8.GetBytes(config.ToString())).ToString();
			_cacheFile = (cacheDir == null) ? null : FileReference.Combine(cacheDir, $"{cacheName}.codechanges-{_configHash.Substring(0, 12)}.json");
		}

		/// <summary>
		/// Creates a finder that reads deltas through the session's monitor instance and caches results next to the changelist index
		/// </summary>
		public static LoreCodeChangeFinder Create(LoreSession session, IEnumerable<string> relativeSyncPaths, string streamName, IEnumerable<string> codeRules, ILogger logger)
		{
			async Task<IReadOnlyList<string>> ReadDeltaAsync(string signature, CancellationToken cancellationToken)
			{
				(LoreRevision _, List<LoreDeltaEntry> delta) = await session.Monitor.GetRevisionInfoAsync(signature, true, cancellationToken);
				List<string> files = new List<string>();
				foreach (LoreDeltaEntry entry in delta.Where(x => x.IsFile))
				{
					files.Add(entry.Path);
					if (entry.FromPath != null)
					{
						files.Add(entry.FromPath);
					}
				}
				return files;
			}

			string cacheName = $"{LoreSync.GetRepositoryKey(session.Settings.Remote)}-{session.Settings.Branch}";
			return new LoreCodeChangeFinder(ReadDeltaAsync, relativeSyncPaths, streamName, codeRules, LoreSync.GetMonitorRoot(session.StoreDir), cacheName, logger);
		}

		/// <summary>
		/// Whether a change with these files counts as a code change: it touches the sync paths and contains a code file
		/// </summary>
		/// <param name="files">Repository-relative paths of the changed files</param>
		public bool IsCodeChange(IEnumerable<string> files)
		{
			bool touchesSyncPaths = false;
			bool containsCode = false;
			foreach (string file in files)
			{
				string relativePath = "/" + file.TrimStart('/');
				touchesSyncPaths |= _syncPathFilter.Matches(relativePath);
				containsCode |= _isCodeFile(_depotPrefix + relativePath);
				if (touchesSyncPaths && containsCode)
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// Finds the newest code change at or before <paramref name="maxChange"/>. When the search reaches the oldest indexed revision, older
		/// history is added to the index a page at a time (a new store's index starts at the takeover's changelist, so a backward sync
		/// otherwise finds nothing). Returns null if there's none in the mirror's history, or none within <see cref="MaxDeltasRead"/> and
		/// <see cref="MaxSearchTime"/>. Read in full only when Perforce can't answer (Perforce's history isn't limited to the mirror's, and it
		/// answers in one query); from the cache alone before asking Perforce.
		/// </summary>
		/// <param name="index">The mirror branch's changelist index</param>
		/// <param name="maxChange">Changelist being synced</param>
		/// <param name="minChange">A known code change at or below maxChange (the workspace's current code change when syncing forward), which bounds the search</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="cachedOnly">Answer only from revisions already classified: null at the first one that isn't, or at the end of the index</param>
		public async Task<int?> FindAsync(LoreRevisionIndex index, int maxChange, int? minChange, CancellationToken cancellationToken, bool cachedOnly = false)
		{
			await LoadCacheAsync(cancellationToken);
			DeltasRead = 0;
			Stopwatch timer = Stopwatch.StartNew();
			try
			{
				if (index.IsInGap(maxChange))
				{
					if (cachedOnly)
					{
						return null;
					}
					await index.FillGapAsync(maxChange, Int32.MaxValue, cancellationToken);
				}
				IReadOnlyList<LoreIndexEntry> entries = index.Entries;
				int idx = FindLastAtOrBefore(entries, maxChange);

				// History is read as the search goes down: a few revisions first, then twice as many each time. The code change is usually close,
				// and Lore fetches every revision a read asks for before answering (about 200 ms each the first time).
				int readDepth = Math.Min(index.FirstPageSize, index.PageSize);
				for (; ; )
				{
					for (; idx >= 0; idx--)
					{
						// Stepping below the gap would skip its revisions: they're read first
						if (index.GapStart == idx + 1 && idx + 1 < entries.Count && entries[idx + 1].Change <= maxChange)
						{
							if (cachedOnly)
							{
								return null;
							}
							int above = entries[idx + 1].Change;
							await index.FillGapAsync(null, readDepth, cancellationToken);
							readDepth = Math.Min(readDepth * 2, index.PageSize);
							entries = index.Entries;
							idx = FindLastAtOrBefore(entries, above - 1) + 1;
							continue;
						}
						LoreIndexEntry entry = entries[idx];
						if (minChange != null && entry.Change <= minChange.Value)
						{
							// The known code change is still the newest one
							return minChange.Value;
						}
						if (!_cache!.TryGetValue(entry.Signature, out bool isCode))
						{
							if (cachedOnly)
							{
								return null;
							}
							if (DeltasRead >= MaxDeltasRead || timer.Elapsed >= MaxSearchTime)
							{
								_logger.LogInformation("  no code change in the {Count} revisions checked back to CL {Change} ({Time:n1}s); giving up.", DeltasRead, entry.Change, timer.Elapsed.TotalSeconds);
								return null;
							}
							IReadOnlyList<string> files = await _readDelta(entry.Signature, cancellationToken);
							isCode = IsCodeChange(files);
							_cache[entry.Signature] = isCode;
							_cacheChanged = true;
							DeltasRead++;
							if ((DeltasRead % 10) == 0)
							{
								_logger.LogInformation("  checked {Count} revisions back to CL {Change} ({Time:n1}s)...", DeltasRead, entry.Change, timer.Elapsed.TotalSeconds);
							}
						}
						if (isCode)
						{
							return entry.Change;
						}
					}

					// Index the next page of older history and carry on below the previous oldest entry; stop at the start of history
					int? oldest = index.Oldest?.Change;
					if (cachedOnly && oldest != null && index.HasOlderHistory)
					{
						return null;
					}
					if (oldest == null || !index.HasOlderHistory)
					{
						if (minChange != null)
						{
							return minChange.Value;
						}
						_logger.LogInformation("  no code change in the mirror's history at or before CL {Change}.", maxChange);
						return null;
					}
					await index.ExtendAsync(0, readDepth, cancellationToken);
					readDepth = Math.Min(readDepth * 2, index.PageSize);
					_logger.LogInformation("  indexed older history back to CL {Change} to find the last code change...", index.Oldest!.Value.Change);
					entries = index.Entries;
					// Below the previous oldest entry, and at or before the target: when the target is older than every entry read so far, the
					// page just indexed can hold entries between the two, which are newer than the target
					idx = FindLastAtOrBefore(entries, Math.Min(oldest.Value - 1, maxChange));
				}
			}
			finally
			{
				await SaveCacheAsync();
			}
		}

		static int FindLastAtOrBefore(IReadOnlyList<LoreIndexEntry> entries, int change)
		{
			int lo = 0;
			int hi = entries.Count - 1;
			int result = -1;
			while (lo <= hi)
			{
				int mid = (lo + hi) / 2;
				if (entries[mid].Change <= change)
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

		async Task LoadCacheAsync(CancellationToken cancellationToken)
		{
			if (_cache != null)
			{
				return;
			}
			_cache = new Dictionary<string, bool>(StringComparer.Ordinal);
			if (_cacheFile != null && FileReference.Exists(_cacheFile))
			{
				try
				{
					byte[] data = await FileReference.ReadAllBytesAsync(_cacheFile, cancellationToken);
					CacheFile? file = JsonSerializer.Deserialize<CacheFile>(data);
					if (file != null && file.Version == 1 && file.ConfigHash == _configHash)
					{
						_cache = new Dictionary<string, bool>(file.Revisions, StringComparer.Ordinal);
					}
				}
				catch (Exception ex) when (ex is JsonException or System.IO.IOException)
				{
					_logger.LogDebug(ex, "Ignoring unreadable code change cache {File}", _cacheFile);
				}
			}
		}

		async Task SaveCacheAsync()
		{
			if (_cacheFile == null || _cache == null || !_cacheChanged)
			{
				return;
			}
			try
			{
				Dictionary<string, bool> revisions = _cache;
				if (revisions.Count > MaxCachedRevisions)
				{
					revisions = revisions.Take(MaxCachedRevisions).ToDictionary(x => x.Key, x => x.Value, StringComparer.Ordinal);
				}
				CacheFile file = new CacheFile { ConfigHash = _configHash, Revisions = revisions };
				DirectoryReference.CreateDirectory(_cacheFile.Directory);
				FileReference tempFile = new FileReference($"{_cacheFile.FullName}.{Guid.NewGuid():N}.tmp");
				await FileReference.WriteAllBytesAsync(tempFile, JsonSerializer.SerializeToUtf8Bytes(file));
				FileReference.Move(tempFile, _cacheFile, true);
				_cacheChanged = false;
			}
			catch (System.IO.IOException ex)
			{
				_logger.LogDebug(ex, "Couldn't save code change cache {File}", _cacheFile);
			}
		}
	}
}
