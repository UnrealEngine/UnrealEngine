// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Runtime.CompilerServices;
using EpicGames.Core;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Users;
using EpicGames.Redis;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using MongoDB.Bson;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Bson.Serialization.Options;
using MongoDB.Driver;
using OpenTelemetry.Trace;
using StackExchange.Redis;

namespace HordeServer.VersionControl.Lore
{
	/// <summary>
	/// A <see cref="LoreService"/> that mirrors commit metadata into Mongo and serves reads from it.
	/// </summary>
	/// <remarks>
	/// Reading a commit from Lore costs a RevisionInfo round trip per commit, and v1's ThinClientService
	/// has no batch form of that call, so a dashboard page or an issue query over a range pays one call
	/// per commit in the range. <see cref="LoreService"/>'s in-process caches cut the repeat cost within
	/// a single server, but they are cold after a restart and are not shared between servers. This
	/// subclass replicates the same records into Mongo so a range read becomes one indexed query.
	///
	/// "No batch form" applies to v1's ThinClientService only. Lore can batch two other ways, neither a
	/// drop-in: legacy BranchRevisionList returns a page of full records but the record type is
	/// deprecated, and a v1 RevisionList page carries metadata hashes that lore.storage.v1 can fetch in
	/// bulk, at the cost of parsing Lore's version-gated internal encoding. The clean fix is a v1 RPC
	/// returning full records per page - a Lore-team request.
	///
	/// The cache is keyed by (stream, signature) and ordered by (stream, order). Both are needed:
	/// identity is the signature, because a Lore revision number is only unique within one branch and
	/// two streams can point at two branches of the same repository; but every range query and sort
	/// in Build works on the order, so it is what the range index is built on. Scoping the order index
	/// by stream is what makes it safe.
	///
	/// Replication rides the base class's <see cref="LoreService.CommitSource.SubscribeAsync"/> rather
	/// than reimplementing the revision walk: that method already handles branch resolution, the
	/// backwards gap scan, cursor non-progress, and NotFound recovery after a branch is recreated
	/// upstream. One background task per Lore stream consumes it and writes what it yields.
	/// </remarks>
	class LoreServiceCache : LoreService, IHostedService
	{
		[SingletonDocument("lore-commit-cache")]
		class CacheState : SingletonBase
		{
			[BsonDictionaryOptions(DictionaryRepresentation.ArrayOfDocuments)]
			public Dictionary<StreamId, StreamState> Streams { get; set; } = new Dictionary<StreamId, StreamState>();
		}

		/// <summary>
		/// The replicated window for one stream. Reads are only served from the cache inside it;
		/// outside it they fall through to the live service.
		/// </summary>
		class StreamState
		{
			/// <summary>
			/// Lowest revision number replicated for this stream.
			/// </summary>
			public int MinCommitOrder { get; set; }

			/// <summary>
			/// Highest revision number replicated for this stream.
			/// </summary>
			public int MaxCommitOrder { get; set; }

			/// <summary>
			/// Commit id of the newest replicated commit, so replication can resume from a real id
			/// rather than one synthesised from the order alone.
			/// </summary>
			public string MaxCommitName { get; set; } = String.Empty;

			/// <summary>
			/// Repository and branch the window was replicated from. Repointing a stream at a
			/// different repository or branch renumbers everything, so the window is discarded rather
			/// than merged - the numbers in it no longer describe the same commits.
			/// </summary>
			public string Source { get; set; } = String.Empty;
		}

		/// <summary>
		/// A replicated Lore commit. Implements <see cref="ICommit"/> so it can be yielded straight
		/// out of a Mongo cursor without a second lookup.
		/// </summary>
		class CachedLoreCommitDoc : ICommit
		{
			[BsonIgnore]
			LoreServiceCache _owner = null!;

			[BsonIgnore]
			StreamConfig _streamConfig = null!;

			[BsonIgnoreIfDefault] // Allow upserts
			public ObjectId Id { get; set; }

			public StreamId StreamId { get; set; }

			/// <summary>
			/// Hex-encoded revision signature. The commit's identity.
			/// </summary>
			public string Signature { get; set; }

			/// <summary>
			/// Per-branch revision number. Ordering key only - never an identity.
			/// </summary>
			public int CommitOrder { get; set; }

			/// <summary>
			/// Signature of the original revision (before Robomerge).
			/// </summary>
			public string OriginalSignature { get; set; }

			/// <summary>
			/// Signature of the self parent, or null at a branch root. Needed to re-run the changed
			/// file diff when the stored file list was truncated.
			/// </summary>
			public string? ParentSignature { get; set; }

			CommitIdWithOrder ICommit.Id => new CommitIdWithOrder(Signature, CommitOrder);
			CommitIdWithOrder ICommit.OriginalCommitId => new CommitIdWithOrder(OriginalSignature, CommitOrder);

			public UserId AuthorId { get; set; }
			public UserId OwnerId { get; set; }
			public string Description { get; set; }
			public string BasePath { get; set; }
			public DateTime DateUtc { get; set; }

			public List<CommitTag> CommitTags { get; set; } = [];
			public List<string> Files { get; set; } = [];

			[BsonElement("haf")]
			public bool HasAllFiles { get; set; } = true;

			/// <summary>
			/// Whether <see cref="CommitTags"/> was computed, as opposed to left empty because the
			/// document was written without paying for a changed-file diff.
			/// </summary>
			/// <remarks>
			/// Defaults true, so documents written before this field existed - all from the replicator,
			/// which does compute tags - stay authoritative. An empty list cannot carry the distinction
			/// itself: "not computed" and "matched no filter" look identical, and conflating them drops
			/// commits from tag-filtered queries.
			/// </remarks>
			[BsonElement("tp")]
			public bool TagsPopulated { get; set; } = true;

			[BsonConstructor]
			CachedLoreCommitDoc()
			{
				Signature = null!;
				OriginalSignature = null!;
				Description = null!;
				BasePath = null!;

				CommitTags = [];
				Files = [];
			}

			public CachedLoreCommitDoc(ICommit commit, string? parentSignature, List<CommitTag> commitTags, List<string> files, bool hasAllFiles)
			{
				StreamId = commit.StreamId;
				Signature = commit.Id.Name;
				CommitOrder = commit.Id.Order;
				OriginalSignature = commit.OriginalCommitId.Name;
				ParentSignature = parentSignature;
				AuthorId = commit.AuthorId;
				OwnerId = commit.OwnerId;
				Description = commit.Description;

				const int MaxDescriptionLength = 128 * 1024; // Matches the Perforce cache; automated submitters do produce descriptions this large
				if (Description.Length > MaxDescriptionLength)
				{
					Description = Description.Substring(0, MaxDescriptionLength);
				}

				BasePath = commit.BasePath;
				DateUtc = commit.DateUtc;

				CommitTags = commitTags;
				Files = files;
				HasAllFiles = hasAllFiles;
			}

			public static async Task<CachedLoreCommitDoc> FromCommitAsync(ICommit commit, CancellationToken cancellationToken)
			{
				List<CommitTag> commitTags = new(await commit.GetTagsAsync(cancellationToken));
				List<string> files = new(await commit.GetFilesAsync(null, MaxFiles, cancellationToken));
				bool hasAllFiles = files.Count < MaxFiles;

				// The self parent only exists on the live Commit, and it is what the changed-file diff
				// is taken against. Without it a truncated file list could never be widened later.
				string? parentSignature = (commit as Commit)?.ParentHash;

				return new CachedLoreCommitDoc(commit, parentSignature, commitTags, files, hasAllFiles);
			}

