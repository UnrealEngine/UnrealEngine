// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using EpicGames.Perforce.Managed;
using Microsoft.Extensions.Logging;
using Microsoft.Win32.SafeHandles;

[assembly: InternalsVisibleTo("UnrealGameSyncShared.Tests")]

namespace UnrealGameSync
{
	/// <summary>
	/// Coordinates reuse of files already synced by other local branch enlistments on this
	/// machine, matched by Perforce digest, to avoid re-fetching byte-identical revisions from
	/// the server. Opt-in via UserSettings.CrossBranchCache* (see UserSettings.cs).
	/// </summary>
	public static class CrossBranchFileCache
	{
		/// <summary>
		/// Finds candidate sibling workspace roots to search for reusable files: other local
		/// branch enlistments on this machine, sourced from UGS's own recent/open project list
		/// plus any user-configured extra roots, excluding the current workspace.
		///
		/// A sibling is only useful if it has previously synced something with this feature
		/// enabled (i.e. it has a populated FileHashCache) -- branches are discovered via the
		/// nearest ancestor directory containing a .ugs folder, rather than resolving the full
		/// Perforce client view, to avoid a server round-trip per candidate on every sync.
		/// </summary>
		public static IReadOnlyList<DirectoryReference> GetCandidateSiblingRoots(UserSettings settings, DirectoryReference currentRootDir)
		{
			return GetCandidateSiblingRoots(settings.RecentProjects.Concat(settings.OpenProjects), settings.CrossBranchCacheExtraRoots, currentRootDir);
		}

		/// <summary>
		/// Core logic for <see cref="GetCandidateSiblingRoots(UserSettings, DirectoryReference)"/>,
		/// taking plain inputs instead of a <see cref="UserSettings"/> instance so it's directly
		/// testable (UserSettings has a heavy constructor tied to on-disk config parsing).
		/// </summary>
		internal static IReadOnlyList<DirectoryReference> GetCandidateSiblingRoots(IEnumerable<UserSelectedProjectSettings> projects, IEnumerable<string> extraRoots, DirectoryReference currentRootDir)
		{
			HashSet<DirectoryReference> roots = new HashSet<DirectoryReference>();

			foreach (UserSelectedProjectSettings project in projects)
			{
				// LocalPath is populated for both UserSelectedProjectType.Client (the normal case --
				// opened via a Perforce client) and .Local (opened via a raw local path with no
				// client context) -- it's the presence of LocalPath that matters here, not Type.
				// An earlier version of this check required Type == Local, which never matches a
				// project opened the ordinary way and made sibling discovery silently find nothing.
				if (project.LocalPath != null)
				{
					try
					{
						DirectoryReference? root = FindEnlistmentRoot(new FileReference(project.LocalPath));
						if (root != null)
						{
							roots.Add(root);
						}
					}
					catch (ArgumentException)
					{
						// LocalPath comes from the same hand-editable UGS config file as extraRoots
						// below; a malformed or non-normalized entry must not abort TryCreate (and with
						// it, the whole sync) any more than a malformed extra root does.
					}
				}
			}

			foreach (string extraRoot in extraRoots)
			{
				try
				{
					DirectoryReference dir = new DirectoryReference(extraRoot);
					if (DirectoryReference.Exists(dir))
					{
						roots.Add(dir);
					}
				}
				catch (ArgumentException)
				{
					// Malformed user-entered path; ignore it rather than failing the whole sync.
				}
			}

			roots.Remove(currentRootDir);

			return roots.ToList();
		}

		/// <summary>
		/// Walks up from a local file (e.g. a .uproject path from the recent projects list)
		/// looking for the enlistment root -- the first ancestor directory containing a .ugs
		/// folder written by a previous sync.
		/// </summary>
		static DirectoryReference? FindEnlistmentRoot(FileReference projectFile)
		{
			for (DirectoryReference? dir = projectFile.Directory; dir != null; dir = dir.ParentDirectory)
			{
				if (DirectoryReference.Exists(DirectoryReference.Combine(dir, ".ugs")))
				{
					return dir;
				}
			}
			return null;
		}

		/// <summary>
		/// Loads the persisted FileHashCache for each candidate sibling root (read-only; a
		/// sibling's cache is only ever written by its own workspace).
		/// </summary>
		public static List<FileHashCache> LoadSiblingCaches(IReadOnlyList<DirectoryReference> siblingRoots)
		{
			List<FileHashCache> caches = new List<FileHashCache>(siblingRoots.Count);
			foreach (DirectoryReference root in siblingRoots)
			{
				caches.Add(FileHashCache.Load(root));
			}
			return caches;
		}

		/// <summary>
		/// Finds the first sibling file matching the given digest and expected size. Only checks
		/// on-disk existence and length -- the caller must still re-hash the file's contents
		/// after copying it, to guard against a stale cache entry or a sibling that's mid-sync.
		/// </summary>
		public static FileReference? TryFindCandidate(IReadOnlyList<FileHashCache> siblingCaches, Md5Hash digest, long expectedSize)
		{
			foreach (FileHashCache cache in siblingCaches)
			{
				foreach ((FileReference path, long size) in cache.GetCandidatesForDigest(digest))
				{
					if (size != expectedSize)
					{
						continue;
					}

					FileInfo info = path.ToFileInfo();
					if (info.Exists && info.Length == expectedSize)
					{
						return path;
					}
				}
			}
			return null;
		}

		/// <summary>
		/// Identifies the server being synced from, for <see cref="FileHashCache.HashDepotFile"/>, or returns null
		/// if it can't be found out. Without it no depot path is recorded or matched, which only costs the lookups
		/// that a match would have saved. Like every other Perforce command here it has a time limit, and so runs
		/// on a connection that can be dropped: the sync connection has no hang monitor.
		/// </summary>
		/// <param name="connection">Connection to ask on; reset if the query times out or fails</param>
		/// <param name="timeout">Longest the query may take</param>
		/// <param name="cancellationToken">Cancels the query</param>
		/// <returns>The server's identity, or null if it could not be found out</returns>
		internal static async Task<string?> TryGetServerIdAsync(ReopenableConnection connection, TimeSpan timeout, CancellationToken cancellationToken)
		{
			using CancellationTokenSource infoCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			infoCts.CancelAfter(timeout);
			try
			{
				IPerforceConnection perforce = await connection.GetAsync(infoCts.Token);
				PerforceResponse<InfoRecord> response = await perforce.TryGetInfoAsync(InfoOptions.ShortOutput, infoCts.Token);
				if (response.Succeeded && !String.IsNullOrEmpty(response.Data.ServerAddress))
				{
					return $"{response.Data.ServerId}|{response.Data.ServerAddress}";
				}
			}
			catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
			{
				connection.Reset();
			}
			catch (PerforceException)
			{
				connection.Reset();
			}
			return null;
		}

		/// <summary>
		/// How long a single directory chunk's fstat scan may run before BackfillAsync gives up on
		/// it and moves on. A single fstat spanning millions of files has no built-in timeout, so a
		/// silent network interruption (VPN drop, laptop sleep) partway through can otherwise hang
		/// indefinitely; chunking bounds the damage to one chunk instead of the whole scan.
		/// </summary>
		static readonly TimeSpan BackfillChunkTimeout = TimeSpan.FromMinutes(20);

		/// <summary>
		/// The least time between two saves of the cache by BackfillAsync, which saves between directory chunks.
		/// A save rewrites the whole file, so saving after every chunk costs more and more as the cache grows.
		/// </summary>
		static readonly TimeSpan BackfillSaveInterval = TimeSpan.FromSeconds(30);

