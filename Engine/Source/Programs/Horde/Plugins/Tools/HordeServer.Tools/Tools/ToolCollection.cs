// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Buffers.Binary;
using System.Diagnostics;
using System.IO.Compression;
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
	/// Thrown when a change to a tool deployment conflicts with its current state; for example, when starting the
	/// rollout of a deployment which is still being prepared, or uploading a deployment while too many others are.
	/// </summary>
	public sealed class ToolDeploymentConflictException(string message) : Exception(message);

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

			// Precomputed zip archive for this deployment, served for zip downloads and agent upgrades. Absent on
			// deployments created before precomputed zips were introduced, until one has been backfilled.
			[BsonElement("zpl"), BsonIgnoreIfNull]
			public BlobLocator? ZipLocator { get; set; }

			[BsonElement("zps"), BsonIgnoreIfNull]
			public long? ZipLength { get; set; }

			[BsonElement("zph"), BsonIgnoreIfNull]
			public IoHash? ZipHash { get; set; }

			// Whether the deployment has been prepared for publication. Absent on deployments created before
			// preparation was introduced, which were published as soon as they were created and are treated as
			// ready; only their precomputed archive may still be missing.
			[BsonElement("prep"), BsonIgnoreIfNull]
			public ToolDeploymentPreparation? Preparation { get; set; }

			// Whether to start the rollout as soon as preparation completes, rather than leaving the deployment
			// paused. Captures the intent of the upload, and of any pause requested while it was being prepared.
			[BsonElement("sor"), BsonIgnoreIfDefault]
			public bool StartOnReady { get; set; }

			[BsonIgnore]
			public bool IsReady => Preparation == null || Preparation == ToolDeploymentPreparation.Ready;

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
			public ToolDeploymentPreparation Preparation => _document.Preparation ?? ToolDeploymentPreparation.Ready;
			public NamespaceId NamespaceId => _document.NamespaceId;
			public RefName RefName => _document.RefName;

			public IBlobRef<DirectoryNode> Content
				=> _collection.Open(_tool.Config, _document);

			public PrecomputedToolBlob? PrecomputedBlob
				=> GetArchive(_document, ToolArchiveFormat.TarZstd);

			public PrecomputedToolBlob? PrecomputedZip
				=> GetArchive(_document, ToolArchiveFormat.Zip);

			public ToolDeployment(Tool tool, ToolCollection collection, ToolDeploymentDocument document, DateTime utcNow)
			{
				_tool = tool;
				_collection = collection;
				_document = document;

				(State, Progress) = GetRolloutState(document, utcNow);
			}

			public Task<Stream> OpenZipStreamAsync(CancellationToken cancellationToken = default)
				=> _collection.GetDeploymentZipAsync(_tool.Config, _document, cancellationToken);

			public async Task<IToolDeployment?> UpdateAsync(ToolDeploymentState action, CancellationToken cancellationToken = default)
			{
				ToolDocument? newDocument = await _collection.UpdateDeploymentAsync(_tool.Document, Id, action, cancellationToken);
				Tool? newTool = _collection.CreateToolObject(newDocument);
				return newTool?.Deployments.FirstOrDefault(x => x.Id == Id);
			}
		}

		// Number of times to re-read the tool document and retry when committing an archive loses the optimistic
		// concurrency check. Contention on a single tool document is rare, so exhausting this means something is
		// hammering the document; the background service will try again on a later pass.
		const int MaxCommitAttempts = 5;

		static readonly FilterDefinitionBuilder<ToolDocument> s_filter = Builders<ToolDocument>.Filter;

		private readonly IServerInfo _serverInfo;
		private readonly IMongoCollection<ToolDocument> _tools;
		private readonly StorageService _storageService;
		private readonly FileObjectStoreFactory _fileObjectStoreFactory;
		private readonly IClock _clock;
		private readonly BundleCache _bundleCache;
		private readonly MemoryMappedFileCache _memoryMappedFileCache;
		private readonly IOptionsMonitor<ToolsConfig> _toolsConfig;
		private readonly IOptions<ToolsServerConfig> _toolsServerConfig;
		private readonly ToolMetrics _metrics;
		private readonly Tracer _tracer;
		private readonly ILogger _logger;

		/// <summary>
		/// Constructor
		/// </summary>
		public ToolCollection(IMongoService mongoService, IServerInfo serverInfo, StorageService storageService, BundleCache bundleCache, MemoryMappedFileCache memoryMappedFileCache, FileObjectStoreFactory fileObjectStoreFactory, IClock clock, IOptionsMonitor<ToolsConfig> toolsConfig, IOptions<ToolsServerConfig> toolsServerConfig, ToolMetrics metrics, Tracer tracer, ILogger<ToolCollection> logger)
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
			_metrics = metrics;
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
				tool = await _tools.Find(s_filter.Eq(x => x.Id, toolConfig.Id)).FirstOrDefaultAsync(cancellationToken);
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
			// Fail before spending time copying the content if the deployment is going to be rejected anyway
			CheckCanAddDeployment(tool, toolConfig);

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
			CheckCanAddDeployment(tool, toolConfig);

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
			// at all. Instead the deployment is recorded as pending, and is invisible to clients selecting a
			// deployment to download until ToolService has built and committed its archive. The rollout, if one
			// was requested, starts at that point rather than now.
			ToolDeploymentDocument deployment = new ToolDeploymentDocument(deploymentId, options, toolConfig.NamespaceId, refName);
			deployment.Preparation = ToolDeploymentPreparation.Pending;
			deployment.StartOnReady = !options.CreatePaused;

			// Create the deployment
			try
			{
				ToolDocument? newTool = tool;
				for (; ; )
				{
					newTool = await TryAddDeploymentAsync(newTool, toolConfig, deployment, cancellationToken);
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
			catch (ToolDeploymentConflictException)
			{
				// Nothing will ever reference the content, so let it be garbage collected
				await storageNamespace.RemoveRefAsync(refName, cancellationToken);
				throw;
			}
		}

		/// <summary>
		/// Checks whether a new deployment may be added to a tool, throwing if it may not
		/// </summary>
		void CheckCanAddDeployment(ToolDocument tool, ToolConfig toolConfig)
		{
			// Deployments only become ready once their archive has been built, so accepting one which will never
			// get an archive would leave it pending forever. Refuse it outright instead.
			if (!_toolsServerConfig.Value.EnablePrecomputedToolBlobs)
			{
				throw new ToolDeploymentConflictException($"Cannot create a deployment of tool {toolConfig.Id} while precomputed tool archives are disabled on the server.");
			}

			int maxStagedDeployments = Math.Max(1, toolConfig.MaxStagedDeployments);
			if (tool.Deployments.Count(x => !x.IsReady) >= maxStagedDeployments)
			{
				throw new ToolDeploymentConflictException($"Tool {toolConfig.Id} already has {maxStagedDeployments} deployment(s) waiting to be prepared. Wait for them to become ready, or cancel them, before uploading another.");
			}
		}

		/// <summary>
		/// Finds every deployment which is missing one of its precomputed archives or is waiting to be published.
		/// </summary>
		/// <remarks>
		/// This covers deployments which were only just created, deployments whose archive could not be built
		/// last time around, and deployments which predate precomputed archives (or precomputed zips) entirely -
		/// all of them are simply deployments with an archive missing. Pending deployments are always included, as
		/// one can have every archive it needs once precomputed zips are disabled, and still has to be published.
		/// Deployments whose last attempt failed are left out until their persisted retry time has passed.
		/// </remarks>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>References to the deployments needing an archive, most valuable first</returns>
		internal async Task<IReadOnlyList<ToolDeploymentRef>> FindDeploymentsWithoutArchivesAsync(CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(FindDeploymentsWithoutArchivesAsync)}");

			ToolsConfig toolsConfig = _toolsConfig.CurrentValue;
			bool buildZips = _toolsServerConfig.Value.EnablePrecomputedToolZips;

			// The tools collection holds one small document per tool, so reading all of them is cheaper than
			// querying for each configured tool in turn.
			List<ToolDocument> documents = await _tools.Find(Builders<ToolDocument>.Filter.Empty).ToListAsync(cancellationToken);

			// Deployments waiting to be published come first, since nothing can use them until they have an
			// archive. After that, every tool's newest deployment comes ahead of every older one: backfilling a
			// tool with several archive-less deployments must not delay the deployment clients are actually
			// downloading, which matters most the first time this runs against a server with a backlog of them.
			List<ToolDeploymentRef> stagedDeployments = new List<ToolDeploymentRef>();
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
					if (!deployment.IsReady || GetMissingArchives(deployment, buildZips).Count > 0)
					{
						List<ToolDeploymentRef> target = !deployment.IsReady ? stagedDeployments : (idx == document.Deployments.Count - 1) ? newestDeployments : olderDeployments;
						target.Add(new ToolDeploymentRef(document.Id, deployment.Id));
					}
				}
			}

			stagedDeployments.AddRange(newestDeployments);
			stagedDeployments.AddRange(olderDeployments);
			span.SetAttribute("horde.tool.archive.num_pending", stagedDeployments.Count);
			return stagedDeployments;
		}

		/// <summary>
		/// Builds the precomputed archives missing from a single deployment and records them on the deployment
		/// document. For a deployment which is waiting to be published, this also marks it as ready and starts its
		/// rollout once it has all of them.
		/// </summary>
		/// <remarks>
		/// Everything is re-resolved from the deployment id rather than passed in, because this may run long
		/// after the deployment was created: the tool may have been reconfigured, and the deployment may have
		/// been cancelled or pruned in the meantime. A deployment whose archive cannot be built stays unpublished.
		/// </remarks>
		/// <param name="deploymentRef">Deployment to build an archive for</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Outcome of the attempt</returns>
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

			ToolsServerConfig serverConfig = _toolsServerConfig.Value;
			if (!serverConfig.EnablePrecomputedToolBlobs)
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
			if (deployment == null)
			{
				return ToolArchiveOutcome.Skipped;
			}

			bool requireZip = serverConfig.EnablePrecomputedToolZips;
			List<ToolArchiveFormat> formats = GetMissingArchives(deployment, requireZip);
			if (formats.Count == 0)
			{
				// A pending deployment may already have every archive it needs, if precomputed zips were disabled
				// while its zip could not be built. It only has to be published.
				return deployment.IsReady ? ToolArchiveOutcome.Skipped : await TryCommitArchivesAsync(document, toolConfig, deploymentId, [], requireZip, cancellationToken);
			}

			IStorageNamespace storageNamespace = _storageService.GetNamespace(deployment.NamespaceId);

			IHashedBlobRef<DirectoryNode>? content = await storageNamespace.TryReadRefAsync<DirectoryNode>(deployment.RefName, DateTime.UtcNow - TimeSpan.FromDays(2.0), cancellationToken: cancellationToken);
			if (content == null)
			{
				_logger.LogWarning("Missing content ref {RefName} for tool {ToolId} deployment {DeploymentId}; cannot create an archive", deployment.RefName, toolId, deploymentId);
				return ToolArchiveOutcome.Failed;
			}

			// Archives are built one at a time, and each one which succeeds is recorded even if a later one fails,
			// so that a retry only has to build what is still missing. The deployment is not published until it
			// has all of them.
			List<(ToolArchiveFormat, PrecomputedToolBlob)> archives = new List<(ToolArchiveFormat, PrecomputedToolBlob)>();
			bool failed = false;
			foreach (ToolArchiveFormat format in formats)
			{
				PrecomputedToolBlob? archive = await TryCreateArchiveAsync(toolId, toolConfig, deploymentId, format, content, cancellationToken);

				// Only advertise an archive after it has been anchored successfully, so that the deployment document
				// can never point at a blob which is eligible for garbage collection.
				if (archive == null || !await TryAnchorArchiveAsync(toolConfig, toolId, deploymentId, format, archive.Value, cancellationToken))
				{
					failed = true;
					break;
				}
				archives.Add((format, archive.Value));
			}

			if (archives.Count == 0)
			{
				return ToolArchiveOutcome.Failed;
			}

			ToolArchiveOutcome outcome = await TryCommitArchivesAsync(document, toolConfig, deploymentId, archives, requireZip, cancellationToken);
			return (failed && outcome != ToolArchiveOutcome.Abandoned) ? ToolArchiveOutcome.Failed : outcome;
		}

		/// <summary>
		/// Gets the archives which still have to be built for a deployment
		/// </summary>
		static List<ToolArchiveFormat> GetMissingArchives(ToolDeploymentDocument deployment, bool requireZip)
		{
			List<ToolArchiveFormat> formats = new List<ToolArchiveFormat>();
			if (deployment.ArchiveLocator == null)
			{
				formats.Add(ToolArchiveFormat.TarZstd);
			}
			if (requireZip && deployment.ZipLocator == null)
			{
				formats.Add(ToolArchiveFormat.Zip);
			}
			return formats;
		}

		/// <summary>
		/// Gets the archive of a particular format recorded on a deployment
		/// </summary>
		static PrecomputedToolBlob? GetArchive(ToolDeploymentDocument deployment, ToolArchiveFormat format)
		{
			(BlobLocator? locator, long? length, IoHash? hash) = format switch
			{
				ToolArchiveFormat.TarZstd => (deployment.ArchiveLocator, deployment.ArchiveLength, deployment.ArchiveHash),
				ToolArchiveFormat.Zip => (deployment.ZipLocator, deployment.ZipLength, deployment.ZipHash),
				_ => throw new ArgumentOutOfRangeException(nameof(format))
			};
			return (locator != null && length != null && hash != null) ? new PrecomputedToolBlob(locator.Value, length.Value, hash.Value) : null;
		}

		/// <summary>
		/// Records newly anchored archives on their deployment, and publishes the deployment if it was waiting for them.
		/// </summary>
		/// <remarks>
		/// This goes through the same optimistic concurrency check as every other update to the tool document.
		/// A blind positional update would race with cancellation and pruning, both of which rewrite the whole
		/// deployment array, and could leave an anchored archive ref behind for a deployment which no longer
		/// exists - which nothing would ever clean up. Committing atomically means either this update wins and
		/// any later removal sees the locator, or it loses and this method removes the ref itself. It also means
		/// the decision to start the rollout is taken against the operator's latest intent: a pause or
		/// cancellation which lands first is re-read, and one which lands afterwards applies to a ready deployment.
		/// </remarks>
		async Task<ToolArchiveOutcome> TryCommitArchivesAsync(ToolDocument document, ToolConfig toolConfig, ToolDeploymentId deploymentId, IReadOnlyList<(ToolArchiveFormat Format, PrecomputedToolBlob Archive)> archives, bool requireZip, CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(TryCommitArchivesAsync)}");

			ToolDocument? newDocument = document;
			for (int attempt = 1; ; attempt++)
			{
				span.SetAttribute("horde.tool.archive.num_attempts", attempt);

				int idx = newDocument?.Deployments.FindIndex(x => x.Id == deploymentId) ?? -1;
				if (newDocument == null || idx == -1)
				{
					// The deployment was cancelled or pruned while its archives were being built. They were not
					// recorded at that point, so the removal path did not know to remove the refs anchoring them.
					_logger.LogInformation("Tool {ToolId} deployment {DeploymentId} was removed before its archives were committed; discarding them", toolConfig.Id, deploymentId);
					await RemoveArchiveRefsAsync(toolConfig, deploymentId, cancellationToken);
					return ToolArchiveOutcome.Abandoned;
				}

				// Another server may have committed some of these archives first. Archives are deterministic and are
				// written to a locator derived from the deployment id and format, so a committed archive is the same
				// as the one built here; the ref which anchors it must stay.
				ToolDeploymentDocument deployment = newDocument.Deployments[idx];
				List<(ToolArchiveFormat Format, PrecomputedToolBlob Archive)> newArchives = archives.Where(x => GetArchive(deployment, x.Format) == null).ToList();

				// The last archive, readiness and start of the rollout are committed together, so no reader can ever
				// observe a published deployment with an archive missing. The rollout clock starts now rather than
				// when the deployment was uploaded, so that it still takes as long as was requested. A deployment
				// which is already published - one which predates an archive format, being backfilled - keeps its
				// readiness and rollout state untouched.
				bool publish = !deployment.IsReady && GetMissingArchives(deployment, requireZip).All(format => newArchives.Any(x => x.Format == format));
				if (newArchives.Count == 0 && !publish)
				{
					return ToolArchiveOutcome.Skipped;
				}
				if (attempt > MaxCommitAttempts)
				{
					_logger.LogWarning("Unable to record archives for tool {ToolId} deployment {DeploymentId} after {NumAttempts} attempts; will retry later", toolConfig.Id, deploymentId, MaxCommitAttempts);
					return ToolArchiveOutcome.Failed;
				}

				DateTime utcNow = _clock.UtcNow;

				List<UpdateDefinition<ToolDocument>> updates = new List<UpdateDefinition<ToolDocument>>();
				foreach ((ToolArchiveFormat format, PrecomputedToolBlob archive) in newArchives)
				{
					if (format == ToolArchiveFormat.TarZstd)
					{
						updates.Add(Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].ArchiveLocator, archive.Locator));
						updates.Add(Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].ArchiveLength, archive.Length));
						updates.Add(Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].ArchiveHash, archive.Hash));
					}
					else
					{
						updates.Add(Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].ZipLocator, archive.Locator));
						updates.Add(Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].ZipLength, archive.Length));
						updates.Add(Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].ZipHash, archive.Hash));
					}
				}

				if (publish)
				{
					updates.Add(Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].Preparation, ToolDeploymentPreparation.Ready));
					if (deployment.StartOnReady)
					{
						updates.Add(Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].StartedAt, utcNow));
					}
				}

				ToolDocument? updatedDocument = await UpdateAsync(newDocument, Builders<ToolDocument>.Update.Combine(updates), cancellationToken);
				if (updatedDocument != null)
				{
					if (publish)
					{
						_logger.LogInformation("Tool {ToolId} deployment {DeploymentId} ({Version}) is ready; {Action}", toolConfig.Id, deploymentId, deployment.Version, deployment.StartOnReady ? "starting rollout" : "leaving paused");
					}
					return ToolArchiveOutcome.Created;
				}

				newDocument = await _tools.Find(s_filter.Eq(x => x.Id, toolConfig.Id)).FirstOrDefaultAsync(cancellationToken);
			}
		}

		/// <summary>
		/// Removes the refs anchoring a deployment's archives, allowing the blobs to be garbage collected. Every
		/// format is removed whether or not it was recorded, since an archive may have been anchored by an attempt
		/// which then failed to record it.
		/// </summary>
		async Task RemoveArchiveRefsAsync(ToolConfig toolConfig, ToolDeploymentId deploymentId, CancellationToken cancellationToken)
		{
			IStorageNamespace storageNamespace = GetStorageNamespace(toolConfig);
			foreach (ToolArchiveFormat format in Enum.GetValues<ToolArchiveFormat>())
			{
				try
				{
					await storageNamespace.RemoveRefAsync(GetArchiveRefName(toolConfig.Id, deploymentId, format), cancellationToken);
				}
				catch (Exception ex) when (ex is not OperationCanceledException)
				{
					_logger.LogWarning(ex, "Unable to remove {Format} archive ref for tool {ToolId} deployment {DeploymentId}", format, toolConfig.Id, deploymentId);
				}
			}
		}

		/// <summary>
		/// Gets the suffix used for the locator and ref of an archive format
		/// </summary>
		static string GetArchiveSuffix(ToolArchiveFormat format)
			=> format switch
			{
				ToolArchiveFormat.TarZstd => "tar.zst",
				ToolArchiveFormat.Zip => "zip",
				_ => throw new ArgumentOutOfRangeException(nameof(format))
			};

		/// <summary>
		/// Gets the locator for a deployment's precomputed archive
		/// </summary>
		static BlobLocator GetArchiveLocator(ToolId toolId, ToolDeploymentId deploymentId, ToolArchiveFormat format)
			=> new BlobLocator($"{toolId}/{deploymentId}/{GetArchiveSuffix(format)}");

		/// <summary>
		/// Gets the name of the ref which keeps a deployment's precomputed archive alive
		/// </summary>
		static RefName GetArchiveRefName(ToolId toolId, ToolDeploymentId deploymentId, ToolArchiveFormat format)
			=> new RefName($"{toolId}/{deploymentId}/{GetArchiveSuffix(format)}");

		/// <summary>
		/// Test hook, called with the spooled archive before it is verified and uploaded
		/// </summary>
		internal Func<ToolArchiveFormat, FileStream, Task>? OnArchiveSpooledAsync { get; set; }

		/// <summary>
		/// Precomputes an archive for a deployment and writes it to storage as a flat blob, so that downloads can be
		/// served directly from the storage backend instead of being rebuilt for every request.
		/// </summary>
		/// <remarks>
		/// Failures here are not thrown, and return null. The caller records the failure on the deployment, which
		/// stays unpublished until a later attempt succeeds.
		/// </remarks>
		async Task<PrecomputedToolBlob?> TryCreateArchiveAsync(ToolId toolId, ToolConfig toolConfig, ToolDeploymentId deploymentId, ToolArchiveFormat format, IHashedBlobRef<DirectoryNode> content, CancellationToken cancellationToken)
		{
			ToolsServerConfig serverConfig = _toolsServerConfig.Value;
			BlobLocator locator = GetArchiveLocator(toolId, deploymentId, format);

			try
			{
				using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(TryCreateArchiveAsync)}");
				span.SetAttribute("horde.tool.id", toolId.ToString());
				span.SetAttribute("horde.tool.deployment_id", deploymentId.ToString());
				span.SetAttribute("horde.tool.archive.format", format.ToString());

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
						// CPU-bound half. Only the tar archive scales with PrecomputedToolBlobWorkers; zip
						// compression is single-threaded.
						using (TelemetrySpan compressSpan = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.CompressArchive"))
						{
							compressSpan.SetAttribute("horde.tool.archive.format", format.ToString());
							compressSpan.SetAttribute("horde.tool.archive.workers", serverConfig.PrecomputedToolBlobWorkers);

							// The zip is produced by exactly the same code as a zip built on the fly for a request, so
							// a client cannot tell which one it was given
							await using (Stream archiveStream = (format == ToolArchiveFormat.Zip) ? content.AsZipStream() : content.AsTarZstdStream(workers: serverConfig.PrecomputedToolBlobWorkers, logger: _logger))
							{
								// Hash and measure the archive as it is written, rather than reading it back afterwards
								await using IoHashStream hashStream = new IoHashStream(archiveStream, leaveOpen: true);
								await hashStream.CopyToAsync(tempStream, cancellationToken);

								hash = hashStream.Hash;
								length = hashStream.BytesRead;
							}

							compressSpan.SetAttribute("horde.tool.archive_length", length);
						}

						if (OnArchiveSpooledAsync != null)
						{
							await OnArchiveSpooledAsync(format, tempStream);
						}

						// Agents extract the zip over their own installation when they upgrade, so check it describes
						// the deployment exactly before anything can download it
						if (format == ToolArchiveFormat.Zip)
						{
							using TelemetrySpan verifySpan = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.VerifyZip");

							tempStream.Seek(0, SeekOrigin.Begin);
							await VerifyZipAsync(tempStream, content, cancellationToken);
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

				_logger.LogInformation("Created {Format} archive for tool {ToolId} deployment {DeploymentId}: {Length} bytes in {ElapsedMs}ms", GetArchiveSuffix(format), toolId, deploymentId, length, (long)timer.Elapsed.TotalMilliseconds);
				return new PrecomputedToolBlob(locator, length, hash);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				_logger.LogWarning(ex, "Unable to create {Format} archive for tool {ToolId} deployment {DeploymentId}", GetArchiveSuffix(format), toolId, deploymentId);
				return null;
			}
		}

		/// <summary>
		/// Checks that a zip archive contains exactly the files of a directory tree: the same paths, lengths, Unix
		/// modes and content. Content is compared by hash against the deployment rather than relying on entry CRCs,
		/// which only show that an entry matches whatever the zip writer was given.
		/// </summary>
		/// <param name="zipStream">Seekable stream containing the zip archive</param>
		/// <param name="content">Directory tree the archive was built from</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <exception cref="InvalidDataException">If the archive does not match the tree</exception>
		internal static async Task VerifyZipAsync(Stream zipStream, IBlobRef<DirectoryNode> content, CancellationToken cancellationToken)
		{
			Dictionary<string, FileEntry> expectedFiles = new Dictionary<string, FileEntry>(StringComparer.Ordinal);
			await FindFilesAsync(content, "", expectedFiles, cancellationToken);

			HashSet<string> foundFiles = new HashSet<string>(StringComparer.Ordinal);
			using (ZipArchive archive = new ZipArchive(zipStream, ZipArchiveMode.Read, leaveOpen: true))
			{
				foreach (ZipArchiveEntry entry in archive.Entries)
				{
					if (!expectedFiles.TryGetValue(entry.FullName, out FileEntry? fileEntry) || !foundFiles.Add(entry.FullName))
					{
						throw new InvalidDataException($"Zip contains unexpected entry {entry.FullName}");
					}
					if (entry.Length != fileEntry.Length)
					{
						throw new InvalidDataException($"Zip entry {entry.FullName} has length {entry.Length}; expected {fileEntry.Length}");
					}

					// Matches the permissions written by DirectoryNodeZipStream
					int expectedMode = ((fileEntry.Flags & FileEntryFlags.Executable) != 0) ? 0b_111_111_101 : 0b_110_110_100;
					int mode = (entry.ExternalAttributes >> 16) & 0x1ff;
					if (mode != expectedMode)
					{
						throw new InvalidDataException($"Zip entry {entry.FullName} has mode {Convert.ToString(mode, 8)}; expected {Convert.ToString(expectedMode, 8)}");
					}

					await using Stream entryStream = await entry.OpenAsync(cancellationToken);
					await using IoHashStream hashStream = new IoHashStream(entryStream, leaveOpen: true);
					await hashStream.CopyToAsync(Stream.Null, cancellationToken);
					if (hashStream.BytesRead != fileEntry.Length || hashStream.Hash != fileEntry.Hash)
					{
						throw new InvalidDataException($"Zip entry {entry.FullName} does not match the deployment content");
					}
				}
			}

			string? missingFile = expectedFiles.Keys.FirstOrDefault(x => !foundFiles.Contains(x));
			if (missingFile != null)
			{
				throw new InvalidDataException($"Zip is missing entry {missingFile}");
			}
		}

		static async Task FindFilesAsync(IBlobRef<DirectoryNode> directoryRef, string prefix, Dictionary<string, FileEntry> files, CancellationToken cancellationToken)
		{
			DirectoryNode directory = await directoryRef.ReadBlobAsync(cancellationToken);
			foreach (DirectoryEntry directoryEntry in directory.Directories)
			{
				await FindFilesAsync(directoryEntry.Handle, $"{prefix}{directoryEntry.Name}/", files, cancellationToken);
			}
			foreach (FileEntry fileEntry in directory.Files)
			{
				files.Add($"{prefix}{fileEntry.Name}", fileEntry);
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
		async Task<bool> TryAnchorArchiveAsync(ToolConfig toolConfig, ToolId toolId, ToolDeploymentId deploymentId, ToolArchiveFormat format, PrecomputedToolBlob archive, CancellationToken cancellationToken)
		{
			try
			{
				using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolCollection)}.{nameof(TryAnchorArchiveAsync)}");
				span.SetAttribute("horde.tool.id", toolId.ToString());
				span.SetAttribute("horde.tool.deployment_id", deploymentId.ToString());
				span.SetAttribute("horde.tool.archive.format", format.ToString());

				RefName refName = GetArchiveRefName(toolId, deploymentId, format);
				AddRefRequest addRef = new AddRefRequest { RefName = refName, Hash = archive.Hash, Target = archive.Locator };
				IStorageBackend storageBackend = CreateStorageBackend(toolConfig);
				await storageBackend.UpdateMetadataAsync(new UpdateMetadataRequest { AddRefs = [addRef] }, cancellationToken);

				// Some storage backends log and suppress individual metadata-write failures. Read the ref back so that
				// the deployment document never advertises a blob which was not actually anchored.
				HashedBlobRefValue? target = await storageBackend.TryReadRefAsync(refName, cancellationToken: cancellationToken);
				if (target == null || target.Locator != archive.Locator || target.Hash != archive.Hash)
				{
					_logger.LogWarning("Storage backend did not persist {Format} archive ref for tool {ToolId} deployment {DeploymentId}", GetArchiveSuffix(format), toolId, deploymentId);
					return false;
				}

				// Read the stored blob back too. Downloads are served from it as it is, so a blob which differs from
				// what was built - such as one damaged on its way to the backend - must be caught here.
				await using (Stream blobStream = await storageBackend.OpenBlobAsync(archive.Locator, cancellationToken))
				{
					await using IoHashStream hashStream = new IoHashStream(blobStream, leaveOpen: true);
					await hashStream.CopyToAsync(Stream.Null, cancellationToken);
					if (hashStream.BytesRead != archive.Length || hashStream.Hash != archive.Hash)
					{
						_logger.LogWarning("Stored {Format} archive for tool {ToolId} deployment {DeploymentId} does not match what was written ({Length} bytes, hash {Hash}; expected {ExpectedLength} bytes, hash {ExpectedHash})", GetArchiveSuffix(format), toolId, deploymentId, hashStream.BytesRead, hashStream.Hash, archive.Length, archive.Hash);
						return false;
					}
				}
				return true;
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				_logger.LogWarning(ex, "Unable to anchor {Format} archive for tool {ToolId} deployment {DeploymentId}", GetArchiveSuffix(format), toolId, deploymentId);
				return false;
			}
		}

		async ValueTask<ToolDocument?> TryAddDeploymentAsync(ToolDocument tool, ToolConfig toolConfig, ToolDeploymentDocument deployment, CancellationToken cancellationToken)
		{
			// Nothing is pruned here. The new deployment is not ready, so every existing deployment is still
			// needed to serve clients until it is; with MaxDeployments = 1, pruning at this point would leave
			// the tool with nothing to download. Retention is enforced once deployments are ready instead - see
			// PruneDeploymentsAsync. This update is conditional on the document being unchanged, so the check
			// below is authoritative.
			CheckCanAddDeployment(tool, toolConfig);
			return await UpdateAsync(tool, Builders<ToolDocument>.Update.Push(x => x.Deployments, deployment), cancellationToken);
		}

		/// <summary>
		/// Removes ready deployments of a tool which exceed its configured limit and are no longer needed to serve any client
		/// </summary>
		/// <param name="toolId">Tool to prune</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		internal async Task PruneDeploymentsAsync(ToolId toolId, CancellationToken cancellationToken)
		{
			if (!_toolsConfig.CurrentValue.TryGetTool(toolId, out ToolConfig? toolConfig) || toolConfig is BundledToolConfig)
			{
				return;
			}

			for (int attempt = 1; attempt <= MaxCommitAttempts; attempt++)
			{
				ToolDocument? document = await _tools.Find(x => x.Id == toolId).FirstOrDefaultAsync(cancellationToken);
				if (document == null)
				{
					return;
				}

				List<ToolDeploymentDocument> removeDeployments = GetDeploymentsToPrune(document.Deployments, toolConfig.MaxDeployments, _clock.UtcNow);
				if (removeDeployments.Count == 0)
				{
					return;
				}

				List<ToolDeploymentDocument> newDeployments = document.Deployments.Except(removeDeployments).ToList();
				if (await UpdateAsync(document, Builders<ToolDocument>.Update.Set(x => x.Deployments, newDeployments), cancellationToken) != null)
				{
					foreach (ToolDeploymentDocument removeDeployment in removeDeployments)
					{
						_logger.LogInformation("Removing tool {ToolId} deployment {DeploymentId} ({Version}); tool has more than {MaxDeployments} deployment(s)", toolId, removeDeployment.Id, removeDeployment.Version, toolConfig.MaxDeployments);
						await RemoveDeploymentRefsAsync(toolId, removeDeployment, cancellationToken);
					}
					return;
				}
			}
		}

		/// <summary>
		/// Prunes the deployments of every configured tool
		/// </summary>
		internal async Task PruneAllDeploymentsAsync(CancellationToken cancellationToken)
		{
			foreach (ToolConfig toolConfig in _toolsConfig.CurrentValue.Tools)
			{
				await PruneDeploymentsAsync(toolConfig.Id, cancellationToken);
			}
		}

		/// <summary>
		/// Determines which deployments can be removed to bring a tool back within its deployment limit.
		/// </summary>
		/// <remarks>
		/// Only ready deployments count towards the limit; staged deployments have their own separate limit.
		/// A deployment is only removed if it is older than the newest deployment currently serving clients, and
		/// is not itself serving any rollout phase. That keeps the previous deployment available for as long as a
		/// replacement is still rolling out, and never removes a newer ready deployment which is waiting to be
		/// activated. The tool may therefore exceed its limit for a while; it is brought back within it at the
		/// next opportunity.
		/// </remarks>
		static List<ToolDeploymentDocument> GetDeploymentsToPrune(List<ToolDeploymentDocument> deployments, int maxDeployments, DateTime utcNow)
		{
			maxDeployments = Math.Max(1, maxDeployments);

			int numReady = deployments.Count(x => x.IsReady);
			if (numReady <= maxDeployments)
			{
				return new List<ToolDeploymentDocument>();
			}

			// Mirrors ToolExtensions.GetCurrentDeployment: walking from newest to oldest, a deployment serves any
			// phase above the progress of every newer deployment and up to its own progress. The oldest ready
			// deployment also serves whatever is left over if no deployment has fully rolled out.
			HashSet<ToolDeploymentId> serving = new HashSet<ToolDeploymentId>();
			int newestServingIdx = -1;
			int oldestReadyIdx = -1;
			double coveredProgress = 0.0;
			for (int idx = deployments.Count - 1; idx >= 0 && coveredProgress < 1.0; idx--)
			{
				ToolDeploymentDocument deployment = deployments[idx];
				if (deployment.IsReady)
				{
					oldestReadyIdx = idx;

					double progress = GetRolloutState(deployment, utcNow).Progress;
					if (progress > coveredProgress)
					{
						serving.Add(deployment.Id);
						newestServingIdx = Math.Max(newestServingIdx, idx);
						coveredProgress = progress;
					}
				}
			}
			if (coveredProgress < 1.0 && oldestReadyIdx != -1)
			{
				serving.Add(deployments[oldestReadyIdx].Id);
				newestServingIdx = Math.Max(newestServingIdx, oldestReadyIdx);
			}

			List<ToolDeploymentDocument> removeDeployments = new List<ToolDeploymentDocument>();
			for (int idx = 0; idx < newestServingIdx && numReady > maxDeployments; idx++)
			{
				ToolDeploymentDocument deployment = deployments[idx];
				if (deployment.IsReady && !serving.Contains(deployment.Id))
				{
					removeDeployments.Add(deployment);
					numReady--;
				}
			}
			return removeDeployments;
		}

		/// <summary>
		/// Gets the rollout state and progress of a deployment at a particular time
		/// </summary>
		static (ToolDeploymentState State, double Progress) GetRolloutState(ToolDeploymentDocument deployment, DateTime utcNow)
		{
			if (deployment.BaseProgress >= 1.0)
			{
				return (ToolDeploymentState.Complete, 1.0);
			}
			else if (deployment.StartedAt == null)
			{
				return (ToolDeploymentState.Paused, deployment.BaseProgress);
			}
			else if (deployment.Duration > TimeSpan.Zero)
			{
				return (ToolDeploymentState.Active, Math.Clamp((utcNow - deployment.StartedAt.Value) / deployment.Duration, 0.0, 1.0));
			}
			else
			{
				return (ToolDeploymentState.Complete, 1.0);
			}
		}

		async Task<ToolDocument?> UpdateDeploymentAsync(ToolDocument tool, ToolDeploymentId deploymentId, ToolDeploymentState action, CancellationToken cancellationToken)
		{
			// The background service updates the same document while it prepares and prunes deployments, so an
			// operator's request is retried against the latest document rather than failing on a lost race
			ToolDocument? currentTool = tool;
			for (int attempt = 1; ; attempt++)
			{
				int idx = currentTool.Deployments.FindIndex(x => x.Id == deploymentId);
				if (idx == -1)
				{
					return null;
				}

				ToolDeploymentDocument deployment = currentTool.Deployments[idx];

				UpdateDefinition<ToolDocument> update;
				switch (action)
				{
					case ToolDeploymentState.Complete:
						CheckReadyForRollout(currentTool.Id, deployment, action);
						update = Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].BaseProgress, 1.0).Unset(x => x.Deployments[idx].StartedAt);
						break;

					case ToolDeploymentState.Cancelled:
						List<ToolDeploymentDocument> newDeployments = currentTool.Deployments.Where(x => x != deployment).ToList();
						update = Builders<ToolDocument>.Update.Set(x => x.Deployments, newDeployments);
						break;

					case ToolDeploymentState.Paused:
						if (!deployment.IsReady)
						{
							// Nothing is rolling out yet; record that it should stay paused once it is ready
							if (!deployment.StartOnReady)
							{
								return currentTool;
							}
							update = Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].StartOnReady, false);
						}
						else if (deployment.StartedAt == null)
						{
							return currentTool;
						}
						else
						{
							double currentProgress = GetRolloutState(deployment, _clock.UtcNow).Progress;
							update = Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].BaseProgress, currentProgress).Set(x => x.Deployments[idx].StartedAt, null);
						}
						break;

					case ToolDeploymentState.Active:
						CheckReadyForRollout(currentTool.Id, deployment, action);
						if (deployment.StartedAt != null)
						{
							return currentTool;
						}
						update = Builders<ToolDocument>.Update.Set(x => x.Deployments[idx].StartedAt, _clock.UtcNow);
						break;

					default:
						throw new ArgumentException("Invalid action for deployment", nameof(action));
				}

				ToolDocument? newTool = await UpdateAsync(currentTool, update, cancellationToken);
				if (newTool != null)
				{
					if (action == ToolDeploymentState.Cancelled)
					{
						await RemoveDeploymentRefsAsync(currentTool.Id, deployment, cancellationToken);
					}
					return newTool;
				}

				if (attempt >= MaxCommitAttempts)
				{
					return null;
				}

				currentTool = await _tools.Find(x => x.Id == currentTool.Id).FirstOrDefaultAsync(cancellationToken);
				if (currentTool == null)
				{
					return null;
				}
			}
		}

		/// <summary>
		/// Checks that a deployment has been prepared before allowing its rollout to be started or completed.
		/// Anything else would publish a deployment whose archive does not exist yet.
		/// </summary>
		static void CheckReadyForRollout(ToolId toolId, ToolDeploymentDocument deployment, ToolDeploymentState action)
		{
			if (!deployment.IsReady)
			{
				throw new ToolDeploymentConflictException($"Cannot change tool {toolId} deployment {deployment.Id} to {action}; it is still being prepared ({deployment.Preparation}).");
			}
		}

		async Task RemoveDeploymentRefsAsync(ToolId toolId, ToolDeploymentDocument deployment, CancellationToken cancellationToken)
		{
			IStorageNamespace storageNamespace = _storageService.GetNamespace(deployment.NamespaceId);
			await storageNamespace.RemoveRefAsync(deployment.RefName, cancellationToken);

			// Every archive ref is removed, recorded or not: an attempt which anchored an archive and then failed to
			// record it leaves a ref behind which nothing else knows about
			foreach (ToolArchiveFormat format in Enum.GetValues<ToolArchiveFormat>())
			{
				await storageNamespace.RemoveRefAsync(GetArchiveRefName(toolId, deployment.Id, format), cancellationToken);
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
		/// Opens a zip stream for a particular deployment. Serves the precomputed zip where there is one, and only
		/// builds the zip on the fly for deployments without one: bundled tools, deployments published before
		/// precomputed zips existed which have not been backfilled yet, and while precomputed zips are disabled.
		/// </summary>
		/// <param name="tool">Identifier for the tool</param>
		/// <param name="deployment">The deployment</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Stream for the data</returns>
		async Task<Stream> GetDeploymentZipAsync(ToolConfig tool, ToolDeploymentDocument deployment, CancellationToken cancellationToken)
		{
#pragma warning disable CA2000
			PrecomputedToolBlob? zip = _toolsServerConfig.Value.EnablePrecomputedToolZips ? GetArchive(deployment, ToolArchiveFormat.Zip) : null;
			if (zip != null)
			{
				_metrics.RecordDownload("zip", ToolDownloadOutcome.Streamed);
				return await CreateStorageBackend(tool).OpenBlobAsync(zip.Value.Locator, cancellationToken);
			}

			IStorageNamespace client = GetStorageNamespace(tool);

			IHashedBlobRef<DirectoryNode> nodeRef = await client.ReadRefAsync<DirectoryNode>(deployment.RefName, DateTime.UtcNow - TimeSpan.FromDays(2.0), cancellationToken: cancellationToken);
			_metrics.RecordDownload("zip", ToolDownloadOutcome.Assembled);
			return nodeRef.AsZipStream();
#pragma warning restore CA2000
		}

		async Task<ToolDocument?> UpdateAsync(ToolDocument tool, UpdateDefinition<ToolDocument> update, CancellationToken cancellationToken)
		{
			update = update.Set(x => x.LastUpdateTime, new DateTime(Math.Max(tool.LastUpdateTime.Ticks + 1, DateTime.UtcNow.Ticks)));

			FilterDefinition<ToolDocument> filter = Builders<ToolDocument>.Filter.Eq(x => x.Id, tool.Id) & Builders<ToolDocument>.Filter.Eq(x => x.LastUpdateTime, tool.LastUpdateTime);
			return await _tools.FindOneAndUpdateAsync(filter, update, new FindOneAndUpdateOptions<ToolDocument> { ReturnDocument = ReturnDocument.After }, cancellationToken);
		}
	}
}
