// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation;

public class DataStoreReferencesStore : IReferencesStore
{
	private static readonly Counter<long> s_putOutcomes = DataStoreTelemetry.Meter.CreateCounter<long>(
		"datastore.ref_put.outcomes", description: "Ref Put completions by admission outcome; equal content may still require a lifetime refresh.");
	private readonly Tracer _tracer;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly INamespacePolicyResolver _namespacePolicyResolver;
	private readonly IDataStoreTable<DataStoreRefRecord> _refTable;
	private readonly IDataStoreTableService _tableService;

	public DataStoreReferencesStore(IDataStoreTableService tableService, Tracer tracer, INamespacePolicyResolver namespacePolicyResolver, IOptionsMonitor<DataStoreSettings> settings)
	{
		_settings = settings;
		_tracer = tracer;
		_namespacePolicyResolver = namespacePolicyResolver;
		_refTable = tableService.GetTableByType<DataStoreRefRecord>();
		_tableService = tableService;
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
		DataStoreRecordView result = await _refTable.FindAsync(GetKeyspace(ns), bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key),
			consistentRead, throwOnIncompleteState, fieldFlags.HasFlag(IReferencesStore.FieldFlags.IncludePayload), cancellationToken: cancellationToken);
		if (!result.Found)
		{
			return null;
		}
		if (result.Payload == null)
		{
			DataStoreRefRecord metadataRecord = DataStoreRefRecord.DeserializeMetadata(result.Header.Span, result.SerializedLength);
			return metadataRecord.ToRefRecord(ns, bucket, key, result.IsFinalized, fieldFlags);
		}
		result.AsObject(out DataStoreRefRecord record);
		return record.ToRefRecord(ns, bucket, key, result.IsFinalized, fieldFlags);
	}

	public async Task PutAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, byte[] blob, bool isFinalized, bool allowOverwrite = false, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_put");
		string outcome = "error";
		try
		{
			NamespacePolicy policy = _namespacePolicyResolver.GetPoliciesForNs(ns);
			bool allowOverwrites = policy.AllowOverwritesOfRefs || allowOverwrite;
			bool nativeWrites = _settings.CurrentValue.RefMergeWritesEnabled;
			scope.SetAttribute("request_allow_overwrite", allowOverwrite)
				.SetAttribute("namespace_allow_overwrite", policy.AllowOverwritesOfRefs)
				.SetAttribute("native_writes", nativeWrites);

			KeyspaceId keyspace = GetKeyspace(ns);
			DataStorePartitionKey partitionKey = DataStoreRefRecord.GetPartitionKey(key);
			DataStoreRecordView partitionValue = await _refTable.FindAsync(keyspace, bucket.ToString(), partitionKey,
				consistentRead: true, throwOnIncompleteState: nativeWrites, refresh: !nativeWrites, cancellationToken: cancellationToken);
			if (partitionValue.Found)
			{
				partitionValue.AsObject(out DataStoreRefRecord oldRecord);
				bool equalContent = oldRecord.BlobHash.Equals(blobHash.AsIoHash());
				scope.SetAttribute("equal_content", equalContent)
					.SetAttribute("existing_finalized", partitionValue.IsFinalized)
					.SetAttribute("existing_native", !oldRecord.Metadata.IsLegacy);
				if (!equalContent && !allowOverwrites)
				{
					outcome = "conflict";
					throw new RefAlreadyExistsException(ns, bucket, key, oldRecord.ToRefRecord(ns, bucket, key, isFinalized: partitionValue.IsFinalized));
				}
				if (nativeWrites && equalContent && partitionValue.IsFinalized && !oldRecord.Metadata.IsLegacy && !oldRecord.Metadata.IsDeleted)
				{
					// Identical finalized Puts use the existing mutation; freshness never outranks a newer content mutation.
					// Refresh resolves current state under its mutation gate instead of reinserting this snapshot.
					if (await _refTable.EnsureRefreshAsync(keyspace, bucket.ToString(), partitionKey, onRequestPath: true, cancellationToken))
					{
						outcome = "equal_content";
						return;
					}
					// A rebuild may remove the reuse candidate; admit the incoming Put as a new record.
					partitionValue = default;
				}
			}

			DataStoreRefRecord record = new DataStoreRefRecord(blobHash, blob);
			if (nativeWrites)
			{
				record.Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: isFinalized);
				record = DataStoreRefRecord.WithFinalization(record, partitionValue.IsFinalized);
			}
			await _refTable.InsertAsync(keyspace, bucket.ToString(), partitionKey, record, isFinalized, cancellationToken);
			outcome = "put";
		}
		catch (OperationCanceledException)
		{
			outcome = "canceled";
			throw;
		}
		finally
		{
			scope.SetAttribute("outcome", outcome);
			s_putOutcomes.Add(1, new KeyValuePair<string, object?>("outcome", outcome));
		}
	}

	public async Task<RefWriteResult> FinalizeAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobIdentifier, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_finalize");
		KeyspaceId keyspace = GetKeyspace(ns);
		DataStoreRecordView value = await _refTable.FindAsync(keyspace, bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), consistentRead: true, cancellationToken: cancellationToken);
		if (!value.Found)
		{
			throw new Exception("value not available when finalizing");
		}

		value.AsObject(out DataStoreRefRecord record);
		if (record.BlobHash != blobIdentifier.AsIoHash())
		{
			throw new ObjectHashMismatchException(ns, bucket, key, blobIdentifier, BlobId.FromIoHash(record.BlobHash));
		}
		if (_settings.CurrentValue.RefMergeWritesEnabled)
		{
			record.Metadata = record.Metadata with { IsFinalized = true };
		}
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
		foreach (KeyspaceId keyspace in LocalTable.GetKeyspacesAsync(cancellationToken))
		{
			NamespaceId ns = keyspace.ToNamespaceId();
			foreach (string prefix in LocalTable.GetPrefixesForNamespaceAsync(GetKeyspace(ns), cancellationToken))
			{
				BucketId bucket = new BucketId(prefix);
				await foreach (DataStorePartitionKey key in LocalTable.EnumerateKeysAsync(GetKeyspace(ns), prefix, cancellationToken))
				{
					yield return (ns, bucket, new RefId(key.ToByteArray()), DateTime.MinValue);
				}
			}
		}
	}

	public async IAsyncEnumerable<(NamespaceId, BucketId, RefId)> GetRecordsWithoutAccessTimeAsync([EnumeratorCancellation] CancellationToken cancellationToken = default)
	{
		foreach (KeyspaceId keyspace in LocalTable.GetKeyspacesAsync(cancellationToken))
		{
			NamespaceId ns = keyspace.ToNamespaceId();
			foreach (string prefix in LocalTable.GetPrefixesForNamespaceAsync(GetKeyspace(ns), cancellationToken))
			{
				BucketId bucket = new BucketId(prefix);
				await foreach (DataStorePartitionKey key in LocalTable.EnumerateKeysAsync(keyspace, prefix, cancellationToken))
				{
					yield return (ns, bucket, new RefId(key.ToByteArray()));
				}
			}
		}
	}

	public IAsyncEnumerable<NamespaceId> GetNamespacesAsync(CancellationToken cancellationToken = default)
	{
		return LocalTable.GetKeyspacesAsync(cancellationToken).Select(k => k.ToNamespaceId()).ToAsyncEnumerable();
	}

	public IAsyncEnumerable<BucketId> GetBucketsAsync(NamespaceId ns, CancellationToken cancellationToken = default)
	{
		return LocalTable.GetPrefixesForNamespaceAsync(GetKeyspace(ns), cancellationToken).Select(p => new BucketId(p)).ToAsyncEnumerable();
	}

	public async Task<bool> DeleteAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_delete");
		if (_settings.CurrentValue.RefMergeWritesEnabled)
		{
			DataStoreRefRecord tombstone = new DataStoreRefRecord
			{
				Blob = Array.Empty<byte>(),
				Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isDeleted: true),
			};
			await _refTable.InsertAsync(GetKeyspace(ns), bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), tombstone, false, cancellationToken);
		}
		else
		{
			await _refTable.DeleteAsync(GetKeyspace(ns), bucket.ToString(), DataStoreRefRecord.GetPartitionKey(key), cancellationToken);
		}

		return true;
	}

	public async Task<long> DropNamespaceAsync(NamespaceId ns, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_drop_namespace");
		return await LocalTable.DropKeyspaceAsync(GetKeyspace(ns), cancellationToken);
	}

	public async Task<long> DeleteBucketAsync(NamespaceId ns, BucketId bucket, CancellationToken cancellationToken = default)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.ref_drop_bucket");
		return await LocalTable.DropPrefixAsync(GetKeyspace(ns), bucket.ToString(), cancellationToken);
	}

	public Task UpdateTTL(NamespaceId ns, BucketId bucket, RefId refId, uint ttl, CancellationToken cancellationToken = default)
	{
		throw new NotImplementedException();
	}

	public Task CleanupTrackedStateAsync()
	{
		return Task.CompletedTask;
	}

	private DataStoreTable<DataStoreRefRecord> LocalTable => _tableService.GetLocalTableByType<DataStoreRefRecord>();

	private static KeyspaceId GetKeyspace(NamespaceId ns)
	{
		return KeyspaceId.FromNamespace(ns);
	}
}

