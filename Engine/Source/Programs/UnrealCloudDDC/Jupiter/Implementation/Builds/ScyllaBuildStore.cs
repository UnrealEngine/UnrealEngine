// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Cassandra;
using Cassandra.Mapping;
using EpicGames.Horde.Storage;
using EpicGames.Serialization;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation;

public class ScyllaBuildStore : IBuildStore
{
	private readonly Tracer _tracer;
	private readonly ISession _session;
	private readonly Mapper _mapper;
	private readonly PreparedStatement _getTtlStatement;

	public ScyllaBuildStore(IScyllaSessionManager scyllaSessionManager, IOptionsMonitor<ScyllaSettings> scyllaSettings, Tracer tracer)
	{
		_tracer = tracer;
		_session = scyllaSessionManager.GetSessionForReplicatedKeyspace();
		_mapper = new Mapper(_session);

		if (!scyllaSettings.CurrentValue.AvoidSchemaChanges)
		{
			_session.Execute(new SimpleStatement(@$"CREATE TABLE IF NOT EXISTS builds (
					namespace text,
					bucket_id text,
					build_id timeuuid,
					build_name text,
					is_finalized boolean,
					build_object blob,
					PRIMARY KEY ((namespace, bucket_id), build_id, build_name)
				) WITH CLUSTERING ORDER BY (build_id DESC, build_name ASC)
				;"
			));
			_session.Execute(new SimpleStatement(@$"CREATE INDEX IF NOT EXISTS builds_by_name ON builds ((namespace, bucket_id), build_name);"));

			_session.Execute(new SimpleStatement(@$"CREATE TABLE IF NOT EXISTS build_parts (
					namespace text,
					bucket_id text,
					build_name text,
					part_name text,
					part_id blob,
					PRIMARY KEY ((namespace, bucket_id, build_name), part_id)
				);"
			));
		}
		_getTtlStatement = _session.Prepare("SELECT TTL(build_object) as ttl FROM builds WHERE namespace = ? AND bucket_id = ? AND build_id = ? AND build_name = ?");
	}

	public async IAsyncEnumerable<BuildMetadata> ListBuildsAsync(NamespaceId ns, BucketId bucket)
	{
		using TelemetrySpan scope = _tracer.BuildScyllaSpan("scylla.list_builds");

		foreach (ScyllaBuildEntry buildEntry in await _mapper.FetchAsync<ScyllaBuildEntry>("WHERE namespace = ? AND bucket_id = ?", ns.ToString(), bucket.ToString()))
		{
			yield return buildEntry.ToBuildMetadata();
		}
	}

	public async Task PutBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName, CbObject buildObject, uint ttl)
	{
		using TelemetrySpan scope = _tracer.BuildScyllaSpan("scylla.put_build");

		TimeUuid buildId = TimeUuid.NewId();
		ScyllaBuildEntry? buildEntry = await GetBuildInternalAsync(ns, bucket, buildName);
		if (buildEntry != null)
		{
			// use the existing build id so that we overwrite the build
			buildId = buildEntry.BuildId;
		}

		await _mapper.InsertAsync<ScyllaBuildEntry>(new ScyllaBuildEntry(ns, bucket, buildId, buildName, buildObject), insertNulls: false, ttl: (int)ttl);
	}

	public async Task FinalizeBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		ScyllaBuildEntry buildEntry = await GetBuildInternalAsync(ns, bucket, buildName) ?? throw new Exception("build not found");
				
		await _mapper.UpdateAsync<ScyllaBuildEntry>("SET is_finalized = true WHERE namespace = ? and bucket_id = ? AND build_id = ? AND build_name = ?", ns.ToString(), bucket.ToString(), buildEntry.BuildId, buildName.ToString());
	}

	public async Task<BuildRecord?> GetBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		ScyllaBuildEntry? slimBuildEntry = await GetBuildInternalAsync(ns, bucket, buildName);
		if (slimBuildEntry == null)
		{
			return null;
		}
		ScyllaBuildEntry? buildEntry = await _mapper.SingleOrDefaultAsync<ScyllaBuildEntry>("WHERE namespace = ? AND bucket_id = ? AND build_id = ? AND build_name = ?", ns.ToString(), bucket.ToString(), slimBuildEntry.BuildId ,buildName.ToString());

		if (buildEntry != null)
		{
			return new BuildRecord {BuildObject = new CbObject(buildEntry.BuildObject), IsFinalized = buildEntry.IsFinalized};
		}

		return null;
	}

	public async Task<ScyllaBuildEntry?> GetBuildInternalAsync(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		using TelemetrySpan scope = _tracer.BuildScyllaSpan("scylla.get_build");
		ScyllaBuildEntry? buildEntry = await _mapper.SingleOrDefaultAsync<ScyllaBuildEntry>("SELECT * FROM builds_by_name_index WHERE namespace = ? AND bucket_id = ? AND build_name = ?", ns.ToString(), bucket.ToString(), buildName.ToString());

		return buildEntry;
	}

	public async Task PutBuildPartAsync(NamespaceId ns, BucketId bucket, BuildName buildName, CbObjectId partId, string partName, uint ttl)
	{
		using TelemetrySpan scope = _tracer.BuildScyllaSpan("scylla.put_build_part");

		await _mapper.InsertAsync<ScyllaBuildPartEntry>(new ScyllaBuildPartEntry(ns, bucket, buildName, partId, partName), insertNulls: false, ttl: (int)ttl);
	}

	public async IAsyncEnumerable<(string, CbObjectId)> GetBuildPartsAsync(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		using TelemetrySpan scope = _tracer.BuildScyllaSpan("scylla.get_build_parts");
		foreach (ScyllaBuildPartEntry buildPartEntry in await _mapper.FetchAsync<ScyllaBuildPartEntry>("WHERE namespace = ? AND bucket_id = ? AND build_name = ?", ns.ToString(), bucket.ToString(), buildName.ToString()))
		{
			yield return (buildPartEntry.PartName, new CbObjectId(buildPartEntry.PartId));
		}
	}

	public async Task<uint?> GetTTL(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		using TelemetrySpan scope = _tracer.BuildScyllaSpan("scylla.get_build_ttl");

		ScyllaBuildEntry? slimBuildEntry = await GetBuildInternalAsync(ns, bucket, buildName);
		if (slimBuildEntry == null)
		{
			return null;
		}

		BoundStatement? boundStatement = _getTtlStatement.Bind(ns.ToString(), bucket.ToString(), slimBuildEntry.BuildId, buildName.ToString());
		RowSet rowSet = await _session.ExecuteAsync(boundStatement);
		foreach (Row row in rowSet)
		{
			// we only expect one row here so we just return once we have a value

			if (row["ttl"] is int ttl)
			{
				return (uint)ttl;
			}
		}

		return null;
	}

	public async Task UpdateTTL(NamespaceId ns, BucketId bucket, BuildName buildName, uint ttl)
	{
		ScyllaBuildEntry? slimBuildEntry = await GetBuildInternalAsync(ns, bucket, buildName);
		if (slimBuildEntry == null)
		{	
			// the build can not be found
			return;
		}
		ScyllaBuildEntry? buildEntry = await _mapper.SingleOrDefaultAsync<ScyllaBuildEntry>("WHERE namespace = ? AND bucket_id = ? AND build_id = ? AND build_name = ?", ns.ToString(), bucket.ToString(), slimBuildEntry.BuildId ,buildName.ToString());

		if (buildEntry == null)
		{
			// failed to find the full build, very unlikely, should have failed earlier
			return;
		}

		// scylla does not support updating the ttl, instead we reinsert the same value with a new ttl
		await _mapper.InsertAsync<ScyllaBuildEntry>(buildEntry, false, (int)ttl);

		foreach (ScyllaBuildPartEntry buildPartEntry in await _mapper.FetchAsync<ScyllaBuildPartEntry>("WHERE namespace = ? AND bucket_id = ? AND build_name = ?", ns.ToString(), bucket.ToString(), buildName.ToString()))
		{
			await _mapper.InsertAsync<ScyllaBuildPartEntry>(buildPartEntry, false, (int)ttl);
		}
	}

	public async Task DeleteBuild(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		ScyllaBuildEntry? slimBuildEntry = await GetBuildInternalAsync(ns, bucket, buildName);
		if (slimBuildEntry == null)
		{
			// the build can not be found
			return;
		}

		await _mapper.DeleteAsync<ScyllaBuildPartEntry>("WHERE namespace = ? AND bucket_id = ? AND build_name = ?", ns.ToString(), bucket.ToString(), buildName.ToString());
		await _mapper.DeleteAsync<ScyllaBuildEntry>("WHERE namespace = ? AND bucket_id = ? AND build_id = ? AND build_name = ?", ns.ToString(), bucket.ToString(), slimBuildEntry.BuildId ,buildName.ToString());
	}
}