			public void PostLoad(LoreServiceCache owner, StreamConfig streamConfig)
			{
				_owner = owner;
				_streamConfig = streamConfig;
			}

			public async ValueTask<IReadOnlyList<CommitTag>> GetTagsAsync(CancellationToken cancellationToken)
			{
				if (TagsPopulated)
				{
					return CommitTags;
				}

				// Same shape as the live Commit.GetTagsAsync, and the same shape GetFilesAsync below
				// already uses for a truncated file list: recompute rather than report an empty answer.
				// MatchesFilterAsync re-runs the diff because HasAllFiles is false on these documents.
				List<CommitTag> commitTags = new List<CommitTag>();
				foreach (CommitTagConfig commitTagConfig in _streamConfig.GetAllCommitTags())
				{
					if (_streamConfig.TryGetCommitTagFilter(commitTagConfig.Name, out FileFilter? filter) && await MatchesFilterAsync(filter, cancellationToken))
					{
						commitTags.Add(commitTagConfig.Name);
					}
				}
				return commitTags;
			}

			public async ValueTask<bool> MatchesFilterAsync(FileFilter filter, CancellationToken cancellationToken)
			{
				if (HasAllFiles)
				{
					return filter.ApplyTo(Files).Any();
				}

				IReadOnlyList<string> files = await GetFilesAsync(null, null, cancellationToken);
				return filter.ApplyTo(files).Any();
			}

			public async ValueTask<IReadOnlyList<string>> GetFilesAsync(int? minFiles, int? maxFiles, CancellationToken cancellationToken)
			{
				if (HasAllFiles)
				{
					IReadOnlyList<string> stored = Files;
					if (maxFiles.HasValue && stored.Count > maxFiles.Value)
					{
						stored = stored.Take(maxFiles.Value).ToArray();
					}
					return stored;
				}

				// The stored list was truncated, so re-run the diff at the requested width. Do not
				// write the result back: the document is sized for the common case deliberately.
				int requestedCap = Math.Max(minFiles ?? 0, MaxFiles);
				(IReadOnlyList<string> files, _) = await _owner.GetCommitChangedFilesAsync(_streamConfig, Signature, ParentSignature, requestedCap, cancellationToken);

				if (maxFiles.HasValue && files.Count > maxFiles.Value)
				{
					files = files.Take(maxFiles.Value).ToArray();
				}
				return files;
			}
		}

		readonly IMongoService _mongoService;
		readonly IRedisService _redisService;
		readonly IMongoCollection<CachedLoreCommitDoc> _commits;
		readonly IOptionsMonitor<BuildConfig> _buildConfig;
		readonly Tracer _cacheTracer;
		readonly ILogger _cacheLogger;

		static readonly RedisChannel<StreamId> s_commitUpdateChannel = new RedisChannel<StreamId>(RedisChannel.Literal("lore-commit-update"));

		readonly object _replicatorLock = new object();
		readonly Dictionary<StreamId, StreamReplicator> _replicators = new Dictionary<StreamId, StreamReplicator>();
		readonly ITicker _updateStreamsTicker;

		/// <summary>
		/// One long-running subscription per Lore stream.
		/// </summary>
		sealed class StreamReplicator : IAsyncDisposable
		{
			public StreamId StreamId { get; }
			public string Source { get; }
			public BackgroundTask Task { get; }

			public StreamReplicator(StreamId streamId, string source, Func<CancellationToken, Task> body)
			{
				StreamId = streamId;
				Source = source;
				Task = BackgroundTask.StartNew(body);
			}

			public async ValueTask DisposeAsync()
				=> await Task.DisposeAsync();
		}

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreServiceCache(
			IUserCollection userCollection,
			IMongoService mongoService,
			IRedisService redisService,
			IOptionsMonitor<LoreConfig> loreConfig,
			IOptionsMonitor<LoreServerConfig> serverConfig,
			IOptionsMonitor<BuildConfig> buildConfig,
			IClock clock,
			Tracer tracer,
			ILogger<LoreService> logger)
			: base(userCollection, loreConfig, serverConfig, clock, tracer, logger)
		{
			_mongoService = mongoService;
			_redisService = redisService;
			_buildConfig = buildConfig;
			_cacheTracer = tracer;
			_cacheLogger = logger;

			List<MongoIndex<CachedLoreCommitDoc>> indexes = new List<MongoIndex<CachedLoreCommitDoc>>();
			// Identity. Unique on the signature, not the order: the order repeats across branches.
			indexes.Add(MongoIndex.Create<CachedLoreCommitDoc>(keys => keys.Ascending(x => x.StreamId).Ascending(x => x.Signature), true));
			// Range reads and sorts. Safe because it is scoped by stream, and a stream is one branch.
			indexes.Add(MongoIndex.Create<CachedLoreCommitDoc>(keys => keys.Ascending(x => x.StreamId).Descending(x => x.CommitOrder), true));
			indexes.Add(MongoIndex.Create<CachedLoreCommitDoc>(keys => keys.Ascending(x => x.StreamId).Ascending(x => x.CommitTags).Descending(x => x.CommitOrder), true));
			_commits = mongoService.GetCollection<CachedLoreCommitDoc>("LoreCommits", indexes);

			// The interval only governs how soon another server picks the work up after this one stops;
			// UpdateStreamsAsync itself loops until its token is cancelled.
			_updateStreamsTicker = clock.AddSharedTicker<LoreServiceCache>(TimeSpan.FromSeconds(30.0), UpdateStreamsAsync, logger);
		}

		/// <inheritdoc/>
		public override async ValueTask DisposeAsync()
		{
			foreach (SemaphoreSlim gate in _backfillGates.Values)
			{
				gate.Dispose();
			}
			_backfillGates.Clear();

			await StopReplicatorsAsync();
			await _updateStreamsTicker.DisposeAsync();
			await base.DisposeAsync();
		}

		/// <inheritdoc/>
		public override async Task StartAsync(CancellationToken cancellationToken)
		{
			await base.StartAsync(cancellationToken);
			await _updateStreamsTicker.StartAsync();
		}

		/// <inheritdoc/>
		public override async Task StopAsync(CancellationToken cancellationToken)
		{
			await _updateStreamsTicker.StopAsync();
			await StopReplicatorsAsync();
			await base.StopAsync(cancellationToken);
		}

		async Task StopReplicatorsAsync()
		{
			List<StreamReplicator> replicators;
			lock (_replicatorLock)
			{
				replicators = new List<StreamReplicator>(_replicators.Values);
				_replicators.Clear();
			}

			foreach (StreamReplicator replicator in replicators)
			{
				try
				{
					await replicator.DisposeAsync();
				}
				catch (Exception ex)
				{
					_cacheLogger.LogWarning(ex, "Exception while stopping Lore commit replicator for stream {StreamId}", replicator.StreamId);
				}
			}
		}

		#region Replication