		/// <summary>
		/// Populates this workspace's FileHashCache for every file it already has synced (its
		/// have-list), without touching any file content. Needed because a branch that's already
		/// fully up to date never syncs anything on its next sync, so the incremental recording
		/// done by CrossBranchSyncSession.ResolveCandidatesAsync never runs for it -- without this,
		/// an already-synced branch could never serve as a source for its siblings. Safe to run at
		/// any time (e.g. right after enabling the feature, or via an explicit rebuild action), and
		/// safe to re-run (existing entries are simply overwritten with the same values).
		///
		/// Scans one directory chunk at a time (see <see cref="GetBackfillChunksAsync"/>) rather than
		/// a single fstat spanning the whole workspace: this bounds how much progress a stalled
		/// connection can lose (see <see cref="BackfillChunkTimeout"/>), persists the cache after
		/// every chunk so a killed/restarted run doesn't lose everything, and gives much finer-grained
		/// progress than one opaque multi-million-file command would.
		///
		/// Uses the same best-effort binary-type filter as the per-sync path rather than re-hashing
		/// every local file (which would cost as much local I/O as this feature is meant to avoid) --
		/// correctness is still guaranteed on the consuming side, since any copy made from an entry
		/// recorded here is digest-verified before being trusted (see CrossBranchSyncSession).
		/// </summary>
		public static async Task<int> BackfillAsync(IPerforceConnection perforce, ProjectInfo project, int minFileSize, ILogger logger, Action<int>? onProgress, CancellationToken cancellationToken)
		{
			FileHashCache cache = FileHashCache.Load(project.LocalRootPath);
			int count = 0;
			System.Diagnostics.Stopwatch saveTimer = System.Diagnostics.Stopwatch.StartNew();

			// Its own connection rather than the caller's, since a chunk that times out drops the
			// connection it ran on, and replaced after each timeout or failure so that the chunks after
			// it are still scanned (see ReopenableConnection).
			using ReopenableConnection connection = new ReopenableConnection(perforce);

			string? serverId = await TryGetServerIdAsync(connection, BackfillChunkTimeout, cancellationToken);

			List<string> chunkSpecs = await GetBackfillChunksAsync(connection, project.ClientRootPath, logger, cancellationToken);
			logger.LogInformation("Cross-branch cache backfill: scanning {Count} directory chunks under {Root}...", chunkSpecs.Count, project.ClientRootPath);

			for (int chunkIdx = 0; chunkIdx < chunkSpecs.Count; chunkIdx++)
			{
				string chunkSpec = chunkSpecs[chunkIdx];
				int countBeforeChunk = count;

				using CancellationTokenSource chunkCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				chunkCts.CancelAfter(BackfillChunkTimeout);

				try
				{
					// #have (not just -Ol/-Rh) is required so digest/fileSize describe the revision
					// this workspace actually has on disk, not the depot's head revision (which can
					// differ).
					// Restrict the response to only the fields actually read below -- fstat has to
					// gather (and the client has to parse/transfer) every field it returns, so limiting
					// it to what this loop uses cuts real time off a scan that can cover millions of
					// files.
					// Inside the chunk's timeout, which also stops a stalled attempt to open a connection
					IPerforceConnection perforceForChunk = await connection.GetAsync(chunkCts.Token);
					await foreach (PerforceResponse<FStatRecord> response in perforceForChunk.TryFStatAsync(-1, -1, null, "depotFile,clientFile,digest,fileSize,headType,headRev,haveRev", -1, FStatOptions.OnlyHave | FStatOptions.IncludeFileSizes, $"{chunkSpec}#have", chunkCts.Token))
					{
						if (!response.Succeeded)
						{
							continue;
						}

						FStatRecord record = response.Data;
						// Note: fstat populates ClientFile ("clientFile"), not Path ("path") -- the
						// latter is never set by this command and would silently discard every
						// record if checked.
						if (record.ClientFile == null || record.Digest == null || record.HeadType == null || record.FileSize < minFileSize)
						{
							continue;
						}

						if (!FileType.TryParse(Encoding.UTF8.GetBytes(record.HeadType), out FileType fileType) || fileType.Base != FileTypeBase.Binary)
						{
							continue;
						}

						Md5Hash digest;
						try
						{
							digest = Md5Hash.Parse(record.Digest);
						}
						catch (FormatException)
						{
							continue;
						}

						string relativePath;
						try
						{
							relativePath = PerforceUtils.GetClientRelativePath(project.LocalRootPath, new FileReference(record.ClientFile));
						}
						catch (PathTooLongException)
						{
							continue;
						}
						catch (ArgumentException)
						{
							// Not actually under the workspace root (unusual client view); skip it.
							continue;
						}

						// headType is only known to describe the synced revision when that is the head revision
						ulong depotFileHash = (serverId != null && record.DepotFile != null) ? FileHashCache.HashDepotFile(serverId, record.DepotFile) : 0;
						int typeModifiers = (record.HaveRevision == record.HeadRevision) ? (int)fileType.Modifiers : -1;
						cache.Update(relativePath, digest, record.HaveRevision, record.FileSize, DateTime.UtcNow, depotFileHash, typeModifiers);
						count++;
					}
				}
				catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
				{
					connection.Reset();
					logger.LogWarning("Cross-branch cache backfill: timed out scanning {Chunk} after {Minutes} minutes; skipping it for now (already-recorded files are unaffected).", chunkSpec, BackfillChunkTimeout.TotalMinutes);
				}
				catch (PerforceException ex)
				{
					// A hard connection/protocol failure (e.g. the server or a proxy refusing/dropping
					// the TCP connection, or the local OS running out of socket resources) throws this
					// immediately rather than hanging, so the timeout above never triggers and never
					// catches it. Confirmed in production: a WSAENOBUFS TCP failure from this exact call
					// propagated uncaught and aborted an entire sync. This is still the same best-effort
					// feature that must never fail the whole backfill over one chunk.
					connection.Reset();
					logger.LogWarning(ex, "Cross-branch cache backfill: Perforce error scanning {Chunk}; skipping it for now (already-recorded files are unaffected).", chunkSpec);
				}

				if (saveTimer.Elapsed >= BackfillSaveInterval)
				{
					cache.Save();
					saveTimer.Restart();
				}
				onProgress?.Invoke(count);
				logger.LogInformation("Cross-branch cache backfill: [{Idx}/{Total}] {Chunk} -> {Added:N0} files added ({Count:N0} total so far)", chunkIdx + 1, chunkSpecs.Count, chunkSpec, count - countBeforeChunk, count);
			}

			// A full backfill is the one place a real per-entry existence/size check is cheap
			// enough to justify (see FileHashCache.PruneMissingOrChanged) -- otherwise the cache
			// only ever grows, since a normal sync's incremental recording has no way to tell
			// "not touched this run" apart from "no longer valid".
			int prunedCount = cache.PruneMissingOrChanged();
			cache.Save();
			if (prunedCount > 0)
			{
				logger.LogInformation("Cross-branch cache backfill: removed {PrunedCount:N0} stale entries (file deleted, moved, or changed size).", prunedCount);
			}

			return count;
		}

