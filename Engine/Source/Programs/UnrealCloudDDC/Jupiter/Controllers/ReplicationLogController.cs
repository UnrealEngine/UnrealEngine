// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;
using System.IO;
using System.Linq;
using System.Net;
using System.Text.Json.Serialization;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.TransactionLog;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;

namespace Jupiter.Controllers
{
	[ApiController]
	[Route("api/v1/replication-log")]
	[InternalApiFilter]
	[Authorize]
	public class ReplicationLogController : ControllerBase
	{
		private readonly IServiceProvider _provider;
		private readonly IRequestHelper _requestHelper;
		private readonly IReplicationLog _replicationLog;
		private readonly IDataStoreObjectStore _dataStoreObjectStore;
		private readonly IOptionsMonitor<SnapshotSettings> _snapshotSettings;

		public ReplicationLogController(IServiceProvider provider, IRequestHelper requestHelper, IReplicationLog replicationLog, IDataStoreObjectStore dataStoreObjectStore, IOptionsMonitor<SnapshotSettings> snapshotSettings)
		{
			_provider = provider;
			_requestHelper = requestHelper;
			_replicationLog = replicationLog;
			_dataStoreObjectStore = dataStoreObjectStore;
			_snapshotSettings = snapshotSettings;
		}

		[HttpGet("snapshots/{ns}")]
		[ProducesDefaultResponseType]
		[ProducesResponseType(type: typeof(ProblemDetails), 400)]
		public async Task<IActionResult> GetSnapshotsAsync(
			[Required] NamespaceId ns
		)
		{
			ActionResult? accessResult = await _requestHelper.HasAccessToScopeAsync(User, Request, new AccessScope(ns), new[] { JupiterAclAction.ReadTransactionLog });
			if (accessResult != null)
			{
				return accessResult;
			}

			try
			{
				return Ok(new ReplicationLogSnapshots(await _replicationLog.GetSnapshotsAsync(ns).ToListAsync()));
			}
			catch (RemoteServiceException e)
			{
				return Problem(e.Message, null, (int)HttpStatusCode.ServiceUnavailable);
			}
		}

		[HttpPost("snapshots/{ns}/create")]
		[ProducesDefaultResponseType]
		[ProducesResponseType(type: typeof(ProblemDetails), 400)]
		public async Task<IActionResult> CreateSnapshotAsync(
			[Required] NamespaceId ns
		)
		{
			ActionResult? accessResult = await _requestHelper.HasAccessToScopeAsync(User, Request, new AccessScope(ns), new[] { JupiterAclAction.WriteTransactionLog });
			if (accessResult != null)
			{
				return accessResult;
			}

			try
			{
				ReplicationLogSnapshotBuilder builder = ActivatorUtilities.CreateInstance<ReplicationLogSnapshotBuilder>(_provider);
				BlobId snapshotBlob = await builder.BuildSnapshotAsync(ns, _snapshotSettings.CurrentValue.SnapshotStorageNamespace, CancellationToken.None);
				return Ok(new SnapshotCreatedResponse(snapshotBlob));
			}
			catch (RemoteServiceException e)
			{
				return Problem(e.Message, null, (int)HttpStatusCode.ServiceUnavailable);
			}
		}

