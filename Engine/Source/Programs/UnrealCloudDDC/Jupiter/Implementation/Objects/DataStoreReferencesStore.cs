// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common;
using Jupiter.DataStore;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation;

public class DataStoreReferencesStore : IReferencesStore
{
	private readonly Tracer _tracer;
	private readonly INamespacePolicyResolver _namespacePolicyResolver;
	private readonly DataStoreTable<DataStoreRefRecord> _refTable;

	public DataStoreReferencesStore(IDataStoreTableService tableService, Tracer tracer, INamespacePolicyResolver namespacePolicyResolver)
	{
		_tracer = tracer;
		_namespacePolicyResolver = namespacePolicyResolver;
		_refTable = tableService.GetTableByType<DataStoreRefRecord>();
	}

	public async Task<RefRecord?> TryGetAsync(NamespaceId ns, BucketId bucket, RefId key, IReferencesStore.FieldFlags fieldFlags, IReferencesStore.OperationFlags opFlags, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_get");
		//bool consistentRead = opFlags.HasFlag(IReferencesStore.OperationFlags.BypassCache);
		// we always do consistent reads due make sure a ddc client can find its values in a different pod immediate
		// if we used something like sticky sessions instead we could avoid this and just make sure the same client hit the same pod
		bool consistentRead = true;
		// the caller can not afford a false miss, so let the partition raise instead of us turning that into
		// an ordinary miss below
		bool throwOnIncompleteState = opFlags.HasFlag(IReferencesStore.OperationFlags.ThrowOnIncompleteState);
		PartitionReadResult result = await _refTable.FindRecordAsync(GetKeyspace(ns), bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key),
			consistentRead, throwOnIncompleteState, fieldFlags.HasFlag(IReferencesStore.FieldFlags.IncludePayload), cancellationToken);
		if (result.Metadata is { } metadata)
		{
			DataStoreRefRecord metadataRecord = DataStoreRefRecord.DeserializeMetadata(metadata.Header.Span, metadata.PayloadLength);
			return metadataRecord.ToRefRecord(ns, bucket, key, metadata.IsFinalized, fieldFlags);
		}
		DataStorePartitionValue? value = result.Value;

		if (value == null)
		{
			return null;
		}
		value.Value.AsObject(out DataStoreRefRecord record);
		return record.ToRefRecord(ns, bucket, key, value.Value.IsFinalized, fieldFlags);
	}

	public async Task PutAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, byte[] blob, bool isFinalized, bool allowOverwrite = false, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_put");
		NamespacePolicy policy = _namespacePolicyResolver.GetPoliciesForNs(ns);
		bool allowOverwrites = policy.AllowOverwritesOfRefs || allowOverwrite;

		KeyspaceId keyspace = GetKeyspace(ns);
		DataStorePartitionValue? partitionValue = await _refTable.FindAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), consistentRead: true, cancellationToken: cancellationToken);
		if (!allowOverwrites)
		{
			if (partitionValue != null)
			{
				partitionValue.Value.AsObject(out DataStoreRefRecord oldRecord);
				if (!oldRecord.BlobHash.Equals(blobHash.AsIoHash()))
				{
					// blob was not the same, e.g. we attempted to change the value, this is not allowed
					throw new RefAlreadyExistsException(ns, bucket, key, oldRecord.ToRefRecord(ns, bucket, key, isFinalized: partitionValue.Value.IsFinalized));
				}
			}
		}

		await _refTable.InsertAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), new DataStoreRefRecord(blobHash, blob), isFinalized, cancellationToken);
	}

	public async Task<RefWriteResult> FinalizeAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobIdentifier, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_finalize");
		KeyspaceId keyspace = GetKeyspace(ns);
		DataStorePartitionValue? value = await _refTable.FindAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), consistentRead: true, cancellationToken: cancellationToken);
		if (value == null)
		{
			throw new Exception("value not available when finalizing");
		}

		value.Value.AsObject(out DataStoreRefRecord record);
		await _refTable.InsertAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), record, true, cancellationToken);
		return RefWriteResult.Complete;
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
				await foreach (DataStorePartitionKey key in _refTable.EnumerateKeysAsync(GetKeyspace(ns), prefix, cancellationToken))
				{
					yield return (ns, bucket, new RefId(key.ToByteArray()), DateTime.MinValue);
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
				await foreach (DataStorePartitionKey key in _refTable.EnumerateKeysAsync(keyspace, prefix, cancellationToken))
				{
					yield return (ns, bucket, new RefId(key.ToByteArray()));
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
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_delete");
		await _refTable.DeleteAsync(GetKeyspace(ns), bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), cancellationToken);

		return true;
	}

	public async Task<long> DropNamespaceAsync(NamespaceId ns, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_drop_namespace");
		return await _refTable.DropKeyspaceAsync(GetKeyspace(ns), cancellationToken);
	}

	public async Task<long> DeleteBucketAsync(NamespaceId ns, BucketId bucket, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_drop_bucket");
		return await _refTable.DropPrefixAsync(GetKeyspace(ns), bucket.ToString(), cancellationToken);
	}

	public Task UpdateTTL(NamespaceId ns, BucketId bucket, RefId refId, uint ttl, CancellationToken cancellationToken = default)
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