[Cassandra.Mapping.Attributes.Table("builds")]
public class ScyllaBuildEntry
{
	public ScyllaBuildEntry()
	{
		Namespace = null!;
		BucketId = null!;
		BuildName = null!;
		BuildObject = null!;
		IsFinalized = false;
	}
	
	public ScyllaBuildEntry(NamespaceId @namespace, BucketId bucketId, TimeUuid buildId, BuildName buildName, CbObject buildObject)
	{
		Namespace = @namespace.ToString();
		BucketId = bucketId.ToString();
		BuildId = buildId;
		BuildName = buildName.ToString();
		BuildObject = buildObject.GetView().ToArray();
		IsFinalized = false;
	}

	[Cassandra.Mapping.Attributes.PartitionKey]
	public string Namespace { get; set; }

	[Cassandra.Mapping.Attributes.Column("bucket_id")]
	[Cassandra.Mapping.Attributes.PartitionKey]
	public string BucketId { get; set; }

	[Cassandra.Mapping.Attributes.Column("build_id")]
	[Cassandra.Mapping.Attributes.ClusteringKey]
	public TimeUuid BuildId { get; set; }

	[Cassandra.Mapping.Attributes.Column("build_name")]
	[Cassandra.Mapping.Attributes.ClusteringKey]
	public string BuildName { get; set; }

