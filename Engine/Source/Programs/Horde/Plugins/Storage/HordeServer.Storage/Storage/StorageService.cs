// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Buffers;
using System.Collections.Concurrent;
using System.ComponentModel;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Linq.Expressions;
using System.Threading.Channels;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Bundles;
using EpicGames.Horde.Storage.ObjectStores;
using EpicGames.Redis;
using EpicGames.Redis.Utility;
using HordeServer.Server;
using HordeServer.Storage.Storage.ObjectStores;
using HordeServer.Utilities;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;
using MongoDB.Driver.Linq;
using OpenTelemetry.Trace;
using StackExchange.Redis;

namespace HordeServer.Storage
{
	/// <summary>
	/// Interface for the storage service
	/// </summary>
	public interface IStorageService : IStorageClient
	{
	}

	/// <summary>
	/// Inexpensive per-namespace GC status for the dashboard
	/// </summary>
	public sealed record GcStatus(Dictionary<NamespaceId, DateTime> LastGcTimes, Dictionary<NamespaceId, long> QueueDepths, Dictionary<NamespaceId, long> DeferredDepths);

	/// <summary>
	/// Functionality related to the storage service
	/// </summary>
	public sealed partial class StorageService : IHostedService, IStorageService, IAsyncDisposable
	{
		class RefCount
		{
			int _value;

			public RefCount() => _value = 1;
			public void AddRef() => Interlocked.Increment(ref _value);
			public int Release() => Interlocked.Decrement(ref _value);
		}

		sealed class StorageBackendImpl : IStorageBackend
		{
			readonly StorageService _outer;
			readonly IObjectStore _store;
			readonly NamespaceConfig _config;

			public NamespaceConfig Config => _config;
			public NamespaceId NamespaceId => _config.Id;

			/// <inheritdoc/>
			public bool SupportsRedirects { get; }

			public StorageBackendImpl(StorageService outer, NamespaceConfig config, IObjectStore store)
			{
				_outer = outer;
				_store = store;
				_config = config;

				SupportsRedirects = store.SupportsRedirects && !config.EnableAliases;
			}

			#region Blobs

			public async Task<Stream> OpenBlobAsync(BlobLocator locator, int offset, int? length, CancellationToken cancellationToken = default)
			{
				await _outer.CheckBlobExistsAsync(NamespaceId, locator, cancellationToken);
				return await _store.OpenAsync(GetObjectKey(locator), offset, length, cancellationToken);
			}

			/// <inheritdoc/>
			public async Task<IReadOnlyMemoryOwner<byte>> ReadBlobAsync(BlobLocator locator, int offset, int? length, CancellationToken cancellationToken = default)
			{
				await _outer.CheckBlobExistsAsync(NamespaceId, locator, cancellationToken);
				return await _store.ReadAsync(GetObjectKey(locator), offset, length, cancellationToken);
			}

			/// <inheritdoc/>
			public async Task<BlobLocator> WriteBlobAsync(Stream stream, IReadOnlyCollection<BlobLocator> imports, string? basePath = null, CancellationToken cancellationToken = default)
			{
				BlobLocator locator = StorageHelpers.CreateUniqueLocator(basePath);
				await WriteBlobAsync(locator, stream, imports, cancellationToken);
				return locator;
			}

			/// <inheritdoc/>
			public async Task WriteBlobAsync(BlobLocator locator, Stream stream, IReadOnlyCollection<BlobLocator> imports, CancellationToken cancellationToken = default)
			{
				await _store.WriteAsync(GetObjectKey(locator), stream, cancellationToken);
				await _outer.AddBlobAsync(NamespaceId, locator, imports, null, cancellationToken);
			}

			/// <inheritdoc/>
			public async ValueTask<Uri?> TryGetBlobReadRedirectAsync(BlobLocator locator, CancellationToken cancellationToken = default)
			{
				await _outer.CheckBlobExistsAsync(NamespaceId, locator, cancellationToken);
				return await _store.TryGetReadRedirectAsync(GetObjectKey(locator), cancellationToken);
			}

			/// <inheritdoc/>
			public async ValueTask<Uri?> TryGetBlobWriteRedirectAsync(BlobLocator locator, IReadOnlyCollection<BlobLocator> imports, CancellationToken cancellationToken = default)
			{
				if (!_store.SupportsRedirects)
				{
					return null;
				}

				Uri? url = await _store.TryGetWriteRedirectAsync(GetObjectKey(locator), cancellationToken);
				if (url == null)
				{
					return null;
				}

				await _outer.AddBlobAsync(NamespaceId, locator, imports, null, cancellationToken);
				return url;
			}

			/// <inheritdoc/>
			public async ValueTask<(BlobLocator, Uri)?> TryGetBlobWriteRedirectAsync(IReadOnlyCollection<BlobLocator> imports, string? prefix = null, CancellationToken cancellationToken = default)
			{
				if (!_store.SupportsRedirects)
				{
					return null;
				}

				BlobLocator locator = StorageHelpers.CreateUniqueLocator(prefix);

				Uri? url = await TryGetBlobWriteRedirectAsync(locator, imports, cancellationToken);
				if (url == null)
				{
					return null;
				}

				return (locator, url);
			}

			#endregion

			#region Aliases

			/// <inheritdoc/>
			public async Task<BlobAliasLocator[]> FindAliasesAsync(string alias, int? maxResults, CancellationToken cancellationToken = default)
			{
				List<(BlobLocator, AliasInfo)> aliases = await _outer.FindAliasesAsync(NamespaceId, alias, cancellationToken);
				if (maxResults != null && maxResults.Value < aliases.Count)
				{
					aliases.RemoveRange(maxResults.Value, aliases.Count - maxResults.Value);
				}
				return aliases.Select(x => new BlobAliasLocator(x.Item1, x.Item2.Rank, x.Item2.Data)).ToArray();
			}

			#endregion

			#region Refs

			/// <inheritdoc/>
			public async Task<HashedBlobRefValue?> TryReadRefAsync(RefName name, RefCacheTime cacheTime, CancellationToken cancellationToken)
			{
				RefInfo? refInfo = await _outer.TryReadRefAsync(NamespaceId, name, cancellationToken);
				if (refInfo == null)
				{
					return null;
				}
				return new HashedBlobRefValue(refInfo.Hash, refInfo.Target);
			}

			/// <inheritdoc/>
			public Task WriteRefAsync(RefName name, HashedBlobRefValue value, RefOptions? options = null, CancellationToken cancellationToken = default)
				=> _outer.AddRefAsync(NamespaceId, name, value, options, cancellationToken);

			/// <inheritdoc/>
			public Task<bool> DeleteRefAsync(RefName name, CancellationToken cancellationToken = default)
				=> _outer.RemoveRefAsync(NamespaceId, name, cancellationToken);

			#endregion

			/// <inheritdoc/>
			public async Task UpdateMetadataAsync(UpdateMetadataRequest request, CancellationToken cancellationToken = default)
			{
				if (request.AddAliases.Count > 0)
				{
					await _outer.AddAliasesAsync(NamespaceId, request.AddAliases, cancellationToken);
				}
				if (request.RemoveAliases.Count > 0)
				{
					await _outer.RemoveAliasesAsync(NamespaceId, request.RemoveAliases, cancellationToken);
				}

				List<Func<CancellationToken, Task>> actions = new List<Func<CancellationToken, Task>>();
				foreach (AddRefRequest addRef in request.AddRefs)
				{
					actions.Add(ctx => _outer.AddRefAsync(NamespaceId, addRef.RefName, new HashedBlobRefValue(addRef.Hash, addRef.Target), addRef.Options, ctx));
				}
				foreach (RemoveRefRequest removeRef in request.RemoveRefs)
				{
					actions.Add(ctx => _outer.RemoveRefAsync(NamespaceId, removeRef.RefName, ctx));
				}

				await Parallel.ForEachAsync(actions, cancellationToken, (action, cancellationToken)
					=> WrapAsync(() => action(cancellationToken)));
			}

			async ValueTask WrapAsync(Func<Task> func)
			{
				try
				{
					await func();
				}
				catch (Exception ex)
				{
					_outer._logger.LogError(ex, "Error during metadata update: {Message}", ex.Message);
					throw;
				}
			}

			/// <inheritdoc/>
			public void GetStats(StorageStats stats) => _store.GetStats(stats);
		}

		class State
		{
			public StorageConfig Config { get; }
			public Dictionary<NamespaceId, NamespaceInfo> Namespaces { get; } = new Dictionary<NamespaceId, NamespaceInfo>();

			public State(StorageConfig config)
			{
				Config = config;
			}

			public IStorageBackend? TryCreateBackend(NamespaceId namespaceId)
			{
				NamespaceInfo? namespaceInfo;
				if (!Namespaces.TryGetValue(namespaceId, out namespaceInfo))
				{
					return null;
				}
				return namespaceInfo.Backend;
			}
		}

		class NamespaceInfo
		{
			public NamespaceId Id => Config.Id;
			public NamespaceConfig Config { get; }
			public IObjectStore Store { get; }
			public StorageBackendImpl Backend { get; }

			public NamespaceInfo(NamespaceConfig config, IObjectStore store, StorageBackendImpl backend)
			{
				Config = config;
				Store = store;
				Backend = backend;
			}
		}

		internal class AliasInfo
		{
			[BsonElement("nam")]
			public string Name { get; set; }

			[BsonElement("frg")]
			public string Fragment { get; set; }

			[BsonElement("rnk"), BsonIgnoreIfDefault]
			public int Rank { get; set; }

			[BsonElement("dat"), BsonIgnoreIfNull]
			public byte[]? Data { get; set; }

			[BsonConstructor]
			public AliasInfo()
			{
				Name = String.Empty;
				Fragment = String.Empty;
			}

			public AliasInfo(string name, string fragment, byte[]? data, int rank)
			{
				Name = name;
				Fragment = fragment;
				Rank = rank;
				Data = (data == null || data.Length == 0) ? null : data;
			}
		}

		const int CurrentGcVersion = 2;

		internal class BlobInfo
		{
			public ObjectId Id { get; set; }

			[BsonElement("ns")]
			public NamespaceId NamespaceId { get; set; }

			[BsonElement("blob")]
			public string Path { get; set; }

			[BsonElement("imp"), BsonIgnoreIfNull]
			public List<ObjectId>? Imports { get; set; }

			[BsonElement("ali"), BsonIgnoreIfNull]
			public List<AliasInfo>? Aliases { get; set; }

			[BsonElement("shd"), BsonIgnoreIfDefault]
			public bool Shadow { get; set; } // Blob has not been added yet, but is referenced by something else

			[BsonElement("del"), BsonIgnoreIfDefault]
			public int GcVersion { get; set; }

			[BsonElement("len"), BsonIgnoreIfDefault]
			public long Length { get; set; }

			[BsonElement("idx"), BsonIgnoreIfDefault]
			public int? UpdateIndex { get; set; }

			[BsonIgnore]
			public BlobLocator Locator => new BlobLocator(Path);

			public BlobInfo()
			{
				Path = String.Empty;
			}

			public BlobInfo(ObjectId id, NamespaceId namespaceId, BlobLocator locator)
			{
				Id = id;
				NamespaceId = namespaceId;
				Path = locator.ToString();
			}
		}

		internal class RefInfo : ISupportInitialize
		{
			[BsonIgnoreIfDefault]
			public ObjectId Id { get; set; }

			[BsonElement("ns")]
			public NamespaceId NamespaceId { get; set; }

			[BsonElement("name")]
			public RefName Name { get; set; }

			[BsonElement("hash")]
			public IoHash Hash { get; set; }

			[BsonElement("tgt")]
			public BlobLocator Target { get; set; }

			[BsonElement("binf")]
			public ObjectId TargetBlobId { get; set; }

			[BsonElement("xa"), BsonIgnoreIfDefault]
			public DateTime? ExpiresAtUtc { get; set; }

			[BsonElement("xt"), BsonIgnoreIfDefault]
			public TimeSpan? Lifetime { get; set; }

#pragma warning disable IDE0051 // Remove unused private members
			[BsonExtraElements]
			BsonDocument? ExtraElements { get; set; }
#pragma warning restore IDE0051 // Remove unused private members

			[BsonConstructor]
			public RefInfo()
			{
				Name = RefName.Empty;
			}

			public RefInfo(NamespaceId namespaceId, RefName name, IoHash hash, BlobLocator target, ObjectId targetBlobId)
			{
				NamespaceId = namespaceId;
				Name = name;
				Hash = hash;
				Target = target;
				TargetBlobId = targetBlobId;
			}

			public bool HasExpired(DateTime utcNow) => ExpiresAtUtc.HasValue && utcNow >= ExpiresAtUtc.Value;