internal record struct DataStoreRefRecord : IDataStoreTableObject<DataStoreRefRecord>
{
	private const int HashLength = 20;
	public static int PayloadHeaderLength => HashLength + sizeof(int);

	public static void ValidatePayloadHeader(ReadOnlySpan<byte> header, int serializedLength) => ReadHeader(header, serializedLength);

	private static IoHash ReadHeader(ReadOnlySpan<byte> header, int serializedLength)
	{
		if (serializedLength < PayloadHeaderLength || header.Length < PayloadHeaderLength
			|| BinaryPrimitives.ReadInt32LittleEndian(header[HashLength..]) != serializedLength - PayloadHeaderLength)
		{
			throw new InvalidDataException("Invalid serialized Ref record header.");
		}
		return new IoHash(header[..HashLength]);
	}

	public static DataStoreRefRecord DeserializeMetadata(ReadOnlySpan<byte> header, int serializedLength)
		=> new() { BlobHash = ReadHeader(header, serializedLength), Blob = Array.Empty<byte>() };

	public IoHash BlobHash { get; set; }

	public byte[] Blob { get; set; }

	public DataStoreRefRecord(BlobId blobHash, byte[] blob)
	{
		BlobHash = blobHash.AsIoHash();
		Blob = blob;
	}

	public static DataStorePartitionKey GetPartitionKey(RefId refId)
	{
		return new DataStorePartitionKey(StringUtils.ToHashFromHexString(refId.ToString()));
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
		RefRecord record = new RefRecord(ns, bucket,key, DateTime.Now, Blob, BlobId.FromIoHash(BlobHash), isFinalized: isFinalized);

		if (!fieldFlags.HasFlag(IReferencesStore.FieldFlags.IncludePayload))
		{
			record.InlinePayload = null;
		}
		return record;
	}

	public static byte[] Serialize(DataStoreRefRecord self)
	{
		byte[] payload = new byte[PayloadHeaderLength + self.Blob.Length];
		MemoryWriter writer = new MemoryWriter(payload);

		writer.WriteFixedLengthBytes(self.BlobHash.ToByteArray().AsSpan()[..HashLength]);
		writer.WriteInt32(self.Blob.Length);
		writer.WriteFixedLengthBytes(self.Blob);

		return payload;
	}

	public static void Deserialize(byte[] payload, out DataStoreRefRecord record)
	{
		record = new DataStoreRefRecord
		{
			BlobHash = ReadHeader(payload, payload.Length),
			Blob = payload.AsSpan(PayloadHeaderLength).ToArray(),
		};
	}

	public static bool HasSortKey()
	{
		return false;
	}

	public static byte[] GetSortKey(DataStoreRefRecord self)
	{
		return null!;
	}
}