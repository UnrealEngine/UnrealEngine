// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;

namespace Jupiter.FunctionalTests.Replication
{
	/// <summary>
	/// An in-memory <see cref="IDataStoreObjectStore"/> used by the data store replication tests so they do not need a
	/// real S3/minio backend. Segments are keyed by their full remote path (which already embeds the keyspace).
	/// </summary>
	public sealed class InMemoryDataStoreObjectStore : IDataStoreObjectStore
	{
		private readonly ConcurrentDictionary<string, byte[]> _files = new ConcurrentDictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);

		/// <summary>Remote paths that have been written via PutFileAsync</summary>
		public ConcurrentBag<string> StoredPaths { get; } = new ConcurrentBag<string>();
		/// <summary>Remote paths that have been successfully fetched via GetFileAsync</summary>
		public ConcurrentBag<string> FetchedPaths { get; } = new ConcurrentBag<string>();

		public void Seed(string remotePath, byte[] data)
		{
			_files[remotePath] = data;
		}

		public bool Contains(string remotePath) => _files.ContainsKey(remotePath);

		public async Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken)
		{
			_files[remotePath] = await File.ReadAllBytesAsync(localPath.FullName, cancellationToken);
			StoredPaths.Add(remotePath);
		}

		public async Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token)
		{
			if (!_files.TryGetValue(remotePath, out byte[]? data))
			{
				return false;
			}

			localFile.Directory?.Create();
			await File.WriteAllBytesAsync(localFile.FullName, data, token);
			FetchedPaths.Add(remotePath);
			return true;
		}

		public async IAsyncEnumerable<DataStoreFile> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			foreach (KeyValuePair<string, byte[]> pair in _files)
			{
				if (pair.Key.StartsWith(remotePath, StringComparison.OrdinalIgnoreCase))
				{
					string fileName = pair.Key.Substring(pair.Key.LastIndexOf('/') + 1);
					yield return new DataStoreFile(fileName, pair.Value.LongLength, DateTime.UtcNow);
				}
			}

			await Task.CompletedTask;
		}

		public async IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(TableType typeName, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			string marker = $"Objects/{typeName}/";
			HashSet<(string, string)> seen = new HashSet<(string, string)>();
			foreach (string key in _files.Keys)
			{
				int idx = key.IndexOf(marker, StringComparison.OrdinalIgnoreCase);
				if (idx < 0)
				{
					continue;
				}

				// remainder is {keyspace}/{prefix}/{file}
				string remainder = key.Substring(idx + marker.Length);
				string[] parts = remainder.Split('/');
				if (parts.Length < 3)
				{
					continue;
				}

				if (seen.Add((parts[0], parts[1])))
				{
					yield return (new KeyspaceId(parts[0]), parts[1]);
				}
			}

			await Task.CompletedTask;
		}

		public async IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumerateReplicationPrefixesAsync(TableType typeName, KeyspaceId? selectedKeyspace, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			await foreach ((KeyspaceId keyspace, string prefix) in EnumeratePrefixesAsync(typeName, cancellationToken))
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (!selectedKeyspace.HasValue || keyspace == selectedKeyspace.Value)
				{
					yield return (keyspace, prefix);
				}
			}
		}

		public Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken)
		{
			foreach (string key in _files.Keys.Where(k => k.StartsWith(remotePath, StringComparison.OrdinalIgnoreCase)).ToList())
			{
				_files.TryRemove(key, out _);
			}

			return Task.CompletedTask;
		}
	}

	public static class TestWait
	{
		/// <summary>
		/// Polls <paramref name="condition"/> until it returns true or the timeout elapses. Used to wait for the
		/// asynchronous, event-driven segment download + hydration that the replicator triggers by publishing an event.
		/// Returns true if the condition was met within the timeout.
		/// </summary>
		public static async Task<bool> UntilAsync(Func<bool> condition, TimeSpan timeout)
		{
			DateTime deadline = DateTime.UtcNow + timeout;
			while (DateTime.UtcNow < deadline)
			{
				if (condition())
				{
					return true;
				}

				await Task.Delay(50);
			}

			return condition();
		}
	}

	public static class DataStoreSegmentTestData
	{
		public static byte[] CreateRecordSegmentBytes(DataStorePartitionKey key, byte[] payload)
		{
			using MemoryStream stream = new();
			new CbObjectStreamHeader().WriteToStream(stream);
			using BinaryWriter writer = new(stream);
			writer.Write(key.ToByteArray());
			writer.Write(payload.Length);
			writer.Write(payload);
			return stream.ToArray();
		}

		/// <summary>
		/// Builds the bytes of a valid but empty data store segment - just the stream header with no entries. This
		/// hydrates cleanly to zero records which is all the replication tests need.
		/// </summary>
		public static byte[] CreateEmptySegmentBytes()
		{
			using MemoryStream ms = new MemoryStream();
			new CbObjectStreamHeader().WriteToStream(ms);
			return ms.ToArray();
		}
	}
}