		/// <summary>
		/// Identifies what a stream's replicated window was built from. Repointing a stream at another
		/// repository or branch renumbers its commits, so a change here invalidates the window.
		/// </summary>
		static string GetSourceKey(StreamConfig streamConfig)
			=> $"{streamConfig.RepositoryName}#{streamConfig.DefaultBranchName ?? String.Empty}";

		/// <summary>
		/// Runs for as long as this server holds the shared ticker, keeping one replicator per Lore
		/// stream alive.
		/// </summary>
		/// <remarks>
		/// The loop lives INSIDE the tick, and the finally stops every replicator, because the ticker
		/// is shared: exactly one server should be polling Lore for a given stream, and when this one
		/// loses the lease its token is cancelled and its replicators have to go with it. Starting
		/// them from a short tick and leaving them running would give a second server its own set the
		/// next time the lease moved. Same shape as PerforceServiceCache.UpdateCommitsAsync.
		/// </remarks>
		async ValueTask UpdateStreamsAsync(CancellationToken cancellationToken)
		{
			try
			{
				for (; ; )
				{
					await UpdateStreamReplicatorsAsync();
					await Task.Delay(TimeSpan.FromSeconds(30.0), cancellationToken);
				}
			}
			finally
			{
				await StopReplicatorsAsync();
			}
		}

		/// <summary>
		/// Starts a replicator for every configured Lore stream and stops the ones that went away.
		/// </summary>
		/// <remarks>
		/// Takes no cancellation token deliberately: each replicator carries its own, handed to it by
		/// <see cref="BackgroundTask"/>, and stopping one is a dispose that cannot be cancelled. The
		/// caller's token governs the loop around this method, not the work inside it.
		/// </remarks>
		async Task UpdateStreamReplicatorsAsync()
		{
			Dictionary<StreamId, StreamConfig> loreStreams = new Dictionary<StreamId, StreamConfig>();
			foreach (StreamConfig streamConfig in _buildConfig.CurrentValue.Streams)
			{
				if (streamConfig.VCS.Equals(Name, StringComparison.OrdinalIgnoreCase) && !String.IsNullOrEmpty(streamConfig.RepositoryName))
				{
					loreStreams[streamConfig.Id] = streamConfig;
				}
			}

			List<StreamReplicator> stopped = new List<StreamReplicator>();
			lock (_replicatorLock)
			{
				foreach (StreamReplicator replicator in _replicators.Values.ToArray())
				{
					// Stop a replicator whose stream is gone, or whose repository or branch changed -
					// the running subscription is walking the wrong branch in the second case.
					if (!loreStreams.TryGetValue(replicator.StreamId, out StreamConfig? current) || !String.Equals(replicator.Source, GetSourceKey(current), StringComparison.Ordinal))
					{
						_replicators.Remove(replicator.StreamId);
						stopped.Add(replicator);
					}
				}

				foreach ((StreamId streamId, StreamConfig streamConfig) in loreStreams)
				{
					if (!_replicators.ContainsKey(streamId))
					{
						string source = GetSourceKey(streamConfig);
						_cacheLogger.LogInformation("Starting Lore commit replication for stream {StreamId} ({Source})", streamId, source);
						_replicators[streamId] = new StreamReplicator(streamId, source, ctx => ReplicateStreamAsync(streamId, source, ctx));
					}
				}
			}

			foreach (StreamReplicator replicator in stopped)
			{
				_cacheLogger.LogInformation("Stopping Lore commit replication for stream {StreamId}", replicator.StreamId);
				try
				{
					await replicator.DisposeAsync();
				}
				catch (Exception ex)
				{
					_cacheLogger.LogWarning(ex, "Exception while stopping Lore commit replicator for stream {StreamId}", replicator.StreamId);
				}
			}
		}

		async Task ReplicateStreamAsync(StreamId streamId, string source, CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				try
				{
					await ReplicateStreamOnceAsync(streamId, source, cancellationToken);
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					break;
				}
				catch (Exception ex)
				{
					_cacheLogger.LogError(ex, "Lore commit replication failed for stream {StreamId}; restarting", streamId);
					await Task.Delay(TimeSpan.FromSeconds(30.0), cancellationToken);
				}
			}
		}

		async Task ReplicateStreamOnceAsync(StreamId streamId, string source, CancellationToken cancellationToken)
		{
			if (!_buildConfig.CurrentValue.TryGetStream(streamId, out StreamConfig? streamConfig))
			{
				return;
			}

			// Resolve the window this run continues from. A source change means the numbers already
			// stored describe commits on a different branch, so drop them rather than interleaving.
			CacheState cacheState = await _mongoService.GetSingletonAsync<CacheState>(cancellationToken);
			if (!cacheState.Streams.TryGetValue(streamId, out StreamState? streamState) || !String.Equals(streamState.Source, source, StringComparison.Ordinal))
			{
				if (streamState != null)
				{
					_cacheLogger.LogInformation("Lore stream {StreamId} now points at {Source} (was {PrevSource}); discarding replicated commits", streamId, source, streamState.Source);
					await _commits.DeleteManyAsync(Builders<CachedLoreCommitDoc>.Filter.Eq(x => x.StreamId, streamId), cancellationToken);
				}
				streamState = null;
			}

			// Start from the newest replicated commit, or from the branch tip on a cold cache. Seeding
			// at the tip rather than at revision 0 is deliberate: backfilling the entire history would
			// cost one RevisionInfo per commit ever made, and reads below the window fall through to
			// the live service anyway.
			CommitSource liveCommits = (CommitSource)base.GetCommits(streamConfig);
			liveCommits.ThrowOnBranchRewrite = true;

			CommitIdWithOrder watermark;
			if (streamState != null && streamState.MaxCommitName.Length > 0)
			{
				// Resume from a real commit id, not one synthesised as (empty name, order). An id with
				// no name is not a commit: TryGetOrder rejects it by design, so anything that resolves
				// through that path would silently restart the subscription from zero.
				watermark = new CommitIdWithOrder(streamState.MaxCommitName, streamState.MaxCommitOrder);

				// The source key cannot see a branch rewritten upstream under the same name. Checked here
				// as well as by the subscription because the subscription only looks back as far as its
				// gap cap, and a branch that has grown that far past the rewrite would hide it.
				if (!await liveCommits.IsOnBranchAsync(watermark, cancellationToken))
				{
					_cacheLogger.LogWarning("Lore stream {StreamId}: newest replicated commit {CommitId} (revision {Order}) is no longer on the branch; discarding replicated commits", streamId, watermark.Name, watermark.Order);
					await DiscardWindowAsync(streamId, cancellationToken);
					return;
				}
			}
			else
			{
				// Cold cache. Seed at the branch tip rather than backfilling: a full history walk would
				// cost one RevisionInfo per commit ever made, and reads below the window fall through
				// to the live service anyway.

				// Start from nothing: drop any window entry and every stored document. A window entry can
				// reach here without a resumable name (written before the field existed), and keeping its
				// bounds over deleted documents would make range reads trust a window with nothing in it.
				// Documents can outlive their window when a discard is cut short between its two steps.
				await DiscardWindowAsync(streamId, cancellationToken);

				ICommit tip = await liveCommits.GetLatestAsync(cancellationToken);
				await WriteCommitAsync(streamConfig, source, tip, cancellationToken);
				watermark = tip.Id;
			}

			try
			{
				await foreach (ICommit commit in liveCommits.SubscribeAsync(watermark, null, cancellationToken))
				{
					await WriteCommitAsync(streamConfig, source, commit, cancellationToken);
				}
			}
			catch (LoreBranchRewrittenException ex)
			{
				// The window holds the old history under numbers the branch now gives to other revisions,
				// so range reads would serve commits that are no longer on it. Returning lets the caller's
				// loop start over from a cold cache, seeded at the new tip.
				_cacheLogger.LogWarning(ex, "Lore stream {StreamId}: branch was rewritten; discarding replicated commits", streamId);
				await DiscardWindowAsync(streamId, cancellationToken);
			}
		}

