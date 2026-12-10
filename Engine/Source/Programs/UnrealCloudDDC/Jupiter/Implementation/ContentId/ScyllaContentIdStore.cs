// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Cassandra;
using Cassandra.Mapping;
using Jupiter.Common;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation
{
	public class ScyllaContentIdStore : IContentIdStore
	{
		private readonly ISession _session;
		private readonly Tracer _tracer;
		private readonly IOptionsMonitor<ScyllaSettings> _settings;
		private readonly IMapper _mapper;
		private readonly IScyllaSessionManager _scyllaSessionManager;

		public ScyllaContentIdStore(IScyllaSessionManager scyllaSessionManager, Tracer tracer, IOptionsMonitor<ScyllaSettings> settings)
			: this(scyllaSessionManager, tracer, settings, null)
		{
		}

		internal ScyllaContentIdStore(IScyllaSessionManager scyllaSessionManager, Tracer tracer, IOptionsMonitor<ScyllaSettings> settings, IMapper? mapper)
		{
			_scyllaSessionManager = scyllaSessionManager;
			_session = scyllaSessionManager.GetSessionForReplicatedKeyspace();
			_tracer = tracer;
			_settings = settings;

			_mapper = mapper ?? new Mapper(_session);

			if (!settings.CurrentValue.AvoidSchemaChanges)
			{
				string blobType = scyllaSessionManager.IsCassandra ? "blob" : "frozen<blob_identifier>";
				_session.Execute(new SimpleStatement(@$"CREATE TABLE IF NOT EXISTS content_id (
					content_id {blobType},
					content_weight int, 
					chunks set<{blobType}>, 
					PRIMARY KEY ((content_id), content_weight)
				);"
				));
			}
		}

		public async IAsyncEnumerable<ContentIdMapping> GetContentIdMappingsAsync(NamespaceId ns, ContentId contentId, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			using TelemetrySpan scope = _tracer.BuildScyllaSpan("ScyllaContentIdStore.GetContentIdMappingsAsync").SetAttribute("resource.name", contentId.ToString());

			if (_scyllaSessionManager.IsScylla)
			{
				IEnumerable<ScyllaContentId> resolvedContentIds = await FetchMappingsAsync<ScyllaContentId>(new ScyllaBlobIdentifier(contentId), cancellationToken);

				foreach (ScyllaContentId? resolvedContentId in resolvedContentIds)
				{
					if (resolvedContentId == null || resolvedContentId.ContentWeight == null || resolvedContentId.Chunks == null)
					{
						throw new InvalidContentIdException(contentId);
					}

					yield return new ContentIdMapping(resolvedContentId.ContentWeight.Value, resolvedContentId.Chunks.Select(identifier => identifier.AsBlobIdentifier()).ToArray());
				}
			}
			else
			{
				IEnumerable<CassandraContentId> resolvedContentIds = await FetchMappingsAsync<CassandraContentId>(contentId.HashData, cancellationToken);

				foreach (CassandraContentId? resolvedContentId in resolvedContentIds)
				{
					if (resolvedContentId == null || resolvedContentId.ContentWeight == null || resolvedContentId.Chunks == null)
					{
						throw new InvalidContentIdException(contentId);
					}

					yield return new ContentIdMapping(resolvedContentId.ContentWeight.Value, resolvedContentId.Chunks.Select(identifier => new BlobId(identifier)).ToArray());
				}
			}
		}

		private async Task<IEnumerable<T>> FetchMappingsAsync<T>(object contentId, CancellationToken cancellationToken)
		{
			// Preserve the explicit query, consistency profile and unavailable-replica fallback used by resolution.
			const string Query = "SELECT chunks, content_id, content_weight FROM content_id WHERE content_id = ? ORDER BY content_weight ASC";
			const string DefaultProfile = "default";
			string executionProfile = _settings.CurrentValue.UseConsistentContentIdResolve ? "local_consistent" : DefaultProfile;
			const int MaxRetries = 3;
			for (int attempt = 0; ; attempt++)
			{
				cancellationToken.ThrowIfCancellationRequested();
				try
				{
					List<T> mappings = new();
					byte[]? pagingState = null;
					do
					{
						cancellationToken.ThrowIfCancellationRequested();
						IPage<T> page = await _mapper.FetchPageAsync<T>(Cql.New(Query, contentId).WithExecutionProfile(executionProfile).WithOptions(options => options.SetPagingState(pagingState)));
						foreach (T mapping in page)
						{
							cancellationToken.ThrowIfCancellationRequested();
							mappings.Add(mapping);
						}
						pagingState = page.PagingState;
					}
					while (pagingState != null);
					return mappings;
				}
				catch (UnavailableException e)
				{
					if (attempt == MaxRetries - 1)
					{
						throw new ContentIdStoreUnavailableException("Error communicating with Scylla", e);
					}
					executionProfile = DefaultProfile;
				}
				catch (Exception e) when (e is QueryExecutionException or TimeoutException or NoHostAvailableException)
				{
					throw new RemoteServiceException("Error communicating with Scylla", e);
				}
			}
		}

		public async Task PutAsync(NamespaceId ns, ContentId contentId, BlobId[] blobIdentifiers, ulong compressedSize, ulong rawSize, CancellationToken cancellationToken)
		{
			using TelemetrySpan scope = _tracer.BuildScyllaSpan("ScyllaContentIdStore.PutContentId").SetAttribute("resource.name", contentId.ToString());

			int contentWeight = (int)compressedSize;
			try
			{
				if (_scyllaSessionManager.IsScylla)
				{
					await _mapper.UpdateAsync<ScyllaContentId>("SET chunks = ? WHERE content_id = ? AND content_weight = ?", blobIdentifiers.Select(id => new ScyllaBlobIdentifier(id)).ToArray(), new ScyllaBlobIdentifier(contentId), contentWeight);

				}
				else
				{
					await _mapper.UpdateAsync<CassandraContentId>("SET chunks = ? WHERE content_id = ? AND content_weight = ?", blobIdentifiers.Select(id => id.HashData).ToArray(), contentId.HashData, contentWeight);
				}
			}
			catch (Exception e) when (e is QueryExecutionException or TimeoutException or NoHostAvailableException)
			{
				throw new RemoteServiceException("Error communicating with Scylla", e);
			}
		}
	}

	[Cassandra.Mapping.Attributes.Table("content_id")]
	public class ScyllaContentId
	{
		public ScyllaContentId()
		{

		}

		public ScyllaContentId(BlobId contentId, BlobId[] chunks, int contentWeight)
		{
			ContentId = new ScyllaBlobIdentifier(contentId);
			ContentWeight = contentWeight;
			Chunks = chunks.Select(b => new ScyllaBlobIdentifier(b)).ToArray();
		}

		[Cassandra.Mapping.Attributes.PartitionKey]
		[Cassandra.Mapping.Attributes.Column("content_id")]
		public ScyllaBlobIdentifier? ContentId { get; set; }

		[Cassandra.Mapping.Attributes.ClusteringKey]
		[Cassandra.Mapping.Attributes.Column("content_weight")]
		public int? ContentWeight { get; set; }

		public ScyllaBlobIdentifier[] Chunks { get; set; } = Array.Empty<ScyllaBlobIdentifier>();
	}

	[Cassandra.Mapping.Attributes.Table("content_id")]
	public class CassandraContentId
	{
		public CassandraContentId()
		{

		}

		public CassandraContentId(BlobId contentId, BlobId[] chunks, int contentWeight)
		{
			ContentId = contentId.HashData;
			ContentWeight = contentWeight;
			Chunks = chunks.Select(b => b.HashData).ToArray();
		}

		[Cassandra.Mapping.Attributes.PartitionKey]
		[Cassandra.Mapping.Attributes.Column("content_id")]
		public byte[]? ContentId { get; set; }

		[Cassandra.Mapping.Attributes.ClusteringKey]
		[Cassandra.Mapping.Attributes.Column("content_weight")]
		public int? ContentWeight { get; set; }

		public byte[][] Chunks { get; set; } = Array.Empty<byte[]>();
	}
}
