// Copyright Epic Games, Inc. All Rights Reserved.

using System.Buffers.Binary;
using System.Diagnostics;
using System.Security.Claims;
using System.Text;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Acls;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Backends;
using EpicGames.Horde.Storage.Bundles;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Storage.ObjectStores;
using EpicGames.Horde.Tools;
using HordeServer.Server;
using HordeServer.Storage;
using HordeServer.Utilities;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;
using OpenTelemetry.Trace;

namespace HordeServer.Tools
{
	/// <summary>
	/// Collection of tool documents
	/// </summary>
	public class ToolCollection : IToolCollection
	{
		class ToolDocument
		{
			public ToolId Id { get; set; }

			[BsonElement("dep")]
			public List<ToolDeploymentDocument> Deployments { get; set; } = new List<ToolDeploymentDocument>();

			// Last time that the document was updated. This field is checked and updated as part of updates to ensure atomicity.
			[BsonElement("_u")]
			public DateTime LastUpdateTime { get; set; }

			[BsonConstructor]
			public ToolDocument(ToolId id)
			{
				Id = id;
			}
		}

		class ToolDeploymentDocument
		{
			public ToolDeploymentId Id { get; set; }

			[BsonElement("ver")]
			public string Version { get; set; }

			[BsonElement("bpr")]
			public double BaseProgress { get; set; }

			[BsonElement("stm")]
			public DateTime? StartedAt { get; set; }

			[BsonElement("dur")]
			public TimeSpan Duration { get; set; }

			[BsonElement("ns")]
			public NamespaceId NamespaceId { get; set; } = ToolConfig.DefaultNamespaceId;

			[BsonElement("ref")]
			public RefName RefName { get; set; }

			// Precomputed tar.zst archive for this deployment. Absent on deployments created before precomputed
			// archives were introduced, and on any deployment whose archive could not be created.
			[BsonElement("tzl")]
			public BlobLocator? ArchiveLocator { get; set; }

			[BsonElement("tzs")]
			public long? ArchiveLength { get; set; }

			[BsonElement("tzh")]
			public IoHash? ArchiveHash { get; set; }

			[BsonConstructor]
			public ToolDeploymentDocument(ToolDeploymentId id)
			{
				Id = id;
				Version = String.Empty;
			}

			public ToolDeploymentDocument(ToolDeploymentId id, ToolDeploymentConfig options, NamespaceId namespaceId, RefName refName)
			{
				Id = id;
				Version = options.Version;
				Duration = options.Duration;
				NamespaceId = namespaceId;
				RefName = refName;
			}
		}

		class Tool : ITool
		{
			readonly ToolCollection _collection;
			readonly ToolDocument _document;
			readonly ToolConfig _config;
			readonly List<ToolDeployment> _deployments;

			public ToolConfig Config => _config;
			public ToolDocument Document => _document;

			public ToolId Id => _config.Id;
			public string Name => _config.Name;
			public string Description => _config.Description;
			public string? Category => _config.Category;
			public string? Group => _config.Group;
			public IReadOnlyList<string>? Platforms => _config.Platforms;
			public bool Public => _config.Public;
			public bool Bundled => _config is BundledToolConfig;
			public bool ShowInUgs => _config.ShowInUgs;
			public bool ShowInDashboard => _config.ShowInDashboard;
			public bool ShowInToolbox => _config.ShowInToolbox;
			public IReadOnlyDictionary<string, string> Metadata => _config.Metadata;
			public IReadOnlyList<IToolDeployment> Deployments => _deployments;

			public Tool(ToolCollection collection, ToolDocument document, ToolConfig config, DateTime utcNow)
			{
				_collection = collection;
				_document = document;
				_config = config;
				_deployments = document.Deployments.ConvertAll(x => new ToolDeployment(this, _collection, x, utcNow));
			}

			public bool Authorize(AclAction action, ClaimsPrincipal principal)
				=> _config.Authorize(action, principal);

			public async Task<ITool?> CreateDeploymentAsync(ToolDeploymentConfig options, Stream stream, CancellationToken cancellationToken = default)
			{
				ToolDocument? document = await _collection.CreateDeploymentAsync(_document, _config, options, stream, cancellationToken);
				return _collection.CreateToolObject(document);
			}

			public async Task<ITool?> CreateDeploymentAsync(ToolDeploymentConfig options, HashedBlobRefValue target, CancellationToken cancellationToken = default)
			{
				ToolDocument? document = await _collection.CreateDeploymentAsync(_document, _config, options, target, cancellationToken);
				return _collection.CreateToolObject(document);
			}

			public IStorageBackend GetStorageBackend()
				=> _collection.CreateStorageBackend(_config);

			public IStorageNamespace GetStorageNamespace()
				=> _collection.GetStorageNamespace(_config);
		}