		/// <summary>
		/// Splits the workspace's have-list into per-directory scan chunks for <see cref="BackfillAsync"/>:
		/// loose files directly under the client root, then for each top-level directory either its
		/// own loose-files chunk plus one recursive chunk per second-level subdirectory (if it has
		/// any), or one recursive chunk for the whole directory (if it's already a leaf). Two levels
		/// is a pragmatic fixed depth -- enough to turn one giant scan into dozens of independently
		/// timed-out/checkpointed pieces without a fully general recursive tree walk.
		/// </summary>
		static async Task<List<string>> GetBackfillChunksAsync(ReopenableConnection connection, string clientRootPath, ILogger logger, CancellationToken cancellationToken)
		{
			List<string> chunks = new List<string> { $"{clientRootPath}/*" };

			// Null means "the command never completed at all" (timeout or a hard PerforceException) --
			// deliberately distinct from a non-null PerforceResponseList<DirsRecord> with zero entries,
			// which is how a genuinely empty (no matching directories) result is represented, and for
			// which .Succeeded is (correctly) vacuously true via this.All(...). Returning an empty list
			// to mean "failed" would have made a hard connection failure indistinguishable from a
			// legitimate empty result -- the !response.Succeeded fallback below would never trigger.
			async Task<PerforceResponseList<DirsRecord>?> TryGetDirsWithTimeoutAsync(string spec)
			{
				// Same reasoning as every timeout elsewhere in this class: the sync connection runs
				// with EnableHangMonitor = false, so a stalled connection here would otherwise hang
				// indefinitely with no feedback, ahead of (and unprotected by) BackfillAsync's own
				// per-chunk timeout below.
				using CancellationTokenSource dirsCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				dirsCts.CancelAfter(BackfillChunkTimeout);
				try
				{
					IPerforceConnection perforce = await connection.GetAsync(dirsCts.Token);
					return await perforce.TryGetDirsAsync(DirsOptions.OnlyHave, null, spec, dirsCts.Token);
				}
				catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
				{
					// The timeout dropped the connection; without a new one, every later listing would
					// come back empty, as if there were no directories, rather than failing
					connection.Reset();
					logger.LogWarning("Cross-branch cache backfill: listing directories under {Spec} timed out after {Minutes} minutes.", spec, BackfillChunkTimeout.TotalMinutes);
					return null;
				}
				catch (PerforceException ex)
				{
					// See the same catch in BackfillAsync's fstat loop: a hard connection failure
					// throws immediately rather than hanging, so it isn't caught by the timeout above.
					connection.Reset();
					logger.LogWarning(ex, "Cross-branch cache backfill: Perforce error listing directories under {Spec}.", spec);
					return null;
				}
			}

			PerforceResponseList<DirsRecord>? topDirsResponse = await TryGetDirsWithTimeoutAsync($"{clientRootPath}/*");
			if (topDirsResponse == null || !topDirsResponse.Succeeded)
			{
				// Can't enumerate top-level directories at all (e.g. a dropped connection, or the
				// timeout above) -- fall back to one chunk covering the whole workspace rather than
				// throwing and aborting the backfill outright; BackfillAsync's own per-chunk timeout
				// still protects this from hanging if the connection is still bad.
				logger.LogWarning("Cross-branch cache backfill: couldn't list top-level directories under {Root} ({Error}); scanning the whole workspace as one chunk instead.", clientRootPath, topDirsResponse?.FirstError);
				chunks.Add($"{clientRootPath}/...");
				return chunks;
			}

			foreach (DirsRecord topDir in topDirsResponse.Data)
			{
				PerforceResponseList<DirsRecord>? subDirsResponse = await TryGetDirsWithTimeoutAsync($"{topDir.Dir}/*");
				if (subDirsResponse == null || !subDirsResponse.Succeeded)
				{
					logger.LogWarning("Cross-branch cache backfill: couldn't list subdirectories under {Dir} ({Error}); scanning it as a single chunk instead.", topDir.Dir, subDirsResponse?.FirstError);
					chunks.Add($"{topDir.Dir}/...");
					continue;
				}

				List<DirsRecord> subDirs = subDirsResponse.Data;
				if (subDirs.Count > 0)
				{
					chunks.Add($"{topDir.Dir}/*");
					chunks.AddRange(subDirs.Select(subDir => $"{subDir.Dir}/..."));
				}
				else
				{
					chunks.Add($"{topDir.Dir}/...");
				}
			}

			return chunks;
		}
	}

	/// <summary>
	/// A candidate file that may be satisfiable from a sibling branch instead of the server.
	/// </summary>
	public readonly record struct CrossBranchCandidate(string DepotFile, string RelativePath, long Size, int Revision);

	/// <summary>
	/// What a sibling's cache recorded for the exact depot revision a candidate needs
	/// </summary>
	/// <param name="Digest">Digest recorded for the revision</param>
	/// <param name="Modifiers">Perforce type modifiers of the revision</param>
	/// <param name="Source">The sibling's copy of the file</param>
	readonly record struct SiblingRevision(Md5Hash Digest, FileTypeModifiers Modifiers, FileReference Source);

	/// <summary>
	/// Drives cross-branch file reuse for a single sync operation: batches digest lookups,
	/// resolves candidates against sibling FileHashCaches, copies and verifies matches, and
	/// tracks what still needs to be flagged as synced (have-table only) in Perforce.
	/// </summary>
	public sealed class CrossBranchSyncSession
	{
		const int BatchSize = 200;

		/// <summary>
		/// Appended to a target's path to name the temp file its copy is written to
		/// </summary>
		const string TempFileSuffix = ".ugstmp";

		/// <summary>
		/// Concurrent file copies across all batches, when there are enough processors. Raised to the Perforce
		/// thread count if that is higher, so that no connection waits for a copy slot.
		/// </summary>
		const int CopyThreadsTarget = 16;

		/// <summary>
		/// How long a single batch's fstat lookup may run before giving up on it and falling back
		/// to the normal sync path for those files. The main sync connection disables HangMonitor
		/// entirely, so without this a stalled connection would hang silently and indefinitely.
		/// </summary>
		static readonly TimeSpan BatchTimeout = TimeSpan.FromMinutes(5);

		readonly FileHashCache _localCache;
		readonly IReadOnlyList<FileHashCache> _siblingCaches;
		int _resolvedCount;

		/// <summary>
		/// The server being synced from (see <see cref="CrossBranchFileCache.TryGetServerIdAsync"/>), or null if unknown
		/// </summary>
		string? _serverId;

		/// <summary>
		/// Directories known to exist, so that each one is only created once per sync
		/// </summary>
		readonly ConcurrentDictionary<string, bool> _knownDirectories = new ConcurrentDictionary<string, bool>(FileHashCache.PathComparer);

		/// <summary>
		/// Minimum file size to consider for cross-branch reuse
		/// </summary>
		public int MinFileSize { get; }

		/// <summary>
		/// Number of files resolved locally so far this sync
		/// </summary>
		public int ResolvedCount => _resolvedCount;

		/// <summary>
		/// Total bytes resolved locally so far this sync (i.e. not fetched from the server)
		/// </summary>
		public long ResolvedBytes { get; private set; }

		private CrossBranchSyncSession(FileHashCache localCache, IReadOnlyList<FileHashCache> siblingCaches, int minFileSize)
		{
			_localCache = localCache;
			_siblingCaches = siblingCaches;
			MinFileSize = minFileSize;
		}

		/// <summary>
		/// Creates a session for the given project if the feature is enabled, or returns null
		/// if disabled (the common case; this feature is opt-in and off by default).
		/// </summary>
		public static CrossBranchSyncSession? TryCreate(UserSettings? settings, ProjectInfo project)
		{
			if (settings == null || !settings.CrossBranchCacheEnabled)
			{
				return null;
			}

			IReadOnlyList<DirectoryReference> siblingRoots = CrossBranchFileCache.GetCandidateSiblingRoots(settings, project.LocalRootPath);
			FileHashCache localCache = FileHashCache.Load(project.LocalRootPath);
			List<FileHashCache> siblingCaches = CrossBranchFileCache.LoadSiblingCaches(siblingRoots);
			return new CrossBranchSyncSession(localCache, siblingCaches, settings.CrossBranchCacheMinFileSize);
		}