		[HttpGet("incremental/{ns}")]
		[ProducesDefaultResponseType]
		[ProducesResponseType(type: typeof(ProblemDetails), 400)]
		public async Task<IActionResult> GetIncrementalEventsAsync(
			[Required] NamespaceId ns,
			[FromQuery] string? lastBucket,
			[FromQuery] Guid? lastEvent,
			[FromQuery] int count = 1000
		)
		{
			ActionResult? accessResult = await _requestHelper.HasAccessToScopeAsync(User, Request, new AccessScope(ns), new[] { JupiterAclAction.ReadTransactionLog });
			if (accessResult != null)
			{
				return accessResult;
			}

			if (((lastBucket == null && lastEvent.HasValue) || (lastBucket != null && !lastEvent.HasValue)) && lastBucket != "now")
			{
				return BadRequest(new ProblemDetails
				{
					Title = $"Both bucket and event has to be specified, or omit both.",
				});
			}

			try
			{
				IAsyncEnumerable<ReplicationLogEvent> events = _replicationLog.GetAsync(ns, lastBucket, lastEvent);

				List<ReplicationLogEvent> l = await events.Take(count).ToListAsync();
				return Ok(new ReplicationLogEvents(l));
			}
			catch (IncrementalLogNotAvailableException)
			{
				// failed to resume from the incremental log, check for a snapshot instead
				SnapshotInfo? snapshot = await _replicationLog.GetLatestSnapshotAsync(ns);
				if (snapshot != null)
				{
					// no log file is available
					return BadRequest(new ProblemDetails
					{
						Title = $"Log file is not available, use snapshot {snapshot.SnapshotBlob} instead",
						Type = ProblemTypes.UseSnapshot,
						Extensions = { { "SnapshotId", snapshot.SnapshotBlob }, { "BlobNamespace", snapshot.BlobNamespace }, }
					});
				}

				// if no snapshot is available we just give up, they can always reset the replication to the default behavior by not sending in lastBucket and lastEvent

				return BadRequest(new ProblemDetails
				{
					Title = $"No snapshot or bucket found for namespace \"{ns}\"",
					Type = ProblemTypes.NoDataFound,
				});
			}
			catch (NamespaceNotFoundException)
			{
				return NotFound(new ProblemDetails
				{
					Title = $"Namespace {ns} was not found",
				});
			}
			catch (RemoteServiceException e)
			{
				return Problem(e.Message, null, (int)HttpStatusCode.ServiceUnavailable);
			}
		}

		[HttpGet("blobs/{ns}/{replicationBucket}")]
		[ProducesDefaultResponseType]
		[ProducesResponseType(type: typeof(ProblemDetails), 400)]
		public async Task<IActionResult> GetBlobLogAsync(
			[Required] NamespaceId ns,
			[Required] string replicationBucket
		)
		{
			ActionResult? accessResult = await _requestHelper.HasAccessToScopeAsync(User, Request, new AccessScope(ns), new[] { JupiterAclAction.ReadTransactionLog });
			if (accessResult != null)
			{
				return accessResult;
			}
			try
			{
				IAsyncEnumerable<BlobReplicationLogEvent> events = _replicationLog.GetBlobEventsAsync(ns, replicationBucket);

				List<BlobReplicationLogEvent> l = await events.ToListAsync();
				return Ok(new BlobReplicationLogEvents(l));
			}
			catch (IncrementalLogNotAvailableException)
			{
				// failed to resume from the incremental log, check for a snapshot instead
				SnapshotInfo? snapshot = await _replicationLog.GetLatestSnapshotAsync(ns);
				if (snapshot != null)
				{
					// no log file is available
					return BadRequest(new ProblemDetails
					{
						Title = $"Log file is not available, use snapshot {snapshot.SnapshotBlob} instead",
						Type = ProblemTypes.UseSnapshot,
						Extensions = { { "SnapshotId", snapshot.SnapshotBlob }, { "BlobNamespace", snapshot.BlobNamespace }, }
					});
				}

				// if no snapshot is available we just give up, the replication will be started to a old bucket by the BlobReplicator	

				return BadRequest(new ProblemDetails
				{
					Title = $"No snapshot or bucket found for namespace \"{ns}\"",
					Type = ProblemTypes.NoDataFound,
				});
			}
			catch (NamespaceNotFoundException)
			{
				return NotFound(new ProblemDetails
				{
					Title = $"Namespace {ns} was not found",
				});
			}
			catch (RemoteServiceException e)
			{
				return Problem(e.Message, null, (int)HttpStatusCode.ServiceUnavailable);
			}
		}