		/// <summary>
		/// Forgets everything replicated for a stream, so the next replication run seeds from the tip.
		/// </summary>
		/// <remarks>
		/// The window entry goes first: with it gone, new reads stop trusting the collection and read
		/// live. A read that loaded the window just before can still see a partly deleted range, once. If
		/// this is cut short between the two steps the documents outlive the window; the cold start in
		/// <see cref="ReplicateStreamOnceAsync"/> clears them. A repoint does not need this - the new
		/// source key already fails the window check - but a rewrite under the same key does.
		/// </remarks>
		async Task DiscardWindowAsync(StreamId streamId, CancellationToken cancellationToken)
		{
			await _mongoService.UpdateSingletonAsync<CacheState>(state => state.Streams.Remove(streamId), cancellationToken);
			await _commits.DeleteManyAsync(Builders<CachedLoreCommitDoc>.Filter.Eq(x => x.StreamId, streamId), cancellationToken);
		}

		async Task WriteCommitAsync(StreamConfig streamConfig, string source, ICommit commit, CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _cacheTracer.StartActiveSpan($"{nameof(LoreServiceCache)}.{nameof(WriteCommitAsync)}");
			span.SetAttribute("stream", streamConfig.Name);
			span.SetAttribute("commit", commit.Id.Name);

			CachedLoreCommitDoc doc = await CachedLoreCommitDoc.FromCommitAsync(commit, cancellationToken);

			FilterDefinition<CachedLoreCommitDoc> filter = Builders<CachedLoreCommitDoc>.Filter.Expr(x => x.StreamId == doc.StreamId && x.Signature == doc.Signature);
			try
			{
				await _commits.ReplaceOneAsync(filter, doc, new ReplaceOptions { IsUpsert = true }, cancellationToken);
			}
			catch (MongoWriteException ex) when (ex.WriteError?.Category == ServerErrorCategory.DuplicateKey)
			{
				// Another revision is stored at this number: history the branch no longer has, stored
				// before a rewrite - by a point lookup answered from Lore's stale list cache, say. The
				// replicator follows the branch as it is now, so its revision wins. Left in place, the
				// unique index on (stream, order) would refuse this write on every retry.
				_cacheLogger.LogWarning("Lore commit {Signature} for stream {StreamId} replaces a different stored revision at {Order}", doc.Signature, doc.StreamId, doc.CommitOrder);
				await _commits.DeleteManyAsync(x => x.StreamId == doc.StreamId && x.CommitOrder == doc.CommitOrder && x.Signature != doc.Signature, cancellationToken);
				await _commits.ReplaceOneAsync(filter, doc, new ReplaceOptions { IsUpsert = true }, cancellationToken);
			}

			await _mongoService.UpdateSingletonAsync<CacheState>(state => ExtendWindow(state, streamConfig.Id, source, doc.CommitOrder, doc.Signature), cancellationToken);

			await _redisService.PublishAsync(s_commitUpdateChannel, streamConfig.Id, CommandFlags.FireAndForget);

			_cacheLogger.LogDebug("Cached Lore commit {CommitId} (revision {Order}) for stream {StreamId} with {NumFiles} files (hasAllFiles={HasAllFiles})",
				doc.Signature, doc.CommitOrder, doc.StreamId, doc.Files.Count, doc.HasAllFiles);
		}

		/// <summary>
		/// One gate per stream, held for the duration of a read-path window extension.
		/// </summary>
		/// <remarks>
		/// In-process only: each server has its own, so the fleet can still extend the same range once
		/// per process. The fix for that is moving extension onto the replicator's shared ticker, which
		/// <see cref="IClock.AddSharedTicker"/> runs once across all processes.
		/// </remarks>
		readonly ConcurrentDictionary<StreamId, SemaphoreSlim> _backfillGates = new ConcurrentDictionary<StreamId, SemaphoreSlim>();

		/// <summary>
		/// Gets the backfill gate for a stream, creating it on first use. Bounded by the number of Lore
		/// streams, so there is nothing to evict.
		/// </summary>
		SemaphoreSlim GetBackfillGate(StreamId streamId)
			=> _backfillGates.GetOrAdd(streamId, _ => new SemaphoreSlim(1, 1));

		/// <summary>
		/// Writes a commit read live during a range backfill and lowers the window's floor to include it.
		/// </summary>
		/// <remarks>
		/// Unlike the point-lookup store-back this DOES move the window: the replicator seeds at the tip
		/// and only grows upward, so nothing else ever makes old commits cheap. The document must be
		/// complete for that to be safe - inside the window a tag-filtered range query matches on stored
		/// tags and would omit a commit whose tags were never computed.
		///
		/// Redis is not notified: that channel wakes subscriptions watching the tip, and this adds
		/// history below them.
		/// </remarks>
		async ValueTask StoreBackfilledCommitAsync(StreamConfig streamConfig, string source, CachedLoreCommitDoc doc, CancellationToken cancellationToken)
		{
			try
			{
				await _commits.ReplaceOneAsync(
					x => x.StreamId == doc.StreamId && x.CommitOrder == doc.CommitOrder,
					doc,
					new ReplaceOptions { IsUpsert = true },
					cancellationToken);

				await _mongoService.UpdateSingletonAsync<CacheState>(state => ExtendWindow(state, streamConfig.Id, source, doc.CommitOrder, doc.Signature), cancellationToken);
			}
			catch (MongoWriteException ex)
			{
				// A concurrent reader backfilled the same commit. Its document says the same thing.
				_cacheLogger.LogDebug(ex, "Lore commit {Signature} for stream {StreamId} was backfilled concurrently", doc.Signature, doc.StreamId);
			}
		}

		/// <summary>
		/// Whether an exception is how a cancelled <see cref="CancellationToken"/> came back from a live
		/// read, so a self-imposed deadline can be told apart from a real failure.
		/// </summary>
		/// <remarks>
		/// The gRPC arm is the one that actually fires: Grpc.Net.Client converts a cancelled token into
		/// an RpcException with StatusCode.Cancelled rather than an OperationCanceledException. The
		/// plain form covers cancellation seen before the call goes out. Missing either lets a deadline
		/// escape as an unhandled 500 with an opaque gRPC message.
		/// </remarks>
		internal static bool IsCancellation(Exception ex)
			=> ex is OperationCanceledException
				|| (ex is Grpc.Core.RpcException rpcException && rpcException.StatusCode == Grpc.Core.StatusCode.Cancelled);

