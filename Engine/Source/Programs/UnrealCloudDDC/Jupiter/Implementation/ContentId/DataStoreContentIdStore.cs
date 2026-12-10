// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

namespace Jupiter.Implementation
{
	public class DataStoreContentIdStore : IContentIdStore
	{
		private readonly Tracer _tracer;
		private readonly INamespacePolicyResolver _policyResolver;
		private readonly IDataStoreTable<DataStoreCidRecord> _cidTable;

		public DataStoreContentIdStore(IDataStoreTableService tableService, Tracer tracer, INamespacePolicyResolver policyResolver)
		{
			_tracer = tracer;
			_policyResolver = policyResolver;
			_cidTable = tableService.GetTableByType<DataStoreCidRecord>();
		}

		public async Task PutAsync(NamespaceId ns, ContentId contentId, BlobId[] blobIdentifiers, ulong compressedSize, ulong rawSize, CancellationToken cancellationToken = default)
		{
			using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.cid_put");
			if (blobIdentifiers.Length != 1)
			{
				throw new NotImplementedException("Chunked blob identifiers not currently supported");
			}

			await _cidTable.InsertAsync(GetKeyspace(ns), CalculatePrefix(contentId), DataStoreCidRecord.GetPartitionKey(contentId), new DataStoreCidRecord(blobIdentifiers.First()) { Weight = (int)Math.Min(compressedSize, (ulong)Int32.MaxValue) }, isFinalized: true, cancellationToken: cancellationToken);
			//await _cidTable.InsertAsync(ns, CalculatePrefix(contentId), new DataStoreCidRecord(blobIdentifiers.First(), contentId, uncompressedSize: rawSize, compressedSize: compressedSize), isFinalized: true, cancellationToken: cancellationToken);
		}

		public async IAsyncEnumerable<ContentIdMapping> GetContentIdMappingsAsync(NamespaceId ns, ContentId contentId, [EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.cid_list");
			DataStoreRecordView value;
			try
			{
				value = await _cidTable.FindAsync(GetKeyspace(ns), CalculatePrefix(contentId), DataStoreCidRecord.GetPartitionKey(contentId), consistentRead: true, throwOnIncompleteState: true, cancellationToken: cancellationToken);
			}
			catch (Exception exception) when (exception is RemoteServiceException or PartitionStateIncompleteException)
			{
				throw new ContentIdStoreUnavailableException("Error reading the DataStore content-ID mapping.", exception);
			}

			if (!value.Found)
			{
				yield break;
			}

			value.AsObject(out DataStoreCidRecord record);
			// Older records did not store compressed size; an unknown weight must not outrank a known one.
			yield return new ContentIdMapping(record.Weight > 0 ? record.Weight : Int32.MaxValue, [BlobId.FromIoHash(record.Blob)]);
		}

		private static string CalculatePrefix(ContentId id)
		{
			return StringUtils.FormatAsHexLowerString(id.HashData.AsSpan()[0..1]);
		}

		private KeyspaceId GetKeyspace(NamespaceId ns)
		{
			string storagePool = _policyResolver.GetPoliciesForNs(ns).StoragePool;
			if (string.IsNullOrEmpty(storagePool))
			{
				storagePool = NamespacePolicy.DefaultStoragePoolName;
			}

			return KeyspaceId.FromStoragePool(storagePool);
		}
	}

	internal record struct DataStoreCidRecord : IDataStoreTableObject<DataStoreCidRecord>
	{
		public IoHash Blob { get; set; }

		public int Weight { get; set; }

		public DataStoreCidRecord(BlobId blob)
		{
			Blob = blob.AsIoHash();
		}

		public static DataStorePartitionKey GetPartitionKey(ContentId cid)
		{
			return new DataStorePartitionKey(StringUtils.ToHashFromHexString(cid.ToString()));
		}

		public static DataStorePartitionKey? MaybeGetPartitionKey(ContentId? cid)
		{
			if (cid == null)
			{
				return null;
			}
			return new DataStorePartitionKey(StringUtils.ToHashFromHexString(cid.ToString()));
		}

		public const int SerializedLength = 20 + 4;

		public static DataStoreMergeCapabilities MergeCapabilities => DataStoreMergeCapabilities.InsertOnly;

		public static DataStoreMergeResult<DataStoreCidRecord> Merge(DataStoreCidRecord? resident, DataStoreCidRecord incoming)
			=> resident is { } current ? new(current, false) : new(incoming, true);

		public static byte[] Serialize(DataStoreCidRecord self)
		{
			byte[] payload = new byte[SerializedLength];
			MemoryWriter writer = new MemoryWriter(payload);

			writer.WriteFixedLengthBytes(self.Blob.ToByteArray());
			writer.WriteInt32(self.Weight);

			return payload;
		}

		public static void Deserialize(byte[] payload, out DataStoreCidRecord record)
		{
			Deserialize(payload.AsSpan(), out record);
		}

		public static void Deserialize(ReadOnlySpan<byte> payload, out DataStoreCidRecord record)
		{
			if (payload.Length != SerializedLength)
			{
				throw new InvalidDataException("Invalid serialized CID record length.");
			}
			BlobId hash = new BlobId(payload[..20].ToArray());
			int weight = BinaryPrimitives.ReadInt32LittleEndian(payload.Slice(20, 4));

			record = new DataStoreCidRecord(hash) {Weight = weight};
		}

		public static bool HasSortKey()
		{
			return false;
		}

		public static byte[] GetSortKey(DataStoreCidRecord self)
		{
			return BitConverter.GetBytes(self.Weight);
		}
	}
}
