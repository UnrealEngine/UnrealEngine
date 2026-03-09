// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;

namespace Jupiter.Implementation
{
	public class DataStoreReferencesStore : IReferencesStore
	{
		private readonly INamespacePolicyResolver _namespacePolicyResolver;
		private readonly DataStoreTable<DataStoreRefRecord> _refTable;

		public DataStoreReferencesStore(IDataStoreTableService tableService, INamespacePolicyResolver namespacePolicyResolver)
		{
			_namespacePolicyResolver = namespacePolicyResolver;
			_refTable = tableService.GetTableByType<DataStoreRefRecord>();
		}

		public async Task<RefRecord> GetAsync(NamespaceId ns, BucketId bucket, RefId key, IReferencesStore.FieldFlags fieldFlags, IReferencesStore.OperationFlags opFlags, CancellationToken cancellationToken = default)
		{
			(DataStoreRefRecord? record, DataStorePartitionValue? partitionValue) = await _refTable.FindValueAsync(GetKeyspace(ns), bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), cancellationToken);

			if (record == null || partitionValue == null)
			{
				throw new RefNotFoundException(ns, bucket, key);
			}
			return record.ToRefRecord(ns, bucket, key, partitionValue.IsFinalized, fieldFlags);
		}

		public async Task PutAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, byte[] blob, bool isFinalized, bool allowOverwrite = false, CancellationToken cancellationToken = default)
		{
			NamespacePolicy policy = _namespacePolicyResolver.GetPoliciesForNs(ns);
			bool allowOverwrites = policy.AllowOverwritesOfRefs || allowOverwrite;

			KeyspaceId keyspace = GetKeyspace(ns);
			(DataStoreRefRecord? oldRecord, DataStorePartitionValue? partitionValue) = await _refTable.FindValueAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), cancellationToken);
			if (!allowOverwrites)
			{
				if (oldRecord != null && partitionValue != null)
				{
					if (!oldRecord.BlobHash.Equals(blobHash.AsIoHash()))
					{
						// blob was not the same, e.g. we attempted to change the value, this is not allowed
						throw new RefAlreadyExistsException(ns, bucket, key, oldRecord.ToRefRecord(ns, bucket, key, isFinalized: partitionValue.IsFinalized));
					}
				}
			}

			await _refTable.InsertAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), new DataStoreRefRecord(blobHash, blob), isFinalized, cancellationToken);
		}

		public async Task FinalizeAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobIdentifier, CancellationToken cancellationToken = default)
		{
			KeyspaceId keyspace = GetKeyspace(ns);
			DataStoreRefRecord? record = await _refTable.FindAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), cancellationToken);
			if (record == null)
			{
				throw new Exception("record not available when finalizing");
			}

			await _refTable.InsertAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), record, true, cancellationToken);
		}

		public Task<DateTime?> GetLastAccessTimeAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken = default)
		{
			// we do not track last access time
			return Task.FromResult((DateTime?)null);
		}

		public Task UpdateLastAccessTimeAsync(NamespaceId ns, BucketId bucket, RefId key, DateTime newLastAccessTime, CancellationToken cancellationToken = default)
		{
			// no op - we do not track last access time
			return Task.CompletedTask;
		}

		public async IAsyncEnumerable<(NamespaceId, BucketId, RefId, DateTime)> GetRecordsAsync([EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			foreach (KeyspaceId keyspace in _refTable.GetKeyspacesAsync(cancellationToken))
			{
				NamespaceId ns = keyspace.ToNamespaceId();
				foreach (string prefix in _refTable.GetPrefixesForNamespaceAsync(GetKeyspace(ns), cancellationToken))
				{
					BucketId bucket = new BucketId(prefix);
					await foreach ((DataStorePartitionKey key, DataStoreRefRecord _) in _refTable.EnumerateRecordsAsync(GetKeyspace(ns), prefix, cancellationToken))
					{
						yield return (ns, bucket, new RefId(key.Bytes), DateTime.MinValue);
					}
				}
			}
		}

		public async IAsyncEnumerable<(NamespaceId, BucketId, RefId)> GetRecordsWithoutAccessTimeAsync([EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			foreach (KeyspaceId keyspace in _refTable.GetKeyspacesAsync(cancellationToken))
			{
				NamespaceId ns = keyspace.ToNamespaceId();
				foreach (string prefix in _refTable.GetPrefixesForNamespaceAsync(GetKeyspace(ns), cancellationToken))
				{
					BucketId bucket = new BucketId(prefix);
					await foreach((DataStorePartitionKey key, DataStoreRefRecord _) in _refTable.EnumerateRecordsAsync(keyspace, prefix, cancellationToken))
					{
						yield return (ns, bucket, new RefId(key.Bytes));
					}
				}
			}
		}

		public IAsyncEnumerable<NamespaceId> GetNamespacesAsync(CancellationToken cancellationToken = default)
		{
			return _refTable.GetKeyspacesAsync(cancellationToken).Select(k => k.ToNamespaceId()).ToAsyncEnumerable();
		}

		public IAsyncEnumerable<BucketId> GetBucketsAsync(NamespaceId ns, CancellationToken cancellationToken = default)
		{
			return _refTable.GetPrefixesForNamespaceAsync(GetKeyspace(ns), cancellationToken).Select(p => new BucketId(p)).ToAsyncEnumerable();
		}

		public async Task<bool> DeleteAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken = default)
		{
			await _refTable.DeleteAsync(GetKeyspace(ns), bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), cancellationToken);

			return true;
		}

		public async Task<long> DropNamespaceAsync(NamespaceId ns, CancellationToken cancellationToken = default)
		{
			return await _refTable.DropKeyspaceAsync(GetKeyspace(ns), cancellationToken);
		}

		public Task<long> DeleteBucketAsync(NamespaceId ns, BucketId bucket, CancellationToken cancellationToken = default)
		{
			return _refTable.DropPrefixAsync(GetKeyspace(ns), bucket.ToString(), cancellationToken);
		}

		public async Task UpdateTTL(NamespaceId ns, BucketId bucket, RefId refId, uint ttl, CancellationToken cancellationToken = default)
		{
			throw new NotImplementedException();
		}

		public Task CleanupTrackedStateAsync()
		{
			return Task.CompletedTask;
		}

		private static KeyspaceId GetKeyspace(NamespaceId ns)
		{
			return KeyspaceId.FromNamespace(ns);
		}
	}

	internal class DataStoreRefRecord
	{
		[CbField("h")]
		public IoHash? BlobHash { get; set; }

		[CbField("b")]
		public byte[] Blob { get; set; }

		public DataStoreRefRecord(BlobId blobHash, byte[] blob)
		{
			BlobHash = blobHash.AsIoHash();
			Blob = blob;
		}

		// used by cb serialization
		public DataStoreRefRecord()
		{
			BlobHash = null!;
			Blob = null!;
		}

		public static DataStorePartitionKey GetPartitionKey(RefId refId)
		{
			return new DataStorePartitionKey(StringUtils.ToHashFromHexString(refId.ToString()!));
		}

		public static DataStorePartitionKey? MaybeGetPartitionKey(RefId? refId)
		{
			if (refId == null)
			{
				return null;
			}
			return new DataStorePartitionKey(StringUtils.ToHashFromHexString(refId.ToString()!));
		}

		public RefRecord ToRefRecord(NamespaceId ns, BucketId bucket, RefId key, bool isFinalized, IReferencesStore.FieldFlags fieldFlags = IReferencesStore.FieldFlags.All)
		{
			RefRecord record = new RefRecord(ns, bucket,key, DateTime.Now, Blob, BlobId.FromIoHash(BlobHash!.Value), isFinalized: isFinalized);

			if (!fieldFlags.HasFlag(IReferencesStore.FieldFlags.IncludePayload))
			{
				record.InlinePayload = null;
			}
			return record;
		}
	}
}
