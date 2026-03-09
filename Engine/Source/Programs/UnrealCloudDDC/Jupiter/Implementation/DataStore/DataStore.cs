// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

public class DataStoreSettings
{
	public string RootDir { get; set; } = "";
	public bool Enabled { get; set; } = false;
}

public interface IDataStoreObjectStore
{
	Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken);
	IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(string typeName, CancellationToken cancellationToken);
	Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token);
	IAsyncEnumerable<(string, long)> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken);
	Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken);
}