		/// <summary>
		/// Attempts to resolve each candidate from a sibling branch instead of the server. Files
		/// copied and digest-verified are flagged synced (have-table only) per batch, and added to
		/// <paramref name="resolvedRelativePaths"/> only once that batch's flag succeeds, so the caller
		/// can exclude them from the normal sync tree. <paramref name="onInstalling"/> is called with
		/// each target before it is modified, whether or not it ends up resolved, from the worker tasks
		/// concurrently, so it must be thread-safe.
		///
		/// This does one fstat round-trip per <see cref="BatchSize"/> candidates, so for a large
		/// candidate set (e.g. the first sync of a fresh/far-behind branch can easily produce
		/// hundreds of thousands of candidates for a single large sync path like Engine/...) this
		/// would be an enormous number of sequential server round-trips before the real transfer
		/// even begins. To keep that bounded, batches are distributed across <paramref name="numThreads"/>
		/// concurrent Perforce connections -- the same pattern the real file transfer already uses
		/// (see SyncFileRevisions/StaticSyncWorker) -- rather than run one at a time.
		/// <paramref name="onProgress"/> lets the caller show that it's still working rather than
		/// appearing to hang.
		/// </summary>
		public async Task ResolveCandidatesAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<CrossBranchCandidate> candidates, HashSet<string> resolvedRelativePaths, Action<FileReference>? onInstalling, ILogger logger, Action<int, int>? onProgress, int numThreads, CancellationToken cancellationToken)
		{
			if (candidates.Count == 0)
			{
				return;
			}

			if (_serverId == null)
			{
				// Not the caller's connection: it goes on to run the main sync, and a timeout would drop it
				using ReopenableConnection infoConnection = new ReopenableConnection(perforce);
				_serverId = await CrossBranchFileCache.TryGetServerIdAsync(infoConnection, BatchTimeout, cancellationToken);
			}

			// Named once here, so that the line for each reused file only needs the file
			if (_siblingCaches.Count > 0)
			{
				logger.LogInformation("Cross-branch cache: reusing files from {Roots}", String.Join(", ", _siblingCaches.Select(x => x.RootDir.FullName)));
			}

			// Note: this still runs the fstat batches (and records digests locally) even when there
			// are no known sibling roots yet -- otherwise a machine's first/only branch could never
			// self-populate a cache for a second branch enlistment to discover later.

			ConcurrentQueue<List<CrossBranchCandidate>> batchQueue = new ConcurrentQueue<List<CrossBranchCandidate>>();
			for (int batchStart = 0; batchStart < candidates.Count; batchStart += BatchSize)
			{
				batchQueue.Enqueue(candidates.Skip(batchStart).Take(BatchSize).ToList());
			}

			int totalBatches = batchQueue.Count;
			int completedBatches = 0;
			object updateLock = new object();

			// File copies are CPU and disk bound, not connection bound, so they get more threads than the Perforce workers
			using SemaphoreSlim copyGate = new SemaphoreSlim(Math.Max(numThreads, Math.Min(Environment.ProcessorCount / 2, CopyThreadsTarget)));

			async Task RunWorkerAsync()
			{
				// Each worker has its own connection, and never uses the caller's: the caller goes on to
				// run the main sync on it, and a batch that times out drops the connection it ran on (see
				// ReopenableConnection). For the same reason the worker opens a new connection after a
				// timeout or failure instead of carrying on with the old one, which would make every later
				// batch return nothing at once.
				//
				// Circuit breaker: a persistent connection failure (VPN drop, sleep/wake -- the exact
				// scenario BatchTimeout exists for) would otherwise make every remaining batch on this
				// worker individually stall for the full BatchTimeout before being skipped, one
				// after another -- with thousands of batches possible for a large candidate set, that
				// could stall resolution for hours instead of falling back to the normal sync path
				// promptly. After a couple of consecutive timeouts, stop drawing more batches from the
				// shared queue on this worker; any batches left unprocessed when every worker has
				// done this simply never get a cross-branch lookup and fall through to the normal sync,
				// same as any other cache miss -- this feature is an optimization, never required for
				// correctness.
				const int MaxConsecutiveTimeouts = 2;
				int consecutiveTimeouts = 0;

				using ReopenableConnection workerConnection = new ReopenableConnection(perforce);
				while (batchQueue.TryDequeue(out List<CrossBranchCandidate>? batch))
				{
					// Opened only once there is a batch for it, so idle workers open no connection. Opening
					// one gets the same time limit as a batch, since it is most likely to stall right after a
					// timeout. A worker that can't open one stops; its batch falls through to the normal sync,
					// like any other cache miss, and the other workers carry on.
					IPerforceConnection batchConnection;
					try
					{
						using CancellationTokenSource connectCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
						connectCts.CancelAfter(BatchTimeout);
						batchConnection = await workerConnection.GetAsync(connectCts.Token);
					}
					catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
					{
						logger.LogWarning("Cross-branch cache: opening a Perforce connection timed out after {Minutes} minutes; stopping this worker, and falling back to syncing its files from Perforce normally.", BatchTimeout.TotalMinutes);
						return;
					}
					catch (PerforceException ex)
					{
						logger.LogWarning(ex, "Cross-branch cache: couldn't open a Perforce connection; stopping this worker, and falling back to syncing its files from Perforce normally.");
						return;
					}

					bool timedOut = await ResolveBatchAsync(batchConnection, project, batch, resolvedRelativePaths, onInstalling, updateLock, copyGate, logger, cancellationToken);

					int done = Interlocked.Increment(ref completedBatches);
					onProgress?.Invoke(Math.Min(done * BatchSize, candidates.Count), candidates.Count);

					if (timedOut)
					{
						workerConnection.Reset();

						consecutiveTimeouts++;
						if (consecutiveTimeouts >= MaxConsecutiveTimeouts)
						{
							logger.LogWarning("Cross-branch cache: stopping this worker after {Count} consecutive batch timeouts; remaining batches will go to other workers, or fall through to the normal sync path if none are left.", consecutiveTimeouts);
							return;
						}
					}
					else
					{
						consecutiveTimeouts = 0;
					}
				}
			}

			// Every worker disposes its own connection before its task completes, so there is nothing
			// left to clean up here.
			int numWorkers = Math.Max(Math.Min(totalBatches, numThreads), 1);
			List<Task> workerTasks = new List<Task>();
			for (int workerIdx = 0; workerIdx < numWorkers; workerIdx++)
			{
				workerTasks.Add(Task.Run(RunWorkerAsync, cancellationToken));
			}
			await Task.WhenAll(workerTasks);

			onProgress?.Invoke(candidates.Count, candidates.Count);
		}