			public bool RequiresTouch(DateTime utcNow) => ExpiresAtUtc.HasValue && Lifetime.HasValue && utcNow >= ExpiresAtUtc.Value - new TimeSpan(Lifetime.Value.Ticks / 4);

			void ISupportInitialize.BeginInit() { }

			void ISupportInitialize.EndInit()
			{
				if (ExtraElements != null)
				{
					if (ExtraElements.TryGetValue("blob", out BsonValue blob) && ExtraElements.TryGetValue("idx", out BsonValue idx))
					{
						Target = new BlobLocator($"{blob.AsString}#{idx.AsInt32}");
					}
					ExtraElements = null;
				}
			}
		}

		[SingletonDocument("gc-state")]
		class GcState : SingletonBase
		{
			public ObjectId LastImportBlobInfoId { get; set; }
			public List<GcNamespaceState> Namespaces { get; set; } = new List<GcNamespaceState>();
			public bool Reset { get; set; }

			public void DoReset()
			{
				LastImportBlobInfoId = ObjectId.Empty;
				Reset = false;
			}

			public GcNamespaceState FindOrAddNamespace(NamespaceId namespaceId)
			{
				GcNamespaceState? namespaceState = Namespaces.FirstOrDefault(x => x.Id == namespaceId);
				if (namespaceState == null)
				{
					namespaceState = new GcNamespaceState { Id = namespaceId, LastTime = DateTime.UtcNow };
					Namespaces.Add(namespaceState);
				}
				return namespaceState;
			}
		}

		[SingletonDocument("length-scan-state")]
		class LengthScanState : SingletonBase
		{
			public ObjectId LastImportBlobInfoId { get; set; }
			public bool Reset { get; set; }

			public void DoReset()
			{
				LastImportBlobInfoId = ObjectId.Empty;
				Reset = false;
			}
		}

		class GcNamespaceState
		{
			public NamespaceId Id { get; set; }
			public DateTime LastTime { get; set; }
		}

		readonly IRedisService _redisService;
		readonly IClock _clock;
		readonly BundleCache _bundleCache;
		readonly IObjectStoreFactory _objectStoreFactory;
		readonly IOptionsMonitor<StorageConfig> _storageConfig;
		readonly IOptions<StorageServerConfig> _staticStorageConfig;
		readonly Tracer _tracer;
		readonly ILogger _logger;

		readonly GcMetrics _gcMetrics;

		readonly ConcurrentDictionary<NamespaceId, GcCounters> _gcCounters = new();

		internal class GcCounters
		{
			long _blobsDeleted;
			long _blobsChecked;
			long _bytesFreed;
			long _sweepDurationUs;
			long _blobsIngested;
			long _enqueueFailures;
			long _refsExpired;

			public void AddSweep(long deleted, long checked_, long bytesFreed, double sweepMs)
			{
				Interlocked.Add(ref _blobsDeleted, deleted);
				Interlocked.Add(ref _blobsChecked, checked_);
				Interlocked.Add(ref _bytesFreed, bytesFreed);
				Interlocked.Add(ref _sweepDurationUs, (long)(sweepMs * 1000.0));
			}

			public void AddIngested(long count) => Interlocked.Add(ref _blobsIngested, count);
			public void AddEnqueueFailures(long count) => Interlocked.Add(ref _enqueueFailures, count);
			public void AddRefsExpired(long count) => Interlocked.Add(ref _refsExpired, count);

			public (long BlobsDeleted, long BlobsChecked, long BytesFreed, double SweepDurationMs, long BlobsIngested, long EnqueueFailures, long RefsExpired) ReadAndReset()
			{
				return (
					Interlocked.Exchange(ref _blobsDeleted, 0),
					Interlocked.Exchange(ref _blobsChecked, 0),
					Interlocked.Exchange(ref _bytesFreed, 0),
					Interlocked.Exchange(ref _sweepDurationUs, 0) / 1000.0,
					Interlocked.Exchange(ref _blobsIngested, 0),
					Interlocked.Exchange(ref _enqueueFailures, 0),
					Interlocked.Exchange(ref _refsExpired, 0)
				);
			}
		}

		GcCounters GetOrAddCounters(NamespaceId ns) => _gcCounters.GetOrAdd(ns, _ => new GcCounters());

		static readonly FilterDefinitionBuilder<BlobInfo> s_blobFilter = Builders<BlobInfo>.Filter;
		static readonly FilterDefinitionBuilder<RefInfo> s_refFilter = Builders<RefInfo>.Filter;

		readonly Counter<long> _blobUpsertRetries;
		readonly IMongoCollection<BlobInfo> _blobCollection;
		readonly IMongoCollection<RefInfo> _refCollection;
		readonly IMongoCollection<BlobInfo> _primaryBlobCollection;
		readonly IMongoCollection<RefInfo> _primaryRefCollection;
		readonly GcRepairRunCollection _gcRepairRuns;
		readonly IMongoService _mongoService;

		readonly ITicker _blobTicker;
		readonly ITicker _refTicker;
		readonly ITicker _gcRepairTicker;

		readonly SingletonDocument<GcState> _gcState;
		readonly ITicker _gcTicker;
		readonly ITicker _gcMetricsTicker;

		readonly SingletonDocument<LengthScanState> _lengthScanState;
		readonly ITicker _lengthScanTicker;

		readonly object _lockObject = new object();

		string? _lastConfigRevision;
		State? _lastState;

		internal IMongoCollection<BlobInfo> BlobCollection => _blobCollection;
		internal IMongoCollection<RefInfo> RefCollection => _refCollection;

		static readonly FieldDefinition<BlobInfo, string> s_blobAliasField
			= new StringFieldDefinition<BlobInfo, string>($"{GetFieldName<BlobInfo>(x => x.Aliases)}.{GetFieldName<AliasInfo>(x => x.Name)}");

		static readonly string s_blobImportsField = GetFieldName<BlobInfo>(x => x.Imports);
		static readonly string s_blobImportsIndexName = $"{s_blobImportsField}_1";
		static readonly string s_refTargetBlobIdField = GetFieldName<RefInfo>(x => x.TargetBlobId);

		class ObjectIdRedisConverter : IRedisConverter<ObjectId>
		{
			public ObjectId FromRedisValue(RedisValue value)
				=> value.IsNullOrEmpty ? ObjectId.Empty : new ObjectId((byte[]?)value);

			public RedisValue ToRedisValue(ObjectId value)
				=> value.ToByteArray();
		}

		static StorageService()
		{
			RedisSerializer.RegisterConverter<ObjectId, ObjectIdRedisConverter>();
		}

		/// <summary>
		/// Constructor
		/// </summary>
		public StorageService(IMongoService mongoService, IRedisService redisService, IClock clock, BundleCache bundleCache, IObjectStoreFactory objectStoreFactory, IOptionsMonitor<StorageConfig> storageConfig, IOptions<StorageServerConfig> staticStorageConfig, GcRepairRunCollection gcRepairRuns, Tracer tracer, Meter meter, ILogger<StorageService> logger)
		{
			_redisService = redisService;
			_clock = clock;
			_bundleCache = bundleCache;
			_objectStoreFactory = objectStoreFactory;
			_storageConfig = storageConfig;
			_staticStorageConfig = staticStorageConfig;
			_gcRepairRuns = gcRepairRuns;
			_mongoService = mongoService;
			_tracer = tracer;
			_logger = logger;

			_gcMetrics = new GcMetrics(meter, clock);
			_blobUpsertRetries = meter.CreateCounter<long>("horde.storage.blob.upsert.retries", description: "Blob upserts retried after a duplicate-key race.");

			List<MongoIndex<BlobInfo>> blobIndexes = new List<MongoIndex<BlobInfo>>();
			blobIndexes.Add(keys => keys.Ascending(x => x.Imports));
			blobIndexes.Add(keys => keys.Ascending(x => x.NamespaceId).Ascending(s_blobAliasField));
			blobIndexes.Add(keys => keys.Ascending(x => x.NamespaceId).Ascending(x => x.Path), unique: true);
			_blobCollection = mongoService.GetCollection<BlobInfo>("Storage.Blobs", blobIndexes);

			List<MongoIndex<RefInfo>> refIndexes = new List<MongoIndex<RefInfo>>();
			refIndexes.Add(keys => keys.Ascending(x => x.NamespaceId).Ascending(x => x.Name), unique: true);
			refIndexes.Add(keys => keys.Ascending(x => x.TargetBlobId));
			refIndexes.Add(keys => keys.Descending(x => x.ExpiresAtUtc), sparse: true);
			_refCollection = mongoService.GetCollection<RefInfo>("Storage.Refs", refIndexes);
			_primaryBlobCollection = _blobCollection.WithReadPreference(ReadPreference.Primary);
			_primaryRefCollection = _refCollection.WithReadPreference(ReadPreference.Primary);

			_blobTicker = clock.AddSharedTicker("Storage:Blobs", TimeSpan.FromMinutes(5.0), TickBlobsAsync, _logger);
			_refTicker = clock.AddSharedTicker("Storage:Refs", TimeSpan.FromMinutes(5.0), TickRefsAsync, _logger);
			_gcRepairTicker = clock.AddSharedTicker("Storage:GcRepair", TimeSpan.FromSeconds(2.0), TickGcRepairAsync, _logger);

			_gcState = new SingletonDocument<GcState>(mongoService);
			// Each namespace is still limited by its GcFrequencyHrs; the tick only bounds how long a due namespace waits.
			_gcTicker = clock.AddTicker("Storage:GC", TimeSpan.FromSeconds(30.0), TickGcAsync, logger);
			_gcMetricsTicker = clock.AddSharedTicker("Storage:GcMetrics", TimeSpan.FromMinutes(1.0), TickGcMetricsAsync, logger);

			_lengthScanState = new SingletonDocument<LengthScanState>(mongoService);
			_lengthScanTicker = clock.AddSharedTicker("Storage:LengthScan", TimeSpan.FromMinutes(5.0), TickLengthsAsync, logger);
		}

		static string GetFieldName<TClass>(Expression<Func<TClass, object?>> expr)
		{
			ExpressionFieldDefinition<TClass> collection = new ExpressionFieldDefinition<TClass>(expr);
			RenderedFieldDefinition fd = collection.Render(new RenderArgs<TClass>(BsonSerializer.LookupSerializer<TClass>(), BsonSerializer.SerializerRegistry));
			return fd.FieldName;
		}

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			await _blobTicker.DisposeAsync();
			await _refTicker.DisposeAsync();
			await _gcRepairTicker.DisposeAsync();
			await _gcTicker.DisposeAsync();
			await _gcMetricsTicker.DisposeAsync();
			await _lengthScanTicker.DisposeAsync();
		}

		internal static ObjectKey GetObjectKey(BlobLocator locator) => new ObjectKey($"{locator.Path}.blob");

		class StorageClient : IStorageClient
		{
			readonly StorageService _storageService;
			readonly StorageConfig _storageConfig;

			public StorageClient(StorageService storageService, StorageConfig storageConfig)
			{
				_storageService = storageService;
				_storageConfig = storageConfig;
			}

			public IStorageNamespace? TryGetNamespace(NamespaceId namespaceId)
				=> _storageService.TryCreateClient(_storageConfig, namespaceId);
		}

		/// <summary>
		/// Creates a new storage namespace factory using the current global config value
		/// </summary>
		public IStorageClient CreateStorageClient(StorageConfig storageConfig)
			=> new StorageClient(this, storageConfig);

		/// <inheritdoc/>
		public async Task StartAsync(CancellationToken cancellationToken)
		{
			await _blobTicker.StartAsync();
			await _refTicker.StartAsync();
			await _gcRepairTicker.StartAsync();
			await _gcTicker.StartAsync();
			await _gcMetricsTicker.StartAsync();
			await _lengthScanTicker.StartAsync();
		}

		/// <inheritdoc/>
		public async Task StopAsync(CancellationToken cancellationToken)
		{
			await _lengthScanTicker.StopAsync();
			await _gcMetricsTicker.StopAsync();
			await _gcTicker.StopAsync();
			await _gcRepairTicker.StopAsync();
			await _refTicker.StopAsync();
			await _blobTicker.StopAsync();
		}

		/// <inheritdoc/>
		public IStorageBackend CreateBackend(NamespaceId namespaceId)
		{
			return TryCreateBackend(namespaceId) ?? throw new StorageException($"Namespace '{namespaceId}' not found");
		}

		/// <inheritdoc/>
		public IStorageBackend? TryCreateBackend(NamespaceId namespaceId)
			=> TryCreateBackend(_storageConfig.CurrentValue, namespaceId);