	[Cassandra.Mapping.Attributes.Column("build_object")]
	public byte[] BuildObject { get; set; }

	[Cassandra.Mapping.Attributes.Column("is_finalized")]
	public bool IsFinalized { get; set; }
	public BuildMetadata ToBuildMetadata()
	{
		return new BuildMetadata(new BuildName(BuildName), new CbObject(BuildObject));
	}
}

[Cassandra.Mapping.Attributes.Table("build_parts")]
public class ScyllaBuildPartEntry
{
	public ScyllaBuildPartEntry()
	{
		Namespace = null!;
		BucketId = null!;
		BuildName = null!;
		PartName = null!;
		PartId = null!;
	}
	
	public ScyllaBuildPartEntry(NamespaceId @namespace, BucketId bucketId, BuildName buildName, CbObjectId partId, string partName)
	{
		Namespace = @namespace.ToString();
		BucketId = bucketId.ToString();
		BuildName = buildName.ToString();
		PartName = partName;
		PartId = partId.ToByteArray();
	}

	[Cassandra.Mapping.Attributes.PartitionKey]
	public string Namespace { get; set; }

	[Cassandra.Mapping.Attributes.Column("bucket_id")]
	[Cassandra.Mapping.Attributes.PartitionKey]
	public string BucketId { get; set; }

	[Cassandra.Mapping.Attributes.Column("build_name")]
	[Cassandra.Mapping.Attributes.PartitionKey]
	public string BuildName { get; set; }

	[Cassandra.Mapping.Attributes.Column("part_name")]
	public string PartName { get; set; }

	[Cassandra.Mapping.Attributes.Column("part_id")]
	[Cassandra.Mapping.Attributes.ClusteringKey]
	public byte[] PartId { get; set; }
}