internal record struct DataStoreRefRecord : IDataStoreTableObject<DataStoreRefRecord>
{
	public static DataStoreMergeCapabilities MergeCapabilities => DataStoreMergeCapabilities.Mutation | DataStoreMergeCapabilities.Freshness | DataStoreMergeCapabilities.StickyFinalization;

	private const int HashLength = 20;
	private const int LegacyHeaderLength = HashLength + sizeof(int);
	private const int VersionedHeaderLength = LegacyHeaderLength + DataStoreMergeMetadata.SerializedLength;
	// Keep merge metadata in the paged record; ordinary hash/length lookups retain only the legacy prefix.
	public static int PayloadHeaderLength => LegacyHeaderLength;

	private DataStoreMergeMetadata? _metadata;
	private bool _legacyFinalized;
	private bool _mergeMetadataIsPaged;
	private int? _projectedPayloadLength;

	public DataStoreMergeMetadata Metadata
	{
		get => _mergeMetadataIsPaged
			? throw new InvalidOperationException("Load the paged Ref record before accessing merge metadata.")
			: _metadata ?? DataStoreMergeMetadata.FromLegacy(false, _legacyFinalized);
		set
		{
			_metadata = value;
			_mergeMetadataIsPaged = false;
		}
	}

	public static (bool IsDeleted, bool IsFinalized) ReadStorageState(ReadOnlySpan<byte> payload, bool legacyFinalized)
	{
		if (payload.IsEmpty)
		{
			return (true, false);
		}
		DataStoreRefRecord record = DeserializeMetadata(payload, payload.Length);
		return record._metadata is { } metadata ? (metadata.IsDeleted, metadata.IsFinalized) : (false, legacyFinalized);
	}

