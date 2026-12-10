// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class DataStoreBlockMaintenanceTests
{
	private static readonly TimeSpan Timeout = TimeSpan.FromSeconds(10);
	private static readonly KeyspaceId Keyspace = new("nightly-test");
	private static DataStorePartitionKey Key(int id)
	{
		Span<byte> bytes = stackalloc byte[20];
		bytes.Clear();
		BinaryPrimitives.WriteInt32BigEndian(bytes, id);
		return new(bytes);
	}
	private static DataStoreBlobRecord Record(int id) => new(new IoHash(new byte[20]), (ulong)id, (ulong)id);
	private static byte[] Payload(int id) => DataStoreBlobRecord.Serialize(Record(id));
	private static BlockPartitionStore Store<T>(DataStoreTablePartition<T> partition) where T : struct, IDataStoreTableObject<T> =>
		(BlockPartitionStore)typeof(DataStoreTablePartition<T>).GetField("_store", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(partition)!;

	[TestMethod]
	public async Task ScheduledReclamationPacksPendingAndSparseStorageWithoutReplayAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.InsertAsync(Key(0), Record(7), false, default);
		await partition.DeleteAsync(Key(1), default);
		BlockPartitionStore store = Store(partition);
		Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected = store.Enumerate().ToDictionary(x => x.Item1, x => x.Item2);
		Assert.AreEqual(PartitionMaintenanceReason.BlockReclamation, fixture.Tables.GetPendingMaintenance().Single().Reasons);
		Assert.AreEqual(0, fixture.Tables.GetPendingRebuilds().Count());
		Assert.IsTrue(store.GetStatistics().ObsoletePayloadBytes > 0);
		// Missing scheduled nights leaves the same reason discoverable; ordinary reads do not consume it.
		Assert.IsNotNull(partition.GetPendingMaintenance());
		Assert.IsNotNull(partition.GetPendingMaintenance());
		await fixture.Scheduler.OnRunAsync(default);
		Assert.AreEqual(1, fixture.Log("00").Replays);
		Assert.AreEqual(0, fixture.Log("00").Flushes);
		Assert.AreSame(store, Store(partition));
		Assert.AreEqual(1L, store.GetStatistics().CompactionCount);
		AssertSettled(fixture, partition);
		AssertContents(partition, expected);
	}

	[TestMethod]
	public async Task OrdinaryPackingLeavesSparseBlocksForTheScheduleAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		fixture.Settings.PartitionMergeMinEntries = fixture.Settings.PartitionMergeMaxEntries = 1;
		fixture.Settings.DeferRebuildToSchedule = false;
		fixture.Log("00").Collected = 0;
		await partition.InsertAsync(Key(0), Record(9), true, default);
		BlockPartitionStore store = Store(partition);
		Assert.AreEqual(0, store.GetStatistics().PendingEntries);
		Assert.IsTrue(store.GetStatistics().ObsoletePayloadBytes > 0);
		await partition.RunGarbageCollectionAsync(default);
		Assert.AreEqual(0L, store.GetStatistics().CompactionCount);
		Assert.AreEqual(PartitionMaintenanceReason.BlockReclamation, partition.GetPendingMaintenance()!.Value.Reasons);
		fixture.Settings.Enabled = false; // A missed scheduled pass leaves the work discoverable.
		await fixture.Scheduler.OnRunAsync(default);
		Assert.AreEqual(0L, store.GetStatistics().CompactionCount);
		fixture.Settings.Enabled = true;
		await fixture.Scheduler.OnRunAsync(default);
		Assert.AreEqual(1L, store.GetStatistics().CompactionCount);
		Assert.AreEqual(1, fixture.Log("00").Replays);
		AssertSettled(fixture, partition);
	}

	[TestMethod]
	public async Task FailedRetentionNeverFallsBackToResidentReclamationAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.InsertAsync(Key(0), Record(9), true, default);
		await partition.RunGarbageCollectionAsync(default);
		BlockPartitionStore original = Store(partition);
		fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = 1;
		await fixture.Scheduler.OnRunAsync(default);
		Assert.AreSame(original, Store(partition));
		Assert.AreEqual(0L, original.GetStatistics().CompactionCount);
		Assert.AreEqual(PartitionMaintenanceReason.Retention | PartitionMaintenanceReason.BlockReclamation, partition.GetPendingMaintenance()!.Value.Reasons);
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
		fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = 1024;
		await fixture.Scheduler.OnRunAsync(default);
		AssertSettled(fixture, partition);
	}

	[TestMethod]
	public async Task AllCompatibleTablesAreDiscoveredAndColdCandidatesStayColdAsync()
	{
		await using Fixture fixture = new();
		async Task SeedAsync<T>(TableType type, T record) where T : struct, IDataStoreTableObject<T>
		{
			DataStoreTable<T> table = fixture.Tables.GetLocalTableByType<T>();
			DataStoreTablePartition<T> partition = await fixture.PartitionAsync(table, type.ToString());
			ReplayLog log = fixture.Log(type.ToString());
			await log.DropPartitionAsync(default);
			byte[] payload = T.Serialize(record);
			for (int i = 0; i < 3; i++)
			{
				await log.InsertAsync(Key(i), payload);
			}
			await partition.EnsureHydrationAsync(default);
			Store(partition).Upsert(Key(7), new(payload, true), deferMerge: true);
		}
		await SeedAsync(TableType.Ref, new DataStoreRefRecord(BlobId.FromBlob(new byte[] { 7 }), new byte[] { 7 }));
		await SeedAsync(TableType.Blob, Record(7));
		await SeedAsync(TableType.Cid, new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 7 })));
		CollectionAssert.AreEquivalent(new[] { TableType.Ref, TableType.Blob, TableType.Cid }, fixture.Tables.GetPendingMaintenance().Select(x => x.Type).ToArray());
		await fixture.Scheduler.OnRunAsync(default);
		Assert.AreEqual(0, fixture.Tables.GetPendingMaintenance().Count());
		DataStoreTablePartition<DataStoreBlobRecord> cold = await fixture.PartitionAsync(fixture.Table, "cold");
		Assert.IsNull(cold.GetPendingMaintenance());
		Assert.AreEqual(PartitionMaintenanceOutcome.Skipped, await cold.MaintainAsync(default));
		Assert.AreEqual(0, fixture.Log("cold").Replays);
		await cold.RunGarbageCollectionAsync(default);
		Assert.AreEqual(PartitionMaintenanceReason.Retention, cold.GetPendingMaintenance()!.Value.Reasons);
		await fixture.Scheduler.OnRunAsync(default);
		Assert.IsNull(cold.GetPendingMaintenance());
		Assert.AreEqual(0, fixture.Log("cold").Replays);
		Assert.IsFalse(cold.IsHydrated);
		Assert.AreEqual(PartitionMaintenanceOutcome.Skipped, await fixture.Tables.MaintainPrefixAsync(TableType.Blob, new("absent"), "absent", default));
	}

	[TestMethod]
	public async Task RetentionCoalescesReclamationAndKeepsLaterCollectionsPendingAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.InsertAsync(Key(0), Record(9), true, default);
		BlockPartitionStore original = Store(partition);
		original.BeforeCompactionPublish = () => Assert.Fail("Retention must replace, not compact, the old store.");
		await partition.RunGarbageCollectionAsync(default);
		Assert.AreEqual(PartitionMaintenanceReason.Retention | PartitionMaintenanceReason.BlockReclamation, partition.GetPendingMaintenance()!.Value.Reasons);
		fixture.Log("00").BeforeReplay = async () =>
		{
			fixture.Log("00").BeforeReplay = null;
			await partition.RunGarbageCollectionAsync(default);
		};
		await fixture.Scheduler.OnRunAsync(default);
		Assert.IsTrue(original.IsEmpty);
		Assert.AreEqual(0L, original.GetStatistics().CompactionCount);
		Assert.AreEqual(1, partition.GetPendingRebuild()!.Value.Segments);
		Assert.AreEqual(PartitionMaintenanceReason.Retention, partition.GetPendingMaintenance()!.Value.Reasons);
		await fixture.Scheduler.OnRunAsync(default);
		AssertSettled(fixture, partition);
		Assert.AreEqual(3, fixture.Log("00").Replays);
	}

	[TestMethod]
	public async Task CollectionDuringResidentReclamationStillRequiresReplayAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.DeleteAsync(Key(0), default);
		Store(partition).BeforeCompactionPublish = () => partition.RunGarbageCollectionAsync(default).GetAwaiter().GetResult();
		Assert.AreEqual(PartitionMaintenanceOutcome.Reclaimed, await partition.MaintainAsync(default));
		Assert.AreEqual(1, partition.GetPendingRebuild()!.Value.Segments);
		Assert.AreEqual(1, fixture.Log("00").Replays);
		Store(partition).BeforeCompactionPublish = null;
		Assert.AreEqual(PartitionMaintenanceOutcome.Rebuilt, await partition.MaintainAsync(default));
		AssertSettled(fixture, partition);
	}

	[TestMethod]
	public async Task NewWritesDuringAReclamationPassRemainPendingAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.InsertAsync(Key(3), Record(3), true, default);
		BlockPartitionStore store = Store(partition);
		store.BeforeFlushPublish = () =>
		{
			store.BeforeFlushPublish = null;
			partition.InsertAsync(Key(4), Record(4), true, default).GetAwaiter().GetResult();
		};
		Assert.AreEqual(PartitionMaintenanceOutcome.Reclaimed, await partition.MaintainAsync(default));
		Assert.AreEqual(1, store.GetStatistics().PendingEntries);
		Assert.IsNotNull(partition.GetPendingMaintenance());
		Assert.AreEqual(5, store.Count);
		await fixture.Scheduler.OnRunAsync(default);
		AssertSettled(fixture, partition);
	}

	[TestMethod]
	public async Task AdmissionDenialAndOnePartitionFailureDoNotLoseLaterWorkAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> first = await fixture.CreateAsync("00");
		DataStoreTablePartition<DataStoreBlobRecord> second = await fixture.CreateAsync("01");
		await first.InsertAsync(Key(3), Record(3), true, default);
		await second.InsertAsync(Key(3), Record(3), true, default);
		using (BlockMaintenanceBudget.Lease held = fixture.Budget.TryReserve(1)!)
		{
			await fixture.Scheduler.OnRunAsync(default);
			Assert.AreEqual(2, fixture.Tables.GetPendingMaintenance().Count());
			Assert.IsTrue(Store(first).GetStatistics().AdmissionDenials > 0);
		}
		Store(first).BeforeFlushPublish = () => throw new IOException("injected packing failure");
		await fixture.Scheduler.OnRunAsync(default);
		Assert.IsNotNull(first.GetPendingMaintenance());
		AssertSettled(fixture, second);
		Store(first).BeforeFlushPublish = null;
		await fixture.Scheduler.OnRunAsync(default);
		AssertSettled(fixture, first);
		Assert.AreEqual(4, Store(first).Count);
		Assert.AreEqual(4, Store(second).Count);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CancellationDuringPackingOrCompactionIsRetryableAsync(bool compaction)
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.InsertAsync(Key(0), Record(7), true, default);
		BlockPartitionStore store = Store(partition);
		using CancellationTokenSource cancellation = new();
		if (compaction)
		{
			store.BeforeCompactionPublish = cancellation.Cancel;
		}
		else
		{
			store.BeforeFlushPublish = cancellation.Cancel;
		}
		await fixture.Scheduler.OnRunAsync(cancellation.Token);
		Assert.IsTrue(cancellation.IsCancellationRequested);
		Assert.IsNotNull(partition.GetPendingMaintenance());
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
		Assert.IsTrue(store.TryGetValue(Key(0), out DataStorePartitionValue value));
		CollectionAssert.AreEqual(Payload(7), value.GetFirstRow());
		store.BeforeCompactionPublish = store.BeforeFlushPublish = null;
		await fixture.Scheduler.OnRunAsync(default);
		AssertSettled(fixture, partition);
	}

	[TestMethod]
	public async Task CapturedReaderRemainsValidAndChargedAfterReclamationAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.DeleteAsync(Key(0), default);
		BlockPartitionStore store = Store(partition);
		using ManualResetEventSlim captured = new(), release = new();
		store.AfterReadCapture = () =>
		{
			captured.Set();
			Assert.IsTrue(release.Wait(Timeout));
		};
		Task<DataStorePartitionValue> reader = Task.Run(() =>
		{
			Assert.IsTrue(store.TryGetValue(Key(2), out DataStorePartitionValue value));
			return value;
		});
		try
		{
			Assert.IsTrue(captured.Wait(Timeout));
			await fixture.Scheduler.OnRunAsync(default);
			Assert.IsNull(partition.GetPendingMaintenance());
			Assert.AreEqual(0L, fixture.Budget.Usage.ScratchBytes);
			Assert.IsTrue(fixture.Budget.Usage.RetiredBytes > 0);
		}
		finally
		{
			release.Set();
		}
		CollectionAssert.AreEqual(Payload(2), (await reader.WaitAsync(Timeout)).GetFirstRow());
		store.AfterReadCapture = null;
		AssertSettled(fixture, partition);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MaintenanceExcludesRebuildAndDehydrationAndCannotResurrectDroppedStateAsync(bool drop)
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.DeleteAsync(Key(0), default);
		BlockPartitionStore store = Store(partition);
		using ManualResetEventSlim ready = new(), release = new();
		store.BeforeCompactionPublish = () =>
		{
			ready.Set();
			Assert.IsTrue(release.Wait(Timeout));
		};
		Task<PartitionMaintenanceOutcome> maintenance = Task.Run(() => partition.MaintainAsync(default));
		try
		{
			Assert.IsTrue(ready.Wait(Timeout));
			Assert.AreEqual(PartitionMaintenanceOutcome.Deferred, await partition.MaintainAsync(default));
			Assert.IsFalse(await partition.RebuildIfPendingAsync(default));
			Assert.IsFalse(await partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			if (drop)
			{
				await partition.DropPartitionAsync(default);
			}
		}
		finally
		{
			release.Set();
		}
		Assert.AreEqual(drop ? PartitionMaintenanceOutcome.Skipped : PartitionMaintenanceOutcome.Reclaimed, await maintenance.WaitAsync(Timeout));
		Assert.AreEqual(drop ? 0 : 2, store.Count);
		AssertSettled(fixture, partition);
		Assert.IsTrue(await partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		Assert.AreEqual(PartitionMaintenanceOutcome.Skipped, await partition.MaintainAsync(default));
	}

	[TestMethod]
	public async Task InterruptedFinalHandoffRemainsScheduledWithoutPendingPayloadsAsync()
	{
		await using Fixture fixture = new();
		DataStoreTablePartition<DataStoreBlobRecord> partition = await fixture.CreateAsync();
		await partition.InsertAsync(Key(3), Record(3), true, default);
		BlockPartitionStore store = Store(partition);
		BlockReaderHandoff handoff = (BlockReaderHandoff)typeof(BlockPartitionStore).GetField("_readerHandoff", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(store)!;
		using CancellationTokenSource cancellation = new();
		using ManualResetEventSlim admitted = new(), release = new();
		using AutoResetEvent waiting = new(false);
		handoff.BeforeWait = () => waiting.Set();
		Task<bool>? reader = null;
		store.BeforeFlushPublish = () =>
		{
			store.AfterReadAdmission = () =>
			{
				admitted.Set();
				Assert.IsTrue(release.Wait(Timeout));
			};
			reader = Task.Run(() => store.TryGetValue(Key(2), out _));
			Assert.IsTrue(admitted.Wait(Timeout));
		};
		Task<PartitionMaintenanceOutcome> maintenance = Task.Run(() => partition.MaintainAsync(cancellation.Token));
		Task<PartitionMaintenanceOutcome>? retry = null;
		try
		{
			await waiting.WaitOneAsync().WaitAsync(Timeout);
			await cancellation.CancelAsync();
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => maintenance.WaitAsync(Timeout));
			Assert.AreEqual(0, store.GetStatistics().PendingEntries);
			Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
			Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
			Assert.IsTrue(handoff.HasPendingHandoff);
			Assert.AreEqual(PartitionMaintenanceReason.BlockReclamation, fixture.Tables.GetPendingMaintenance().Single().Reasons);
			store.BeforeFlushPublish = null;
			retry = Task.Run(() => partition.MaintainAsync(default));
			await waiting.WaitOneAsync().WaitAsync(Timeout);
			Assert.IsFalse(retry.IsCompleted);
		}
		finally
		{
			release.Set();
		}
		Assert.IsNotNull(reader);
		Assert.IsTrue(await reader.WaitAsync(Timeout));
		Assert.IsNotNull(retry);
		Assert.AreEqual(PartitionMaintenanceOutcome.Reclaimed, await retry.WaitAsync(Timeout));
		Assert.IsFalse(handoff.HasPendingHandoff);
		Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
		AssertSettled(fixture, partition);
	}

	private static void AssertSettled(Fixture fixture, DataStoreTablePartition<DataStoreBlobRecord> partition)
	{
		Assert.IsNull(partition.GetPendingMaintenance());
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
		BlockStoreStatistics statistics = Store(partition).GetStatistics();
		Assert.AreEqual(0, statistics.PendingEntries);
		Assert.AreEqual(0L, statistics.ObsoletePayloadBytes);
		long tracked = (long)typeof(DataStoreTablePartition<DataStoreBlobRecord>).GetField("_trackedBytes", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(partition)!;
		Assert.AreEqual(statistics.LogicalPayloadBytes, tracked);
	}

	private static void AssertContents(DataStoreTablePartition<DataStoreBlobRecord> partition, Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected)
	{
		BlockPartitionStore store = Store(partition);
		Assert.AreEqual(expected.Count, store.Count);
		CollectionAssert.AreEquivalent(expected.Keys.ToArray(), store.EnumerateKeys().ToArray());
		foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in expected)
		{
			Assert.IsTrue(store.TryGetValue(key, out DataStorePartitionValue actual));
			CollectionAssert.AreEqual(value.GetFirstRow(), actual.GetFirstRow());
			Assert.AreEqual(value.IsFinalized, actual.IsFinalized);
			Assert.AreEqual(value.LastLogWriteTimeUtc, actual.LastLogWriteTimeUtc);
		}
	}

	private sealed class Fixture : IAsyncDisposable
	{
		private readonly ServiceProvider _provider;
		private readonly List<IDisposable> _partitions = new();
		private readonly Dictionary<string, ReplayLog> _logs = new();
		private readonly string _root = Directory.CreateTempSubdirectory("jupiter-nightly-").FullName;
		public DataStoreSettings Settings { get; } = new()
		{
			Enabled = true,
			BlockPartitions = new() { Enabled = true },
			PartitionMergeMinEntries = int.MaxValue,
			PartitionMergeMaxEntries = int.MaxValue,
			PartitionMergeDeltaBytesBudget = 0,
		};
		public BlockMaintenanceBudget Budget { get; } = new();
		public DataStoreTableService Tables { get; }
		public DataStoreTable<DataStoreBlobRecord> Table => Tables.GetLocalTableByType<DataStoreBlobRecord>();
		public DataStoreRebuildService Scheduler { get; }
		public Fixture()
		{
			IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == Settings);
			Mock<IDataStoreTableLogService> logs = new();
			logs.Setup(x => x.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()))
				.Returns((KeyspaceId _, TableType _, string prefix) => Log(prefix));
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(options);
			services.AddSingleton(Budget);
			services.AddSingleton(logs.Object);
			services.AddSingleton(TracerProvider.Default.GetTracer("nightly-maintenance-tests"));
			services.AddSingleton<IDataStoreTableService, DataStoreTableService>();
			services.Configure<BufferedPayloadOptions>(o => o.FilesystemTempPayloadRoot = _root);
			_provider = services.BuildServiceProvider();
			Tables = (DataStoreTableService)_provider.GetRequiredService<IDataStoreTableService>();
			Scheduler = new(_provider, options, Mock.Of<IOptionsMonitor<JupiterSettings>>(o => o.CurrentValue == new JupiterSettings()), NullLogger<DataStoreRebuildService>.Instance);
		}
		public ReplayLog Log(string prefix)
		{
			if (!_logs.TryGetValue(prefix, out ReplayLog? log))
			{
				log = new();
				_logs.Add(prefix, log);
			}
			return log;
		}
		public async Task<DataStoreTablePartition<T>> PartitionAsync<T>(DataStoreTable<T> table, string prefix) where T : struct, IDataStoreTableObject<T>
		{
			MethodInfo method = typeof(DataStoreTable<T>).GetMethod("GetPartitionForPrefixAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			DataStoreTablePartition<T> partition = await (Task<DataStoreTablePartition<T>>)method.Invoke(table, new object[] { Keyspace, prefix, CancellationToken.None })!;
			_partitions.Add(partition);
			return partition;
		}
		public async Task<DataStoreTablePartition<DataStoreBlobRecord>> CreateAsync(string prefix = "00")
		{
			DataStoreTablePartition<DataStoreBlobRecord> partition = await PartitionAsync(Table, prefix);
			await partition.EnsureHydrationAsync(default);
			return partition;
		}
		public async ValueTask DisposeAsync()
		{
			await Scheduler.DisposeAsync();
			foreach (IDisposable partition in _partitions)
			{
				partition.Dispose();
			}
			await _provider.DisposeAsync();
			Directory.Delete(_root, true);
		}
	}

	private sealed class ReplayLog : IDataStoreTableLog
	{
		private readonly List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> _entries = Enumerable.Range(0, 3)
			.Select(i => (DataStoreSegmentId.NewId(), DataStoreBlockMaintenanceTests.Key(i), DataStoreBlockMaintenanceTests.Payload(i))).ToList();
		public int Replays { get; private set; }
		public int Flushes { get; private set; }
		public int Collected { get; set; } = 1;
		public Func<Task>? BeforeReplay { get; set; }
		public async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, [EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			Replays++;
			(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)[] entries = _entries.ToArray();
			if (BeforeReplay != null)
			{
				await BeforeReplay();
			}
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in entries)
			{
				cancellationToken.ThrowIfCancellationRequested();
				yield return (segment, key, payload);
			}
		}
		public Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
		{
			_entries.Add((DataStoreSegmentId.NewId(), key, data));
			return Task.CompletedTask;
		}
		public Task FlushAsync()
		{
			Flushes++;
			return Task.CompletedTask;
		}
		public Task DropPartitionAsync(CancellationToken cancellationToken)
		{
			_entries.Clear();
			return Task.CompletedTask;
		}
		public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken) => Task.FromResult(Collected);
		public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key) => Task.FromResult<byte[]?>(null);
		public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken) => Task.CompletedTask;
		public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default) => Task.CompletedTask;
		public TableType Type => TableType.Blob;
		public KeyspaceId Keyspace => DataStoreBlockMaintenanceTests.Keyspace;
		public string Prefix => "00";
		public bool ReadRecentValueSupported => false;
	}
}