		class ToolDeployment : IToolDeploymentInternal
		{
			readonly Tool _tool;
			readonly ToolCollection _collection;
			readonly ToolDeploymentDocument _document;

			public ToolDeploymentId Id => _document.Id;
			public string Version => _document.Version;
			public ToolDeploymentState State { get; }
			public double Progress { get; }
			public DateTime? StartedAt => _document.StartedAt;
			public TimeSpan Duration => _document.Duration;
			public NamespaceId NamespaceId => _document.NamespaceId;
			public RefName RefName => _document.RefName;

			public IBlobRef<DirectoryNode> Content
				=> _collection.Open(_tool.Config, _document);

			public PrecomputedToolBlob? PrecomputedBlob
				=> (_document.ArchiveLocator != null && _document.ArchiveLength != null && _document.ArchiveHash != null)
					? new PrecomputedToolBlob(_document.ArchiveLocator.Value, _document.ArchiveLength.Value, _document.ArchiveHash.Value)
					: null;

			public ToolDeployment(Tool tool, ToolCollection collection, ToolDeploymentDocument document, DateTime utcNow)
			{
				_tool = tool;
				_collection = collection;
				_document = document;

				if (document.BaseProgress >= 1.0)
				{
					State = ToolDeploymentState.Complete;
					Progress = 1.0;
				}
				else if (StartedAt == null)
				{
					State = ToolDeploymentState.Paused;
					Progress = document.BaseProgress;
				}
				else if (Duration > TimeSpan.Zero)
				{
					State = ToolDeploymentState.Active;
					Progress = Math.Clamp((utcNow - StartedAt.Value) / Duration, 0.0, 1.0);
				}
				else
				{
					State = ToolDeploymentState.Complete;
					Progress = 1.0;
				}
			}

			public Task<Stream> OpenZipStreamAsync(CancellationToken cancellationToken = default)
				=> _collection.GetDeploymentZipAsync(_tool.Config, _document, cancellationToken);

			public async Task<IToolDeployment?> UpdateAsync(ToolDeploymentState action, CancellationToken cancellationToken = default)
			{
				ToolDocument? newDocument = await _collection.UpdateDeploymentAsync(_tool.Document, Id, action, Progress, cancellationToken);
				Tool? newTool = _collection.CreateToolObject(newDocument);
				return newTool?.Deployments.FirstOrDefault(x => x.Id == Id);
			}
		}

		// Number of times to re-read the tool document and retry when committing an archive loses the optimistic
		// concurrency check. Contention on a single tool document is rare, so exhausting this means something is
		// hammering the document; the background service will try again on a later pass.
		const int MaxCommitAttempts = 5;

		private readonly IServerInfo _serverInfo;
		private readonly IMongoCollection<ToolDocument> _tools;
		private readonly StorageService _storageService;
		private readonly FileObjectStoreFactory _fileObjectStoreFactory;
		private readonly IClock _clock;
		private readonly BundleCache _bundleCache;
		private readonly MemoryMappedFileCache _memoryMappedFileCache;
		private readonly IOptionsMonitor<ToolsConfig> _toolsConfig;
		private readonly IOptions<ToolsServerConfig> _toolsServerConfig;
		private readonly Tracer _tracer;
		private readonly ILogger _logger;

		/// <summary>
		/// Constructor
		/// </summary>
		public ToolCollection(IMongoService mongoService, IServerInfo serverInfo, StorageService storageService, BundleCache bundleCache, MemoryMappedFileCache memoryMappedFileCache, FileObjectStoreFactory fileObjectStoreFactory, IClock clock, IOptionsMonitor<ToolsConfig> toolsConfig, IOptions<ToolsServerConfig> toolsServerConfig, Tracer tracer, ILogger<ToolCollection> logger)
		{
			_serverInfo = serverInfo;
			_tools = mongoService.GetCollection<ToolDocument>("Tools");
			_storageService = storageService;
			_fileObjectStoreFactory = fileObjectStoreFactory;
			_clock = clock;
			_toolsConfig = toolsConfig;
			_toolsServerConfig = toolsServerConfig;
			_bundleCache = bundleCache;
			_memoryMappedFileCache = memoryMappedFileCache;
			_tracer = tracer;
			_logger = logger;
		}

		Tool? CreateToolObject(ToolDocument? document)
		{
			if (document == null)
			{
				return null;
			}

			ToolConfig? toolConfig;
			if (!_toolsConfig.CurrentValue.TryGetTool(document.Id, out toolConfig))
			{
				return null;
			}

			return new Tool(this, document, toolConfig, _clock.UtcNow);
		}