		/// <summary>
		/// Resolves a single batch of candidates on the given connection: one fstat round-trip,
		/// then per-candidate digest/type checks and (on a sibling hit) copy+verify. Safe to run
		/// concurrently across batches on different connections -- shared in-memory state
		/// (<see cref="_localCache"/>, the resolved count, <see cref="ResolvedBytes"/>,
		/// and the caller's <paramref name="resolvedRelativePaths"/>) is only ever touched under
		/// <paramref name="updateLock"/>; the file copy/verify itself (the expensive part) runs
		/// outside the lock since it touches a different file per candidate.
		/// </summary>
		/// <returns>
		/// True if a Perforce command for this batch timed out (see <see cref="BatchTimeout"/>) or failed
		/// -- callers use this to replace the worker's connection, which a timeout drops, and to detect
		/// a connection problem that persists (VPN drop, sleep/wake) and stop feeding the worker more
		/// batches, rather than let every remaining batch stall for the full timeout one after another.
		/// </returns>
		async Task<bool> ResolveBatchAsync(IPerforceConnection perforce, ProjectInfo project, List<CrossBranchCandidate> batch, HashSet<string> resolvedRelativePaths, Action<FileReference>? onInstalling, object updateLock, SemaphoreSlim copyGate, ILogger logger, CancellationToken cancellationToken)
		{
			// Batches run concurrently across worker connections, so there's no meaningful single
			// "batch N of M" sequence to report here (see ResolveCandidatesAsync's onProgress for
			// the overall running total instead) -- this just proves the log isn't silent.
			logger.LogInformation("Cross-branch cache: checking a batch of {Count} files...", batch.Count);

			// A sibling that has the same depot file at the same revision already recorded what the server
			// would answer (digest and type), so those candidates need no lookup. The copy is still verified
			// against that digest.
			//
			// The sibling's cache is trusted here by design: it belongs to another workspace of the same user,
			// and not asking Perforce for what is cached locally is the point. The accepted gap is a file
			// obliterated and added again with the same revision number and size, which matches a stale entry.
			Dictionary<string, SiblingRevision> siblingRevisions = new Dictionary<string, SiblingRevision>(StringComparer.Ordinal);
			List<CrossBranchCandidate> lookupCandidates = [];
			foreach (CrossBranchCandidate candidate in batch)
			{
				// A file named like a temp file is left to the normal sync: its path is where the copy of the
				// file next to it keeps its temp file, and the two copies would run at the same time
				if (candidate.RelativePath.EndsWith(TempFileSuffix, StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}

				if (TryFindSiblingRevision(candidate, out SiblingRevision siblingRevision))
				{
					siblingRevisions[candidate.DepotFile] = siblingRevision;
				}
				else
				{
					lookupCandidates.Add(candidate);
				}
			}

			// '#' selects a specific revision number; '@' would select "as of this changelist
			// number" instead, which is a different (and on this depot's scale, essentially
			// always wrong) thing. DepotFile comes back from the server already in escaped form
			// (e.g. a real '#' in a filename arrives as '%23'), so it's used as-is here -- same as
			// every other pre-existing use of DepotFile in this codebase (e.g. WorkspaceUpdate.cs's
			// ResolveAsync(..., unresolvedFile.DepotFile, ...)); escaping it again would double-escape
			// and break the spec for exactly the files with special characters that need it most.
			List<string> fstatSpecs = lookupCandidates.Select(c => $"{c.DepotFile}#{c.Revision}").ToList();

			// Ordinal, not OrdinalIgnoreCase: depot paths are a server-side Perforce namespace, always
			// case-sensitive on a case-sensitive server regardless of this client's platform (unlike
			// FileHashCache.PathComparer's workspace-relative paths, which follow the local filesystem's
			// case sensitivity). Two depot paths differing only by case are different files with
			// different digests; treating them as the same dictionary key would let one candidate's
			// record silently evict the other's, so its digest gets checked against the wrong file --
			// and since that same (wrong) digest is what TryCopyAndVerifyAsync verifies the copy
			// against, the mismatch would go completely undetected if the two files' sizes happen to
			// match.
			Dictionary<string, FStatRecord> depotFileToRecord = new Dictionary<string, FStatRecord>(StringComparer.Ordinal);
			// fstat's headType is documented as the type at the depot's actual head revision, not the
			// revision pinned in the spec ('-Ol' is what makes fileSize/digest per-revision -- there's
			// no equivalent for type). 'p4 files' on the same revision-pinned specs, by contrast,
			// returns "the file type after this change" for that exact revision. If a file's type
			// changed between the candidate's revision and head (e.g. gained +x, or lost/gained
			// keyword expansion), using headType here would make the binary-only filter, the
			// AlwaysWritable/read-only decision, and the executable-bit decision below all reason
			// about the wrong revision's type.
			Dictionary<string, string> depotFileToType = new Dictionary<string, string>(StringComparer.Ordinal);
			bool timedOut = false;
			if (lookupCandidates.Count > 0)
			{
				try
				{
					// The normal sync connection disables HangMonitor entirely (see
					// WorkspaceUpdate.ExecuteAsync), so without a timeout here a stalled connection
					// (VPN drop, sleep/wake) would hang this batch -- and the whole sync -- silently
					// and indefinitely, with zero feedback in the log.
					using CancellationTokenSource batchCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
					batchCts.CancelAfter(BatchTimeout);

					// Restrict the response to only the fields actually read below -- a real win here,
					// since this runs once per batch (see BatchSize) across the whole candidate set.
					await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(-1, -1, null, "depotFile,digest,fileSize", -1, FStatOptions.IncludeFileSizes, fstatSpecs, batchCts.Token))
					{
						if (response.Succeeded && response.Data.DepotFile != null && response.Data.Digest != null)
						{
							depotFileToRecord[response.Data.DepotFile] = response.Data;
						}
					}

					PerforceResponseList<FilesRecord> filesResponses = await perforce.TryFilesAsync(FilesOptions.None, fstatSpecs, batchCts.Token);
					foreach (PerforceResponse<FilesRecord> response in filesResponses)
					{
						// Same null guard as the fstat loop just above: a succeeded response can still
						// carry a null record field, whatever the declared (non-nullable) property type
						// claims -- an unguarded index-set here would throw ArgumentNullException on a
						// null DepotFile (null dictionary key), and an unguarded lookup later would throw
						// the same on a null Type passed to Encoding.UTF8.GetBytes.
						if (response.Succeeded && response.Data.DepotFile != null && response.Data.Type != null)
						{
							depotFileToType[response.Data.DepotFile] = response.Data.Type;
						}
					}
				}
				catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
				{
					// This batch's candidates simply fall through to the normal sync path below,
					// same as any other cache miss.
					timedOut = true;
					logger.LogWarning("Cross-branch cache lookup timed out after {Minutes} minutes for a batch of {Count} files; falling back to syncing them from Perforce normally.", BatchTimeout.TotalMinutes, lookupCandidates.Count);
				}
				catch (PerforceException ex)
				{
					// A hard connection/protocol failure (e.g. a dropped TCP connection, or the OS running
					// out of socket resources -- confirmed in production via a WSAENOBUFS failure from this
					// exact fstat/files call) throws immediately rather than hanging, so it isn't caught by
					// the timeout above. Left uncaught, this previously faulted the worker task and, via
					// Task.WhenAll in ResolveCandidatesAsync, aborted the entire sync -- for a feature whose
					// whole point is to be a best-effort optimization that's never required for a sync to
					// succeed. Treat it the same as a timeout: this batch's candidates fall through to the
					// normal sync path, and the worker's own circuit breaker (see RunWorkerAsync) can still
					// abandon a connection that keeps failing this way.
					timedOut = true;
					logger.LogWarning(ex, "Cross-branch cache: Perforce error resolving a batch of {Count} files; falling back to syncing them from Perforce normally.", lookupCandidates.Count);
				}
			}

			// A lookup that timed out or failed has dropped this connection, and a command on a dropped
			// connection can return nothing without reporting an error. Flagging files on it could then pass
			// for a success, so the whole batch is left to the normal sync, sibling matches included.
			if (timedOut)
			{
				return true;
			}

			// Resolved files are flagged synced (have-table only, via FlagBatchSyncedAsync below) as soon as
			// this batch finishes, rather than accumulated across the whole session and flagged at the end.
			bool TryResolveCandidate(CrossBranchCandidate candidate)
			{
				Md5Hash digest;
				FileTypeModifiers modifiers;
				FileReference? source = null;
				if (siblingRevisions.TryGetValue(candidate.DepotFile, out SiblingRevision siblingRevision))
				{
					digest = siblingRevision.Digest;
					modifiers = siblingRevision.Modifiers;
					source = siblingRevision.Source;
				}
				else
				{
					if (!depotFileToRecord.TryGetValue(candidate.DepotFile, out FStatRecord? record))
					{
						return false;
					}

					// Sanity check the fstat result actually describes the revision we asked for --
					// guards against any future filespec mistake silently mismatching a digest to
					// the wrong revision's size.
					if (record.FileSize != candidate.Size)
					{
						return false;
					}

					// Best-effort filter: skip types where the depot digest may not match the bytes
					// that end up on disk (keyword expansion, line-ending translation). This is only
					// an efficiency filter -- the post-copy digest re-check below is what actually
					// guarantees correctness, regardless of type.
					if (!depotFileToType.TryGetValue(candidate.DepotFile, out string? typeString)
						|| !FileType.TryParse(Encoding.UTF8.GetBytes(typeString), out FileType fileType)
						|| fileType.Base != FileTypeBase.Binary)
					{
						return false;
					}

					try
					{
						digest = Md5Hash.Parse(record.Digest!);
					}
					catch (FormatException)
					{
						return false;
					}
					modifiers = fileType.Modifiers;
				}

				// Record the digest for this candidate regardless of whether a sibling copy is
				// found below -- we already know it from this fstat batch, so this workspace's
				// own cache builds up incrementally even for files it fetches normally, letting
				// it serve as a source for sibling branches later. The (approximate) timestamp
				// is only used for logging/diagnostics, never for matching -- Digest and Size are
				// what TryFindCandidate actually checks.
				ulong depotFileHash = (_serverId != null) ? FileHashCache.HashDepotFile(_serverId, candidate.DepotFile) : 0;
				lock (updateLock)
				{
					_localCache.Update(candidate.RelativePath, digest, candidate.Revision, candidate.Size, DateTime.UtcNow, depotFileHash, (int)modifiers);
					source ??= CrossBranchFileCache.TryFindCandidate(_siblingCaches, digest, candidate.Size);
				}

				if (source == null)
				{
					return false;
				}

				FileReference target = FileReference.Combine(project.LocalRootPath, candidate.RelativePath);
				// Read-only is applied to the copy before it is moved into place, unless the type is always writable
				bool makeReadOnly = !modifiers.HasFlag(FileTypeModifiers.AlwaysWritable);
				if (!TryCopyAndVerify(source, target, digest, onInstalling, cancellationToken, candidate.Size, makeReadOnly, _knownDirectories))
				{
					return false;
				}

				// A raw stream copy doesn't preserve the source file's Unix executable bit (unlike a
				// real p4 sync, which sets it per the depot type map). Without this, a binary+x file
				// (e.g. a prebuilt tool/dylib) copied cross-branch would pass digest verification and
				// get marked synced, yet be silently non-executable -- and since the have-table now
				// matches, a normal sync would never notice or re-fetch it to fix that. If setting the
				// bit fails (e.g. GetFileMode itself fails), don't trust this copy as resolved -- leave
				// it out of resolvedRelativePaths so it falls through to the normal sync path below,
				// which sets permissions correctly via Perforce's own typemap-aware transfer.
				if (modifiers.HasFlag(FileTypeModifiers.Executable) && !ApplyExecutableBit(target))
				{
					logger.LogWarning("Could not set the executable bit on {RelativePath} after copying it from {Source}; falling back to a normal Perforce sync for this file.", candidate.RelativePath, source);
					return false;
				}

				lock (updateLock)
				{
					_localCache.Update(candidate.RelativePath, digest, candidate.Revision, candidate.Size, DateTime.UtcNow, depotFileHash, (int)modifiers);
				}

				// One short line per file, like the lines Perforce prints for the files it syncs
				logger.LogInformation("Reused {File}", target);
				return true;
			}

			// Copies fan out over the pool, bounded by copyGate across all batches, while this batch keeps its one connection.
			bool[] resolvedFlags = new bool[batch.Count];
			List<Task> copyTasks = new List<Task>(batch.Count);
			try
			{
				for (int idx = 0; idx < batch.Count; idx++)
				{
					await copyGate.WaitAsync(cancellationToken);
					int candidateIdx = idx;
					// No token here: a task that never started would never release the gate
					copyTasks.Add(Task.Run(() =>
					{
						try
						{
							cancellationToken.ThrowIfCancellationRequested();
							resolvedFlags[candidateIdx] = TryResolveCandidate(batch[candidateIdx]);
						}
						finally
						{
							copyGate.Release();
						}
					}, CancellationToken.None));
				}
			}
			finally
			{
				await Task.WhenAll(copyTasks);
			}

			List<CrossBranchCandidate> resolvedInBatch = batch.Where((_, idx) => resolvedFlags[idx]).ToList();

			if (resolvedInBatch.Count > 0)
			{
				// Only publish as resolved once the whole batch is flagged; otherwise it falls through to the normal sync
				(bool flagged, bool flagTimedOut) = await FlagBatchSyncedAsync(perforce, resolvedInBatch, logger, cancellationToken);
				timedOut |= flagTimedOut;
				if (flagged)
				{
					lock (updateLock)
					{
						foreach (CrossBranchCandidate resolved in resolvedInBatch)
						{
							_resolvedCount++;
							ResolvedBytes += resolved.Size;
							resolvedRelativePaths.Add(resolved.RelativePath);
						}
					}
				}
			}

			return timedOut;
		}