		/// <summary>
		/// Whether a lower bound is revision number 0, which names no commit. As a lower bound it means
		/// "before the first revision" - a schedule that has never triggered stores it - and the live
		/// walk reads it that way. Resolved as a commit id it is the branch tip instead, because a
		/// request for number 0 asks Lore for the tip.
		/// </summary>
		internal static bool IsBeforeFirstRevision(CommitId commitId)
			=> ClassifyCommitId(commitId.Name, out ulong revisionNumber) == LoreCommitIdKind.RevisionNumber && revisionNumber == 0;

		static bool ExtendWindow(CacheState state, StreamId streamId, string source, int commitOrder, string commitName)
		{
			if (!state.Streams.TryGetValue(streamId, out StreamState? streamState) || !String.Equals(streamState.Source, source, StringComparison.Ordinal))
			{
				state.Streams[streamId] = new StreamState { MinCommitOrder = commitOrder, MaxCommitOrder = commitOrder, MaxCommitName = commitName, Source = source };
				return true;
			}

			bool modified = false;
			if (commitOrder < streamState.MinCommitOrder)
			{
				streamState.MinCommitOrder = commitOrder;
				modified = true;
			}
			if (commitOrder > streamState.MaxCommitOrder || streamState.MaxCommitName.Length == 0)
			{
				streamState.MaxCommitOrder = Math.Max(commitOrder, streamState.MaxCommitOrder);
				streamState.MaxCommitName = commitName;
				modified = true;
			}
			return modified;
		}

		#endregion

		#region ICommitCollection implementation

		/// <summary>
		/// Serves commits from the replicated window, falling through to the live service outside it.
		/// </summary>
		class CachedLoreCommitSource : CommitSource
		{
			readonly LoreServiceCache _owner;

			public CachedLoreCommitSource(LoreServiceCache owner, StreamConfig streamConfig, ILogger logger)
				: base(owner, streamConfig, logger)
			{
				_owner = owner;
			}

			async Task<StreamState?> GetStreamStateAsync(CancellationToken cancellationToken)
			{
				CacheState cacheState = await _owner._mongoService.GetSingletonAsync<CacheState>(cancellationToken);
				if (cacheState.Streams.TryGetValue(StreamConfig.Id, out StreamState? streamState) && String.Equals(streamState.Source, GetSourceKey(StreamConfig), StringComparison.Ordinal))
				{
					return streamState;
				}
				return null;
			}

			/// <summary>
			/// Looks a commit id up in the replicated window, by signature or by per-branch revision
			/// number. Returns null when the id is not cached, leaving the caller to fall through to
			/// the live service.
			/// </summary>
			/// <remarks>
			/// A revision number is a valid key here despite not being a global identity: documents are
			/// stream-scoped, and the unique index on (StreamId, CommitOrder) asserts the pair names one
			/// commit. Answering from Mongo avoids the live branch walk, which costs O(tip - N).
			/// </remarks>
			async ValueTask<CachedLoreCommitDoc?> FindCachedAsync(CommitId commitId, CancellationToken cancellationToken)
			{
				LoreCommitIdKind kind = ClassifyCommitId(commitId.Name, out ulong revisionNumber);
				if (kind != LoreCommitIdKind.Signature && kind != LoreCommitIdKind.RevisionNumber)
				{
					// A branch name resolves to a tip, which moves; never answer that from a cache.
					// An invalid id has no reading at all.
					return null;
				}

				// Confirm the documents still describe this stream's current repository and branch:
				// GetStreamStateAsync returns null on a Source mismatch. Revision 5000 of one repository
				// is an unrelated commit to revision 5000 of another, and two projects on separate
				// repositories both have a "main". Signatures need it too - globally unique names the same
				// content, but the document also asserts an order and a stream membership.
				//
				// The window BOUNDS are deliberately not checked; they only tell a RANGE query whether an
				// absent document means "no such commit" or "not replicated".
				if (await GetStreamStateAsync(cancellationToken) == null)
				{
					return null;
				}

				if (kind == LoreCommitIdKind.Signature)
				{
					return await _owner._commits.Find(x => x.StreamId == StreamConfig.Id && x.Signature == commitId.Name).FirstOrDefaultAsync(cancellationToken);
				}

				// A number beyond the order field's range was never written, so there is nothing to
				// find; ToOrder would throw here for no benefit.
				if (revisionNumber > Int32.MaxValue)
				{
					return null;
				}

				int order = (int)revisionNumber;
				return await _owner._commits.Find(x => x.StreamId == StreamConfig.Id && x.CommitOrder == order).FirstOrDefaultAsync(cancellationToken);
			}

			/// <summary>
			/// Stores a commit that was resolved live, so no later request has to derive it again.
			/// Best-effort: losing the write costs a repeat resolution, not correctness.
			/// </summary>
			/// <remarks>
			/// A revision number is a POSITION - resolving one costs a walk from the branch tip, indexed but
			/// still proportional to the distance, where a signature is an O(1) content-addressed read.
			/// Every commit id recorded before Lore identity became the signature holds a decimal, so
			/// without this those records re-pay the walk forever.
			///
			/// Deliberately does NOT move the window, unlike <see cref="WriteCommitAsync"/> and
			/// <see cref="StoreBackfilledCommitAsync"/>. The window is a CONTIGUOUS range and this reaches
			/// an isolated commit far below it; widening it would claim everything between was replicated.
			///
			/// Tags and files are left uncomputed - a RevisionDiff each, and the batch route wants
			/// neither. <see cref="CachedLoreCommitDoc.TagsPopulated"/> and
			/// <see cref="CachedLoreCommitDoc.HasAllFiles"/> record that so a later reader recomputes.
			/// </remarks>
			async ValueTask StoreResolvedCommitAsync(ICommit commit, CancellationToken cancellationToken)
			{
				CachedLoreCommitDoc doc = new CachedLoreCommitDoc(commit, (commit as Commit)?.ParentHash, [], [], false)
				{
					TagsPopulated = false,
				};

				try
				{
					// Insert, never replace. This only runs after FindCachedAsync found nothing, but a
					// replicator tick or another request can land a COMPLETE document in between, and an
					// upsert would downgrade it to this tagless one. Losing the race is correct.
					await _owner._commits.InsertOneAsync(doc, null, cancellationToken);
				}
				catch (MongoWriteException ex) when (ex.WriteError?.Category == ServerErrorCategory.DuplicateKey)
				{
					// Exactly the race above: whoever got there first holds a document at least as good.
					Logger.LogDebug(ex, "Lore commit {Signature} for stream {StreamId} was stored concurrently", doc.Signature, doc.StreamId);
				}
			}

			/// <summary>
			/// How long a live read of a commit named only by a revision number may run before it is
			/// abandoned.
			/// </summary>
			/// <remarks>
			/// Resolving a number costs a walk from the branch tip - indexed, via
			/// <see cref="LoreService.ResolveRevisionNumberAsync"/>, but still proportional to the distance
			/// below the tip. Far enough down it exceeds Lore's own request handler timeout, and the caller
			/// waits that out only to get a 500, or on the batch route a silent X-Missing-Commits entry.
			/// Set above the cost of a read just below the window and well below Lore's timeout.
			/// </remarks>
			static readonly TimeSpan s_liveRevisionNumberTimeout = TimeSpan.FromSeconds(30.0);

			/// <summary>
			/// Whether an exception is how a cancelled <see cref="CancellationToken"/> came back from the
			/// live read. See <see cref="LoreServiceCache.IsCancellation"/>.
			/// </summary>
			static bool IsCancellation(Exception ex)
				=> LoreServiceCache.IsCancellation(ex);