		/// <inheritdoc/>
		public IStorageBackend? TryCreateBackend(StorageConfig storageConfig, NamespaceId namespaceId)
		{
			State snapshot = CreateState(storageConfig);
			return snapshot.TryCreateBackend(namespaceId);
		}

		/// <inheritdoc/>
		public IStorageNamespace? TryGetNamespace(NamespaceId namespaceId)
			=> TryCreateClient(namespaceId, null);

		/// <inheritdoc/>
		public IStorageNamespace? TryCreateClient(NamespaceId namespaceId, BundleOptions? bundleOptions = null)
			=> TryCreateClient(_storageConfig.CurrentValue, namespaceId, bundleOptions);

		/// <inheritdoc/>
		public IStorageNamespace? TryCreateClient(StorageConfig storageConfig, NamespaceId namespaceId, BundleOptions? bundleOptions = null)
		{
#pragma warning disable CA2000 // Call dispose on backend; will be disposed by BundleStorageNamespace
			IStorageBackend? backend = TryCreateBackend(storageConfig, namespaceId);
#pragma warning restore CA2000
			if (backend == null)
			{
				return null;
			}
			else
			{
				return new BundleStorageNamespace(backend, _bundleCache, bundleOptions, _logger);
			}
		}

		#region Config

		State CreateState(StorageConfig storageConfig)
		{
			lock (_lockObject)
			{
				if (_lastState == null || !String.Equals(_lastConfigRevision, storageConfig.Revision, StringComparison.Ordinal))
				{
					_logger.LogDebug("Updating storage providers for config {Revision}", storageConfig.Revision);

					State nextState = new State(storageConfig);

					foreach (NamespaceConfig namespaceConfig in storageConfig.Namespaces)
					{
						NamespaceId namespaceId = namespaceConfig.Id;
						try
						{
							IObjectStore objectStore = CreateObjectStore(storageConfig, namespaceConfig.Backend);
							if (!String.IsNullOrEmpty(namespaceConfig.Prefix))
							{
								objectStore = new PrefixedObjectStore(namespaceConfig.Prefix, objectStore);
							}

							StorageBackendImpl backend = new StorageBackendImpl(this, namespaceConfig, objectStore);

							NamespaceInfo namespaceInfo = new NamespaceInfo(namespaceConfig, objectStore, backend);
							nextState.Namespaces.Add(namespaceId, namespaceInfo);
						}
						catch (Exception ex)
						{
							_logger.LogError(ex, "Unable to create storage backend for {NamespaceId}: ", namespaceId);
						}
					}

					_lastState = nextState;
					_lastConfigRevision = storageConfig.Revision;
				}
				return _lastState;
			}
		}

		IObjectStore CreateObjectStore(StorageConfig storageConfig, BackendId backendId)
		{
			BackendConfig? backendConfig = _staticStorageConfig.Value.Backends.FirstOrDefault(x => x.Id == backendId);
			if (backendConfig == null && !storageConfig.TryGetBackend(backendId, out backendConfig))
			{
				throw new StorageException($"Missing or invalid backend identifier '{backendId}');");
			}

			IObjectStore objectStore = _objectStoreFactory.CreateObjectStore(backendConfig);
			if (!backendConfig.Secondary.IsEmpty)
			{
				IObjectStore secondaryObjectStore = CreateObjectStore(storageConfig, backendConfig.Secondary);
				objectStore = new ChainedObjectStore(objectStore, secondaryObjectStore);
			}

			return objectStore;
		}

		#endregion

		#region Blobs

		internal async Task<BlobInfo> AddBlobAsync(NamespaceId namespaceId, BlobLocator locator, IReadOnlyCollection<BlobLocator> imports, List<AliasInfo>? exports = null, CancellationToken cancellationToken = default)
		{
			List<ObjectId> importIds = (await FindOrAddShadowBlobsAsync(namespaceId, imports, cancellationToken)).Distinct().ToList();

			FilterDefinition<BlobInfo> insertFilter =
				Builders<BlobInfo>.Filter.Eq(x => x.NamespaceId, namespaceId) &
				Builders<BlobInfo>.Filter.Eq(x => x.Path, locator.ToString());

			UpdateDefinition<BlobInfo> insertUpdate = Builders<BlobInfo>.Update
				.Unset(x => x.Shadow)
				.SetOnInsert(x => x.NamespaceId, namespaceId)  // Set these only on insert
				.SetOnInsert(x => x.Path, locator.ToString());

			if (importIds.Count > 0)
			{
				insertUpdate = insertUpdate.AddToSetEach(x => x.Imports!, importIds);
			}
			if (exports is { Count: > 0 })
			{
				insertUpdate = insertUpdate.Set(x => x.Aliases, exports);
			}

			FindOneAndUpdateOptions<BlobInfo, BlobInfo> options = new() { IsUpsert = true, ReturnDocument = ReturnDocument.After };
			BlobInfo blobInfo;
			for (int attempt = 0; ; attempt++)
			{
				cancellationToken.ThrowIfCancellationRequested();
				try
				{
					blobInfo = await _blobCollection.FindOneAndUpdateAsync(insertFilter, insertUpdate, options, cancellationToken);
					break;
				}
				catch (MongoCommandException ex) when (attempt < 2 && ex.IsDuplicateKeyError())
				{
					// A concurrent upsert or shadow insert won the unique (namespace, path) key.
					// The document now exists, so retry the same update to preserve its id and merge imports.
					_blobUpsertRetries.Add(1, new KeyValuePair<string, object?>("namespace", namespaceId.ToString()));
					_logger.LogDebug(ex, "Duplicate key upserting blob {Path} in {NamespaceId}; retrying", locator, namespaceId);
				}
			}
			_logger.LogDebug("Created blob {BlobId} at {Path} ({NumImports} imports)", blobInfo.Id, blobInfo.Path, imports.Count);
			return blobInfo;
		}

