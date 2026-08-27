// Copyright Epic Games, Inc. All Rights Reserved.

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
	/// Reading a commit from Lore costs a RevisionInfo round trip per commit, and there is no batch
	/// form of that call in Lore's v1 surface, so a dashboard page or an issue query over a range pays
	/// one call per commit in the range. <see cref="LoreService"/>'s in-process caches cut the repeat
	/// cost within a single server, but they are cold after a restart and are not shared between
	/// servers. This subclass replicates the same records into Mongo so a range read becomes one
	/// indexed query.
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

			public ValueTask<IReadOnlyList<CommitTag>> GetTagsAsync(CancellationToken cancellationToken)
				=> new ValueTask<IReadOnlyList<CommitTag>>(CommitTags);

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
			ICommitCollection liveCommits = base.GetCommits(streamConfig);

			CommitIdWithOrder watermark;
			if (streamState != null && streamState.MaxCommitName.Length > 0)
			{
				// Resume from a real commit id, not one synthesised as (empty name, order). An id with
				// no name is not a commit: TryGetOrder rejects it by design, so anything that resolves
				// through that path would silently restart the subscription from zero.
				watermark = new CommitIdWithOrder(streamState.MaxCommitName, streamState.MaxCommitOrder);
			}
			else
			{
				// Cold cache. Seed at the branch tip rather than backfilling: a full history walk would
				// cost one RevisionInfo per commit ever made, and reads below the window fall through
				// to the live service anyway.
				ICommit tip = await liveCommits.GetLatestAsync(cancellationToken);
				await WriteCommitAsync(streamConfig, source, tip, cancellationToken);
				watermark = tip.Id;
			}

			await foreach (ICommit commit in liveCommits.SubscribeAsync(watermark, null, cancellationToken))
			{
				await WriteCommitAsync(streamConfig, source, commit, cancellationToken);
			}
		}

		async Task WriteCommitAsync(StreamConfig streamConfig, string source, ICommit commit, CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _cacheTracer.StartActiveSpan($"{nameof(LoreServiceCache)}.{nameof(WriteCommitAsync)}");
			span.SetAttribute("stream", streamConfig.Name);
			span.SetAttribute("commit", commit.Id.Name);

			CachedLoreCommitDoc doc = await CachedLoreCommitDoc.FromCommitAsync(commit, cancellationToken);

			FilterDefinition<CachedLoreCommitDoc> filter = Builders<CachedLoreCommitDoc>.Filter.Expr(x => x.StreamId == doc.StreamId && x.Signature == doc.Signature);
			await _commits.ReplaceOneAsync(filter, doc, new ReplaceOptions { IsUpsert = true }, cancellationToken);

			await _mongoService.UpdateSingletonAsync<CacheState>(state => ExtendWindow(state, streamConfig.Id, source, doc.CommitOrder, doc.Signature), cancellationToken);

			await _redisService.PublishAsync(s_commitUpdateChannel, streamConfig.Id, CommandFlags.FireAndForget);

			_cacheLogger.LogDebug("Cached Lore commit {CommitId} (revision {Order}) for stream {StreamId} with {NumFiles} files (hasAllFiles={HasAllFiles})",
				doc.Signature, doc.CommitOrder, doc.StreamId, doc.Files.Count, doc.HasAllFiles);
		}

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

			/// <inheritdoc/>
			public override async Task<ICommit> GetAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				// Only a signature can be looked up in the cache. A bare number is ambiguous until it
				// is resolved against this stream's branch, and that resolution is exactly what the
				// live path does - so hand a number straight over rather than guessing.
				if (IsRevisionHash(commitId.Name))
				{
					CachedLoreCommitDoc? doc = await _owner._commits.Find(x => x.StreamId == StreamConfig.Id && x.Signature == commitId.Name).FirstOrDefaultAsync(cancellationToken);
					if (doc != null)
					{
						doc.PostLoad(_owner, StreamConfig);
						return doc;
					}
				}
				return await base.GetAsync(commitId, cancellationToken);
			}

			/// <inheritdoc/>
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
				StreamState? streamState = await GetStreamStateAsync(cancellationToken);
				if (streamState == null)
				{
					await foreach (ICommit commit in base.FindAsync(minCommitId, includeMinCommit, maxCommitId, includeMaxCommit, maxResults, tags, sortOrder, cancellationToken))
					{
						yield return commit;
					}
					yield break;
				}

				// Resolve the bounds to orders. A bound that cannot be ordered from the id alone is
				// resolved through the live service once; that is one call, not one per commit.
				int? minOrder = await TryResolveOrderAsync(minCommitId, cancellationToken);
				int? maxOrder = await TryResolveOrderAsync(maxCommitId, cancellationToken);

				// Serve from the cache ONLY when the request lies wholly inside the replicated window.
				//
				// Both open ends have to disqualify it, and the upper one is the subtle case: an
				// absent max bound means "up to the branch tip", and the replicated maximum is not
				// necessarily the tip - the replicator polls, so it trails by up to one poll interval.
				// Clamping to the replicated maximum instead would silently drop the newest commits
				// and make this cache answer "no new commits" to a schedule that should have fired.
				// Falling through costs a live read; clamping would produce a wrong answer.
				//
				// The lower end disqualifies for the plain reason that those commits were never
				// replicated. Serving the covered part here and the rest live would mean merging two
				// ordered streams, which is not worth it for a range that is by definition unusual.
				bool covered =
					minOrder.HasValue && minOrder.Value >= streamState.MinCommitOrder &&
					maxOrder.HasValue && maxOrder.Value <= streamState.MaxCommitOrder;

				if (!covered)
				{
					await foreach (ICommit commit in base.FindAsync(minCommitId, includeMinCommit, maxCommitId, includeMaxCommit, maxResults, tags, sortOrder, cancellationToken))
					{
						yield return commit;
					}
					yield break;
				}

				FilterDefinition<CachedLoreCommitDoc> filter = Builders<CachedLoreCommitDoc>.Filter.Eq(x => x.StreamId, StreamConfig.Id);

				filter &= includeMinCommit
					? Builders<CachedLoreCommitDoc>.Filter.Gte(x => x.CommitOrder, minOrder.Value)
					: Builders<CachedLoreCommitDoc>.Filter.Gt(x => x.CommitOrder, minOrder.Value);

				filter &= includeMaxCommit
					? Builders<CachedLoreCommitDoc>.Filter.Lte(x => x.CommitOrder, maxOrder.Value)
					: Builders<CachedLoreCommitDoc>.Filter.Lt(x => x.CommitOrder, maxOrder.Value);

				if (tags != null && tags.Count > 0)
				{
					filter &= (tags.Count == 1)
						? Builders<CachedLoreCommitDoc>.Filter.AnyEq(x => x.CommitTags, tags[0])
						: Builders<CachedLoreCommitDoc>.Filter.AnyIn(x => x.CommitTags, tags);
				}

				IFindFluent<CachedLoreCommitDoc, CachedLoreCommitDoc> query = _owner._commits.Find(filter);
				query = (sortOrder == CommitSortOrder.Ascending)
					? query.SortBy(x => x.CommitOrder)
					: query.SortByDescending(x => x.CommitOrder);

				using (IAsyncCursor<CachedLoreCommitDoc> cursor = await query.Limit(maxResults).ToCursorAsync(cancellationToken))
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
				if (commitId.TryGetOrder() is int order && order != 0)
				{
					return order;
				}

				if (IsRevisionHash(commitId.Name))
				{
					CachedLoreCommitDoc? doc = await _owner._commits.Find(x => x.StreamId == StreamConfig.Id && x.Signature == commitId.Name).FirstOrDefaultAsync(cancellationToken);
					if (doc != null)
					{
						return doc.CommitOrder;
					}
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

			/// <inheritdoc/>
			public override async ValueTask<CommitIdWithOrder> GetOrderedAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				if (commitId is CommitIdWithOrder ordered && ordered.Order > 0)
				{
					return ordered;
				}

				if (IsRevisionHash(commitId.Name))
				{
					CachedLoreCommitDoc? doc = await _owner._commits.Find(x => x.StreamId == StreamConfig.Id && x.Signature == commitId.Name).FirstOrDefaultAsync(cancellationToken);
					if (doc != null)
					{
						return new CommitIdWithOrder(doc.Signature, doc.CommitOrder);
					}
				}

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
				if (await GetStreamStateAsync(cancellationToken) == null)
				{
					await foreach (ICommit commit in base.SubscribeAsync(minCommitId, tags, cancellationToken))
					{
						yield return commit;
					}
					yield break;
				}

				// Read replicated commits and wait on the replicator rather than opening a second
				// subscription against the Lore server: one poll loop per stream is already running.
				int minOrder = await TryResolveOrderAsync(minCommitId, cancellationToken) ?? 0;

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
						}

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