			/// <inheritdoc/>
			public override async Task<ICommit> GetAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				CachedLoreCommitDoc? doc = await FindCachedAsync(commitId, cancellationToken);
				if (doc != null)
				{
					doc.PostLoad(_owner, StreamConfig);
					return doc;
				}

				// A signature that missed the cache is still a direct content-addressed read live, so
				// only a revision number needs the store-back and the guard below.
				if (ClassifyCommitId(commitId.Name, out ulong revisionNumber) != LoreCommitIdKind.RevisionNumber || revisionNumber > Int32.MaxValue)
				{
					return await base.GetAsync(commitId, cancellationToken);
				}

				using CancellationTokenSource timeoutCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				timeoutCts.CancelAfter(s_liveRevisionNumberTimeout);
				try
				{
					ICommit resolved = await base.GetAsync(commitId, timeoutCts.Token);

					// Derived the hard way once; store it so nothing walks for this number again. The
					// lookup at the top of this method is what finds it next time.
					await StoreResolvedCommitAsync(resolved, cancellationToken);
					return resolved;
				}
				catch (Exception ex) when (IsCancellation(ex) && timeoutCts.IsCancellationRequested && !cancellationToken.IsCancellationRequested)
				{
					// Must NOT escape as an OperationCanceledException: the batch route's handler
					// records a per-commit failure for every exception EXCEPT that one, which it treats
					// as the client going away and rethrows - so a timeout here would fail the whole
					// batch instead of the single commit it belongs to.
					StreamState? streamState = await GetStreamStateAsync(CancellationToken.None);

					// The batch route turns this into one entry in a response header and nothing else, so
					// without a log there is no server-side trace of it at all.
					Logger.LogWarning("Timed out resolving revision {Revision} in Lore stream {StreamId} after {Seconds}s; it is outside the replicated commit cache", commitId.Name, StreamConfig.Id, s_liveRevisionNumberTimeout.TotalSeconds);

					string window = (streamState == null)
						? "no commits have been replicated for this stream"
						: $"the replicated window covers revisions {streamState.MinCommitOrder} to {streamState.MaxCommitOrder}";

					throw new CommitCollectionException(
						$"Timed out resolving revision {commitId.Name} in Lore stream '{StreamConfig.Id}' after {s_liveRevisionNumberTimeout.TotalSeconds:0}s. " +
						$"It is outside the replicated commit cache ({window}), and Lore resolves a revision number by walking the branch back from its tip, " +
						$"so the cost grows with the distance below the tip. Name the commit by its revision signature to read it directly.",
						null);
				}
			}

