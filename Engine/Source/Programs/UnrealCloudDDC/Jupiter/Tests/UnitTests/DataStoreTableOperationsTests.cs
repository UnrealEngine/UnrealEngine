// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreTableOperationsTests
{
	private static readonly NamespaceId s_namespace = new NamespaceId("operation-tests");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_ref = RefId.FromName("record");
	private static readonly Tracer s_tracer = TracerProvider.Default.GetTracer("table-operation-tests");

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RefProjectionPreservesFinalizationWithoutLocalTableAsync(bool finalized)
	{
		byte[] blob = [1, 2, 3];
		BlobId hash = BlobId.FromBlob(blob);
		byte[] serialized = DataStoreRefRecord.Serialize(new DataStoreRefRecord(hash, blob));
		OperationTable<DataStoreRefRecord> table = new OperationTable<DataStoreRefRecord>
		{
			Result = DataStoreRecordView.FromMetadata(serialized.AsMemory(0, DataStoreRefRecord.PayloadHeaderLength), serialized.Length, finalized),
		};
		Mock<IDataStoreTableService> tables = Tables(table);
		DataStoreReferencesStore refs = new DataStoreReferencesStore(tables.Object, s_tracer, Policy(""), Options(new DataStoreSettings()));
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		RefRecord? found = await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None,
			IReferencesStore.OperationFlags.ThrowOnIncompleteState, cancellation.Token);
		Assert.IsNotNull(found);
		Assert.AreEqual(hash, found.BlobIdentifier);
		Assert.AreEqual(finalized, found.IsFinalized);
		Assert.IsNull(found.InlinePayload);
		Assert.IsTrue(table.ConsistentRead);
		Assert.IsTrue(table.ThrowOnIncompleteState);
		Assert.IsFalse(table.IncludePayload);
		Assert.AreEqual(cancellation.Token, table.CancellationToken);
		Assert.AreEqual(KeyspaceId.FromNamespace(s_namespace), table.Keyspace);
		Assert.AreEqual(s_bucket.ToString(), table.Prefix);
		Assert.AreEqual(DataStoreRefRecord.GetPartitionKey(s_ref), table.Key);
		Assert.ThrowsExactly<InvalidOperationException>(() => table.Result.AsObject(out DataStoreRefRecord _));

		table.Result = default;
		Assert.IsNull(await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		tables.Verify(t => t.GetLocalTableByType<DataStoreRefRecord>(), Times.Never);
	}

	[TestMethod]
	public async Task RefFinalizeRetainsNativeMutationAndLegacyStorageStateAsync()
	{
		byte[] blob = [4, 5, 6];
		BlobId hash = BlobId.FromBlob(blob);
		DataStoreRefRecord record = new DataStoreRefRecord(hash, blob);
		OperationTable<DataStoreRefRecord> table = new OperationTable<DataStoreRefRecord>
		{
			Result = DataStoreRecordView.FromPayload(DataStoreRefRecord.Serialize(record), true),
		};
		table.Result.AsObject(out DataStoreRefRecord legacy);
		Assert.IsTrue(legacy.Metadata.IsFinalized);
		record.Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow);
		table.Result = DataStoreRecordView.FromPayload(DataStoreRefRecord.Serialize(record), false);
		Mock<IDataStoreTableService> tables = Tables(table);
		DataStoreReferencesStore refs = new DataStoreReferencesStore(tables.Object, s_tracer, Policy(""), Options(new DataStoreSettings { RefMergeWritesEnabled = true }));
		await refs.FinalizeAsync(s_namespace, s_bucket, s_ref, hash);
		Assert.IsTrue(table.InsertedFinalized);
		Assert.AreEqual(record.Metadata with { IsFinalized = true }, table.Inserted.Metadata);
		CollectionAssert.AreEqual(blob, table.Inserted.Blob);
		tables.Verify(t => t.GetLocalTableByType<DataStoreRefRecord>(), Times.Never);
	}

	[TestMethod]
	public async Task IdenticalRefPutAwaitsForegroundRefreshWithoutLocalTableAsync()
	{
		byte[] blob = [4, 5, 6];
		BlobId hash = BlobId.FromBlob(blob);
		DataStoreRefRecord record = new DataStoreRefRecord(hash, blob)
		{
			Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true),
		};
		OperationTable<DataStoreRefRecord> table = new OperationTable<DataStoreRefRecord>
		{
			Result = DataStoreRecordView.FromPayload(DataStoreRefRecord.Serialize(record), true),
		};
		Mock<IDataStoreTableService> tables = Tables(table);
		DataStoreReferencesStore refs = new DataStoreReferencesStore(tables.Object, s_tracer, Policy(""), Options(new DataStoreSettings { RefMergeWritesEnabled = true }));
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		table.Refresh = completion.Task;
		Task put = refs.PutAsync(s_namespace, s_bucket, s_ref, hash, blob, false, cancellationToken: cancellation.Token);
		Assert.IsFalse(put.IsCompleted);
		Assert.AreEqual(1, table.Refreshes);
		Assert.IsTrue(table.OnRequestPath);
		Assert.IsTrue(table.ConsistentRead);
		Assert.IsTrue(table.ThrowOnIncompleteState);
		Assert.IsFalse(table.RefreshOnRead);
		Assert.AreEqual(cancellation.Token, table.CancellationToken);
		Assert.AreEqual(KeyspaceId.FromNamespace(s_namespace), table.Keyspace);
		Assert.AreEqual(s_bucket.ToString(), table.Prefix);
		Assert.AreEqual(DataStoreRefRecord.GetPartitionKey(s_ref), table.Key);
		Assert.AreEqual(cancellation.Token, table.RefreshCancellationToken);
		Assert.AreEqual(KeyspaceId.FromNamespace(s_namespace), table.RefreshKeyspace);
		Assert.AreEqual(s_bucket.ToString(), table.RefreshPrefix);
		Assert.AreEqual(DataStoreRefRecord.GetPartitionKey(s_ref), table.RefreshKey);
		completion.SetException(new IOException("Remote retention failed."));
		await Assert.ThrowsExactlyAsync<IOException>(() => put);
		table.Refresh = Task.CompletedTask;
		await refs.PutAsync(s_namespace, s_bucket, s_ref, hash, blob, false);
		Assert.AreEqual(2, table.Refreshes);
		Assert.AreEqual(0, table.Inserts);
		tables.Verify(t => t.GetLocalTableByType<DataStoreRefRecord>(), Times.Never);
	}

	[TestMethod]
	[DataRow("")]
	[DataRow("shared-pool")]
	public async Task BlobOperationsUseConfiguredPoolWithoutLocalTableAsync(string pool)
	{
		BlobId blob = BlobId.FromBlob([7, 8, 9]);
		OperationTable<DataStoreBlobRecord> table = new OperationTable<DataStoreBlobRecord>();
		Mock<IDataStoreTableService> tables = Tables(table);
		DataStoreBlobIndex index = new DataStoreBlobIndex(tables.Object, Policy(pool), s_tracer, Options(new JupiterSettings()));
		await index.AddBlobToIndexAsync(s_namespace, blob, 123);
		Assert.AreEqual(KeyspaceId.FromStoragePool(pool.Length == 0 ? NamespacePolicy.DefaultStoragePoolName : pool), table.Keyspace);
		Assert.AreEqual(DataStoreBlobIndex.CalculatePrefix(blob), table.Prefix);
		Assert.AreEqual(DataStoreBlobRecord.GetPartitionKey(blob), table.Key);
		Assert.AreEqual(123UL, table.Inserted.UncompressedSize);
		Assert.IsTrue(table.InsertedFinalized);
		Assert.IsFalse(await index.BlobExistsInRegionAsync(s_namespace, blob));
		table.Result = DataStoreRecordView.FromPayload(DataStoreBlobRecord.Serialize(table.Inserted), true);
		Assert.IsTrue(await index.BlobExistsInRegionAsync(s_namespace, blob));
		Assert.IsTrue(table.ConsistentRead);
		await index.RemoveBlobFromAllRegionsAsync(s_namespace, blob);
		Assert.AreEqual(1, table.Deletes);
		tables.Verify(t => t.GetLocalTableByType<DataStoreBlobRecord>(), Times.Never);
	}

	[TestMethod]
	[DataRow(0, Int32.MaxValue)]
	[DataRow(42, 42)]
	public async Task CidResolutionPreservesWeightsWithoutLocalTableAsync(int weight, int expected)
	{
		BlobId blob = BlobId.FromBlob([10, 11, 12]);
		ContentId cid = new ContentId("abcdef0123456789abcdef0123456789abcdef01");
		OperationTable<DataStoreCidRecord> table = new OperationTable<DataStoreCidRecord>();
		Mock<IDataStoreTableService> tables = Tables(table);
		DataStoreContentIdStore store = new DataStoreContentIdStore(tables.Object, s_tracer, Policy("shared-pool"));
		Assert.AreEqual(0, await store.GetContentIdMappingsAsync(s_namespace, cid).CountAsync());
		await store.PutAsync(s_namespace, cid, [blob], UInt64.MaxValue, 123);
		Assert.AreEqual(Int32.MaxValue, table.Inserted.Weight);
		Assert.AreEqual(KeyspaceId.FromStoragePool("shared-pool"), table.Keyspace);
		Assert.AreEqual("ab", table.Prefix);
		Assert.AreEqual(DataStoreCidRecord.GetPartitionKey(cid), table.Key);
		table.Result = DataStoreRecordView.FromPayload(DataStoreCidRecord.Serialize(new DataStoreCidRecord(blob) { Weight = weight }), true);
		ContentIdMapping mapping = await store.GetContentIdMappingsAsync(s_namespace, cid).SingleAsync();
		Assert.AreEqual(expected, mapping.Weight);
		CollectionAssert.AreEqual(new[] { blob }, mapping.ReferencedBlobs);
		Assert.IsTrue(table.ConsistentRead);
		tables.Verify(t => t.GetLocalTableByType<DataStoreCidRecord>(), Times.Never);
	}

	private static Mock<IDataStoreTableService> Tables<T>(OperationTable<T> table) where T : struct, IDataStoreTableObject<T>
	{
		Mock<IDataStoreTableService> tables = new Mock<IDataStoreTableService>(MockBehavior.Strict);
		tables.Setup(t => t.GetTableByType<T>()).Returns(table);
		return tables;
	}

	private static INamespacePolicyResolver Policy(string pool)
		=> Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(s_namespace) == new NamespacePolicy { StoragePool = pool });

	private static IOptionsMonitor<T> Options<T>(T settings) where T : class => Mock.Of<IOptionsMonitor<T>>(o => o.CurrentValue == settings);

	private sealed class OperationTable<T> : IDataStoreTable<T> where T : struct, IDataStoreTableObject<T>
	{
		public DataStoreRecordView Result { get; set; }
		public KeyspaceId Keyspace { get; private set; }
		public string Prefix { get; private set; } = "";
		public DataStorePartitionKey Key { get; private set; }
		public bool ConsistentRead { get; private set; }
		public bool ThrowOnIncompleteState { get; private set; }
		public bool IncludePayload { get; private set; }
		public CancellationToken CancellationToken { get; private set; }
		public T Inserted { get; private set; }
		public bool InsertedFinalized { get; private set; }
		public int Deletes { get; private set; }
		public int Inserts { get; private set; }
		public int Refreshes { get; private set; }
		public bool RefreshOnRead { get; private set; }
		public bool OnRequestPath { get; private set; }
		public KeyspaceId RefreshKeyspace { get; private set; }
		public string RefreshPrefix { get; private set; } = "";
		public DataStorePartitionKey RefreshKey { get; private set; }
		public CancellationToken RefreshCancellationToken { get; private set; }
		public Task Refresh { get; set; } = Task.CompletedTask;

		public Task<DataStoreRecordView> FindAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, bool consistentRead, bool throwOnIncompleteState, bool includePayload, bool refresh, CancellationToken cancellationToken)
		{
			(Keyspace, Prefix, Key) = (keyspace, prefix, key);
			(ConsistentRead, ThrowOnIncompleteState, IncludePayload, RefreshOnRead, CancellationToken) = (consistentRead, throwOnIncompleteState, includePayload, refresh, cancellationToken);
			return Task.FromResult(Result);
		}

		public Task InsertAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, T record, bool isFinalized, CancellationToken cancellationToken)
		{
			(Keyspace, Prefix, Key) = (keyspace, prefix, key);
			(Inserted, InsertedFinalized) = (record, isFinalized);
			Inserts++;
			return Task.CompletedTask;
		}

		public Task DeleteAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, CancellationToken cancellationToken)
		{
			(Keyspace, Prefix, Key) = (keyspace, prefix, key);
			Deletes++;
			return Task.CompletedTask;
		}

		public async Task<bool> EnsureRefreshAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, bool onRequestPath, CancellationToken cancellationToken)
		{
			(RefreshKeyspace, RefreshPrefix, RefreshKey) = (keyspace, prefix, key);
			(OnRequestPath, RefreshCancellationToken) = (onRequestPath, cancellationToken);
			Refreshes++;
			await Refresh;
			return true;
		}

		public Task<DataStoreMergeOutcome> MergeAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, T record, CancellationToken cancellationToken)
			=> throw new NotSupportedException();
	}
}