	public static bool MergeOnWrite(DataStoreRefRecord record) => record._metadata.HasValue;

	public static bool MayContainTombstone(long serializedLength)
		// Only an empty native record can be a tombstone. Its full record is just 46 bytes.
		=> serializedLength == VersionedHeaderLength;

	public static DataStoreRefRecord WithStorageState(DataStoreRefRecord record, bool isFinalized)
	{
		record._legacyFinalized = isFinalized;
		return record;
	}

	public static DataStoreRefRecord WithFinalization(DataStoreRefRecord record, bool isFinalized)
	{
		if (record._metadata.HasValue)
		{
			record.Metadata = record.Metadata with { IsFinalized = !record.Metadata.IsDeleted && (record.Metadata.IsFinalized || isFinalized) };
		}
		return record;
	}

	public static DataStoreRefRecord Refresh(DataStoreRefRecord record, DateTime utcNow, bool nativeWrites)
	{
		if (nativeWrites || record._metadata.HasValue)
		{
			record.Metadata = record.Metadata.Refresh(utcNow);
		}
		return record;
	}

	static int IDataStoreTableObject<DataStoreRefRecord>.MergeHeaderLength => VersionedHeaderLength;
	static DataStoreRefRecord IDataStoreTableObject<DataStoreRefRecord>.ReadMergeHeader(ReadOnlySpan<byte> header, int serializedLength)
		=> DeserializeMetadata(header, serializedLength);
	static DataStoreMergeMetadata IDataStoreTableObject<DataStoreRefRecord>.GetMergeMetadata(DataStoreRefRecord record) => record.Metadata;
	static void IDataStoreTableObject<DataStoreRefRecord>.WriteMergeMetadata(Span<byte> header, DataStoreMergeMetadata metadata)
		=> metadata.Write(header[LegacyHeaderLength..]);
	static bool IDataStoreTableObject<DataStoreRefRecord>.MayHaveNativeMutation(ReadOnlySpan<byte> header)
		=> BinaryPrimitives.ReadInt32LittleEndian(header[HashLength..]) < 0;

	public static void ValidatePayloadHeader(ReadOnlySpan<byte> header, int serializedLength) => DeserializeMetadata(header, serializedLength);