		/// <summary>
		/// Looks for a sibling that recorded the candidate's exact depot file and revision, with its type, and
		/// still has a file of the right size on disk, so that a sibling that lost the file does not hide one that
		/// still has it. Sibling caches are never modified, so this takes no lock.
		/// </summary>
		/// <param name="candidate">The file to look for</param>
		/// <param name="siblingRevision">What the sibling recorded, and its copy of the file</param>
		/// <returns>True if a sibling has the revision; false if none does or the server is unknown</returns>
		bool TryFindSiblingRevision(CrossBranchCandidate candidate, out SiblingRevision siblingRevision)
		{
			if (_serverId == null)
			{
				siblingRevision = default;
				return false;
			}

			ulong depotFileHash = FileHashCache.HashDepotFile(_serverId, candidate.DepotFile);
			foreach (FileHashCache cache in _siblingCaches)
			{
				FileHashCacheEntry? entry = cache.TryGetEntry(candidate.RelativePath);
				if (entry == null || entry.DepotFileHash != depotFileHash || entry.TypeModifiers < 0 || entry.Revision != candidate.Revision || entry.Length != candidate.Size)
				{
					continue;
				}

				FileReference source;
				try
				{
					source = FileReference.Combine(cache.RootDir, entry.RelativePath);
				}
				catch (Exception ex) when (ex is ArgumentException or NotSupportedException)
				{
					// Corrupt path in the cache (see FileHashCache.GetCandidatesForDigest)
					continue;
				}

				FileInfo info = source.ToFileInfo();
				if (info.Exists && info.Length == candidate.Size)
				{
					siblingRevision = new SiblingRevision(entry.Digest, (FileTypeModifiers)entry.TypeModifiers, source);
					return true;
				}
			}

			siblingRevision = default;
			return false;
		}