			/// <summary>
			/// Serves a commit range from the replicated window, extending it downward on demand and
			/// falling through to the live service for anything it still cannot cover.
			/// </summary>
			/// <remarks>
			/// Same shape as <c>PerforceServiceCache.CachedCommitSource.FindAsync</c>. Three stages:
			///
			/// CLAMP the upper bound to what is replicated rather than disqualifying the window. The
			/// replicator polls, so the tip usually sits a commit or two above it, and treating that as a
			/// miss would send the common case live. The cost is that an interactive read can trail the
			/// branch by up to one poll interval; schedules do not pay it, they use SubscribeAsync.
			///
			/// BACKFILL below the window - read live once, cache it, lower the floor - because the
			/// replicator only grows upward and nothing else makes old commits cheap. Only for
			/// tag-filtered queries: a document inside the window must carry its tags, and computing them
			/// costs a diff per commit that a query which never asked about tags should not pay.
			///
			/// Then FALL THROUGH live for whatever remains.
			/// </remarks>
			public override async IAsyncEnumerable<ICommit> FindAsync(
				CommitId? minCommitId = null,
				bool includeMinCommit = true,
				CommitId? maxCommitId = null,
				bool includeMaxCommit = true,
				int? maxResults = null,
				IReadOnlyList<CommitTag>? tags = null,
				CommitSortOrder sortOrder = CommitSortOrder.Descending,
				[EnumeratorCancellation] CancellationToken cancellationToken = default)
			{
				// A tag the stream does not configure can never appear on any of its commits - only
				// configured tags are ever attached - so the answer is empty without asking anything. Worth
				// checking because `tags` is a free-text query parameter: a typo otherwise sends the live
				// walk through its entire scan cap computing a diff per commit, looking for something that
				// cannot be there.
				if (tags != null && tags.Count > 0 && !tags.Any(x => StreamConfig.TryGetCommitTagFilter(x, out _)))
				{
					Logger.LogDebug("Lore commit query on stream {StreamId} names no configured commit tag; returning empty", StreamConfig.Id);
					yield break;
				}

				StreamState? streamState = await GetStreamStateAsync(cancellationToken);

				int? minOrder = await TryResolveMinOrderAsync(minCommitId, cancellationToken);
				int? maxOrder = await TryResolveOrderAsync(maxCommitId, cancellationToken);

				// Everything below reasons in orders, so anything that cannot be expressed that way leaves
				// now, passing the caller's arguments on VERBATIM. A supplied bound that did not resolve is
				// the case that matters: reducing it to a null order would silently widen the query to
				// "unbounded on that side". Ascending leaves because with a limit it means the OLDEST n,
				// which cannot be assembled from a clamped head plus a backfilled tail - IssueService's
				// bidirectional suspect query depends on that.
				bool boundsUsable = (minCommitId == null || minOrder != null) && (maxCommitId == null || maxOrder != null);
				if (streamState == null || !boundsUsable || sortOrder != CommitSortOrder.Descending)
				{
					await foreach (ICommit commit in base.FindAsync(minCommitId, includeMinCommit, maxCommitId, includeMaxCommit, maxResults, tags, sortOrder, cancellationToken))
					{
						yield return commit;
					}
					yield break;
				}

				// Fold exclusivity into the orders once, here, so everything below deals only in
				// inclusive ranges. Same normalisation the Perforce cache opens with.
				if (minOrder != null && !includeMinCommit)
				{
					minOrder = minOrder.Value + 1;
				}
				if (maxOrder != null && !includeMaxCommit)
				{
					maxOrder = maxOrder.Value - 1;
				}

				if (minOrder != null && maxOrder != null && minOrder.Value > maxOrder.Value)
				{
					yield break;
				}

				int remaining = maxResults ?? Int32.MaxValue;

				if (maxOrder == null || maxOrder.Value > streamState.MinCommitOrder)
				{
					int cacheMax = Math.Min(maxOrder ?? streamState!.MaxCommitOrder, streamState!.MaxCommitOrder);
					int cacheMin = Math.Max(minOrder ?? streamState.MinCommitOrder, streamState.MinCommitOrder);

					if (cacheMin <= cacheMax)
					{
						FilterDefinition<CachedLoreCommitDoc> filter = Builders<CachedLoreCommitDoc>.Filter.Eq(x => x.StreamId, StreamConfig.Id);
						filter &= Builders<CachedLoreCommitDoc>.Filter.Gte(x => x.CommitOrder, cacheMin);
						filter &= Builders<CachedLoreCommitDoc>.Filter.Lte(x => x.CommitOrder, cacheMax);

						if (tags != null && tags.Count > 0)
						{
							filter &= (tags.Count == 1)
								? Builders<CachedLoreCommitDoc>.Filter.AnyEq(x => x.CommitTags, tags[0])
								: Builders<CachedLoreCommitDoc>.Filter.AnyIn(x => x.CommitTags, tags);
						}

						using (IAsyncCursor<CachedLoreCommitDoc> cursor = await _owner._commits.Find(filter).SortByDescending(x => x.CommitOrder).Limit(remaining == Int32.MaxValue ? null : remaining).ToCursorAsync(cancellationToken))
						{
							while (await cursor.MoveNextAsync(cancellationToken))
							{
								foreach (CachedLoreCommitDoc doc in cursor.Current)
								{
									doc.PostLoad(_owner, StreamConfig);
									yield return doc;
									remaining--;
								}
							}
						}
					}

					// The caller's range never reached below the window, so there is nothing to backfill.
					if (minOrder != null && minOrder.Value >= streamState.MinCommitOrder)
					{
						yield break;
					}

					maxOrder = streamState.MinCommitOrder - 1;

					// Backfill ONLY for a tag-filtered query. A document has to carry its tags, and computing
					// tags costs a RevisionDiff per commit: ~310ms against ~6ms to read the same commit
					// without one. A tag query pays that either way, so caching is free value; a query that
					// never asked would be paying half a minute for a later query that may never come.
					//
					// This is where the Perforce shape stops transferring - there, changed files arrive
					// with the description, so completing a document is free. Lore charges a separate diff.
					bool backfillWorthwhile = tags != null && tags.Count > 0;

					// One extension at a time per stream, and never wait for it. Concurrent readers over the
					// same range would otherwise each write the same documents; whoever arrives second
					// skips the backfill and takes the live path it would have taken anyway. Try-acquire
					// rather than wait, because waiting would queue readers behind a backfill that runs
					// for tens of seconds. Bounds duplication within one process only - see the gate field.
					SemaphoreSlim? backfillGate = null;
					if (remaining > 0 && maxOrder.Value > 0 && backfillWorthwhile)
					{
						backfillGate = _owner.GetBackfillGate(StreamConfig.Id);
						if (!await backfillGate.WaitAsync(0, cancellationToken))
						{
							backfillGate = null;
						}
					}

					if (backfillGate != null)
					{
						// Read live WITHOUT the tag filter and match afterwards: the document being written
						// has to carry every tag it qualifies for, not just the ones this caller asked
						// about, or the next tag query over the same range gets a wrong answer from it.
						//
						// Always the widened allowance, since this only runs for a tag-filtered query: the
						// walk reads more commits than it yields. Computed from maxResults rather than the
						// already-decremented `remaining`, and saturating, because doubling a value near
						// Int32.MaxValue wraps negative and a negative limit makes the live walk return
						// nothing at all.
						int? backfillLimit = (maxResults == null) ? null : (int)Math.Min(2L * remaining, Int32.MaxValue);

						CommitId backfillMax = new CommitId(maxOrder.Value.ToString(System.Globalization.CultureInfo.InvariantCulture));
						CommitId? backfillMin = (minOrder == null) ? null : new CommitId(minOrder.Value.ToString(System.Globalization.CultureInfo.InvariantCulture));

						int backfilled = 0;
						int? lowestBackfilled = null;

						// try/finally, not a statement after the loop: the loop exits by `yield break` as soon
						// as the page fills, which is the common case, so anything after it would never run.
						// An iterator forbids catch around a yield but allows finally, which also covers the
						// caller abandoning the enumeration.
						try
						{
							await foreach (ICommit commit in base.FindAsync(backfillMin, true, backfillMax, true, backfillLimit, null, sortOrder, cancellationToken))
							{
								CachedLoreCommitDoc doc = await CachedLoreCommitDoc.FromCommitAsync(commit, cancellationToken);
								doc.PostLoad(_owner, StreamConfig);
								await _owner.StoreBackfilledCommitAsync(StreamConfig, GetSourceKey(StreamConfig), doc, cancellationToken);
								lowestBackfilled = doc.CommitOrder;
								backfilled++;

								if (tags == null || tags.Count == 0 || tags.Any(x => doc.CommitTags.Contains(x)))
								{
									yield return doc;
									if (--remaining <= 0)
									{
										yield break;
									}
								}
							}
						}
						finally
						{
							backfillGate.Release();

							if (lowestBackfilled != null)
							{
								// Information, not Debug: infrequent, it is why the request was slow, and it
								// records the cache permanently getting deeper. The per-query cache-or-live
								// line stays at Debug precisely because it is none of those things - it
								// fires on every commit query and would drown the log.
								Logger.LogInformation("Extended the Lore commit cache for stream {StreamId} down to revision {Order} by backfilling {Count} commits", StreamConfig.Id, lowestBackfilled.Value, backfilled);
							}
						}

						// The backfill can stop on its allowance rather than the range - likely with a tag
						// filter, which reads more than it yields. The fallthrough must resume strictly BELOW
						// what it covered, or it re-reads the same range and yields the same commits twice.
						if (lowestBackfilled != null)
						{
							maxOrder = lowestBackfilled.Value - 1;
							if (maxOrder.Value <= 0 || (minOrder != null && maxOrder.Value < minOrder.Value))
							{
								yield break;
							}
						}
					}
				}

				if (remaining > 0)
				{
					Logger.LogDebug("Lore commit query on stream {StreamId} going live for the remainder (min {MinOrder}, max {MaxOrder})", StreamConfig.Id, minOrder, maxOrder);

					CommitId? liveMin = (minOrder == null) ? null : new CommitId(minOrder.Value.ToString(System.Globalization.CultureInfo.InvariantCulture));
					CommitId? liveMax = (maxOrder == null) ? maxCommitId : new CommitId(maxOrder.Value.ToString(System.Globalization.CultureInfo.InvariantCulture));

					// maxResults, not `remaining == Int32.MaxValue`: the cached read above may have
					// decremented `remaining` off that sentinel, which would turn "no limit" into a
					// limit of about two billion. Harmless in practice, wrong in principle.
					await foreach (ICommit commit in base.FindAsync(liveMin, true, liveMax, true, (maxResults == null) ? null : remaining, tags, sortOrder, cancellationToken))
					{
						yield return commit;
						if (--remaining <= 0)
						{
							yield break;
						}
					}
				}
			}

			/// <summary>
			/// Resolves a commit id to an order without a per-commit round trip where possible: an id
			/// that already carries an order answers for free, a replicated signature answers from
			/// Mongo, and only an unknown id falls through to the live service.
			/// </summary>
			async ValueTask<int?> TryResolveOrderAsync(CommitId? commitId, CancellationToken cancellationToken)
			{
				if (commitId == null)
				{
					return null;
				}
				// A numeric name already carries its own order, so this answers without any lookup -
				// which is why a numeric bound was never the slow case here.
				if (commitId.TryGetOrder() is int order && order != 0)
				{
					return order;
				}

				CachedLoreCommitDoc? doc = await FindCachedAsync(commitId, cancellationToken);
				if (doc != null)
				{
					return doc.CommitOrder;
				}

				try
				{
					CommitIdWithOrder resolved = await base.GetOrderedAsync(commitId, cancellationToken);
					return resolved.Order;
				}
				catch (CommitCollectionException)
				{
					return null;
				}
			}