		/// <inheritdoc/>
		public async Task<ITool?> GetAsync(ToolId id, CancellationToken cancellationToken)
		{
			ToolsConfig toolsConfig = _toolsConfig.CurrentValue;

			ToolConfig? toolConfig;
			if (toolsConfig.TryGetTool(id, out toolConfig))
			{
				ToolDocument document = await FindOrAddDocumentAsync(toolConfig, cancellationToken);
				return new Tool(this, document, toolConfig, _clock.UtcNow);
			}

			BundledToolConfig? bundledToolConfig;
			if (_toolsServerConfig.Value.TryGetBundledTool(id, out bundledToolConfig))
			{
				ToolDocument document = CreateBundledToolDocument(bundledToolConfig);
				return new Tool(this, document, bundledToolConfig, _clock.UtcNow);
			}

			return null;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITool>> GetAllAsync(CancellationToken cancellationToken)
		{
			DateTime utcNow = _clock.UtcNow;
			ToolsConfig toolsConfig = _toolsConfig.CurrentValue;

			List<Tool> tools = new List<Tool>();
			foreach (ToolConfig toolConfig in toolsConfig.Tools)
			{
				ToolDocument document = await FindOrAddDocumentAsync(toolConfig, cancellationToken);
				tools.Add(new Tool(this, document, toolConfig, utcNow));
			}
			foreach (BundledToolConfig bundledToolConfig in _toolsServerConfig.Value.BundledTools)
			{
				ToolDocument document = CreateBundledToolDocument(bundledToolConfig);
				tools.Add(new Tool(this, document, bundledToolConfig, utcNow));
			}

			return tools;
		}

		async Task<ToolDocument> FindOrAddDocumentAsync(ToolConfig toolConfig, CancellationToken cancellationToken)
		{
			ToolDocument? tool;
			for (; ; )
			{
				tool = await _tools.Find(x => x.Id == toolConfig.Id).FirstOrDefaultAsync(cancellationToken);
				if (tool != null)
				{
					break;
				}

				tool = new ToolDocument(toolConfig.Id);
				if (await _tools.InsertOneIgnoreDuplicatesAsync(tool, cancellationToken))
				{
					break;
				}
			}
			return tool;
		}

		static ToolDocument CreateBundledToolDocument(BundledToolConfig bundledToolConfig)
		{
			ToolDocument tool = new ToolDocument(bundledToolConfig.Id);

			ToolDeploymentId deploymentId = GetDeploymentId(bundledToolConfig);

			ToolDeploymentDocument deployment = new ToolDeploymentDocument(deploymentId);
			deployment.StartedAt = DateTime.MinValue;
			deployment.Version = bundledToolConfig.Version;
			deployment.RefName = bundledToolConfig.RefName;
			tool.Deployments.Add(deployment);

			return tool;
		}

		static ToolDeploymentId GetDeploymentId(BundledToolConfig bundledToolConfig)
		{
			// Create a pseudo-random deployment id from the tool id and version
			IoHash hash = IoHash.Compute(Encoding.UTF8.GetBytes($"{bundledToolConfig.Id}/{bundledToolConfig.Version}"));

			Span<byte> bytes = stackalloc byte[IoHash.NumBytes];
			hash.CopyTo(bytes);

			// Set a valid timestamp to allow it to appear as an ObjectId
			BinaryPrimitives.WriteInt32BigEndian(bytes, 1446492960);
			return new ToolDeploymentId(new BinaryId(bytes));
		}

		async Task<ToolDocument?> CreateDeploymentAsync(ToolDocument tool, ToolConfig toolConfig, ToolDeploymentConfig options, Stream stream, CancellationToken cancellationToken)
		{
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryIdUtils.CreateNew());

			IStorageNamespace client = _storageService.GetNamespace(toolConfig.NamespaceId);

			IHashedBlobRef<DirectoryNode> nodeRef;
			await using (IBlobWriter writer = client.CreateBlobWriter($"{tool.Id}/{deploymentId}", cancellationToken: cancellationToken))
			{
				using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.CopyFromZipStream");
				span.SetAttribute("horde.tool.id", tool.Id.ToString());
				span.SetAttribute("horde.tool.deployment_id", deploymentId.ToString());

				DirectoryNode directoryNode = new DirectoryNode();
				await directoryNode.CopyFromZipStreamAsync(stream, writer, new ChunkingOptions(), cancellationToken: cancellationToken);
				nodeRef = await writer.WriteBlobAsync(directoryNode, cancellationToken: cancellationToken);
			}

			return await CreateDeploymentInternalAsync(tool, toolConfig, deploymentId, options, client, nodeRef, cancellationToken);
		}

		async Task<ToolDocument?> CreateDeploymentAsync(ToolDocument tool, ToolConfig toolConfig, ToolDeploymentConfig options, HashedBlobRefValue target, CancellationToken cancellationToken)
		{
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryIdUtils.CreateNew());

			IStorageNamespace client = _storageService.GetNamespace(toolConfig.NamespaceId);
			return await CreateDeploymentInternalAsync(tool, toolConfig, deploymentId, options, client, client.CreateBlobRef(target), cancellationToken);
		}