		/// <summary>
		/// Returns false if the executable bit could not be applied (e.g. reading the current mode
		/// failed) -- callers must not trust the copy as resolved in that case. Windows has no
		/// executable-bit concept, so there's nothing to do there and this always succeeds.
		/// </summary>
		static bool ApplyExecutableBit(FileReference target)
		{
			const int ExecuteMask = 0b_001_001_001;
			if (RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
			{
				int mode = FileUtils.GetFileMode_Linux(target.FullName);
				if (mode < 0)
				{
					return false;
				}
				FileUtils.SetFileMode_Linux(target.FullName, (ushort)(mode | ExecuteMask));
			}
			else if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
			{
				int mode = FileUtils.GetFileMode_Mac(target.FullName);
				if (mode < 0)
				{
					return false;
				}
				FileUtils.SetFileMode_Mac(target.FullName, (ushort)(mode | ExecuteMask));
			}
			return true;
		}

		internal static Task<bool> TryCopyAndVerifyAsync(FileReference source, FileReference target, Md5Hash expectedDigest, CancellationToken cancellationToken)
			=> TryCopyAndVerifyAsync(source, target, expectedDigest, null, cancellationToken);

		internal static Task<bool> TryCopyAndVerifyAsync(FileReference source, FileReference target, Md5Hash expectedDigest, Action<FileReference>? onInstalling, CancellationToken cancellationToken)
			=> Task.Run(() => TryCopyAndVerify(source, target, expectedDigest, onInstalling, cancellationToken), cancellationToken);

		/// <summary>
		/// Size of the buffer a file is copied through, and of each read and write
		/// </summary>
		const int CopyBufferSize = 1024 * 1024;

		/// <summary>
		/// Alignment of the buffer, and of every read and write but the last, for unbuffered I/O. A multiple of
		/// both 512 byte and 4 KB sector sizes.
		/// </summary>
		const int CopyAlignment = 4096;

		/// <summary>
		/// FILE_FLAG_NO_BUFFERING, which FileOptions has no name for. Copies bypass the system file cache:
		/// pushing this much data through it from many threads at once contends on the memory manager's
		/// standby page lists, and evicts everything else from the cache.
		/// </summary>
		const FileOptions NoBuffering = (FileOptions)0x20000000;

		/// <summary>
		/// Files smaller than this are copied through the file cache. There is too little of their data to
		/// contend on it, and an unbuffered copy costs them an extra call to trim the padded last write.
		/// </summary>
		const long UnbufferedMinSize = 64 * 1024;

		/// <summary>
		/// Options for the copy's file handles: unbuffered where the platform supports it
		/// </summary>
		static readonly FileOptions s_copyOptions = RuntimeInformation.IsOSPlatform(OSPlatform.Windows) ? NoBuffering : FileOptions.None;

		/// <summary>
		/// Pinned copy buffers, kept for reuse; never more of them than concurrent copies
		/// </summary>
		static readonly ConcurrentBag<byte[]> s_copyBuffers = new ConcurrentBag<byte[]>();

		/// <summary>
		/// Copies <paramref name="source"/> over <paramref name="target"/> if its content matches <paramref name="expectedDigest"/>.
		/// Small files are dominated by file system calls, not data, so this makes as few of them as it can.
		/// </summary>
		/// <param name="source">The sibling's copy of the file</param>
		/// <param name="target">Where to install the file</param>
		/// <param name="expectedDigest">Digest the copied bytes must have</param>
		/// <param name="onInstalling">Called with the target before it is changed</param>
		/// <param name="cancellationToken">Cancels the copy</param>
		/// <param name="sizeHint">Expected size of the file, or -1 if unknown; picks cached or unbuffered I/O</param>
		/// <param name="makeReadOnly">Whether the installed file should be read-only</param>
		/// <param name="knownDirectories">Directories that already exist, added to as they are created</param>
		/// <returns>True if the target was installed; false if the copy failed or did not match the digest, or the target is writable</returns>
		internal static bool TryCopyAndVerify(FileReference source, FileReference target, Md5Hash expectedDigest, Action<FileReference>? onInstalling, CancellationToken cancellationToken, long sizeHint = -1, bool makeReadOnly = false, ConcurrentDictionary<string, bool>? knownDirectories = null)
		{
			bool wroteTempFile = false;
			bool strippedTargetReadOnly = false;
			FileReference tempFile = new FileReference($"{target.FullName}{TempFileSuffix}");
			try
			{
				// Recorded only once it exists, so that another thread never skips a directory still being created
				if (knownDirectories == null || !knownDirectories.ContainsKey(target.Directory.FullName))
				{
					DirectoryReference.CreateDirectory(target.Directory);
					knownDirectories?.TryAdd(target.Directory.FullName, true);
				}

				// One query answers both whether the target exists and what its attributes are
				FileInfo targetInfo = target.ToFileInfo();
				bool targetExists = targetInfo.Exists;
				if (targetExists)
				{
					// A writable target is either open for edit (should already have been excluded
					// upstream) or a file the user modified outside of Perforce -- either way, don't
					// silently clobber it. UGS's normal sync path has its own clobber-detection/prompt
					// flow for exactly this case; fall through to it instead.
					if (!targetInfo.Attributes.HasFlag(FileAttributes.ReadOnly))
					{
						return false;
					}
				}

				// FileShare.Delete: this feature's whole premise is reading files out of a sibling
				// branch that may itself be mid-sync (see TryFindCandidate's caller). p4 sync replaces
				// a file by writing a temp file and renaming over the target -- without Delete sharing,
				// holding this handle open for the duration of a multi-GB copy would make that rename
				// fail with a sharing violation in the sibling's own sync, for as long as we're reading.
				//
				// The digest is computed from the bytes as they are copied, in large chunks: rereading
				// the temp file to hash it doubled the read volume, in 4 KB reads.
				long bytesCopied = 0;
				long tempLength;
				Md5Hash actualDigest;
				bool unbuffered = s_copyOptions.HasFlag(NoBuffering) && (sizeHint < 0 || sizeHint >= UnbufferedMinSize);
				FileOptions copyOptions = unbuffered ? NoBuffering : FileOptions.None;
				if (!s_copyBuffers.TryTake(out byte[]? buffer))
				{
					// Pinned so that the aligned offset into it stays valid
					buffer = GC.AllocateUninitializedArray<byte>(CopyBufferSize + CopyAlignment, pinned: true);
				}
				try
				{
					int bufferOffset = (int)((CopyAlignment - (Marshal.UnsafeAddrOfPinnedArrayElement(buffer, 0).ToInt64() % CopyAlignment)) % CopyAlignment);

					// Plain handles with explicit offsets, not FileStream: it keeps a file position, and syncs it
					// to the handle whenever the handle is used directly, which an unbuffered handle rejects when
					// the position is not a whole number of sectors
					using SafeFileHandle sourceHandle = File.OpenHandle(source.FullName, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete, FileOptions.SequentialScan | copyOptions);

					using SafeFileHandle tempHandle = File.OpenHandle(tempFile.FullName, FileMode.Create, FileAccess.Write, FileShare.None, copyOptions);
					wroteTempFile = true;
					using IncrementalHash hasher = IncrementalHash.CreateHash(HashAlgorithmName.MD5);
					for (; ; )
					{
						cancellationToken.ThrowIfCancellationRequested();
						int bytesRead = RandomAccess.Read(sourceHandle, buffer.AsSpan(bufferOffset, CopyBufferSize), bytesCopied);
						if (bytesRead == 0)
						{
							break;
						}
						hasher.AppendData(buffer, bufferOffset, bytesRead);

						// An unbuffered write must be a whole number of sectors, so the last one is padded and
						// the file cut back to its real length
						int bytesToWrite = bytesRead;
						if (unbuffered && (bytesRead % CopyAlignment) != 0)
						{
							bytesToWrite = bytesRead + CopyAlignment - (bytesRead % CopyAlignment);
							Array.Clear(buffer, bufferOffset + bytesRead, bytesToWrite - bytesRead);
						}
						RandomAccess.Write(tempHandle, buffer.AsSpan(bufferOffset, bytesToWrite), bytesCopied);
						bytesCopied += bytesRead;
						if (bytesToWrite != bytesRead)
						{
							RandomAccess.SetLength(tempHandle, bytesCopied);
							break;
						}
					}
					actualDigest = new Md5Hash(hasher.GetHashAndReset());

					// A short read that was not the end of the file would have ended the loop early
					if (bytesCopied != RandomAccess.GetLength(sourceHandle))
					{
						actualDigest = Md5Hash.Zero;
					}

					// Both through the open handle, which is cheaper than going back to the file by path
					tempLength = RandomAccess.GetLength(tempHandle);
					if (makeReadOnly && actualDigest == expectedDigest && tempLength == bytesCopied)
					{
						File.SetAttributes(tempHandle, FileAttributes.ReadOnly);
					}
				}
				finally
				{
					s_copyBuffers.Add(buffer);
				}

				// The length check stands in for the reread: it catches a short or truncated temp file.
				if (actualDigest != expectedDigest || tempLength != bytesCopied)
				{
					CleanUpTempFile();
					return false;
				}

				// Report before the first change to the target, so post-sync tooling hears about it even if the batch isn't resolved
				onInstalling?.Invoke(target);

				// Copy into a fresh temp file and move it into place, rather than truncating/rewriting
				// an existing target in place: the target path may be an NTFS hardlink to the same
				// file in another workspace on this machine -- a real, already-tooled-around scenario
				// in this ecosystem (see the "touch-peers" comment on SyncedFiles in WorkspaceUpdate.cs).
				// Rewriting a hardlinked file's data in place modifies the shared inode, silently
				// corrupting every other workspace's copy of that file too -- and since their own have-
				// tables/caches never recorded this sync, none of their own digest checks would ever
				// catch it. Deleting the old link and moving a distinct, freshly-verified file into its
				// place instead only ever detaches this workspace's own path from the shared data,
				// exactly like a real p4 sync (which also clears ReadOnly before its own DeleteFile --
				// the existing "touch-peers" tool already knows how to detect and repair that from the
				// deleted path, same as it does for a normal sync).
				if (targetExists)
				{
					FileReference.SetAttributes(target, FileAttributes.Normal);
					strippedTargetReadOnly = true;
					FileReference.Delete(target);
				}
				FileReference.Move(tempFile, target, overwrite: true);

				return true;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				CleanUpTempFile();
				RestoreTargetReadOnlyIfStripped();
				return false;
			}
			catch (Exception) when (wroteTempFile)
			{
				// Cancellation or another unexpected failure after we started writing the temp file --
				// don't leave it behind for the next sync to trip over. The real target (if it existed)
				// is never touched until the temp file is fully written and digest-verified, except for
				// the brief SetAttributes-then-Delete above -- see RestoreTargetReadOnlyIfStripped for
				// why that still needs its own rollback.
				CleanUpTempFile();
				RestoreTargetReadOnlyIfStripped();
				throw;
			}

			void CleanUpTempFile()
			{
				// A file this call did not create is not its to delete, whatever its name
				if (!wroteTempFile)
				{
					return;
				}

				try
				{
					// Read-only once this call has verified it
					FileReference.SetAttributes(tempFile, FileAttributes.Normal);
					FileReference.Delete(tempFile);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}

			void RestoreTargetReadOnlyIfStripped()
			{
				// If Delete(target) itself throws (e.g. an AV scanner/indexer transiently locking the
				// file in the window between clearing ReadOnly and deleting it), the target is left
				// behind with its old, stale content but now writable. UGS's normal sync path treats
				// any writable, not-open-for-edit file as locally modified and routes it into the
				// clobber-detection/prompt flow -- for a file the user never touched -- so restore
				// ReadOnly here rather than leaving that half-finished.
				if (strippedTargetReadOnly && FileReference.Exists(target))
				{
					try
					{
						FileReference.SetAttributes(target, FileAttributes.ReadOnly);
					}
					catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
					{
					}
				}
			}
		}

		/// <summary>
		/// Updates Perforce's have-table for the files a single batch just resolved, without
		/// transferring any file content (SyncOptions.KeepWorkspaceFiles, i.e. "sync -k"). Called
		/// immediately after each batch (from <see cref="ResolveBatchAsync"/>) rather than once for
		/// the whole session at the end of the sync -- deferring it would leave disk content and the
		/// have-table able to diverge for the entire (potentially hours-long) transfer that follows;
		/// per-batch keeps that window to a handful of seconds. Returns true only if the command
		/// completed with no error responses, the same success rule the main transfer uses (see
		/// StaticSyncFileRevisions); on false the caller lets the normal transfer sync the batch.
		/// ConnectionFailed is true if the command timed out or failed, which (for a timeout) drops the
		/// connection, so the caller must not use it again.
		/// </summary>
		static async Task<(bool Succeeded, bool ConnectionFailed)> FlagBatchSyncedAsync(IPerforceConnection perforce, List<CrossBranchCandidate> resolvedInBatch, ILogger logger, CancellationToken cancellationToken)
		{
			// DepotFile is already in escaped form from the server -- see the same note in
			// ResolveBatchAsync's fstatSpecs.
			List<string> specs = resolvedInBatch.Select(f => $"{f.DepotFile}#{f.Revision}").ToList();
			bool succeeded = true;
			try
			{
				// Same reasoning as every other Perforce call in this class (see ResolveBatchAsync and
				// BackfillAsync): the sync connection runs with EnableHangMonitor = false, so without a
				// timeout here a stalled connection would hang this call -- and, since this is awaited
				// inside a worker task that ResolveCandidatesAsync joins via Task.WhenAll, the entire
				// sync -- silently and indefinitely.
				using CancellationTokenSource batchCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				batchCts.CancelAfter(BatchTimeout);

				await foreach (PerforceResponse<SyncRecord> response in perforce.TrySyncAsync(SyncOptions.KeepWorkspaceFiles, specs, batchCts.Token))
				{
					if (!response.Succeeded && response.Error != null)
					{
						logger.LogWarning("Failed to flag locally-reused file as synced in Perforce: {Error}", response.Error.Data);
						succeeded = false;
					}
				}
			}
			catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
			{
				logger.LogWarning("Flagging locally-reused files as synced timed out after {Minutes} minutes for a batch of {Count} files; syncing them from Perforce normally instead.", BatchTimeout.TotalMinutes, resolvedInBatch.Count);
				return (false, true);
			}
			catch (PerforceException ex)
			{
				// Same reasoning as every other PerforceException catch in this class: a hard
				// connection failure throws immediately rather than hanging, so it isn't caught by the
				// timeout above, and must not be allowed to propagate and fail the whole sync.
				logger.LogWarning(ex, "Failed to flag locally-reused files as synced in Perforce for a batch of {Count} files; syncing them from Perforce normally instead.", resolvedInBatch.Count);
				return (false, true);
			}
			return (succeeded, false);
		}

		/// <summary>
		/// Persists this workspace's updated FileHashCache, including entries recorded by
		/// <see cref="ResolveCandidatesAsync"/> for every candidate it fstat'd (whether or not a
		/// sibling copy was found), so this workspace can serve as a source for its siblings later.
		/// </summary>
		public void SaveLocalCache() => _localCache.Save();
	}

	/// <summary>
	/// A Perforce connection of its own, which can be closed and opened again. Every command in this file has a timeout, and
	/// the native client cancels a running command by dropping its connection to the server for good: every later command on
	/// it returns nothing and reports no error (or, with newer native libraries, fails). So the cross-branch cache never times
	/// out a command on a connection its caller goes on to use (the main sync would then silently sync nothing), and opens a
	/// new connection after a timeout rather than carrying on with the old one. Not thread-safe: each user owns one.
	/// </summary>
	sealed class ReopenableConnection : IDisposable
	{
		readonly IPerforceSettings _settings;
		readonly ILogger _logger;
		IPerforceConnection? _connection;

		/// <summary>
		/// Opens connections with the same settings as <paramref name="template"/>, which is never used itself
		/// </summary>
		public ReopenableConnection(IPerforceConnection template)
		{
			_settings = template.Settings;
			_logger = template.Logger;
		}

		/// <summary>
		/// Returns the open connection, opening one first if there is none. Opening one waits on the server like any command,
		/// so it can stall too: <paramref name="cancellationToken"/> (normally the caller's command timeout) stops the wait.
		/// </summary>
		public async Task<IPerforceConnection> GetAsync(CancellationToken cancellationToken)
		{
			if (_connection == null)
			{
				Task<IPerforceConnection> connectTask = PerforceConnection.CreateAsync(_settings, _logger);
				try
				{
					_connection = await connectTask.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					// The native client cannot cancel a connection attempt, so close the connection if it is made after all
					_ = connectTask.ContinueWith(task => task.Result.Dispose(), CancellationToken.None, TaskContinuationOptions.OnlyOnRanToCompletion, TaskScheduler.Default);
					throw;
				}
			}
			return _connection;
		}

		/// <summary>
		/// Closes the connection after a command on it timed out or failed, so that the next <see cref="GetAsync"/> opens a new one
		/// </summary>
		public void Reset()
		{
			_connection?.Dispose();
			_connection = null;
		}

		/// <inheritdoc/>
		public void Dispose() => Reset();
	}
}