		/// <summary>Discover keyspace/prefix pairs, selecting one namespace's Refs or its entire CID/Blob storage pool.</summary>
		[HttpGet("datastore/{type}/prefixes")]
		[ProducesDefaultResponseType]
		[ProducesResponseType(type: typeof(ProblemDetails), 400)]
		public async Task<IActionResult> GetDataStorePrefixesAsync([Required] TableType type, [FromQuery(Name = "namespace")] string? namespaceFilter, CancellationToken cancellationToken)
		{
			ActionResult? accessResult = await _requestHelper.HasAccessForGlobalOperationsAsync(User, new[] { JupiterAclAction.ReadTransactionLog });
			if (accessResult != null)
			{
				return accessResult;
			}
			if (!Enum.IsDefined(type))
			{
				return BadRequest("Invalid DataStore table type.");
			}
			if (type == TableType.ImportReceipt)
			{
				return NotFound();
			}

			KeyspaceId? selected = null;
			if (Request.Query.ContainsKey("namespace"))
			{
				if (Request.Query["namespace"].Count != 1 || string.IsNullOrWhiteSpace(namespaceFilter))
				{
					return BadRequest("Specify a concrete namespace or *.");
				}
				if (namespaceFilter != "*")
				{
					if (!DataStoreReplicationPartition.IsValidPathComponent(namespaceFilter))
					{
						return BadRequest("Invalid namespace filter.");
					}
					try
					{
						NamespaceId ns = new(namespaceFilter);
						NamespacePolicy policy = _provider.GetRequiredService<INamespacePolicyResolver>().GetPoliciesForNs(ns);
						selected = type == TableType.Ref ? KeyspaceId.FromNamespace(ns) : KeyspaceId.FromStoragePool(policy.StoragePool);
					}
					catch (ArgumentException)
					{
						return BadRequest("Invalid namespace filter.");
					}
					catch (NamespaceNotFoundException)
					{
						return NotFound("No policy applies to the selected namespace.");
					}
				}
			}

			HashSet<DataStoreReplicationPartition> partitions = new();
			await foreach ((KeyspaceId keyspace, string prefix) in _dataStoreObjectStore.EnumerateReplicationPrefixesAsync(type, selected, cancellationToken))
			{
				if (DataStoreReplicationPartition.IsValidPathComponent(keyspace.ToString()) && DataStoreReplicationPartition.IsValidPathComponent(prefix))
				{
					partitions.Add(new(keyspace, prefix));
				}
			}
			return Ok(new DataStoreReplicationPartitions(partitions.ToList()));
		}

		/// <summary>Enumerate one concrete partition. Namespace selection belongs to discovery only.</summary>
		[HttpGet("datastore/{type}/{keyspace}/{prefix}/segments")]
		[ProducesDefaultResponseType]
		[ProducesResponseType(type: typeof(ProblemDetails), 400)]
		public async Task<IActionResult> GetDataStorePartitionSegmentsAsync([Required] TableType type, [Required] KeyspaceId keyspace, [Required] string prefix, CancellationToken cancellationToken)
		{
			ActionResult? accessResult = await _requestHelper.HasAccessForGlobalOperationsAsync(User, new[] { JupiterAclAction.ReadTransactionLog });
			if (accessResult != null)
			{
				return accessResult;
			}
			if (!Enum.IsDefined(type) || !DataStoreReplicationPartition.IsValidPathComponent(keyspace.ToString()) || !DataStoreReplicationPartition.IsValidPathComponent(prefix))
			{
				return BadRequest("Invalid DataStore partition.");
			}
			if (type == TableType.ImportReceipt)
			{
				return NotFound();
			}
			List<DataStoreSegmentReplicationLogEvent> events = new();
			await foreach (DataStoreFile file in _dataStoreObjectStore.EnumerateFilesAsync(keyspace, $"Objects/{type}/{keyspace}/{prefix}/", cancellationToken))
			{
				if (file.Path.EndsWith(".bulk", StringComparison.OrdinalIgnoreCase) && DataStoreSegmentId.TryParse(file.Path[..^5], out DataStoreSegmentId segment))
				{
					events.Add(new(keyspace, type, prefix, segment, file.Size));
				}
			}
			return Ok(new DataStoreSegmentReplicationLogEvents(events));
		}

