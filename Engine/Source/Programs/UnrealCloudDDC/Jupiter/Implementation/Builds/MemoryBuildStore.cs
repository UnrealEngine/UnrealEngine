// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Horde.Storage;
using EpicGames.Serialization;

namespace Jupiter.Implementation;

public class MemoryBuildStore : IBuildStore
{
	private readonly ConcurrentDictionary<string, MemoryBuildRecord> _builds = new();

	public Task PutBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName, CbObject buildObject, uint ttl)
	{
		string key = BuildKey(ns, bucket, buildName);

		_builds.AddOrUpdate(key, _ =>
		{
			MemoryBuildRecord o = new() { Namespace = ns, Bucket = bucket, BuildName = buildName, BuildObject = buildObject, ExpireTime = DateTime.Now.AddSeconds(ttl) };
			return o;
		}, (s, o) =>
		{
			o.BuildObject = buildObject;
			o.IsFinalized = false;
			o.ExpireTime = DateTime.Now.AddSeconds(ttl);
			return o;
		});

		return Task.CompletedTask;
	}

	public Task FinalizeBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		string key = BuildKey(ns, bucket, buildName);

		if (_builds.TryGetValue(key, out MemoryBuildRecord? value))
		{
			value.IsFinalized = true;
		}

		return Task.CompletedTask;
	}

	public Task<BuildRecord?> GetBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		return Task.FromResult(_builds.TryGetValue(BuildKey(ns, bucket, buildName), out MemoryBuildRecord? value) ? value.ToBuildRecord() : null);
	}

	public Task DeleteBuild(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		_builds.TryRemove(BuildKey(ns, bucket, buildName), out MemoryBuildRecord? _);

		return Task.CompletedTask;
	}

	public async IAsyncEnumerable<BuildMetadata> ListBuildsAsync(NamespaceId ns, BucketId bucket)
	{
		await Task.CompletedTask;
		foreach (MemoryBuildRecord build in _builds.Values.OrderByDescending(record => record.CreationDate))
		{
			if (build.Namespace != ns || build.Bucket != bucket)
			{
				continue;
			}

			yield return new BuildMetadata(build.BuildName, build.BuildObject);
		}
	}

	public Task PutBuildPartAsync(NamespaceId ns, BucketId bucket, BuildName buildName, CbObjectId partId, string partName, uint ttl)
	{
		string key = BuildKey(ns, bucket, buildName);

		if (!_builds.TryGetValue(key, out MemoryBuildRecord? build))
		{
			return Task.CompletedTask;
		}

		build.BuildParts[partName] = new MemoryBuildPart { PartId = partId, PartName = partName };
		return Task.CompletedTask;

	}

	public async IAsyncEnumerable<(string, CbObjectId)> GetBuildPartsAsync(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		string key = BuildKey(ns, bucket, buildName);

		if (_builds.TryGetValue(key, out MemoryBuildRecord? value))
		{
			foreach (KeyValuePair<string, MemoryBuildPart> buildPart in value.BuildParts)
			{
				yield return (buildPart.Value.PartName, buildPart.Value.PartId);
			}
		}

		await Task.CompletedTask;
	}

	public Task UpdateTTL(NamespaceId ns, BucketId bucket, BuildName buildName, uint ttl)
	{
		string key = BuildKey(ns, bucket, buildName);

		if (_builds.TryGetValue(key, out MemoryBuildRecord? value))
		{
			value.ExpireTime = DateTime.Now.AddSeconds(ttl);
		}

		return Task.CompletedTask;
	}

	public Task<uint?> GetTTL(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		string key = BuildKey(ns, bucket, buildName);

		return Task.FromResult(_builds.TryGetValue(key, out MemoryBuildRecord? value) ? (uint?)(value.ExpireTime - DateTime.Now).TotalSeconds : null);
	}

	private static string BuildKey(NamespaceId ns, BucketId bucket, BuildName buildName)
	{
		return $"{ns}.{bucket}.{buildName}";
	}
}

internal class MemoryBuildPart
{
	public CbObjectId PartId { get; init; }
	public string PartName { get; init; } = null!;
}

internal class MemoryBuildRecord
{
	public bool IsFinalized { get; set; }
	public DateTime ExpireTime { get; set; }
	public CbObject BuildObject { get; set; } = CbObject.Empty;
	public ConcurrentDictionary<string, MemoryBuildPart> BuildParts { get; set; } = new();
	public NamespaceId Namespace { get; set; }
	public BucketId Bucket { get; set; }
	public BuildName BuildName { get; set; }
	public DateTime CreationDate { get; set; } = DateTime.Now;

	public BuildRecord ToBuildRecord()
	{
		return new BuildRecord { BuildObject = BuildObject, IsFinalized = IsFinalized };
	}
}