		async Task<ToolDocument?> CreateDeploymentInternalAsync(ToolDocument tool, ToolConfig toolConfig, ToolDeploymentId deploymentId, ToolDeploymentConfig options, IStorageNamespace storageNamespace, IHashedBlobRef content, CancellationToken cancellationToken)
		{
			if (toolConfig is BundledToolConfig)
			{
				throw new InvalidOperationException("Cannot update the state of bundled tools.");
			}

			// Write a ref for the deployment content so its blobs aren't GC'd.
			RefName refName = new RefName($"{tool.Id}/{deploymentId}");
			await storageNamespace.AddRefAsync(refName, content, cancellationToken: cancellationToken);

			// Create the new deployment object. The precomputed archive is deliberately not built here: it is by
			// far the slowest part of publishing a deployment - minutes for a large tool - and doing it inline
			// pushed this request past the client's timeout, which cancelled the request and left no deployment
			// at all. ToolService picks the deployment up and fills in the archive fields afterwards; until then
			// downloads assemble the archive on demand, exactly as they do for deployments which never get one.
			ToolDeploymentDocument deployment = new ToolDeploymentDocument(deploymentId, options, toolConfig.NamespaceId, refName);

			// Start the deployment
			DateTime utcNow = _clock.UtcNow;
			if (!options.CreatePaused)
			{
				deployment.StartedAt = utcNow;
			}

			// Create the deployment
			ToolDocument? newTool = (ToolDocument)tool;
			for (; ; )
			{
				newTool = await TryAddDeploymentAsync(newTool, deployment, toolConfig.MaxDeployments, cancellationToken);
				if (newTool != null)
				{
					return newTool;
				}

				newTool = await FindOrAddDocumentAsync(toolConfig, cancellationToken);
				if (newTool == null)
				{
					return null;
				}
			}
		}

		/// <summary>
		/// Finds every deployment which does not yet have a precomputed archive.
		/// </summary>
		/// <remarks>
		/// This covers deployments which were only just created, deployments whose archive could not be built
		/// last time around, and deployments which predate precomputed archives entirely - all of them are simply
		/// deployments with no archive recorded, so no extra bookkeeping is needed to tell them apart.
		/// </remarks>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>References to the deployments needing an archive, most valuable first</returns>
		internal async Task<IReadOnlyList<ToolDeploymentRef>> FindDeploymentsWithoutArchivesAsync(CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(FindDeploymentsWithoutArchivesAsync)}");

			ToolsConfig toolsConfig = _toolsConfig.CurrentValue;

			// The tools collection holds one small document per tool, so reading all of them is cheaper than
			// querying for each configured tool in turn.
			List<ToolDocument> documents = await _tools.Find(Builders<ToolDocument>.Filter.Empty).ToListAsync(cancellationToken);

			// Every tool's newest deployment comes ahead of every older one. Backfilling a tool with several
			// archive-less deployments must not delay the deployment clients are actually about to download,
			// which matters most the first time this runs against a server with a backlog of them.
			List<ToolDeploymentRef> newestDeployments = new List<ToolDeploymentRef>();
			List<ToolDeploymentRef> olderDeployments = new List<ToolDeploymentRef>();

			foreach (ToolDocument document in documents)
			{
				if (!toolsConfig.TryGetTool(document.Id, out ToolConfig? toolConfig) || toolConfig is BundledToolConfig)
				{
					continue;
				}

				for (int idx = document.Deployments.Count - 1; idx >= 0; idx--)
				{
					ToolDeploymentDocument deployment = document.Deployments[idx];
					if (deployment.ArchiveLocator == null)
					{
						List<ToolDeploymentRef> target = (idx == document.Deployments.Count - 1) ? newestDeployments : olderDeployments;
						target.Add(new ToolDeploymentRef(document.Id, deployment.Id));
					}
				}
			}