		/// <summary>
		/// List all data store log segments currently present in this region's object store for a given table type.
		/// Used by the DataStore replicator in another region to discover which segments to fetch.
		/// </summary>
		/// <param name="type">The data store table type (Ref, Blob or Cid)</param>
		/// <param name="since">Optional unix time (seconds, UTC) - only return segments newer than this, based on the segment id timestamp</param>
		/// <param name="cancellationToken"></param>
		[HttpGet("datastore/{type}/segments")]
		[ProducesDefaultResponseType]
		[ProducesResponseType(type: typeof(ProblemDetails), 400)]
		public async Task<IActionResult> GetDataStoreSegmentsAsync(
			[Required] TableType type,
			[FromQuery] long? since,
			CancellationToken cancellationToken
		)
		{
			ActionResult? accessResult = await _requestHelper.HasAccessForGlobalOperationsAsync(User, new[] { JupiterAclAction.ReadTransactionLog });
			if (accessResult != null)
			{
				return accessResult;
			}

			if (!Enum.IsDefined(type))
			{
				return BadRequest("Invalid DataStore table type.");
			}
			if (type == TableType.ImportReceipt)
			{
				return NotFound();
			}

			List<DataStoreSegmentReplicationLogEvent> events = new List<DataStoreSegmentReplicationLogEvent>();

			await foreach ((KeyspaceId keyspace, string prefix) in _dataStoreObjectStore.EnumeratePrefixesAsync(type, cancellationToken))
			{
				string remotePathBase = $"Objects/{type}/{keyspace}/{prefix}/";
				await foreach (DataStoreFile file in _dataStoreObjectStore.EnumerateFilesAsync(keyspace, remotePathBase, cancellationToken))
				{
					string fileName = file.Path;
					if (!fileName.EndsWith(".bulk", StringComparison.OrdinalIgnoreCase))
					{
						continue;
					}

					string segmentText = fileName.Substring(0, fileName.Length - ".bulk".Length);
					if (!DataStoreSegmentId.TryParse(segmentText, out DataStoreSegmentId segmentId))
					{
						continue;
					}

					if (since.HasValue && segmentId.AsTimeOffset().ToUnixTimeSeconds() < since.Value)
					{
						continue;
					}

					events.Add(new DataStoreSegmentReplicationLogEvent(keyspace, type, prefix, segmentId, file.Size));
				}
			}

			return Ok(new DataStoreSegmentReplicationLogEvents(events));
		}

		/// <summary>
		/// Download the raw bytes of a single data store log segment from this region's object store.
		/// Used by the DataStore replicator in another region to fetch a segment it is missing.
		/// </summary>
		[HttpGet("datastore/{type}/{keyspace}/{prefix}/{segmentId}")]
		[ProducesDefaultResponseType]
		[ProducesResponseType(type: typeof(ProblemDetails), 404)]
		public async Task<IActionResult> GetDataStoreSegmentAsync(
			[Required] TableType type,
			[Required] KeyspaceId keyspace,
			[Required] string prefix,
			[Required] DataStoreSegmentId segmentId,
			CancellationToken cancellationToken
		)
		{
			ActionResult? accessResult = await _requestHelper.HasAccessForGlobalOperationsAsync(User, new[] { JupiterAclAction.ReadTransactionLog });
			if (accessResult != null)
			{
				return accessResult;
			}

			if (!Enum.IsDefined(type))
			{
				return BadRequest("Invalid DataStore table type.");
			}
			if (type == TableType.ImportReceipt)
			{
				return NotFound();
			}

			if (!DataStoreReplicationPartition.IsValidPathComponent(keyspace.ToString()) || !DataStoreReplicationPartition.IsValidPathComponent(prefix))
			{
				return BadRequest("Invalid DataStore partition.");
			}
			string remotePath = $"Objects/{type}/{keyspace}/{prefix}/{segmentId}.bulk";
			FileInfo tempFile = new FileInfo(Path.Combine(Path.GetTempPath(), $"datastore-segment-{Guid.NewGuid()}.bulk"));

			try
			{
				bool found = await _dataStoreObjectStore.GetFileAsync(keyspace, remotePath, tempFile, cancellationToken);
				if (!found)
				{
					if (tempFile.Exists)
					{
						tempFile.Delete();
					}

					return NotFound(new ProblemDetails
					{
						Title = $"Data store segment {segmentId} was not found for {type} {keyspace} {prefix}",
						Type = ProblemTypes.NoDataFound,
					});
				}

				// File method disposes the stream after use
#pragma warning disable CA2000
				FileStream stream = new FileStream(tempFile.FullName, FileMode.Open, FileAccess.Read, FileShare.Read, 4096, FileOptions.Asynchronous | FileOptions.DeleteOnClose);
#pragma warning restore CA2000
				return File(stream, "application/octet-stream");
			}
			catch (Exception)
			{
				// delete on close will not delete it if there is an exception so in this case we delete it manually
				if (tempFile.Exists)
				{
					tempFile.Delete();
				}
				throw;
			}
		}
	}

