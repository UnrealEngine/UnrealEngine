// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Threading.Tasks;
using EpicGames.Horde.Storage;
using EpicGames.Serialization;

namespace Jupiter.Implementation;

public interface IBuildStore
{
	Task PutBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName, CbObject buildObject, uint ttl);
	Task FinalizeBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName);
	Task<BuildRecord?> GetBuildAsync(NamespaceId ns, BucketId bucket, BuildName buildName);
	IAsyncEnumerable<BuildMetadata> ListBuildsAsync(NamespaceId ns, BucketId bucket);

	Task PutBuildPartAsync(NamespaceId ns, BucketId bucket, BuildName buildName, CbObjectId partId, string partName, uint ttl);
	IAsyncEnumerable<(string, CbObjectId)> GetBuildPartsAsync(NamespaceId ns, BucketId bucket, BuildName buildName);
	Task UpdateTTL(NamespaceId ns, BucketId bucket, BuildName buildName, uint ttl);
	Task DeleteBuild(NamespaceId ns, BucketId bucket, BuildName buildName);
	Task<uint?> GetTTL(NamespaceId ns, BucketId bucket, BuildName buildName);
}

public class BuildMetadata
{
	public BuildMetadata(BuildName buildName, CbObject metadata)
	{
		BuildName = buildName;
		Metadata = metadata;
	}

	public BuildName BuildName { get; set; }
	public CbObject Metadata { get; set; } = null!;
}

public class BuildRecord
{
	public bool IsFinalized { get; set; }
	public CbObject BuildObject { get; set; } = CbObject.Empty;

}