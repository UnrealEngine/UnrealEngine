// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class PartitionStoreSelectionTests
{
	[TestMethod]
	public void DisabledBlockIgnoresUnusedLimitsAndEnabledBlockRejectsUnboundedPending()
	{
		DataStoreSettings settings = new() { BlockPartitions = new() { PendingBytes = 0, MaintenanceBytes = 0, MaintenanceConcurrency = 0 } };
		Assert.AreEqual(PartitionStoreEngine.Compact, PartitionStoreSelection.Resolve(settings, false).Engine);
		IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings);
		using BlockMaintenanceService coordinator = new(options, Microsoft.Extensions.Logging.Abstractions.NullLogger<BlockMaintenanceService>.Instance);
		settings.BlockPartitions = new() { Enabled = true, PendingBytes = long.MaxValue };
		Assert.IsFalse(settings.BlockPartitions.HasValidLimits());
		Assert.ThrowsExactly<ArgumentException>(() => PartitionStoreSelection.Resolve(settings, false));
		Assert.ThrowsExactly<ArgumentException>(() => new BlockMaintenanceService(options, Microsoft.Extensions.Logging.Abstractions.NullLogger<BlockMaintenanceService>.Instance));
	}

	[TestMethod]
	public void SelectionMatrixAndProductionLayout()
	{
		foreach (bool compact in new[] { false, true })
		{
			foreach (bool block in new[] { false, true })
			{
				foreach (bool sortKey in new[] { false, true })
				{
					DataStoreSettings settings = new()
					{
						CompactPartitionsEnabled = compact,
						BlockPartitions = new() { Enabled = block },
					};
					PartitionStoreSelection selection = PartitionStoreSelection.Resolve(settings, sortKey);
					Assert.AreEqual(!compact || sortKey ? PartitionStoreEngine.Dictionary
						: block ? PartitionStoreEngine.Block : PartitionStoreEngine.Compact, selection.Engine);
					Assert.AreEqual(4 * 1024 * 1024, selection.BlockOptions.TargetBlockBytes);
					Assert.AreEqual(16384, selection.BlockOptions.MaxBlockRecords);
					Assert.AreEqual(256, selection.BlockOptions.MaxPublishRecords);
					Assert.IsTrue(selection.BlockOptions.HandoffToReaders);
					Assert.IsFalse(selection.BlockOptions.HandoffOnlyOnContention);
				}
			}
		}
		Assert.AreEqual(PartitionStoreEngine.Compact, PartitionStoreSelection.Resolve(new(), false).Engine);
	}

	[TestMethod]
	[DataRow(TableType.Ref, false)]
	[DataRow(TableType.Ref, true)]
	[DataRow(TableType.Blob, false)]
	[DataRow(TableType.Blob, true)]
	[DataRow(TableType.Cid, false)]
	[DataRow(TableType.Cid, true)]
	public Task SelectionSurvivesReloadNewPartitionsAndRehydrationAsync(TableType table, bool block)
		=> table switch
		{
			TableType.Ref => CheckSelectionLifetimeAsync(table, block, new DataStoreRefRecord(new BlobId(new byte[20]), new byte[] { 1, 2, 3 })),
			TableType.Blob => CheckSelectionLifetimeAsync(table, block, new DataStoreBlobRecord(new ContentId(new byte[20]), 3, 2)),
			TableType.Cid => CheckSelectionLifetimeAsync(table, block, new DataStoreCidRecord(new BlobId(new byte[20]))),
			_ => throw new ArgumentOutOfRangeException(nameof(table)),
		};

	private static async Task CheckSelectionLifetimeAsync<T>(TableType type, bool block, T record) where T : struct, IDataStoreTableObject<T>
	{
		DataStoreSettings settings = new() { BlockPartitions = new() { Enabled = block } };
		byte[] payload = T.Serialize(record);
		ReplayLog log = new(type, payload);
		using ServiceProvider provider = Provider(settings, log);
		DataStoreTable<T> table = new(provider, type);
		using DataStoreTablePartition<T> first = await PartitionAsync(table, "first");
		await first.EnsureHydrationAsync(default);
		AssertEngine(first, block);
		settings.CompactPartitionsEnabled = false;
		settings.BlockPartitions.Enabled = !block;
		using DataStoreTablePartition<T> second = await PartitionAsync(table, "second");
		await second.EnsureHydrationAsync(default);
		AssertEngine(second, block);
		Assert.IsTrue(await first.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		AssertEngine(first, block);
		await first.EnsureHydrationAsync(default);
		AssertEngine(first, block);
		Assert.AreEqual(3, log.DirectLoads, "Selected engines must retain the borrowed-payload cold-load path.");
		DataStorePartitionValue? value = await first.FindAsync(new(new byte[20]), false, false, default);
		CollectionAssert.AreEqual(payload, value!.Value.GetFirstRow());
	}

	[TestMethod]
	public async Task CapacityRejectsBeforeForegroundLogAppendAsync()
	{
		DataStoreSettings settings = new() { BlockPartitions = new() { Enabled = true } };
		Mock<IDataStoreTableLog> log = Log();
		using ServiceProvider provider = Provider(settings, log.Object);
		PartitionStoreSelection selection = PartitionStoreSelection.Resolve(settings, false);
		using DataStoreTablePartition<DataStoreRefRecord> partition = new(provider, new("test"), TableType.Ref, "limited",
			selection with { BlockOptions = selection.BlockOptions with { MaxPartitionRecords = 1 } });
		await partition.EnsureHydrationAsync(default);
		Store(partition).Upsert(new(new byte[20]), new(DataStoreRefRecord.Serialize(new(new BlobId(new byte[20]), new byte[] { 1 })), true));
		byte[] second = new byte[20];
		second[0] = 1;
		await Assert.ThrowsExactlyAsync<PartitionCapacityException>(() => partition.InsertAsync(new(second), new DataStoreRefRecord(new BlobId(new byte[20]), new byte[] { 2 }), true, default));
		log.Verify(x => x.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>()), Times.Never);
		Assert.AreEqual(1, Store(partition).Count);
	}

	private static IPartitionRecordStore Store<T>(DataStoreTablePartition<T> partition) where T : struct, IDataStoreTableObject<T>
		=> (IPartitionRecordStore)partition.GetType().GetField("_store", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(partition)!;

	[TestMethod]
	public async Task CapacityFailureRetainsOlderReplayCursorAndAcceptedRecordsAsync()
	{
		DataStoreSettings settings = new() { BlockPartitions = new() { Enabled = true } };
		Mock<IDataStoreTableLog> log = Log();
		DataStorePartitionKey first = new(new byte[20]);
		byte[] keyBytes = new byte[20];
		keyBytes[0] = 1;
		DataStorePartitionKey second = new(keyBytes);
		DataStoreSegmentId initial = DataStoreSegmentId.NewId();
		DataStoreSegmentId older = new(0, 1, 1, 1);
		DataStoreSegmentId? replayStart = null;
		bool incremental = false;
		byte[] payload = DataStoreRefRecord.Serialize(new(new BlobId(new byte[20]), new byte[] { 1 }));
		async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> Entries()
		{
			await Task.CompletedTask;
			yield return (incremental ? older : initial, incremental ? second : first, payload);
		}
		log.Setup(x => x.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>()))
			.Returns((DataStoreSegmentId? start, Action<DataStoreSegmentId, Exception>? _, CancellationToken _) =>
			{
				replayStart = start;
				return Entries();
			});
		log.Setup(x => x.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
		using ServiceProvider provider = Provider(settings, log.Object);
		PartitionStoreSelection selection = PartitionStoreSelection.Resolve(settings, false);
		using DataStoreTablePartition<DataStoreRefRecord> partition = new(provider, new("test"), TableType.Ref, "limited-replay",
			selection with { BlockOptions = selection.BlockOptions with { MaxPartitionRecords = 1 } });
		await partition.EnsureHydrationAsync(default);
		incremental = true;
		await Assert.ThrowsExactlyAsync<PartitionCapacityException>(() => partition.IncrementallyHydrateAsync(older, default));
		Assert.IsTrue(Store(partition).TryGetValue(first, out _));
		Assert.IsFalse(Store(partition).TryGetValue(second, out _));
		Assert.AreEqual(older, partition.GetType().GetField("_lastHydratedSegment", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(partition));
		await partition.DeleteAsync(first, default);
		await partition.IncrementallyHydrateAsync(initial, default);
		Assert.AreEqual(older, replayStart, "A later announcement must still retry the failed older segment inclusively.");
		Assert.IsTrue(Store(partition).TryGetValue(second, out _));
		Assert.AreEqual(1, Store(partition).Count);
	}

	private static void AssertEngine<T>(DataStoreTablePartition<T> partition, bool block) where T : struct, IDataStoreTableObject<T>
		=> Assert.AreEqual(block ? typeof(BlockPartitionStore) : typeof(CompactPartitionStore), Store(partition).GetType());

	private static Task<DataStoreTablePartition<T>> PartitionAsync<T>(DataStoreTable<T> table, string prefix) where T : struct, IDataStoreTableObject<T>
		=> (Task<DataStoreTablePartition<T>>)table.GetType().GetMethod("GetPartitionForPrefixAsync", BindingFlags.Instance | BindingFlags.NonPublic)!
			.Invoke(table, new object[] { new KeyspaceId("test"), prefix, CancellationToken.None })!;

	private static Mock<IDataStoreTableLog> Log()
	{
		Mock<IDataStoreTableLog> log = new();
		log.Setup(x => x.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>())).Returns(EmptyAsync());
		log.Setup(x => x.FlushAsync()).Returns(Task.CompletedTask);
		return log;
	}

	private static async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> EmptyAsync()
	{
		await Task.CompletedTask;
		yield break;
	}

	private sealed class ReplayLog : IDataStoreTableLog, IDataStoreHydrationSource
	{
		private readonly byte[] _payload;

		public ReplayLog(TableType type, byte[] payload)
		{
			Type = type;
			_payload = payload;
		}

		public int DirectLoads { get; private set; }
		public Task ReplayPayloadsAsync(DataStorePayloadSink sink, DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default)
		{
			DirectLoads++;
			sink.Invoke(DataStoreSegmentId.NewId(), new(new byte[20]), _payload);
			return Task.CompletedTask;
		}
		public IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default) => EmptyAsync();
		public Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default) => Task.CompletedTask;
		public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key) => Task.FromResult<byte[]?>(null);
		public Task FlushAsync() => Task.CompletedTask;
		public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken) => Task.CompletedTask;
		public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default) => Task.CompletedTask;
		public Task DropPartitionAsync(CancellationToken cancellationToken) => Task.CompletedTask;
		public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken) => Task.FromResult(0);
		public TableType Type { get; }
		public KeyspaceId Keyspace => new("test");
		public string Prefix => "test";
		public bool ReadRecentValueSupported => false;
	}

	private static ServiceProvider Provider(DataStoreSettings settings, IDataStoreTableLog log)
	{
		Mock<IDataStoreTableLogService> logs = new();
		logs.Setup(x => x.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>())).Returns(log);
		return new ServiceCollection().AddLogging()
			.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(x => x.CurrentValue == settings))
			.AddSingleton(logs.Object).AddSingleton(TracerProvider.Default.GetTracer("selection-tests")).BuildServiceProvider();
	}
}