	public class SnapshotCreatedResponse
	{
		public SnapshotCreatedResponse()
		{
			SnapshotBlobId = null!;
		}

		public SnapshotCreatedResponse(BlobId snapshotBlob)
		{
			SnapshotBlobId = snapshotBlob;
		}

		[CbField("snapshotBlobId")]
		public BlobId SnapshotBlobId { get; set; }
	}

	public class ReplicationLogSnapshots
	{
		public ReplicationLogSnapshots()
		{
			Snapshots = new List<SnapshotInfo>();
		}

		[JsonConstructor]
		public ReplicationLogSnapshots(List<SnapshotInfo> snapshots)
		{
			Snapshots = snapshots;
		}

		[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "Used by serialization")]
		public List<SnapshotInfo> Snapshots { get; set; }
	}

	public class ReplicationLogEvents
	{
		public ReplicationLogEvents()
		{
			Events = new List<ReplicationLogEvent>();
		}

		[JsonConstructor]
		public ReplicationLogEvents(List<ReplicationLogEvent> events)
		{
			Events = events;
		}

		[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "Used by serialization")]
		public List<ReplicationLogEvent> Events { get; set; }
	}

	public class BlobReplicationLogEvents
	{
		public BlobReplicationLogEvents()
		{
			Events = new List<BlobReplicationLogEvent>();
		}

		[JsonConstructor]
		public BlobReplicationLogEvents(List<BlobReplicationLogEvent> events)
		{
			Events = events;
		}

		[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "Used by serialization")]
		public List<BlobReplicationLogEvent> Events { get; set; }
	}

	public class DataStoreSegmentReplicationLogEvent
	{
		public DataStoreSegmentReplicationLogEvent()
		{
			Keyspace = default;
			Prefix = "";
		}

		[JsonConstructor]
		public DataStoreSegmentReplicationLogEvent(KeyspaceId keyspace, TableType type, string prefix, DataStoreSegmentId segmentId, long size)
		{
			Keyspace = keyspace;
			Type = type;
			Prefix = prefix;
			SegmentId = segmentId;
			Size = size;
		}

		public KeyspaceId Keyspace { get; set; }
		public TableType Type { get; set; }
		public string Prefix { get; set; }
		public DataStoreSegmentId SegmentId { get; set; }
		public long Size { get; set; }
	}

	public record DataStoreReplicationPartition(KeyspaceId Keyspace, string Prefix)
	{
		public static bool IsValidPathComponent(string? value) => !string.IsNullOrEmpty(value) && value is not "." and not ".." &&
			value.All(character => char.IsAsciiLetterOrDigit(character) || character is '.' or '_' or '-');
	}

	public record DataStoreReplicationPartitions(List<DataStoreReplicationPartition> Partitions);

	public class DataStoreSegmentReplicationLogEvents
	{
		public DataStoreSegmentReplicationLogEvents()
		{
			Events = new List<DataStoreSegmentReplicationLogEvent>();
		}

		[JsonConstructor]
		public DataStoreSegmentReplicationLogEvents(List<DataStoreSegmentReplicationLogEvent> events)
		{
			Events = events;
		}

		[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "Used by serialization")]
		public List<DataStoreSegmentReplicationLogEvent> Events { get; set; }
	}
}