		async Task<List<ObjectId>> FindOrAddShadowBlobsAsync(NamespaceId namespaceId, IReadOnlyCollection<BlobLocator> imports, CancellationToken cancellationToken = default)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(StorageService)}.{nameof(FindOrAddShadowBlobsAsync)}");

			List<ObjectId> importIds = new List<ObjectId>(imports.Count);
			if(imports.Count > 0)
			{
				// Find all the unique import paths
				HashSet<string> remaining = new HashSet<string>(imports.Count, StringComparer.Ordinal);
				foreach (BlobLocator import in imports)
				{
					remaining.Add(import.ToString());
				}

				// Get the corresponding import ids
				Dictionary<BlobLocator, ObjectId> locatorToId = new Dictionary<BlobLocator, ObjectId>(imports.Count);
				for (; ;)
				{
					// Find all the existing blobs, in batches of 100
					foreach (IReadOnlyList<string> batch in remaining.Batch(100))
					{
						FilterDefinition<BlobInfo> filter =
							Builders<BlobInfo>.Filter.Eq(x => x.NamespaceId, namespaceId) &
							Builders<BlobInfo>.Filter.In(x => x.Path, batch);

						ProjectionDefinition<BlobInfo> projection =
							Builders<BlobInfo>.Projection.Include(x => x.Id).Include(x => x.Path);

						await foreach (BlobInfo blobInfo in _blobCollection.Find(filter).Project<BlobInfo>(projection).ToAsyncEnumerable(cancellationToken))
						{
							remaining.Remove(blobInfo.Path);
							locatorToId.Add(new BlobLocator(blobInfo.Path), blobInfo.Id);
						}
					}

					// Break out if there's nothing to upsert
					if (remaining.Count == 0)
					{
						break;
					}

					// If there's anything left, try to insert shadow blobs for them. We'll do a separate query to figure out which succeeded.
					List<WriteModel<BlobInfo>> writes = new List<WriteModel<BlobInfo>>();
					foreach (string import in remaining)
					{
						FilterDefinition<BlobInfo> filter =
							Builders<BlobInfo>.Filter.Eq(x => x.NamespaceId, namespaceId) &
							Builders<BlobInfo>.Filter.Eq(x => x.Path, import);

						UpdateDefinition<BlobInfo> update =
							Builders<BlobInfo>.Update.SetOnInsert(x => x.Shadow, true);

						writes.Add(new UpdateOneModel<BlobInfo>(filter, update) { IsUpsert = true });
					}
					try
					{
						await _blobCollection.BulkWriteAsync(writes, new BulkWriteOptions { IsOrdered = false }, cancellationToken);
					}
					catch (MongoBulkWriteException ex)
					{
						foreach (WriteError writeError in ex.WriteErrors)
						{
							if (writeError.Category != ServerErrorCategory.DuplicateKey)
							{
								throw;
							}
						}
					}
				}

				// Find all the matching import ids in order
				foreach (BlobLocator import in imports)
				{
					importIds.Add(locatorToId[import]);
				}
			}
			return importIds;
		}

		internal async Task<BlobInfo?> GetBlobAsync(ObjectId id, CancellationToken cancellationToken = default)
		{
			return await _blobCollection.Find(x => x.Id == id).FirstOrDefaultAsync(cancellationToken);
		}

		internal async Task<BlobInfo?> FindBlobAsync(NamespaceId namespaceId, BlobLocator locator, CancellationToken cancellationToken = default)
		{
			return await _blobCollection.Find(x => x.NamespaceId == namespaceId && x.Path == locator.ToString()).FirstOrDefaultAsync(cancellationToken);
		}

		async ValueTask CheckBlobExistsAsync(NamespaceId namespaceId, BlobLocator locator, CancellationToken cancellationToken)
		{
			if (_storageConfig.CurrentValue.EnableGcVerification)
			{
				try
				{
					string path = locator.Path.ToString();

					BlobInfo? blobInfo = await _blobCollection.Find(x => x.NamespaceId == namespaceId && x.Path == path && x.GcVersion >= CurrentGcVersion).FirstOrDefaultAsync(cancellationToken);
					if (blobInfo != null)
					{
						_logger.LogWarning("Blob {BlobId} ({Locator}) accessed after being garbage collected", blobInfo.Id, locator);
					}
				}
				catch (OperationCanceledException)
				{
					throw;
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Exception checking if blob {NamespaceId}:{Locator} exists", namespaceId, locator);
				}
			}
		}

		internal async Task<bool> IsBlobReferencedAsync(ObjectId blobInfoId, CancellationToken cancellationToken = default)
		{
			if (await _primaryBlobCollection.Find(GetIncomingImportFilter(blobInfoId), s_gcImportLookupOptions).Limit(1).AnyAsync(cancellationToken))
			{
				return true;
			}
			return await _primaryRefCollection.Find(GetIncomingRefFilter(blobInfoId), new FindOptions { MaxTime = s_gcReachabilityQueryTimeout }).Limit(1).AnyAsync(cancellationToken);
		}

		/// <summary>
		/// Maximum number of concurrent import lookups for one batch in <see cref="FindReferencedBlobsAsync"/>.
		/// </summary>
		const int GcImportLookupConcurrency = 8;

		/// <summary>
		/// Server-side time limit for each GC reachability query. A timeout fails the sweep and leaves the entries queued; it never
		/// counts as unreferenced.
		/// </summary>
		static readonly TimeSpan s_gcReachabilityQueryTimeout = TimeSpan.FromSeconds(120);

		// The index must be hinted by name. On DocumentDB the key form ({imp: 1}) adds a blocking SORT for this multikey index, so even
		// a Limit(1) lookup reads every importer of the id (thousands for log chunks). Do not change it to the key form.
		static readonly FindOptions s_gcImportLookupOptions = new FindOptions { Hint = s_blobImportsIndexName, MaxTime = s_gcReachabilityQueryTimeout };

		/// <summary>
		/// Batch form of <see cref="IsBlobReferencedAsync"/>. Returns the subset of the given blobs that are imported by another blob or targeted by a ref.
		/// </summary>
		internal async Task<HashSet<ObjectId>> FindReferencedBlobsAsync(IReadOnlyCollection<ObjectId> blobInfoIds, TelemetrySpan? span = null, CancellationToken cancellationToken = default)
		{
			HashSet<ObjectId> referenced = new HashSet<ObjectId>();

			// Each ref has a single target, so the result is bounded by the refs that point into the batch. The hint keeps DocumentDB from
			// planning a collection scan for a long $in list; the key form is fine here because the index is not multikey.
			long refsTimestamp = Stopwatch.GetTimestamp();
			List<BsonDocument> refs = await _primaryRefCollection
				.Find(Builders<RefInfo>.Filter.In(x => x.TargetBlobId, blobInfoIds), new FindOptions { Hint = new BsonDocument(s_refTargetBlobIdField, 1), MaxTime = s_gcReachabilityQueryTimeout })
				.Project(Builders<RefInfo>.Projection.Include(x => x.TargetBlobId).Exclude(x => x.Id))
				.ToListAsync(cancellationToken);
			foreach (BsonDocument refDocument in refs)
			{
				referenced.Add(refDocument[s_refTargetBlobIdField].AsObjectId);
			}
			span?.SetAttribute("RefsMs", Stopwatch.GetElapsedTime(refsTimestamp).TotalMilliseconds);

			// One Limit(1) lookup per remaining id. A single $in query cannot do this cheaply: a positional projection resolves only one
			// queried id per importer, so ids with many importers or sharing a parent took one round each, and an unhinted $in plans a
			// full collection scan of Storage.Blobs. A hinted lookup reads a single index key.
			long importsTimestamp = Stopwatch.GetTimestamp();
			ObjectId[] remaining = blobInfoIds.Where(x => !referenced.Contains(x)).ToArray();
			bool[] imported = new bool[remaining.Length];
			ParallelOptions parallel = new ParallelOptions { MaxDegreeOfParallelism = GcImportLookupConcurrency, CancellationToken = cancellationToken };
			await Parallel.ForEachAsync(Enumerable.Range(0, remaining.Length), parallel, async (idx, token) =>
			{
				imported[idx] = await _primaryBlobCollection.Find(GetIncomingImportFilter(remaining[idx]), s_gcImportLookupOptions).Limit(1).AnyAsync(token);
			});
			for (int idx = 0; idx < remaining.Length; idx++)
			{
				if (imported[idx])
				{
					referenced.Add(remaining[idx]);
				}
			}
			span?.SetAttribute("ImportLookups", remaining.Length);
			span?.SetAttribute("ImportsMs", Stopwatch.GetElapsedTime(importsTimestamp).TotalMilliseconds);

			return referenced;
		}

		/// <summary>
		/// Queues blobs whose grace period has elapsed for reachability checking. The delay allows write redirects and
		/// out-of-order uploads to register their import metadata first.
		/// </summary>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		internal async ValueTask TickBlobsAsync(CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(StorageService)}.{nameof(TickBlobsAsync)}");

			StorageConfig storageConfig = _storageConfig.CurrentValue;
			GcState gcState = await _gcState.GetAsync(cancellationToken);

			// Drain deferred sets even when namespace isolation has been disabled since the entries were added.
			await DrainDeferredSetsAsync(gcState, storageConfig, cancellationToken);

			long ingestedCount = 0;
			ObjectId latestInfoId = ObjectId.GenerateNewId(GetGcGraceCutoffUtc());
			for (; ; )
			{
				if (gcState.Reset)
				{
					_logger.LogInformation("Resetting scan for new blobs...");
					gcState = await _gcState.UpdateAsync(x => x.DoReset(), cancellationToken);
				}

				List<BlobInfo> current = await _blobCollection
					.Find(x => x.Id > gcState.LastImportBlobInfoId && x.Id < latestInfoId)
					.SortBy(x => x.Id)
					.Limit(storageConfig.GcBlobIngestionBatchSize)
					.ToListAsync(cancellationToken);
				if (current.Count == 0)
				{
					break;
				}

				HashSet<NamespaceId>? pausedNamespaces = await GetPausedNamespacesAsync(storageConfig, current, cancellationToken);
				if (!storageConfig.EnablePerNamespaceQueueIsolation && pausedNamespaces != null)
				{
					int delaySecs = 1;
					while (pausedNamespaces != null)
					{
						HashSet<NamespaceId> blockingNamespaces = pausedNamespaces;
						long waitTimestamp = Stopwatch.GetTimestamp();
						try
						{
							await Task.Delay(TimeSpan.FromSeconds(delaySecs), cancellationToken);
							delaySecs = Math.Min(delaySecs * 2, 128);
							pausedNamespaces = await GetPausedNamespacesAsync(storageConfig, current, cancellationToken);
						}
						finally
						{
							// Each blocking namespace is charged the whole wait
							foreach (NamespaceId blockingNamespaceId in blockingNamespaces)
							{
								_gcMetrics.RecordIngestionBlockedTime(blockingNamespaceId, Stopwatch.GetElapsedTime(waitTimestamp));
							}
						}
					}
				}

				_logger.LogDebug("Adding {NumBlobs} blobs for GC consideration ({FirstId} to {LastId})", current.Count, current[0].Id, current[^1].Id);
				foreach (BlobInfo blobInfo in current.Where(x => x.Shadow))
				{
					_logger.LogWarning("Referenced blob {NamespaceId} {Path} was never uploaded.", blobInfo.NamespaceId, blobInfo.Path);
				}

				List<IGrouping<NamespaceId, BlobInfo>> namespaceBatches = current.GroupBy(x => x.NamespaceId).ToList();
				foreach (IGrouping<NamespaceId, BlobInfo> batch in namespaceBatches)
				{
					ObjectId[] blobIds = batch.Select(x => x.Id).ToArray();
					bool defer = storageConfig.EnablePerNamespaceQueueIsolation && pausedNamespaces?.Contains(batch.Key) == true;
					try
					{
						if (defer)
						{
							await _redisService.GetDatabase().SetAddAsync(GetDeferredScanSet(batch.Key), blobIds).WaitAsync(cancellationToken);
						}
						else
						{
							await PublishGcChecksAsync(batch.Key, blobIds, GcQueueSource.Ingestion, cancellationToken);
						}
					}
					catch (Exception ex)
					{
						RecordGcEnqueueFailure(batch.Key, ex, defer ? "defer" : "publish", blobIds.Length);
						throw;
					}
				}

				// Publication must be acknowledged for every namespace before this global watermark advances.
				gcState = await _gcState.UpdateAsync(s => s.LastImportBlobInfoId = current[^1].Id, cancellationToken);
				ingestedCount += current.Count;
				foreach (IGrouping<NamespaceId, BlobInfo> batch in namespaceBatches)
				{
					_gcMetrics.RecordIngested(batch.Key, batch.Count());
					GetOrAddCounters(batch.Key).AddIngested(batch.Count());
				}
			}

			_logger.LogInformation("Added {NumBlobs} blobs for GC (upper time: {Time})", ingestedCount, gcState.LastImportBlobInfoId.CreationTime);
		}

		async Task DrainDeferredSetsAsync(GcState gcState, StorageConfig storageConfig, CancellationToken cancellationToken)
		{
			foreach (GcNamespaceState nsState in gcState.Namespaces)
			{
				long length = await _redisService.GetDatabase().SortedSetLengthAsync(GetGcCheckSet(nsState.Id)).WaitAsync(cancellationToken);
				if (length > storageConfig.GcQueueLimit)
				{
					continue;
				}

				List<ObjectId> deferred = await ReadDeferredBlobsAsync(nsState.Id, cancellationToken);
				if (deferred.Count > 0)
				{
					_logger.LogInformation("Draining {Count} deferred blobs for namespace {NamespaceId}", deferred.Count, nsState.Id);
					try
					{
						await RequeueDeferredBlobsAsync(nsState.Id, deferred, cancellationToken);
					}
					catch (Exception ex)
					{
						RecordGcEnqueueFailure(nsState.Id, ex, "requeue", deferred.Count);
						throw;
					}
				}
			}
		}

		internal async Task<List<ObjectId>> ReadDeferredBlobsAsync(NamespaceId namespaceId, CancellationToken cancellationToken)
		{
			RedisSetKey<ObjectId> deferredKey = GetDeferredScanSet(namespaceId);
			List<ObjectId> deferred = new List<ObjectId>(DeferredDrainPageSize);
			await foreach (ObjectId blobId in _redisService.GetDatabase().SetScanAsync(deferredKey, pageSize: DeferredDrainPageSize).WithCancellation(cancellationToken))
			{
				deferred.Add(blobId);
				if (deferred.Count >= DeferredDrainPageSize)
				{
					break;
				}
			}
			return deferred;
		}

		internal async Task RequeueDeferredBlobsAsync(NamespaceId namespaceId, IReadOnlyCollection<ObjectId> blobIds, CancellationToken cancellationToken)
		{
			ObjectId[] drained = blobIds.Distinct().ToArray();
			if (drained.Length == 0)
			{
				return;
			}

			await PublishGcChecksAsync(namespaceId, drained, GcQueueSource.Requeue, cancellationToken);
			await _redisService.GetDatabase().SetRemoveAsync(GetDeferredScanSet(namespaceId), drained).WaitAsync(cancellationToken);
		}

		async Task<HashSet<NamespaceId>?> GetPausedNamespacesAsync(StorageConfig storageConfig, IEnumerable<BlobInfo> blobs, CancellationToken cancellationToken)
		{
			HashSet<NamespaceId>? pausedNamespaces = null;
			foreach (NamespaceId namespaceId in blobs.Select(x => x.NamespaceId).Distinct())
			{
				long length = await _redisService.GetDatabase().SortedSetLengthAsync(GetGcCheckSet(namespaceId)).WaitAsync(cancellationToken);
				if (length > storageConfig.GcQueueLimit)
				{
					_logger.LogInformation("Length of GC queue for namespace {NamespaceId} is {Count}. Pausing addition of new items.", namespaceId, length);
					_gcMetrics.RecordThrottleEvent(namespaceId);
					pausedNamespaces ??= new HashSet<NamespaceId>();
					pausedNamespaces.Add(namespaceId);
				}
			}
			return pausedNamespaces;
		}

		#endregion

		#region Nodes

		async Task AddAliasesAsync(NamespaceId namespaceId, IEnumerable<AddAliasRequest> addAliases, CancellationToken cancellationToken)
		{
			foreach (IGrouping<BlobLocator, AddAliasRequest> group in addAliases.GroupBy(x => x.Target.BaseLocator))
			{
				string path = group.Key.ToString();
				for (; ; )
				{
					// Get the existing blob definition
					BlobInfo? blobInfo = await _blobCollection.Find(x => x.NamespaceId == namespaceId && x.Path == path).FirstOrDefaultAsync(cancellationToken);
					if (blobInfo == null)
					{
						break;
					}

					// Create all the new alises
					List<AliasInfo> aliases = new List<AliasInfo>();
					foreach (AddAliasRequest addAlias in group)
					{
						string fragment = addAlias.Target.Fragment.ToString();
						aliases.Add(new AliasInfo(addAlias.Name, fragment, addAlias.Data, addAlias.Rank));
					}

					// Add all the current aliases that haven't been replaced
					if (blobInfo.Aliases != null)
					{
						HashSet<(string Name, string Fragment)> excludeAliases = aliases.Select(x => (x.Name, x.Fragment)).ToHashSet();
						foreach (AliasInfo aliasInfo in blobInfo.Aliases)
						{
							if (!excludeAliases.Contains((aliasInfo.Name, aliasInfo.Fragment)))
							{
								aliases.Add(aliasInfo);
							}
						}
					}

					// Update the blob info
					FilterDefinition<BlobInfo> filter = Builders<BlobInfo>.Filter.Eq(x => x.Id, blobInfo.Id);
					if (blobInfo.UpdateIndex == null)
					{
						filter &= Builders<BlobInfo>.Filter.Exists(x => x.UpdateIndex, false);
					}
					else
					{
						filter &= Builders<BlobInfo>.Filter.Eq(x => x.UpdateIndex, blobInfo.UpdateIndex);
					}

					UpdateDefinition<BlobInfo> update = Builders<BlobInfo>.Update.Set(x => x.Aliases, aliases).Set(x => x.UpdateIndex, (blobInfo.UpdateIndex ?? 0) + 1);

					UpdateResult result = await _blobCollection.UpdateOneAsync(filter, update, cancellationToken: cancellationToken);
					if (result.MatchedCount > 0)
					{
						break;
					}
				}

				foreach (AddAliasRequest addAlias in group)
				{
					_logger.LogDebug("Added alias {Name} to {Target}", addAlias.Name, addAlias.Target);
				}
			}
		}

		async Task RemoveAliasesAsync(NamespaceId namespaceId, IEnumerable<RemoveAliasRequest> removeAliases, CancellationToken cancellationToken)
		{
			foreach (IGrouping<BlobLocator, RemoveAliasRequest> group in removeAliases.GroupBy(x => x.Target.BaseLocator))
			{
				string path = group.Key.ToString();
				for (; ; )
				{
					// Get the existing blob definition
					BlobInfo? blobInfo = await _blobCollection.Find(x => x.NamespaceId == namespaceId && x.Path == path).FirstOrDefaultAsync(cancellationToken);
					if (blobInfo == null || blobInfo.Aliases == null)
					{
						break;
					}

					// Build a set of aliases to remove
					HashSet<(string Name, string Fragment)> excludeAliases = new();
					foreach (RemoveAliasRequest removeAlias in group)
					{
						string fragment = removeAlias.Target.Fragment.ToString();
						excludeAliases.Add((removeAlias.Name, fragment));
					}

					// Remove them from the blob
					List<AliasInfo> aliases = blobInfo.Aliases.Where(x => !excludeAliases.Contains((x.Name, x.Fragment))).ToList();

					// Update the blob info
					FilterDefinition<BlobInfo> filter = Builders<BlobInfo>.Filter.Eq(x => x.Id, blobInfo.Id);
					if (blobInfo.UpdateIndex == null)
					{
						filter &= Builders<BlobInfo>.Filter.Exists(x => x.UpdateIndex, false);
					}
					else
					{
						filter &= Builders<BlobInfo>.Filter.Eq(x => x.UpdateIndex, blobInfo.UpdateIndex);
					}

					UpdateDefinition<BlobInfo> update = Builders<BlobInfo>.Update.Set(x => x.UpdateIndex, (blobInfo.UpdateIndex ?? 0) + 1);
					if (aliases.Count == 0)
					{
						update = update.Unset(x => x.Aliases);
					}
					else
					{
						update = update.Set(x => x.Aliases, aliases);
					}

					UpdateResult result = await _blobCollection.UpdateOneAsync(filter, update, cancellationToken: cancellationToken);
					if (result.MatchedCount > 0)
					{
						break;
					}
				}

				foreach (RemoveAliasRequest removeAlias in group)
				{
					_logger.LogDebug("Removed alias {Name} from {Target}", removeAlias.Name, removeAlias.Target);
				}
			}
		}

		/// <summary>
		/// Finds nodes with the given type and hash
		/// </summary>
		/// <param name="namespaceId">Namespace to search</param>
		/// <param name="name">Alias for the node</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Sequence of thandles</returns>
		async Task<List<(BlobLocator, AliasInfo)>> FindAliasesAsync(NamespaceId namespaceId, string name, CancellationToken cancellationToken = default)
		{
			FilterDefinition<BlobInfo> filter =
				Builders<BlobInfo>.Filter.Eq(x => x.NamespaceId, namespaceId) & Builders<BlobInfo>.Filter.Eq(s_blobAliasField, name);

			List<(BlobLocator, AliasInfo)> results = new List<(BlobLocator, AliasInfo)>();
			await foreach (BlobInfo blobInfo in _blobCollection.Find(filter).ToAsyncEnumerable(cancellationToken))
			{
				if (blobInfo.Aliases != null)
				{
					foreach (AliasInfo aliasInfo in blobInfo.Aliases)
					{
						if (String.Equals(aliasInfo.Name, name, StringComparison.Ordinal))
						{
							BlobLocator locator = new BlobLocator(blobInfo.Locator, aliasInfo.Fragment);
							results.Add((locator, aliasInfo));
						}
					}
				}
			}
			return results.OrderByDescending(x => x.Item2.Rank).ToList();
		}

		#endregion

		#region Refs

		/// <summary>
		/// Expires any refs that are no longer valid
		/// </summary>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		internal async ValueTask TickRefsAsync(CancellationToken cancellationToken)
		{
			DateTime utcNow = _clock.UtcNow;
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(StorageService)}.{nameof(TickRefsAsync)}");

			FilterDefinition<RefInfo> queryFilter = Builders<RefInfo>.Filter.Exists(x => x.ExpiresAtUtc) & Builders<RefInfo>.Filter.Lt(x => x.ExpiresAtUtc, utcNow);
			using IAsyncCursor<RefInfo> cursor = await _refCollection.Find(queryFilter).ToCursorAsync(cancellationToken);
			while (await cursor.MoveNextAsync(cancellationToken))
			{
				foreach (IGrouping<NamespaceId, RefInfo> group in cursor.Current.GroupBy(x => x.NamespaceId))
				{
					List<RefInfo> expiredRefs = group.ToList();
					List<WriteModel<RefInfo>> requests = expiredRefs
						.Select(refInfo => (WriteModel<RefInfo>)new DeleteOneModel<RefInfo>(CreateRefSnapshotFilter(refInfo)))
						.ToList();
					BulkWriteResult<RefInfo> result;
					try
					{
						result = await _refCollection.BulkWriteAsync(requests, cancellationToken: cancellationToken);
					}
					catch
					{
						// A bulk write can delete some refs before failing. Rechecking every snapshot is safe even
						// when its conditional delete lost a race, because the live ref still protects the target.
						try
						{
							await PublishGcChecksAfterMutationAsync(group.Key, expiredRefs.Select(x => x.TargetBlobId));
						}
						catch
						{
							// The handoff logged its failure. Preserve the original database exception.
						}
						throw;
					}

					if (result.DeletedCount > 0)
					{
						GetOrAddCounters(group.Key).AddRefsExpired(result.DeletedCount);
						_gcMetrics.RecordRefsExpired(group.Key, result.DeletedCount);
						// Publishing snapshots for conditional deletes that lost a race only causes a safe extra check.
						await PublishGcChecksAfterMutationAsync(group.Key, expiredRefs.Select(x => x.TargetBlobId));
						_logger.LogInformation("Expired {Count} refs in namespace {NamespaceId}", result.DeletedCount, group.Key);
					}
				}
			}
		}

		/// <inheritdoc/>
		async Task<bool> RemoveRefAsync(NamespaceId namespaceId, RefName name, CancellationToken cancellationToken = default)
		{
			FilterDefinition<RefInfo> filter = Builders<RefInfo>.Filter.Expr(x => x.NamespaceId == namespaceId && x.Name == name);
			return await RemoveRefInternalAsync(namespaceId, name, filter, cancellationToken);
		}

		/// <summary>
		/// Deletes a ref document that has reached its expiry time.
		/// </summary>
		internal Task<bool> RemoveExpiredRefAsync(RefInfo refDocument, CancellationToken cancellationToken = default)
			=> RemoveRefInternalAsync(refDocument.NamespaceId, refDocument.Name, CreateRefSnapshotFilter(refDocument), cancellationToken);

		// A replacement keeps the ref's document id, so the snapshot also pins the fields that a replacement or touch changes.
		static FilterDefinition<RefInfo> CreateRefSnapshotFilter(RefInfo refInfo)
		{
			return Builders<RefInfo>.Filter.Eq(x => x.Id, refInfo.Id)
				& Builders<RefInfo>.Filter.Eq(x => x.TargetBlobId, refInfo.TargetBlobId)
				& Builders<RefInfo>.Filter.Eq(x => x.ExpiresAtUtc, refInfo.ExpiresAtUtc);
		}

		async Task<bool> RemoveRefInternalAsync(NamespaceId namespaceId, RefName name, FilterDefinition<RefInfo> filter, CancellationToken cancellationToken)
		{
			RefInfo? oldRefInfo = await _refCollection.FindOneAndDeleteAsync<RefInfo>(filter, cancellationToken: cancellationToken);
			if (oldRefInfo == null)
			{
				return false;
			}

			_logger.LogInformation("Deleted ref {NamespaceId}:{RefName}", namespaceId, name);
			await PublishGcChecksAfterMutationAsync(namespaceId, [oldRefInfo.TargetBlobId]);
			return true;
		}

		/// <inheritdoc/>
		internal async Task<RefInfo?> TryReadRefAsync(NamespaceId namespaceId, RefName name, CancellationToken cancellationToken = default)
		{
			// Read authoritative state. Ref mutations and expiry can run concurrently on different servers.
			RefInfo? refDocument = await _refCollection.Find(s_refFilter.Eq(x => x.NamespaceId, namespaceId) & s_refFilter.Eq(x => x.Name, name)).FirstOrDefaultAsync(cancellationToken);
			if (refDocument == null)
			{
				return null;
			}

			if (refDocument.ExpiresAtUtc != null)
			{
				DateTime utcNow = _clock.UtcNow;
				if (refDocument.HasExpired(utcNow))
				{
					try
					{
						await RemoveExpiredRefAsync(refDocument, cancellationToken);
					}
					catch (StorageException)
					{
						// The ref is gone either way. The failed handoff has already been logged and counted.
					}
					return default;
				}
				if (refDocument.RequiresTouch(utcNow))
				{
					await _refCollection.UpdateOneAsync(CreateRefSnapshotFilter(refDocument), Builders<RefInfo>.Update.Set(x => x.ExpiresAtUtc, utcNow + refDocument.Lifetime!.Value), cancellationToken: cancellationToken);
				}
			}

			return refDocument;
		}

		/// <inheritdoc/>
		async Task AddRefAsync(NamespaceId namespaceId, RefName name, HashedBlobRefValue value, RefOptions? options = null, CancellationToken cancellationToken = default)
		{
			string path = value.Locator.BaseLocator.ToString();
			BlobInfo? newBlobInfo = await _blobCollection.Find(s_blobFilter.Eq(x => x.NamespaceId, namespaceId) & s_blobFilter.Eq(x => x.Path, path)).FirstOrDefaultAsync(cancellationToken);
			if (newBlobInfo == null)
			{
				throw new Exception($"Invalid/unknown blob identifier '{path}' in namespace {namespaceId}");
			}

			RefInfo newRefInfo = new RefInfo(namespaceId, name, value.Hash, value.Locator, newBlobInfo.Id);
			if (options?.Lifetime != null)
			{
				newRefInfo.ExpiresAtUtc = _clock.UtcNow + options.Lifetime.Value;
				if (options.Extend ?? true)
				{
					newRefInfo.Lifetime = options.Lifetime;
				}
			}

			RefInfo? oldRefInfo = await _refCollection.FindOneAndReplaceAsync<RefInfo>(
				s_refFilter.Eq(x => x.NamespaceId, namespaceId) & s_refFilter.Eq(x => x.Name, name),
				newRefInfo,
				new FindOneAndReplaceOptions<RefInfo, RefInfo> { IsUpsert = true, ReturnDocument = ReturnDocument.Before },
				cancellationToken);
			_logger.LogDebug("Added ref {NamespaceId}:{Name} to {Target}", namespaceId, name, value);
			if (oldRefInfo != null && oldRefInfo.TargetBlobId != newBlobInfo.Id)
			{
				await PublishGcChecksAfterMutationAsync(namespaceId, [oldRefInfo.TargetBlobId]);
			}
		}

		const int MaxGcHandoffAttempts = 3;
		static readonly TimeSpan s_gcHandoffTimeout = TimeSpan.FromSeconds(10.0);
		static readonly TimeSpan s_gcHandoffRetryDelay = TimeSpan.FromMilliseconds(100.0);

		internal async Task<ObjectId> GetGcWatermarkAsync(CancellationToken cancellationToken)
			=> (await _gcState.GetAsync(cancellationToken)).LastImportBlobInfoId;

		// Queues the targets displaced by a committed ref mutation. Targets still inside the grace period are left for
		// ingestion, which publishes every blob once its grace period has elapsed.
		internal async Task PublishGcChecksAfterMutationAsync(NamespaceId namespaceId, IEnumerable<ObjectId> targetBlobIds)
		{
			ObjectId[] blobIds = FilterGcEligible(targetBlobIds);
			if (blobIds.Length == 0)
			{
				return;
			}

			try
			{
				await RetryTransientRedisFailuresAsync(cancellationToken => PublishGcChecksAsync(namespaceId, blobIds, GcQueueSource.Mutation, cancellationToken));
			}
			catch (Exception ex)
			{
				// The ref mutation has already committed. Surface the error without restoring the ref; a scan reset replays
				// the metadata if the target would otherwise never be checked.
				RecordGcEnqueueFailure(namespaceId, ex, "post-commit handoff", blobIds.Length);
				throw new StorageException("The ref mutation committed, but its garbage collection handoff failed.", ex);
			}
		}

		internal static async Task RetryTransientRedisFailuresAsync(Func<CancellationToken, Task> operation)
		{
			using CancellationTokenSource timeoutSource = new CancellationTokenSource(s_gcHandoffTimeout);
			for (int attempt = 1; ; attempt++)
			{
				try
				{
					await operation(timeoutSource.Token);
					return;
				}
				catch (Exception ex) when (attempt < MaxGcHandoffAttempts && IsTransientRedisException(ex) && !timeoutSource.IsCancellationRequested)
				{
					await Task.Delay(s_gcHandoffRetryDelay, CancellationToken.None);
				}
			}
		}

		static bool IsTransientRedisException(Exception exception)
		{
			if (exception is RedisConnectionException redisConnectionException)
			{
				return redisConnectionException.FailureType is not ConnectionFailureType.AuthenticationFailure
					and not ConnectionFailureType.ProtocolFailure
					and not ConnectionFailureType.ResponseIntegrityFailure;
			}
			return exception is RedisTimeoutException;
		}

		void RecordGcEnqueueFailure(NamespaceId namespaceId, Exception exception, string operation, int blobCount)
		{
			_gcMetrics.RecordEnqueueFailure(namespaceId, operation);
			GetOrAddCounters(namespaceId).AddEnqueueFailures(1);
			_logger.LogError(exception, "GC enqueue operation {Operation} failed for {BlobCount} blobs in namespace {NamespaceId}", operation, blobCount, namespaceId);
		}

		#endregion

		#region GC

		static RedisKey GetRedisKey(string suffix) => $"storage:{suffix}";
		static RedisKey GetRedisKey(NamespaceId namespaceId, string suffix) => GetRedisKey($"{namespaceId}:{suffix}");

		internal static RedisSortedSetKey<ObjectId> GetGcCheckSet(NamespaceId namespaceId) => new RedisSortedSetKey<ObjectId>(GetRedisKey(namespaceId, "check"));

		internal static RedisSetKey<ObjectId> GetDeferredScanSet(NamespaceId namespaceId) => new RedisSetKey<ObjectId>(GetRedisKey(namespaceId, "gc-deferred"));

		const int DeferredDrainPageSize = 500;

		/// <summary>
		/// Blobs younger than this may still be missing import edges from in-flight uploads, so they are only checked for
		/// reachability once ingestion publishes them.
		/// </summary>
		static readonly TimeSpan s_gcGracePeriod = TimeSpan.FromHours(12.0);

		DateTime GetGcGraceCutoffUtc() => _clock.UtcNow - s_gcGracePeriod;

		ObjectId[] FilterGcEligible(IEnumerable<ObjectId> blobIds)
		{
			DateTime cutoffUtc = GetGcGraceCutoffUtc();
			return blobIds.Where(x => x.CreationTime < cutoffUtc).Distinct().ToArray();
		}

		/// <summary>
		/// Find the next namespace to run GC on
		/// </summary>
		/// <param name="cancellationToken"></param>
		/// <returns></returns>
		internal async ValueTask TickGcAsync(CancellationToken cancellationToken)
		{
			HashSet<NamespaceId> ranNamespaceIds = new HashSet<NamespaceId>();
			_gcMetrics.InitializeNamespaces(_storageConfig.CurrentValue.Namespaces.Select(x => x.Id));

			DateTime utcNow = _clock.UtcNow;
			for (; ; )
			{
				StorageConfig storageConfig = _storageConfig.CurrentValue;
				if (!storageConfig.EnableGc && !storageConfig.EnableGcVerification)
				{
					break;
				}

				State state = CreateState(storageConfig);

				// Synchronize the list of configured namespaces with the GC state object
				GcState gcState = await _gcState.GetAsync(cancellationToken);
				if (!Enumerable.SequenceEqual(storageConfig.Namespaces.Select(x => x.Id.Text.Text).OrderBy(x => x), gcState.Namespaces.Select(x => x.Id.Text.Text).OrderBy(x => x)))
				{
					gcState = await _gcState.UpdateAsync(s => SyncNamespaceList(s, storageConfig.Namespaces), cancellationToken);
				}

				// Find all the namespaces that need to have GC run on them
				List<(DateTime, GcNamespaceState)> pending = new List<(DateTime, GcNamespaceState)>();
				foreach (GcNamespaceState namespaceState in gcState.Namespaces)
				{
					if (!ranNamespaceIds.Contains(namespaceState.Id))
					{
						NamespaceConfig? namespaceConfig;
						if (storageConfig.TryGetNamespace(namespaceState.Id, out namespaceConfig))
						{
							DateTime time = namespaceState.LastTime + TimeSpan.FromHours(namespaceConfig.GcFrequencyHrs);
							if (time < utcNow)
							{
								pending.Add((time, namespaceState));
							}
						}
					}
				}
				pending.SortBy(x => x.Item1);

				// If there's nothing left to GC, bail out
				if (pending.Count == 0)
				{
					break;
				}

				// Update the first one we can acquire a lock for
				foreach ((_, GcNamespaceState namespaceState) in pending)
				{
					NamespaceId namespaceId = namespaceState.Id;
					if (ranNamespaceIds.Add(namespaceId))
					{
						RedisKey key = GetRedisKey(namespaceId, "lock");
#pragma warning disable CA2000 // Dispose objects before losing scope
						using (RedisLock namespaceLock = new RedisLock(_redisService.GetDatabase(), key))
						{
							if (await namespaceLock.AcquireAsync(TimeSpan.FromMinutes(20.0)))
							{
								try
								{
									await TickGcForNamespaceAsync(state.Namespaces[namespaceId], utcNow, cancellationToken);
								}
								catch (OperationCanceledException ex)
								{
									_logger.LogInformation(ex, "Cancelled GC pass for {NamespaceId}", namespaceId);
								}
								catch (Exception ex)
								{
									_logger.LogError(ex, "Exception while running garbage collection: {Message}", ex.Message);
								}
								break;
							}
						}
#pragma warning restore CA2000 // Dispose objects before losing scope
					}
				}
			}
		}

		class GcSweepState
		{
			int _numItemsRemoved;
			long _bytesFreed;
			int _numItemsChecked;

			int _flushedItemsRemoved;
			long _flushedBytesFreed;
			int _flushedItemsChecked;
			double _flushedElapsedMs;

			/// <summary>
			/// Identifies the sweep in its batch spans, so they can be found from the sweep's span
			/// </summary>
			public string SweepId { get; } = ObjectId.GenerateNewId().ToString();

			public int NumRemovedItems => _numItemsRemoved;
			public long BytesFreed => Interlocked.Read(ref _bytesFreed);
			public int NumItemsChecked => _numItemsChecked;

			public void OnRemovedItem(long length)
			{
				Interlocked.Increment(ref _numItemsRemoved);
				Interlocked.Add(ref _bytesFreed, length);
			}

			public void OnCheckedItem()
				=> Interlocked.Increment(ref _numItemsChecked);

			public void OnCheckedItems(int count)
				=> Interlocked.Add(ref _numItemsChecked, count);

			/// <summary>
			/// Adds the progress since the previous flush to the namespace counters, so long sweeps show up in the metrics while they run.
			/// Not thread-safe: calls must not overlap.
			/// </summary>
			public void FlushTo(GcCounters counters, double elapsedMs)
			{
				int numItemsRemoved = NumRemovedItems;
				long bytesFreed = BytesFreed;
				int numItemsChecked = NumItemsChecked;
				counters.AddSweep(numItemsRemoved - _flushedItemsRemoved, numItemsChecked - _flushedItemsChecked, bytesFreed - _flushedBytesFreed, elapsedMs - _flushedElapsedMs);
				_flushedItemsRemoved = numItemsRemoved;
				_flushedBytesFreed = bytesFreed;
				_flushedItemsChecked = numItemsChecked;
				_flushedElapsedMs = elapsedMs;
			}
		}

		static readonly TimeSpan s_gcCounterFlushInterval = TimeSpan.FromSeconds(30.0);

		async Task TickGcForNamespaceAsync(NamespaceInfo namespaceInfo, DateTime utcNow, CancellationToken cancellationToken)
		{
			// Blob metadata carries reverse-indexed import and ref edges. Publishers only queue blobs whose grace period has
			// elapsed, so every queued entry can be checked immediately regardless of ingestion progress.
			//
			// Queue scores are namespace-wide generations. A consumer only acknowledges the generation it inspected, so a
			// concurrent publication remains queued. The queue does not fence writers that reattach or overwrite an eligible
			// unreferenced locator during deletion; clients that require those operations need separate deletion coordination.
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			using IDisposable? notification = _storageConfig.OnChange((_, _) => cancellationSource.Cancel());

			StorageConfig storageConfig = _storageConfig.CurrentValue;
			if (storageConfig.EnableGc || storageConfig.EnableGcVerification)
			{
				Stopwatch timer = Stopwatch.StartNew();
				DateTime startUtc = DateTime.UtcNow;
				_logger.LogInformation("Running garbage collection for namespace {NamespaceId}...", namespaceInfo.Id);
				GcSweepState sweepState = new GcSweepState();
				string outcome = "failed";
				AsyncEvent queueChangeEvent = new AsyncEvent();
				int batchSize = Math.Max(1, storageConfig.GcBatchSize);
				// Entries stay in the read window until they are acknowledged, so it must hold a full batch for every worker.
				int readCount = Math.Max(1024, batchSize * storageConfig.GcWorkerCount);
				Channel<SortedSetEntry<ObjectId>[]> channel = Channel.CreateBounded<SortedSetEntry<ObjectId>[]>(new BoundedChannelOptions(128));

				using CancellationTokenSource flushCancellationSource = new CancellationTokenSource();
				Task flushTask = FlushGcCountersDuringSweepAsync(namespaceInfo.Id, sweepState, timer, flushCancellationSource.Token);
				try
				{
					// GcWorkerCount is the number of concurrent units of work: single entries, or batches when GcBatchSize is above 1.
					await using AsyncPipeline pipeline = new AsyncPipeline(cancellationSource.Token);
					_ = pipeline.AddTask(ctx => FindBlobsForReachabilityCheckAsync(namespaceInfo, batchSize, readCount, channel.Writer, queueChangeEvent, ctx));
					if (batchSize == 1)
					{
						pipeline.AddTasks(storageConfig.GcWorkerCount, channel.Reader, (batch, ctx) => CheckReachabilityAsync(namespaceInfo, batch[0], sweepState, storageConfig, queueChangeEvent, ctx));
					}
					else
					{
						pipeline.AddTasks(storageConfig.GcWorkerCount, channel.Reader, (batch, ctx) => CheckReachabilityBatchAsync(namespaceInfo, batch, sweepState, storageConfig, queueChangeEvent, ctx));
					}
					await pipeline.WaitForCompletionAsync();
					outcome = "completed";
				}
				catch (OperationCanceledException) when (cancellationSource.IsCancellationRequested)
				{
					outcome = "cancelled";
					throw;
				}
				catch (Exception)
				{
					// Includes timeouts surfacing as cancellation without the sweep being cancelled.
					_gcMetrics.RecordSweepError(namespaceInfo.Id);
					throw;
				}
				finally
				{
					try
					{
						await flushCancellationSource.CancelAsync();
						await flushTask;

						// Failed or cancelled sweeps may already have committed deletions.
						sweepState.FlushTo(GetOrAddCounters(namespaceInfo.Id), timer.Elapsed.TotalMilliseconds);
					}
					finally
					{
						_gcMetrics.RecordSweep(namespaceInfo.Id, outcome, timer.Elapsed);
						RecordSweepSpan(namespaceInfo.Id, sweepState, outcome, startUtc);
					}
				}

				await _gcState.UpdateAsync(state => state.FindOrAddNamespace(namespaceInfo.Id).LastTime = utcNow, cancellationToken);
				_logger.LogInformation("Finished garbage collection for namespace {NamespaceId} in {TimeSecs}s ({NumItems} removed)", namespaceInfo.Id, timer.Elapsed.TotalSeconds, sweepState.NumRemovedItems);
			}
		}

		// Emitted when the sweep ends rather than kept active while it runs: an active span would collect every queue read of a sweep
		// that can last hours into one trace. Batch spans are separate traces carrying the same SweepId.
		void RecordSweepSpan(NamespaceId namespaceId, GcSweepState sweepState, string outcome, DateTime startUtc)
		{
			// The root span must not change the trace context of the code that runs after it in this method's caller.
			Activity? previousActivity = Activity.Current;
			try
			{
				using TelemetrySpan span = _tracer.StartRootSpan($"{nameof(StorageService)}.SweepNamespace", startTime: startUtc);
				span.SetAttribute("Namespace", namespaceId.ToString());
				span.SetAttribute("SweepId", sweepState.SweepId);
				span.SetAttribute("Outcome", outcome);
				span.SetAttribute("Checked", sweepState.NumItemsChecked);
				span.SetAttribute("Deleted", sweepState.NumRemovedItems);
				span.SetAttribute("BytesFreed", sweepState.BytesFreed);
				if (outcome == "failed")
				{
					span.SetStatus(Status.Error);
				}
			}
			finally
			{
				Activity.Current = previousActivity;
			}
		}

		async Task FlushGcCountersDuringSweepAsync(NamespaceId namespaceId, GcSweepState sweepState, Stopwatch timer, CancellationToken cancellationToken)
		{
			try
			{
				for (; ; )
				{
					await Task.Delay(s_gcCounterFlushInterval, cancellationToken);
					sweepState.FlushTo(GetOrAddCounters(namespaceId), timer.Elapsed.TotalMilliseconds);
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
			}
		}

		// Reads the first readCount entries of the check set and queues them for reachability checking, in batches of up to batchSize entries.
		async Task FindBlobsForReachabilityCheckAsync(NamespaceInfo namespaceInfo, int batchSize, int readCount, ChannelWriter<SortedSetEntry<ObjectId>[]> writer, AsyncEvent queueChangeEvent, CancellationToken cancellationToken)
		{
			HashSet<SortedSetEntry<ObjectId>> queuedItems = new HashSet<SortedSetEntry<ObjectId>>();
			Stopwatch? timer = null;
			RedisSortedSetKey<ObjectId> checkSet = GetGcCheckSet(namespaceInfo.Id);
			for (; ; )
			{
				queueChangeEvent.Reset();
				Task queueChangeTask = queueChangeEvent.Task;

				if (timer == null || timer.Elapsed > TimeSpan.FromSeconds(30))
				{
					long queueLength = await _redisService.GetDatabase().SortedSetLengthAsync(checkSet).WaitAsync(cancellationToken);
					_logger.LogInformation("Garbage collection queue for namespace {NamespaceId} ({QueueName}) has {Length} entries", namespaceInfo.Id, checkSet.Inner, queueLength);
					timer = Stopwatch.StartNew();
				}

				SortedSetEntry<ObjectId>[] entries = await _redisService.GetDatabase().SortedSetRangeByRankWithScoresAsync(checkSet, 0, readCount - 1).WaitAsync(cancellationToken);
				if (entries.Length == 0)
				{
					_logger.LogInformation("Garbage collection complete for namespace {NamespaceId}", namespaceInfo.Id);
					writer.Complete();
					break;
				}

				// Entries already handed to a worker are identified by their generation. A republished entry carries a new
				// generation and is checked again.
				HashSet<SortedSetEntry<ObjectId>> nextQueuedItems = new HashSet<SortedSetEntry<ObjectId>>(entries.Length);
				List<SortedSetEntry<ObjectId>> batch = new List<SortedSetEntry<ObjectId>>(batchSize);
				foreach (SortedSetEntry<ObjectId> entry in entries)
				{
					if (!queuedItems.Contains(entry))
					{
						batch.Add(entry);
						if (batch.Count == batchSize)
						{
							await writer.WriteAsync(batch.ToArray(), cancellationToken);
							batch.Clear();
						}
					}
					nextQueuedItems.Add(entry);
				}
				if (batch.Count > 0)
				{
					await writer.WriteAsync(batch.ToArray(), cancellationToken);
				}
				queuedItems = nextQueuedItems;

				await queueChangeTask.WaitAsync(cancellationToken);
			}
		}

		// Checks whether an individual blob can be removed.
		async ValueTask CheckReachabilityAsync(NamespaceInfo namespaceInfo, SortedSetEntry<ObjectId> entry, GcSweepState state, StorageConfig storageConfig, AsyncEvent queueChangeEvent, CancellationToken cancellationToken)
		{
			ObjectId blobInfoId = entry.Element;
			try
			{
				using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(StorageService)}.{nameof(TickGcForNamespaceAsync)}");
				span.SetAttribute("BlobId", blobInfoId.ToString());
				span.SetAttribute("Namespace", namespaceInfo.Id.ToString());
				span.SetAttribute("SweepId", state.SweepId);
				long startTimestamp = Stopwatch.GetTimestamp();

				string result = "referenced";
				if (!await IsBlobReferencedAsync(blobInfoId, cancellationToken))
				{
					result = "already_gone";
					if (storageConfig.EnableGc)
					{
						BlobInfo? blobInfo = await _primaryBlobCollection.Find(x => x.Id == blobInfoId && x.NamespaceId == namespaceInfo.Id).FirstOrDefaultAsync(cancellationToken);
						if (blobInfo != null)
						{
							ObjectKey objectKey = GetObjectKey(new BlobLocator(blobInfo.Path));
							_logger.LogDebug("Deleting {NamespaceId} blob {BlobId}, key: {ObjectKey} ({ImportCount} imports)", namespaceInfo.Id, blobInfoId, objectKey, blobInfo.Imports?.Count ?? 0);
							try
							{
								await namespaceInfo.Store.DeleteAsync(objectKey, cancellationToken);
							}
							catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
							{
								throw;
							}
							catch (Exception ex)
							{
								_gcMetrics.RecordObjectDeleteFailures(namespaceInfo.Id, 1);
								_logger.LogWarning(ex, "Unable to delete object {ObjectKey} for blob {BlobId} in namespace {NamespaceId}", objectKey, blobInfoId, namespaceInfo.Id);
								throw;
							}

							BlobInfo? removedBlobInfo = await _blobCollection.FindOneAndDeleteAsync(x => x.Id == blobInfoId && x.NamespaceId == namespaceInfo.Id, cancellationToken: cancellationToken);
							if (removedBlobInfo != null)
							{
								// Publish children only after the parent edge is gone. Children still inside the grace period are left
								// for ingestion. If this handoff fails, a scan reset is required because a later parent retry cannot
								// reconstruct the removed imports.
								ObjectId[] imports = FilterGcEligible(removedBlobInfo.Imports ?? []);
								_gcMetrics.RecordDeleted(namespaceInfo.Id, 1, Math.Max(0, removedBlobInfo.Length));
								state.OnRemovedItem(removedBlobInfo.Length);
								result = "deleted";
								await PublishGcCascadeChecksAsync(namespaceInfo.Id, imports, cancellationToken);
							}
						}
					}
					else
					{
						BlobInfo? blobInfo = await _blobCollection.FindOneAndUpdateAsync(x => x.Id == blobInfoId && x.NamespaceId == namespaceInfo.Id, Builders<BlobInfo>.Update.Set(x => x.GcVersion, CurrentGcVersion), cancellationToken: cancellationToken);
						if (blobInfo != null)
						{
							result = "verify_only";
						}
						ObjectId[] imports = FilterGcEligible(blobInfo?.Imports ?? []);
						await PublishGcCascadeChecksAsync(namespaceInfo.Id, imports, cancellationToken);
					}
				}

				state.OnCheckedItem();
				_gcMetrics.RecordChecked(namespaceInfo.Id, result);
				_gcMetrics.RecordReachabilityCheck(namespaceInfo.Id, Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds);
				await RemoveGcCheckIfScoreMatchesAsync(namespaceInfo.Id, blobInfoId, entry.Score, cancellationToken);
			}
			catch (OperationCanceledException ex) when (!cancellationToken.IsCancellationRequested)
			{
				// AsyncPipeline treats cancellation as a normal worker exit. A backend timeout must instead fail the
				// pipeline, otherwise the producer can wait forever for a worker that has silently stopped.
				throw new StorageException("A garbage collection operation was cancelled without cancelling the sweep.", ex);
			}
			finally
			{
				queueChangeEvent.Latch();
			}
		}

		/// <summary>
		/// Checks a batch of entries with batched queries, keeping the guarantees of <see cref="CheckReachabilityAsync"/>: an
		/// object is deleted before its metadata, children are published only after the parent metadata is gone, and an entry is only
		/// acknowledged once its check is complete and its generation is unchanged.
		/// </summary>
		/// <remarks>
		/// The time between the reachability check and the object delete grows from one entry to one batch. The race with writers that
		/// reattach an eligible unreferenced locator (see <see cref="TickGcForNamespaceAsync"/>) is unchanged, but its window is wider, so
		/// keep batches small enough to finish well within a second.
		/// </remarks>
		async ValueTask CheckReachabilityBatchAsync(NamespaceInfo namespaceInfo, SortedSetEntry<ObjectId>[] entries, GcSweepState state, StorageConfig storageConfig, AsyncEvent queueChangeEvent, CancellationToken cancellationToken)
		{
			try
			{
				using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(StorageService)}.{nameof(CheckReachabilityBatchAsync)}");
				span.SetAttribute("BatchSize", entries.Length);
				span.SetAttribute("Namespace", namespaceInfo.Id.ToString());
				span.SetAttribute("SweepId", state.SweepId);
				long startTimestamp = Stopwatch.GetTimestamp();

				ObjectId[] blobInfoIds = entries.Select(x => x.Element).ToArray();
				HashSet<ObjectId> referenced = await FindReferencedBlobsAsync(blobInfoIds, span, cancellationToken);
				TimeSpan reachabilityTime = Stopwatch.GetElapsedTime(startTimestamp);
				span.SetAttribute("Referenced", referenced.Count);
				span.SetAttribute("ReachabilityMs", reachabilityTime.TotalMilliseconds);
				_gcMetrics.RecordBatchPhase(namespaceInfo.Id, "reachability", reachabilityTime);
				_gcMetrics.RecordChecked(namespaceInfo.Id, "referenced", referenced.Count);

				HashSet<ObjectId> failedIds = new HashSet<ObjectId>();
				ObjectId[] unreferenced = blobInfoIds.Where(x => !referenced.Contains(x)).ToArray();
				if (unreferenced.Length > 0)
				{
					long readTimestamp = Stopwatch.GetTimestamp();
					FilterDefinition<BlobInfo> filter = GetBlobBatchFilter(namespaceInfo.Id, unreferenced);
					ProjectionDefinition<BlobInfo> projection = Builders<BlobInfo>.Projection.Include(x => x.Path).Include(x => x.Length).Include(x => x.Imports);
					List<BlobInfo> blobInfos = await _primaryBlobCollection.Find(filter).Project<BlobInfo>(projection).ToListAsync(cancellationToken);
					TimeSpan readTime = Stopwatch.GetElapsedTime(readTimestamp);
					span.SetAttribute("ReadMs", readTime.TotalMilliseconds);
					_gcMetrics.RecordBatchPhase(namespaceInfo.Id, "read", readTime);

					// Unreferenced entries whose metadata has already been removed are acknowledged without a delete.
					_gcMetrics.RecordChecked(namespaceInfo.Id, "already_gone", unreferenced.Length - blobInfos.Count);
					if (blobInfos.Count > 0)
					{
						if (storageConfig.EnableGc)
						{
							long deletedCount;
							(failedIds, deletedCount) = await DeleteBlobBatchAsync(namespaceInfo, blobInfos, state, span, cancellationToken);
							_gcMetrics.RecordChecked(namespaceInfo.Id, "deleted", deletedCount);
							_gcMetrics.RecordChecked(namespaceInfo.Id, "already_gone", blobInfos.Count - failedIds.Count - deletedCount);
						}
						else
						{
							await _blobCollection.UpdateManyAsync(filter, Builders<BlobInfo>.Update.Set(x => x.GcVersion, CurrentGcVersion), cancellationToken: cancellationToken);
							_gcMetrics.RecordChecked(namespaceInfo.Id, "verify_only", blobInfos.Count);
							ObjectId[] imports = FilterGcEligible(blobInfos.SelectMany(x => x.Imports ?? []));
							await PublishGcCascadeChecksAsync(namespaceInfo.Id, imports, cancellationToken);
						}
					}
				}

				// Entries whose object could not be deleted keep their metadata and stay queued.
				SortedSetEntry<ObjectId>[] completed = entries.Where(x => !failedIds.Contains(x.Element)).ToArray();
				state.OnCheckedItems(completed.Length);

				// Recorded once per entry with the batch time divided evenly, so the histogram stays comparable with the per-blob path.
				double durationMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds / entries.Length;
				_gcMetrics.RecordReachabilityCheck(namespaceInfo.Id, durationMs, entries.Length);

				long ackTimestamp = Stopwatch.GetTimestamp();
				await RemoveGcChecksIfScoresMatchAsync(namespaceInfo.Id, completed, cancellationToken);
				TimeSpan ackTime = Stopwatch.GetElapsedTime(ackTimestamp);
				span.SetAttribute("AckMs", ackTime.TotalMilliseconds);
				_gcMetrics.RecordBatchPhase(namespaceInfo.Id, "ack", ackTime);

				if (failedIds.Count > 0)
				{
					// The producer does not dispatch an entry again while it stays queued, so end the sweep. The next sweep retries it.
					throw new StorageException($"Unable to delete {failedIds.Count} objects in namespace {namespaceInfo.Id}. Their blobs remain queued for the next sweep.");
				}
			}
			catch (OperationCanceledException ex) when (!cancellationToken.IsCancellationRequested)
			{
				throw new StorageException("A garbage collection operation was cancelled without cancelling the sweep.", ex);
			}
			finally
			{
				queueChangeEvent.Latch();
			}
		}

		/// <summary>
		/// Deletes the objects and then the metadata of a batch of unreferenced blobs, and publishes their children.
		/// </summary>
		/// <returns>Ids of the blobs whose object could not be deleted, whose metadata is left in place, and the number of blob documents this call deleted.</returns>
		async Task<(HashSet<ObjectId> FailedIds, long DeletedCount)> DeleteBlobBatchAsync(NamespaceInfo namespaceInfo, List<BlobInfo> blobInfos, GcSweepState state, TelemetrySpan span, CancellationToken cancellationToken)
		{
			Dictionary<ObjectKey, BlobInfo> keyToBlobInfo = blobInfos.ToDictionary(x => GetObjectKey(new BlobLocator(x.Path)));
			_logger.LogDebug("Deleting {Count} {NamespaceId} blobs", keyToBlobInfo.Count, namespaceInfo.Id);

			long deleteTimestamp = Stopwatch.GetTimestamp();
			IReadOnlyList<ObjectKey> failedKeys = await namespaceInfo.Store.DeleteManyAsync(keyToBlobInfo.Keys.ToArray(), cancellationToken);
			TimeSpan deleteTime = Stopwatch.GetElapsedTime(deleteTimestamp);
			span.SetAttribute("ObjectDeleteMs", deleteTime.TotalMilliseconds);
			_gcMetrics.RecordBatchPhase(namespaceInfo.Id, "object_delete", deleteTime);
			span.SetAttribute("ObjectDeleteFailures", failedKeys.Count);

			HashSet<ObjectId> failedIds = failedKeys.Select(x => keyToBlobInfo[x].Id).ToHashSet();
			if (failedIds.Count > 0)
			{
				_gcMetrics.RecordObjectDeleteFailures(namespaceInfo.Id, failedIds.Count);
				_logger.LogWarning("Unable to delete {FailedCount} of {Count} objects in namespace {NamespaceId} (first: {ObjectKey} for blob {BlobId})", failedIds.Count, keyToBlobInfo.Count, namespaceInfo.Id, failedKeys[0], keyToBlobInfo[failedKeys[0]].Id);
			}

			List<BlobInfo> deleted = blobInfos.Where(x => !failedIds.Contains(x.Id)).ToList();
			span.SetAttribute("Deleted", deleted.Count);
			long deletedCount = 0;
			if (deleted.Count > 0)
			{
				long metadataTimestamp = Stopwatch.GetTimestamp();
				DeleteResult result = await _blobCollection.DeleteManyAsync(GetBlobBatchFilter(namespaceInfo.Id, deleted.Select(x => x.Id)), cancellationToken);
				TimeSpan metadataTime = Stopwatch.GetElapsedTime(metadataTimestamp);
				span.SetAttribute("MetadataDeleteMs", metadataTime.TotalMilliseconds);
				_gcMetrics.RecordBatchPhase(namespaceInfo.Id, "metadata_delete", metadataTime);
				if (result.DeletedCount != deleted.Count)
				{
					_logger.LogWarning("Deleted {DeletedCount} blob documents in namespace {NamespaceId}, expected {ExpectedCount}", result.DeletedCount, namespaceInfo.Id, deleted.Count);
				}

				// Count only the documents this call removed; another consumer may have removed some of them concurrently. Which ones is
				// unknown, so the freed bytes are scaled to match.
				deletedCount = result.DeletedCount;
				long deletedBytes = deleted.Sum(x => Math.Max(0, x.Length));
				if (deletedCount != deleted.Count)
				{
					deletedBytes = deletedBytes * deletedCount / deleted.Count;
				}
				_gcMetrics.RecordDeleted(namespaceInfo.Id, deletedCount, deletedBytes);
				foreach (BlobInfo blobInfo in deleted)
				{
					state.OnRemovedItem(blobInfo.Length);
				}

				// Publish children only after the parent edges are gone. The imports of an unreferenced blob only change if a writer
				// reattaches it (the unfenced race described in TickGcForNamespaceAsync), so the documents read before the delete give
				// the same children. If another consumer removed one of them concurrently, its children are only checked twice.
				// Children still inside the grace period are left for ingestion. If this handoff fails, a scan reset is required.
				ObjectId[] imports = FilterGcEligible(deleted.SelectMany(x => x.Imports ?? []));
				await PublishGcCascadeChecksAsync(namespaceInfo.Id, imports, cancellationToken);
			}
			return (failedIds, deletedCount);
		}

		static FilterDefinition<BlobInfo> GetBlobBatchFilter(NamespaceId namespaceId, IEnumerable<ObjectId> blobInfoIds)
			=> Builders<BlobInfo>.Filter.In(x => x.Id, blobInfoIds) & Builders<BlobInfo>.Filter.Eq(x => x.NamespaceId, namespaceId);

		async Task PublishGcCascadeChecksAsync(NamespaceId namespaceId, ObjectId[] blobIds, CancellationToken cancellationToken)
		{
			try
			{
				await PublishGcChecksAsync(namespaceId, blobIds, GcQueueSource.Cascade, cancellationToken);
			}
			catch (Exception ex)
			{
				RecordGcEnqueueFailure(namespaceId, ex, "child cascade", blobIds.Length);
				throw;
			}
		}

		static void SyncNamespaceList(GcState state, List<NamespaceConfig> namespaces)
		{
			HashSet<NamespaceId> validNamespaceIds = new HashSet<NamespaceId>(namespaces.Select(x => x.Id));
			state.Namespaces.RemoveAll(x => !validNamespaceIds.Contains(x.Id));

			HashSet<NamespaceId> currentNamespaceIds = new HashSet<NamespaceId>(state.Namespaces.Select(x => x.Id));
			foreach (NamespaceConfig config in namespaces)
			{
				if (!currentNamespaceIds.Contains(config.Id))
				{
					state.Namespaces.Add(new GcNamespaceState { Id = config.Id });
				}
			}

			state.Namespaces.SortBy(x => x.Id.Text.Text);
		}

		/// <summary>
		/// Reads and resets accumulated GC counters for all namespaces
		/// </summary>
		public Dictionary<NamespaceId, (long BlobsDeleted, long BlobsChecked, long BytesFreed, double SweepDurationMs, long BlobsIngested, long EnqueueFailures, long RefsExpired)> ReadAndResetGcCounters()
		{
			Dictionary<NamespaceId, (long, long, long, double, long, long, long)> result = new();
			foreach ((NamespaceId ns, GcCounters counters) in _gcCounters)
			{
				(long BlobsDeleted, long BlobsChecked, long BytesFreed, double SweepDurationMs, long BlobsIngested, long EnqueueFailures, long RefsExpired) snapshot = counters.ReadAndReset();
				if (snapshot.BlobsDeleted > 0 || snapshot.BlobsChecked > 0 || snapshot.BlobsIngested > 0 || snapshot.EnqueueFailures > 0 || snapshot.RefsExpired > 0)
				{
					result[ns] = snapshot;
				}
			}
			return result;
		}

		/// <summary>
		/// Gets inexpensive per-namespace GC status for the dashboard
		/// </summary>
		public async Task<GcStatus> GetGcStatusAsync(CancellationToken cancellationToken)
		{
			GcState gcState = await _gcState.GetAsync(cancellationToken);
			StorageConfig storageConfig = _storageConfig.CurrentValue;

			Dictionary<NamespaceId, DateTime> lastGcTimes = gcState.Namespaces.ToDictionary(x => x.Id, x => x.LastTime);
			Dictionary<NamespaceId, long> queueDepths = new Dictionary<NamespaceId, long>();
			Dictionary<NamespaceId, long> deferredDepths = new Dictionary<NamespaceId, long>();
			foreach (NamespaceConfig nsConfig in storageConfig.Namespaces)
			{
				queueDepths[nsConfig.Id] = await _redisService.GetDatabase().SortedSetLengthAsync(GetGcCheckSet(nsConfig.Id)).WaitAsync(cancellationToken);
				deferredDepths[nsConfig.Id] = await _redisService.GetDatabase().SetLengthAsync(GetDeferredScanSet(nsConfig.Id)).WaitAsync(cancellationToken);
			}

			return new GcStatus(lastGcTimes, queueDepths, deferredDepths);
		}

		#endregion

		#region Length scan

		/// <summary>
		/// Scan new blobs for their sizes
		/// </summary>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <summary>
		/// Takes the snapshot of shared GC state reported by the gauges in <see cref="GcMetrics"/>. Runs on one instance at a time.
		/// </summary>
		internal async ValueTask TickGcMetricsAsync(CancellationToken cancellationToken)
		{
			using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeoutSource.CancelAfter(TimeSpan.FromSeconds(20.0));

			StorageConfig storageConfig = _storageConfig.CurrentValue;
			GcStatus status = await GetGcStatusAsync(timeoutSource.Token);
			GcState gcState = await _gcState.GetAsync(timeoutSource.Token);
			GcRepairRunDocument? run = await _gcRepairRuns.FindCurrentAsync(timeoutSource.Token);

			DateTime utcNow = _clock.UtcNow;
			double? ingestionLagSecs = (gcState.LastImportBlobInfoId == ObjectId.Empty) ? null : Math.Max(0.0, (utcNow - gcState.LastImportBlobInfoId.CreationTime).TotalSeconds);
			int? repairQueueCeiling = (run == null || GcRepairRunCollection.IsTerminal(run.Status)) ? null : GetGcRepairQueueCeiling(run.Tuning, storageConfig);
			double? repairProgress = (run == null) ? null : GetGcRepairProgress(run);
			_gcMetrics.SetSnapshot(new GcMetricsSnapshot(utcNow, status.QueueDepths, ingestionLagSecs, storageConfig.GcQueueLimit, run?.Status, repairQueueCeiling, repairProgress));
		}

		internal async ValueTask TickLengthsAsync(CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(StorageService)}.{nameof(TickLengthsAsync)}");

			State state = CreateState(_storageConfig.CurrentValue);

			Channel<BlobInfo> channel = Channel.CreateBounded<BlobInfo>(new BoundedChannelOptions(1000));

			await using AsyncPipeline pipeline = new AsyncPipeline(cancellationToken);
			_ = pipeline.AddTask(ctx => FindBlobsForLengthScanAsync(channel.Writer, ctx));
			pipeline.AddTasks(8, channel.Reader, (entry, ctx) => FindBlobLengthsAsync(entry, state, ctx));
			await pipeline.WaitForCompletionAsync();
		}

		async Task FindBlobsForLengthScanAsync(ChannelWriter<BlobInfo> writer, CancellationToken cancellationToken)
		{
			DateTime latestTimeUtc = _clock.UtcNow - TimeSpan.FromMinutes(30.0);
			ObjectId latestInfoId = ObjectId.GenerateNewId(latestTimeUtc);

			long scannedCount = 0;
			LengthScanState lengthScanState = await _lengthScanState.GetAsync(cancellationToken);

			for (; ; )
			{
				// Reset the state
				if (lengthScanState.Reset)
				{
					_logger.LogInformation("Resetting scan for blob lengths...");
					lengthScanState = await _lengthScanState.UpdateAsync(x => x.DoReset(), cancellationToken);
				}

				// Fetch the next batch of blobs
				List<BlobInfo> current = await _blobCollection.Find(x => x.Id > lengthScanState.LastImportBlobInfoId && x.Id < latestInfoId).SortBy(x => x.Id).Limit(2000).ToListAsync(cancellationToken);
				if (current.Count == 0)
				{
					break;
				}

				// Add a check record for each new blob
				_logger.LogDebug("Finding length for {NumBlobs} blobs ({FirstId} to {LastId})", current.Count, current[0].Id, current[^1].Id);
				foreach (BlobInfo blobInfo in current)
				{
					await writer.WriteAsync(blobInfo, cancellationToken);
				}

				// Update the last imported blob id
				lengthScanState.LastImportBlobInfoId = current[^1].Id;
				if (!await _lengthScanState.TryUpdateAsync(lengthScanState, cancellationToken))
				{
					lengthScanState = await _lengthScanState.GetAsync(cancellationToken);
				}
				scannedCount += current.Count;
			}

			_logger.LogInformation("Added lengths for {NumBlobs} blobs", scannedCount);
			writer.Complete();
		}

		async ValueTask FindBlobLengthsAsync(BlobInfo blobInfo, State state, CancellationToken cancellationToken)
		{
			NamespaceInfo? namespaceInfo;
			if (state.Namespaces.TryGetValue(blobInfo.NamespaceId, out namespaceInfo))
			{
				ObjectKey key = GetObjectKey(blobInfo.Locator);
				long length = await namespaceInfo.Store.GetSizeAsync(key, cancellationToken);
				_logger.LogDebug("Length of blob {BlobId} ({Key}): {Length}", blobInfo.Id, key, length);

				FilterDefinition<BlobInfo> filter = Builders<BlobInfo>.Filter.Eq(x => x.Id, blobInfo.Id);
				UpdateDefinition<BlobInfo> update = Builders<BlobInfo>.Update.Set(x => x.Length, length);
				await _blobCollection.UpdateOneAsync(filter, update, cancellationToken: cancellationToken);
			}
		}

		#endregion
	}
}