			newestDeployments.AddRange(olderDeployments);
			span.SetAttribute("horde.tool.archive.num_pending", newestDeployments.Count);
			return newestDeployments;
		}

		/// <summary>
		/// Builds the precomputed archive for a single deployment and records it on the deployment document.
		/// </summary>
		/// <remarks>
		/// Everything is re-resolved from the deployment id rather than passed in, because this may run long
		/// after the deployment was created: the tool may have been reconfigured, and the deployment may have
		/// been cancelled or pruned in the meantime.
		/// </remarks>
		/// <param name="deploymentRef">Deployment to build an archive for</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		internal async Task<ToolArchiveOutcome> TryCreateDeploymentArchiveAsync(ToolDeploymentRef deploymentRef, CancellationToken cancellationToken)
		{
			// Wraps the whole job so the compress, upload, anchor and commit spans below hang off one span per
			// deployment, and so the outcome is recorded in a single place rather than at every early return
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(TryCreateDeploymentArchiveAsync)}");
			span.SetAttribute("horde.tool.id", deploymentRef.ToolId.ToString());
			span.SetAttribute("horde.tool.deployment_id", deploymentRef.DeploymentId.ToString());

			ToolArchiveOutcome outcome = await CreateDeploymentArchiveAsync(deploymentRef, cancellationToken);
			span.SetAttribute("horde.tool.archive.outcome", outcome.ToString());
			return outcome;
		}

		async Task<ToolArchiveOutcome> CreateDeploymentArchiveAsync(ToolDeploymentRef deploymentRef, CancellationToken cancellationToken)
		{
			(ToolId toolId, ToolDeploymentId deploymentId) = deploymentRef;

			if (!_toolsServerConfig.Value.EnablePrecomputedToolBlobs)
			{
				return ToolArchiveOutcome.Skipped;
			}
			if (!_toolsConfig.CurrentValue.TryGetTool(toolId, out ToolConfig? toolConfig) || toolConfig is BundledToolConfig)
			{
				return ToolArchiveOutcome.Skipped;
			}

			ToolDocument? document = await _tools.Find(x => x.Id == toolId).FirstOrDefaultAsync(cancellationToken);
			if (document == null)
			{
				return ToolArchiveOutcome.Skipped;
			}

			ToolDeploymentDocument? deployment = document.Deployments.FirstOrDefault(x => x.Id == deploymentId);
			if (deployment == null || deployment.ArchiveLocator != null)
			{
				return ToolArchiveOutcome.Skipped;
			}

			IStorageNamespace storageNamespace = _storageService.GetNamespace(deployment.NamespaceId);

			IHashedBlobRef<DirectoryNode>? content = await storageNamespace.TryReadRefAsync<DirectoryNode>(deployment.RefName, DateTime.UtcNow - TimeSpan.FromDays(2.0), cancellationToken: cancellationToken);
			if (content == null)
			{
				_logger.LogWarning("Missing content ref {RefName} for tool {ToolId} deployment {DeploymentId}; cannot create an archive", deployment.RefName, toolId, deploymentId);
				return ToolArchiveOutcome.Failed;
			}

			PrecomputedToolBlob? archive = await TryCreateArchiveAsync(toolId, toolConfig, deploymentId, content, cancellationToken);
			if (archive == null)
			{
				return ToolArchiveOutcome.Failed;
			}

			// Only advertise an archive after it has been anchored successfully, so that the deployment document
			// can never point at a blob which is eligible for garbage collection.
			if (!await TryAnchorArchiveAsync(toolConfig, toolId, deploymentId, archive.Value, cancellationToken))
			{
				return ToolArchiveOutcome.Failed;
			}

			return await TryCommitArchiveAsync(document, toolConfig, deploymentId, archive.Value, cancellationToken);
		}

		/// <summary>
		/// Records a newly anchored archive on its deployment.
		/// </summary>
		/// <remarks>
		/// This goes through the same optimistic concurrency check as every other update to the tool document.
		/// A blind positional update would race with cancellation and pruning, both of which rewrite the whole
		/// deployment array, and could leave an anchored archive ref behind for a deployment which no longer
		/// exists - which nothing would ever clean up. Committing atomically means either this update wins and
		/// any later removal sees the locator, or it loses and this method removes the ref itself.
		/// </remarks>
		async Task<ToolArchiveOutcome> TryCommitArchiveAsync(ToolDocument document, ToolConfig toolConfig, ToolDeploymentId deploymentId, PrecomputedToolBlob archive, CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(TryCommitArchiveAsync)}");

			ToolDocument? newDocument = document;
			for (int attempt = 1; ; attempt++)
			{
				span.SetAttribute("horde.tool.archive.num_attempts", attempt);

				int idx = newDocument?.Deployments.FindIndex(x => x.Id == deploymentId) ?? -1;
				if (newDocument == null || idx == -1)
				{
					// The deployment was cancelled or pruned while its archive was being built. It had no archive
					// recorded at that point, so the removal path did not know to remove the ref anchoring it.
					_logger.LogInformation("Tool {ToolId} deployment {DeploymentId} was removed before its archive was committed; discarding it", toolConfig.Id, deploymentId);
					await RemoveArchiveRefAsync(toolConfig, deploymentId, cancellationToken);
					return ToolArchiveOutcome.Abandoned;
				}
				if (newDocument.Deployments[idx].ArchiveLocator != null)
				{
					// Another server committed an archive first. Archives are deterministic and are written to a
					// locator derived from the deployment id, so the committed archive is this one; the ref which
					// anchors it must stay.
					return ToolArchiveOutcome.Skipped;
				}
				if (attempt > MaxCommitAttempts)
				{
					_logger.LogWarning("Unable to record archive for tool {ToolId} deployment {DeploymentId} after {NumAttempts} attempts; will retry later", toolConfig.Id, deploymentId, MaxCommitAttempts);
					return ToolArchiveOutcome.Failed;
				}

				UpdateDefinition<ToolDocument> update = Builders<ToolDocument>.Update
					.Set(x => x.Deployments[idx].ArchiveLocator, archive.Locator)
					.Set(x => x.Deployments[idx].ArchiveLength, archive.Length)
					.Set(x => x.Deployments[idx].ArchiveHash, archive.Hash);

				ToolDocument? updatedDocument = await UpdateAsync(newDocument, update, cancellationToken);
				if (updatedDocument != null)
				{
					return ToolArchiveOutcome.Created;
				}

				newDocument = await _tools.Find(x => x.Id == toolConfig.Id).FirstOrDefaultAsync(cancellationToken);
			}
		}

		/// <summary>
		/// Removes the ref anchoring a deployment's archive, allowing the blob to be garbage collected
		/// </summary>
		async Task RemoveArchiveRefAsync(ToolConfig toolConfig, ToolDeploymentId deploymentId, CancellationToken cancellationToken)
		{
			try
			{
				IStorageNamespace storageNamespace = GetStorageNamespace(toolConfig);
				await storageNamespace.RemoveRefAsync(GetArchiveRefName(toolConfig.Id, deploymentId), cancellationToken);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				_logger.LogWarning(ex, "Unable to remove archive ref for tool {ToolId} deployment {DeploymentId}", toolConfig.Id, deploymentId);
			}
		}

		/// <summary>
		/// Gets the locator for a deployment's precomputed archive
		/// </summary>
		static BlobLocator GetArchiveLocator(ToolId toolId, ToolDeploymentId deploymentId)
			=> new BlobLocator($"{toolId}/{deploymentId}/tar.zst");

		/// <summary>
		/// Gets the name of the ref which keeps a deployment's precomputed archive alive
		/// </summary>
		static RefName GetArchiveRefName(ToolId toolId, ToolDeploymentId deploymentId)
			=> new RefName($"{toolId}/{deploymentId}/tar.zst");

		/// <summary>
		/// Precomputes a compressed tar archive for a deployment and writes it to storage as a flat blob, so that
		/// downloads can be served directly from the storage backend instead of being rebuilt for every request.
		/// </summary>
		/// <remarks>
		/// Failures here are deliberately not fatal, and return null. Downloads fall back to assembling the
		/// archive on demand, so a deployment with no archive is slower to serve but perfectly correct.
		/// </remarks>
		async Task<PrecomputedToolBlob?> TryCreateArchiveAsync(ToolId toolId, ToolConfig toolConfig, ToolDeploymentId deploymentId, IHashedBlobRef content, CancellationToken cancellationToken)
		{
			ToolsServerConfig serverConfig = _toolsServerConfig.Value;
			BlobLocator locator = GetArchiveLocator(toolId, deploymentId);

			try
			{
				using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(TryCreateArchiveAsync)}");
				span.SetAttribute("horde.tool.id", toolId.ToString());
				span.SetAttribute("horde.tool.deployment_id", deploymentId.ToString());

				Stopwatch timer = Stopwatch.StartNew();

				IoHash hash;
				long length;

				IStorageBackend storageBackend = CreateStorageBackend(toolConfig);

				// Spool the archive to a temporary file rather than piping it straight into the backend. Backends
				// are allowed to require the length of a blob up front - the S3 backend reads Stream.Length to
				// choose between a single put and a multi-part upload - and the compressed length is only known
				// once the whole archive has been produced.
				string tempFileName = Path.GetTempFileName();
				try
				{
					await using (FileStream tempStream = new FileStream(tempFileName, FileMode.Create, FileAccess.ReadWrite, FileShare.None, 64 * 1024, FileOptions.Asynchronous))
					{
						// Traced separately from the upload below, because they fail and stall for entirely
						// different reasons: this reads every content blob back and compresses it, so it is the
						// CPU-bound half and the one that scales with PrecomputedToolBlobWorkers.
						using (TelemetrySpan compressSpan = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.CompressArchive"))
						{
							compressSpan.SetAttribute("horde.tool.archive.workers", serverConfig.PrecomputedToolBlobWorkers);

							await using (Stream archiveStream = content.ForType<DirectoryNode>().AsTarZstdStream(workers: serverConfig.PrecomputedToolBlobWorkers, logger: _logger))
							{
								// Hash and measure the archive as it is written, rather than reading it back afterwards
								await using IoHashStream hashStream = new IoHashStream(archiveStream, leaveOpen: true);
								await hashStream.CopyToAsync(tempStream, cancellationToken);

								hash = hashStream.Hash;
								length = hashStream.BytesRead;
							}

							compressSpan.SetAttribute("horde.tool.archive_length", length);
						}

						// The other half: a single put or multi-part upload of the whole archive to the backend
						using (TelemetrySpan uploadSpan = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.WriteArchiveBlob"))
						{
							uploadSpan.SetAttribute("horde.tool.archive_length", length);

							tempStream.Seek(0, SeekOrigin.Begin);
							await storageBackend.WriteBlobAsync(locator, tempStream, Array.Empty<BlobLocator>(), cancellationToken);
						}
					}
				}
				finally
				{
					File.Delete(tempFileName);
				}

				span.SetAttribute("horde.tool.archive_length", length);

				_logger.LogInformation("Created archive for tool {ToolId} deployment {DeploymentId}: {Length} bytes in {ElapsedMs}ms", toolId, deploymentId, length, (long)timer.Elapsed.TotalMilliseconds);
				return new PrecomputedToolBlob(locator, length, hash);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				_logger.LogWarning(ex, "Unable to create archive for tool {ToolId} deployment {DeploymentId}; downloads will be assembled on demand", toolId, deploymentId);
				return null;
			}
		}

		/// <summary>
		/// Attempts to anchor a previously written archive blob with a ref, so that it is not garbage collected.
		/// </summary>
		/// <remarks>
		/// This goes through the storage backend rather than <see cref="IStorageNamespace"/>, because the latter
		/// only understands locators addressing an export inside a bundle, and the archive is deliberately stored
		/// as a flat blob so that it can be served to plain HTTP clients verbatim.
		/// </remarks>
		/// <returns>True if the ref was persisted successfully</returns>
		async Task<bool> TryAnchorArchiveAsync(ToolConfig toolConfig, ToolId toolId, ToolDeploymentId deploymentId, PrecomputedToolBlob archive, CancellationToken cancellationToken)
		{
			try
			{
				using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(TryAnchorArchiveAsync)}");
				span.SetAttribute("horde.tool.id", toolId.ToString());
				span.SetAttribute("horde.tool.deployment_id", deploymentId.ToString());

				RefName refName = GetArchiveRefName(toolId, deploymentId);
				AddRefRequest addRef = new AddRefRequest { RefName = refName, Hash = archive.Hash, Target = archive.Locator };
				IStorageBackend storageBackend = CreateStorageBackend(toolConfig);
				await storageBackend.UpdateMetadataAsync(new UpdateMetadataRequest { AddRefs = [addRef] }, cancellationToken);

				// Some storage backends log and suppress individual metadata-write failures. Read the ref back so that
				// the deployment document never advertises a blob which was not actually anchored.
				HashedBlobRefValue? target = await storageBackend.TryReadRefAsync(refName, cancellationToken: cancellationToken);
				if (target == null || target.Locator != archive.Locator || target.Hash != archive.Hash)
				{
					_logger.LogWarning("Storage backend did not persist archive ref for tool {ToolId} deployment {DeploymentId}; downloads will be assembled on demand", toolId, deploymentId);
					return false;
				}
				return true;
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				_logger.LogWarning(ex, "Unable to anchor archive for tool {ToolId} deployment {DeploymentId}; downloads will be assembled on demand", toolId, deploymentId);
				return false;
			}
		}

		async ValueTask<ToolDocument?> TryAddDeploymentAsync(ToolDocument tool, ToolDeploymentDocument deployment, int maxDeploymentCount, CancellationToken cancellationToken)
		{
			maxDeploymentCount = Math.Max(1, maxDeploymentCount);

			ToolDocument? newTool = tool;

			// If there are already a maximum number of deployments, remove the oldest one
			while (newTool.Deployments.Count >= maxDeploymentCount)
			{
				ToolDeploymentDocument removeDeployment = newTool.Deployments[0];
				newTool = await UpdateAsync(newTool, Builders<ToolDocument>.Update.PopFirst(x => x.Deployments), cancellationToken);
				if (newTool == null)
				{
					return null;
				}

				await RemoveDeploymentRefsAsync(tool.Id, removeDeployment, cancellationToken);
			}

			// Add the new deployment
			return await UpdateAsync(newTool, Builders<ToolDocument>.Update.Push(x => x.Deployments, deployment), cancellationToken);
		}

		async Task<ToolDocument?> UpdateDeploymentAsync(ToolDocument tool, ToolDeploymentId deploymentId, ToolDeploymentState action, double currentProgress, CancellationToken cancellationToken)
		{
			int idx = tool.Deployments.FindIndex(x => x.Id == deploymentId);
			if (idx == -1)
			{
				return null;
			}

			ToolDeploymentDocument deployment = tool.Deployments[idx];
			switch (action)
			{
				case ToolDeploymentState.Complete:
					return await UpdateAsync(tool, Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].BaseProgress, 1.0).Unset(x => x.Deployments[idx].StartedAt), cancellationToken);

				case ToolDeploymentState.Cancelled:
					List<ToolDeploymentDocument> newDeployments = tool.Deployments.Where(x => x != deployment).ToList();
					ToolDocument? newTool = await UpdateAsync(tool, Builders<ToolDocument>.Update.Set(x => x.Deployments, newDeployments), cancellationToken);
					if (newTool != null)
					{
						await RemoveDeploymentRefsAsync(tool.Id, deployment, cancellationToken);
					}
					return newTool;

				case ToolDeploymentState.Paused:
					if (deployment.StartedAt == null)
					{
						return tool;
					}
					else
					{
						return await UpdateAsync(tool, Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].BaseProgress, currentProgress).Set(x => x.Deployments[idx].StartedAt, null), cancellationToken);
					}

				case ToolDeploymentState.Active:
					if (deployment.StartedAt != null)
					{
						return tool;
					}
					else
					{
						return await UpdateAsync(tool, Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].StartedAt, _clock.UtcNow), cancellationToken);
					}

				default:
					throw new ArgumentException("Invalid action for deployment", nameof(action));
			}
		}

		async Task RemoveDeploymentRefsAsync(ToolId toolId, ToolDeploymentDocument deployment, CancellationToken cancellationToken)
		{
			IStorageNamespace storageNamespace = _storageService.GetNamespace(deployment.NamespaceId);
			await storageNamespace.RemoveRefAsync(deployment.RefName, cancellationToken);

			if (deployment.ArchiveLocator != null)
			{
				await storageNamespace.RemoveRefAsync(GetArchiveRefName(toolId, deployment.Id), cancellationToken);
			}
		}

		/// <summary>
		/// Gets the storage namespace containing data for a particular tool
		/// </summary>
		/// <param name="toolConfig">Identifier for the tool</param>
		/// <returns>Storage namespace for the data</returns>
		IStorageNamespace GetStorageNamespace(ToolConfig toolConfig)
		{
			if (toolConfig is BundledToolConfig bundledConfig)
			{
				return BundleStorageNamespace.CreateFromDirectory(DirectoryReference.Combine(_serverInfo.AppDir, bundledConfig.DataDir ?? "Tools"), _bundleCache, _memoryMappedFileCache, _logger);
			}
			else
			{
				return _storageService.GetNamespace(toolConfig.NamespaceId);
			}
		}

		/// <summary>
		/// Gets the storage backend containing data for a particular tool
		/// </summary>
		/// <param name="toolConfig">Identifier for the tool</param>
		/// <returns>Storage client for the data</returns>
		IStorageBackend CreateStorageBackend(ToolConfig toolConfig)
		{
			if (toolConfig is BundledToolConfig bundledConfig)
			{
				return new FileStorageBackend(_fileObjectStoreFactory.CreateStore(DirectoryReference.Combine(_serverInfo.AppDir, bundledConfig.DataDir ?? "Tools")), _logger);
			}
			else
			{
				return _storageService.CreateBackend(toolConfig.NamespaceId);
			}
		}

		IBlobRef<DirectoryNode> Open(ToolConfig tool, ToolDeploymentDocument deployment)
		{
			IStorageNamespace client = GetStorageNamespace(tool);
			return client.CreateBlobRef<DirectoryNode>(deployment.RefName, DateTime.UtcNow - TimeSpan.FromDays(2.0));
		}

		/// <summary>
		/// Opens a stream to the data for a particular deployment
		/// </summary>
		/// <param name="tool">Identifier for the tool</param>
		/// <param name="deployment">The deployment</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Stream for the data</returns>
		async Task<Stream> GetDeploymentZipAsync(ToolConfig tool, ToolDeploymentDocument deployment, CancellationToken cancellationToken)
		{
#pragma warning disable CA2000
			IStorageNamespace client = GetStorageNamespace(tool);

			IHashedBlobRef<DirectoryNode> nodeRef = await client.ReadRefAsync<DirectoryNode>(deployment.RefName, DateTime.UtcNow - TimeSpan.FromDays(2.0), cancellationToken: cancellationToken);
			return nodeRef.AsZipStream();
#pragma warning restore CA2000
		}

		async Task<ToolDocument> UpdateAsync(ToolDocument tool, UpdateDefinition<ToolDocument> update, CancellationToken cancellationToken)
		{
			update = update.Set(x => x.LastUpdateTime, new DateTime(Math.Max(tool.LastUpdateTime.Ticks + 1, DateTime.UtcNow.Ticks)));

			FilterDefinition<ToolDocument> filter = Builders<ToolDocument>.Filter.Eq(x => x.Id, tool.Id) & Builders<ToolDocument>.Filter.Eq(x => x.LastUpdateTime, tool.LastUpdateTime);
			return await _tools.FindOneAndUpdateAsync(filter, update, new FindOneAndUpdateOptions<ToolDocument> { ReturnDocument = ReturnDocument.After }, cancellationToken);
		}
	}
}