	public static DataStoreRefRecord DeserializeMetadata(ReadOnlySpan<byte> header, int serializedLength)
	{
		if (serializedLength < LegacyHeaderLength || header.Length < LegacyHeaderLength)
		{
			throw new InvalidDataException("Invalid serialized Ref record header.");
		}
		int encodedLength = BinaryPrimitives.ReadInt32LittleEndian(header[HashLength..]);
		bool versioned = encodedLength < 0;
		int headerLength = versioned ? VersionedHeaderLength : LegacyHeaderLength;
		int payloadLength = versioned ? ~encodedLength : encodedLength;
		if (payloadLength != serializedLength - headerLength)
		{
			throw new InvalidDataException("Invalid serialized Ref record length.");
		}
		DataStoreRefRecord record = new DataStoreRefRecord
		{
			BlobHash = new IoHash(header[..HashLength]),
			Blob = Array.Empty<byte>(),
			_projectedPayloadLength = payloadLength,
			_mergeMetadataIsPaged = versioned,
		};
		if (versioned && header.Length >= VersionedHeaderLength)
		{
			record.Metadata = DataStoreMergeMetadata.Read(header[LegacyHeaderLength..]);
			record.ValidateMergeState();
		}
		return record;
	}

	public static string? GetImportWarning(DataStoreRefRecord record)
	{
		if (record.Blob.Length == 0)
		{
			return null;
		}
		IoHash computedHash = IoHash.Compute(record.Blob);
		return computedHash != record.BlobHash
			? $"Ref inline payload has hash {computedHash}, but its stored hash is {record.BlobHash} ({record.Blob.Length} bytes); preserving the source record."
			: null;
	}

	public static DataStoreMergeResult<DataStoreRefRecord> Merge(DataStoreRefRecord? resident, DataStoreRefRecord incoming)
	{
		incoming.ValidateMergeState();
		if (resident is not { } current)
		{
			return new DataStoreMergeResult<DataStoreRefRecord>(incoming, true);
		}
		current.ValidateMergeState();
		bool samePayload = current.Metadata.IsDeleted == incoming.Metadata.IsDeleted && current.BlobHash == incoming.BlobHash;
		DataStoreMergeMetadata merged = current.Metadata.Merge(incoming.Metadata, samePayload);
		DataStoreRefRecord selected = incoming.Metadata.MutationId.CompareTo(current.Metadata.MutationId) > 0 ? incoming : current;
		if (merged != selected.Metadata)
		{
			selected.Metadata = merged;
		}
		return new DataStoreMergeResult<DataStoreRefRecord>(selected, selected.BlobHash != current.BlobHash || selected.Metadata != current.Metadata);
	}

	private void ValidateMergeState()
	{
		Metadata.Validate();
		if (Metadata.IsDeleted && (BlobHash != default || (_projectedPayloadLength ?? Blob.Length) != 0))
		{
			throw new InvalidDataException("A Ref tombstone cannot contain a live payload.");
		}
	}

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
		self.ValidateMergeState();
		if (self._projectedPayloadLength.HasValue && self._projectedPayloadLength.Value != self.Blob.Length)
		{
			throw new InvalidOperationException("A Ref metadata projection must load its payload before serialization.");
		}
		int headerLength = self._metadata.HasValue ? VersionedHeaderLength : LegacyHeaderLength;
		byte[] payload = new byte[checked(headerLength + self.Blob.Length)];
		MemoryWriter writer = new MemoryWriter(payload);
		writer.WriteFixedLengthBytes(self.BlobHash.ToByteArray());
		// Legacy lengths are nonnegative, so their complement unambiguously marks a versioned record.
		writer.WriteInt32(self._metadata.HasValue ? ~self.Blob.Length : self.Blob.Length);
		if (self._metadata.HasValue)
		{
			self.Metadata.Write(payload.AsSpan(LegacyHeaderLength));
		}
		self.Blob.CopyTo(payload, headerLength);
		return payload;
	}

	public static void Deserialize(byte[] payload, out DataStoreRefRecord record)
	{
		if (payload.Length == 0)
		{
			// Empty legacy log entries have no record body or ordering information.
			record = new DataStoreRefRecord { Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.FromLegacy(true, false) };
			return;
		}
		record = DeserializeMetadata(payload, payload.Length);
		int headerLength = record._metadata.HasValue ? VersionedHeaderLength : LegacyHeaderLength;
		record.Blob = payload.AsSpan(headerLength).ToArray();
		record._projectedPayloadLength = null;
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