			/// <summary>
			/// Resolves a lower bound to an order. Revision number 0 is order 0 here, not the tip that
			/// <see cref="TryResolveOrderAsync"/> resolves it to: a range bounded below by the tip is
			/// empty, so a schedule that has never triggered would never find a change to start.
			/// </summary>
			async ValueTask<int?> TryResolveMinOrderAsync(CommitId? minCommitId, CancellationToken cancellationToken)
			{
				if (minCommitId != null && IsBeforeFirstRevision(minCommitId))
				{
					return 0;
				}
				return await TryResolveOrderAsync(minCommitId, cancellationToken);
			}

			/// <inheritdoc/>
			public override async ValueTask<CommitIdWithOrder> GetOrderedAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				if (commitId is CommitIdWithOrder ordered && ordered.Order > 0)
				{
					return ordered;
				}

				// A bare number reaches here from any route that takes a legacy numeric change - the
				// jobs list's maxChange among them - and the base implementation resolves it by reading
				// the whole commit, which is the branch walk. Both lookups below answer with one indexed
				// query, and return the signature as the name rather than echoing the number, so callers
				// downstream carry the commit's real identity.
				CachedLoreCommitDoc? doc = await FindCachedAsync(commitId, cancellationToken);
				if (doc != null)
				{
					return new CommitIdWithOrder(doc.Signature, doc.CommitOrder);
				}

				// The base reads the commit through GetAsync, which is virtual, so it lands in THIS
				// GetAsync rather than the base one. That matters: for a bare number the read is the branch
				// walk, and the base GetAsync would run it without the deadline and without storing what
				// it derived, so a deep number on this route (the jobs list's maxChange, among others) would
				// stall until Lore's own timeout and then do it all again on the next request. The override
				// supplies both. The base then checks that a signature it was given is on this stream's
				// branch, which a miss on the replicated window above leaves open.
				return await base.GetOrderedAsync(commitId, cancellationToken);
			}

			/// <inheritdoc/>
			public override async IAsyncEnumerable<ICommit> SubscribeAsync(
				CommitId minCommitId,
				IReadOnlyList<CommitTag>? tags = null,
				[EnumeratorCancellation] CancellationToken cancellationToken = default)
			{
				// Nothing replicated yet, so there is nothing to read and nothing to wait for. Reading
				// the empty collection and blocking on Redis would make this yield forever without ever
				// producing a commit - and callers here are IssueTagService and the schedule triggers,
				// which would simply stop working, silently. Fall through to the live subscription until
				// the replicator has a window.
				StreamState? initialState = await GetStreamStateAsync(cancellationToken);
				if (initialState == null)
				{
					await foreach (ICommit commit in base.SubscribeAsync(minCommitId, tags, cancellationToken))
					{
						yield return commit;
					}
					yield break;
				}

				// A watermark with no order on this branch - rewritten away upstream, or never on it -
				// would read as order 0 below and replay the whole window. The live subscription knows how
				// to resume from such a watermark, so hand it over.
				int? resolvedMinOrder = await TryResolveMinOrderAsync(minCommitId, cancellationToken);
				if (resolvedMinOrder == null)
				{
					Logger.LogInformation("Lore subscription watermark {CommitId} for stream {StreamId} has no order on the stream's branch (rewritten away, from another branch, or unknown); subscribing live", minCommitId, StreamConfig.Id);
					await foreach (ICommit commit in base.SubscribeAsync(minCommitId, tags, cancellationToken))
					{
						yield return commit;
					}
					yield break;
				}

				// Read replicated commits and wait on the replicator rather than opening a second
				// subscription against the Lore server: one poll loop per stream is already running.
				int minOrder = resolvedMinOrder.Value;
				CommitId watermark = minCommitId;
				int windowMaxOrder = initialState.MaxCommitOrder;

				AsyncEvent updateEvent = new AsyncEvent();

				void OnUpdate(StreamId streamId)
				{
					if (streamId == StreamConfig.Id)
					{
						updateEvent.Set();
					}
				}

				RedisSubscription? subscription = null;
				try
				{
					for (; ; )
					{
						cancellationToken.ThrowIfCancellationRequested();

						Task task = updateEvent.Task;

						await foreach (ICommit commit in FindReplicatedAscendingAsync(minOrder, tags, cancellationToken))
						{
							yield return commit;
							minOrder = commit.Id.Order;
							watermark = commit.Id;
						}

						// When the branch is rewritten the replicator discards the window and reseeds it at
						// the new tip, which can sit below everything this subscriber has seen; waiting for
						// orders above its watermark would then skip the new history without a word. A
						// window that is gone or has moved backwards is the sign. The live subscription
						// detects the rewrite itself and resumes from the tip, so hand over to it.
						StreamState? currentState = await GetStreamStateAsync(cancellationToken);
						if (currentState == null || currentState.MaxCommitOrder < windowMaxOrder)
						{
							Logger.LogInformation("Replicated window for Lore stream {StreamId} was discarded or moved backwards; subscription from {CommitId} continues live", StreamConfig.Id, watermark);

							// Nothing waits on the replicator's notifications from here on.
							if (subscription != null)
							{
								await subscription.DisposeAsync();
								subscription = null;
							}

							await foreach (ICommit commit in base.SubscribeAsync(watermark, tags, cancellationToken))
							{
								yield return commit;
							}
							yield break;
						}
						windowMaxOrder = currentState.MaxCommitOrder;

						if (subscription == null)
						{
							subscription = await _owner._redisService.SubscribeAsync(s_commitUpdateChannel, OnUpdate);
							continue;
						}

						await task;
					}
				}
				finally
				{
					if (subscription != null)
					{
						await subscription.DisposeAsync();
					}
				}
			}

			async IAsyncEnumerable<ICommit> FindReplicatedAscendingAsync(int minOrder, IReadOnlyList<CommitTag>? tags, [EnumeratorCancellation] CancellationToken cancellationToken)
			{
				FilterDefinition<CachedLoreCommitDoc> filter = Builders<CachedLoreCommitDoc>.Filter.Eq(x => x.StreamId, StreamConfig.Id);
				filter &= Builders<CachedLoreCommitDoc>.Filter.Gt(x => x.CommitOrder, minOrder);

				if (tags != null && tags.Count > 0)
				{
					filter &= (tags.Count == 1)
						? Builders<CachedLoreCommitDoc>.Filter.AnyEq(x => x.CommitTags, tags[0])
						: Builders<CachedLoreCommitDoc>.Filter.AnyIn(x => x.CommitTags, tags);
				}

				using (IAsyncCursor<CachedLoreCommitDoc> cursor = await _owner._commits.Find(filter).SortBy(x => x.CommitOrder).ToCursorAsync(cancellationToken))
				{
					while (await cursor.MoveNextAsync(cancellationToken))
					{
						foreach (CachedLoreCommitDoc doc in cursor.Current)
						{
							doc.PostLoad(_owner, StreamConfig);
							yield return doc;
						}
					}
				}
			}
		}

		/// <inheritdoc/>
		public override ICommitCollection GetCommits(StreamConfig streamConfig)
			=> new CachedLoreCommitSource(this, streamConfig, _cacheLogger);

		#endregion
	}
}
