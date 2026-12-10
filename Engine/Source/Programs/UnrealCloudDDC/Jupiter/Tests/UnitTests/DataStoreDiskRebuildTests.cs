// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class DataStoreDiskRebuildTests
{
	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task DisabledOrDictionaryRebuildDoesNotRequireDiskAsync(bool compact, bool block)
	{
		await using Fixture fixture = new(compact, block);
		fixture.Settings.DiskBackedRebuild.Enabled = !compact;
		fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = 0;
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		Assert.IsNotNull(await fixture.ReadAsync());
	}

	[TestMethod]
	[DataRow("missing", false)]
	[DataRow("missing", true)]
	[DataRow("update", false)]
	[DataRow("update", true)]
	[DataRow("delete", false)]
	[DataRow("delete", true)]
	public async Task DiskRebuildPreservesPendingReadWithoutResurrectingDeletedDataAsync(string replay, bool block)
	{
		await using Fixture fixture = new(block: block);
		Assert.IsNotNull(await fixture.ReadAsync()); // queues a refresh; the worker has not started
		fixture.Entries.Clear();
		if (replay != "missing")
		{
			fixture.Entries.Add((DataStoreSegmentId.NewId(), fixture.Key, replay == "delete" ? Array.Empty<byte>() : DataStoreRefRecord.Serialize(Record(2))));
		}
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		DataStorePartitionValue? value = await fixture.ReadAsync();
		if (replay == "delete")
		{
			Assert.IsNull(value);
		}
		else
		{
			Assert.IsNotNull(value);
			CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(replay == "update" ? (byte)2 : (byte)1)), value.Value.GetFirstRow());
		}
		fixture.AssertSpoolsEmpty();
	}

	[TestMethod]
	[DataRow("drop", false)]
	[DataRow("drop", true)]
	[DataRow("dispose", false)]
	[DataRow("dispose", true)]
	[DataRow("dehydrate", false)]
	[DataRow("dehydrate", true)]
	[DataRow("cancel", false)]
	[DataRow("cancel", true)]
	[DataRow("write", false)]
	[DataRow("write", true)]
	public async Task DiskRebuildHonorsChangesBeforeSwapAsync(string change, bool block)
	{
		await using Fixture fixture = new(block: block);
		using CancellationTokenSource cancellation = new();
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		bool hookRan = false;
		DataStoreRebuildTestHooks.BeforeSwapAsync = async () =>
		{
			hookRan = true;
			if (change == "drop")
			{
				await fixture.Partition.DropPartitionAsync(default);
			}
			if (change == "dispose")
			{
				fixture.Partition.Dispose();
			}
			if (change == "dehydrate")
			{
				Assert.IsFalse(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			}
			if (change == "cancel")
			{
				await cancellation.CancelAsync();
			}
			if (change == "write")
			{
				await fixture.Partition.InsertAsync(fixture.Key, Record(2), true, default);
			}
		};
		try
		{
			Assert.AreEqual(change is "write" or "dehydrate", await fixture.Partition.RebuildIfPendingAsync(cancellation.Token));
			Assert.IsTrue(hookRan);
			if (change == "drop")
			{
				Assert.IsNull(await fixture.ReadAsync(), "the discarded generation must not be published");
			}
			else if (change == "dispose")
			{
				Assert.AreEqual(0L, TrackedBytes(fixture));
			}
			else
			{
				DataStorePartitionValue? value = await fixture.ReadAsync();
				CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(change == "write" ? (byte)2 : (byte)1)), value!.Value.GetFirstRow());
				Assert.AreEqual(change == "cancel", fixture.Partition.GetPendingRebuild() != null);
			}
			fixture.AssertSpoolsEmpty();
		}
		finally
		{
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task SpoolFailureKeepsServingStoreAndPendingCleanupAsync(bool block)
	{
		await using Fixture fixture = new(block: block);
		await fixture.Partition.EnsureHydrationAsync(default);
		Assert.IsFalse(Directory.Exists(PartitionReplaySpool.GetDirectory(fixture.TempPayloadRoot)), "cold hydration must not create a spool");
		fixture.Entries.Clear();
		fixture.Entries.Add((DataStoreSegmentId.NewId(), fixture.Key, DataStoreRefRecord.Serialize(Record(2))));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = 1;
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.Partition.RebuildIfPendingAsync(default));
		Assert.IsNotNull(fixture.Partition.GetPendingRebuild());
		Assert.IsTrue(fixture.Partition.IsHydrated);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(1)), (await fixture.ReadAsync())!.Value.GetFirstRow());
		fixture.AssertSpoolsEmpty();
		fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = 1024;
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		Assert.IsNull(fixture.Partition.GetPendingRebuild());
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(2)), (await fixture.ReadAsync())!.Value.GetFirstRow());
		fixture.AssertSpoolsEmpty();
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task WritesAndDeletesDuringReplayWinAsync(bool block, bool disk)
	{
		await using Fixture fixture = new(block: block);
		fixture.Settings.DiskBackedRebuild.Enabled = disk;
		DataStorePartitionKey deleted = new(Enumerable.Repeat((byte)1, 20).ToArray());
		DataStorePartitionKey reinserted = new(Enumerable.Repeat((byte)2, 20).ToArray());
		fixture.Entries.Add((DataStoreSegmentId.NewId(), deleted, DataStoreRefRecord.Serialize(Record(1))));
		fixture.Entries.Add((DataStoreSegmentId.NewId(), reinserted, DataStoreRefRecord.Serialize(Record(1))));
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		fixture.BeforeReplay = async () =>
		{
			await fixture.Partition.InsertAsync(fixture.Key, Record(2), false, default);
			await fixture.Partition.DeleteAsync(deleted, default);
			await fixture.Partition.DeleteAsync(reinserted, default);
			await fixture.Partition.InsertAsync(reinserted, Record(3), true, default);
		};
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		DataStorePartitionValue updated = (await fixture.ReadAsync())!.Value;
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(2)), updated.GetFirstRow());
		Assert.IsFalse(updated.IsFinalized);
		Assert.IsNull(await fixture.Partition.FindAsync(deleted, false, false, default));
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(3)), (await fixture.Partition.FindAsync(reinserted, false, false, default))!.Value.GetFirstRow());
		Assert.AreEqual(2L * DataStoreRefRecord.Serialize(Record(1)).Length, TrackedBytes(fixture));
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task DeferredAnnouncementIsReplayedAfterSuccessOrFailureAsync(bool block, bool fail)
	{
		await using Fixture fixture = new(block: block);
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		fixture.BeforeReplay = async () =>
		{
			fixture.BeforeReplay = null;
			DataStoreSegmentId announcement = DataStoreSegmentId.NewId();
			fixture.Entries.Add((announcement, fixture.Key, DataStoreRefRecord.Serialize(Record(4))));
			await fixture.Partition.IncrementallyHydrateAsync(announcement, default);
		};
		if (fail)
		{
			fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = 1;
			await Assert.ThrowsExactlyAsync<IOException>(() => fixture.Partition.RebuildIfPendingAsync(default));
		}
		else
		{
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		}
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(4)), (await fixture.ReadAsync())!.Value.GetFirstRow());
		Assert.AreEqual(fail, fixture.Partition.GetPendingRebuild() != null);
		fixture.AssertSpoolsEmpty();
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task CancellationAtEndOfReplayKeepsResidentStoreAsync(bool block, bool disk)
	{
		await using Fixture fixture = new(block: block);
		fixture.Settings.DiskBackedRebuild.Enabled = disk;
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		IPartitionRecordStore original = Store(fixture);
		using CancellationTokenSource cancellation = new();
		fixture.Entries.Clear();
		fixture.BeforeReplay = () => cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => fixture.Partition.RebuildIfPendingAsync(cancellation.Token));
		Assert.AreSame(original, Store(fixture));
		Assert.IsFalse(original.IsEmpty);
		Assert.IsNotNull(fixture.Partition.GetPendingRebuild());
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
	}

	[TestMethod]
	[DataRow(false, "rebuild")]
	[DataRow(true, "rebuild")]
	[DataRow(true, "drop")]
	[DataRow(true, "dispose")]
	public async Task ReplacementRetiresBlocksWhileReadersSurviveAsync(bool captured, string action)
	{
		await using Fixture fixture = new(block: true);
		fixture.Entries.Clear();
		fixture.Entries.Add((DataStoreSegmentId.NewId(), fixture.Key, DataStoreRefRecord.Serialize(Record(1))));
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		BlockPartitionStore original = (BlockPartitionStore)Store(fixture);
		using ManualResetEventSlim entered = new(), release = new();
		Action pause = () =>
		{
			entered.Set();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		if (captured)
		{
			original.AfterReadCapture = pause;
		}
		else
		{
			original.AfterReadAdmission = pause;
		}
		Task<DataStorePartitionValue?> read = Task.Run(fixture.ReadAsync);
		try
		{
			Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(10)));
			if (action == "rebuild")
			{
				Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			}
			else if (action == "drop")
			{
				await fixture.Partition.DropPartitionAsync(default);
			}
			else
			{
				fixture.Partition.Dispose();
			}
			Assert.IsTrue(original.IsEmpty);
			Assert.AreEqual(captured, fixture.Budget.Usage.RetiredBytes > 0);
		}
		finally
		{
			release.Set();
		}
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(1)), (await read.WaitAsync(TimeSpan.FromSeconds(10)))!.Value.GetFirstRow());
		Assert.AreEqual(0, original.GetStatistics().ReadersAwaitingCapture);
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
	}

	[TestMethod]
	public async Task SuspendedBlockEnumerationFollowsReplacementWithoutPinningBlocksAsync()
	{
		await using Fixture fixture = new(block: true);
		fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = 1024 * 1024;
		fixture.Settings.DiskBackedRebuild.MaxConcurrentSpoolBytes = 2 * 1024 * 1024;
		fixture.Entries.Clear();
		for (int i = 0; i < 600; i++)
		{
			byte[] key = new byte[20];
			System.Buffers.Binary.BinaryPrimitives.WriteInt32BigEndian(key, i);
			fixture.Entries.Add((DataStoreSegmentId.NewId(), new(key), DataStoreRefRecord.Serialize(Record(1))));
		}
		await fixture.Partition.EnsureHydrationAsync(default);
		IPartitionRecordStore original = Store(fixture);
		await using IAsyncEnumerator<(DataStorePartitionKey, DataStorePartitionValue)> records = fixture.Partition.EnumerateRecordsAsync(default).GetAsyncEnumerator();
		await using IAsyncEnumerator<DataStorePartitionKey> keys = fixture.Partition.EnumerateKeysAsync(default).GetAsyncEnumerator();
		Assert.IsTrue(await records.MoveNextAsync());
		Assert.IsTrue(await keys.MoveNextAsync());
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		Assert.IsTrue(original.IsEmpty);
		int count = 1;
		while (await records.MoveNextAsync())
		{
			Assert.IsTrue(await keys.MoveNextAsync());
			Assert.AreEqual(records.Current.Item1, keys.Current);
			count++;
		}
		Assert.AreEqual(600, count);
		Assert.IsFalse(await keys.MoveNextAsync());
		fixture.AssertSpoolsEmpty();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task DirtyReconciliationPacksBeyondPendingCapacityAsync(bool disk)
	{
		await using Fixture fixture = new(block: true, pendingEntries: 2);
		fixture.Settings.DiskBackedRebuild.Enabled = disk;
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		BlockPartitionStore original = (BlockPartitionStore)Store(fixture);
		DataStorePartitionKey Key(int value) => new(Enumerable.Repeat((byte)value, 20).ToArray());
		fixture.BeforeReplay = async () =>
		{
			fixture.BeforeReplay = null;
			for (int i = 1; i <= 6; i++)
			{
				await fixture.Partition.InsertAsync(Key(i), Record((byte)i), i % 2 == 0, default);
				Assert.IsTrue(await original.DrainAsync());
			}
			await fixture.Partition.DeleteAsync(fixture.Key, default);
			Assert.IsTrue(await original.DrainAsync());
		};
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		IPartitionRecordStore rebuilt = Store(fixture);
		Assert.AreNotSame(original, rebuilt);
		Assert.IsTrue(original.IsEmpty);
		Assert.IsFalse(rebuilt.TryGetValue(fixture.Key, out _));
		Assert.AreEqual(6, rebuilt.Count);
		long bytes = 0;
		for (int i = 1; i <= 6; i++)
		{
			Assert.IsTrue(rebuilt.TryGetValue(Key(i), out DataStorePartitionValue value));
			byte[] expected = DataStoreRefRecord.Serialize(Record((byte)i));
			CollectionAssert.AreEqual(expected, value.GetFirstRow());
			Assert.AreEqual(i % 2 == 0, value.IsFinalized);
			bytes += expected.Length;
		}
		Assert.AreEqual(bytes, TrackedBytes(fixture));
		Assert.IsNull(fixture.Partition.GetPendingRebuild());
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
		if (disk)
		{
			fixture.AssertSpoolsEmpty();
		}
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task ReconciliationWaitPreservesLateReadsAndSupportsCancellationAsync(bool disk, bool cancel)
	{
		await using Fixture fixture = new(block: true, pendingEntries: 2);
		using CancellationTokenSource cancellation = new();
		fixture.Settings.DiskBackedRebuild.Enabled = disk;
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		BlockPartitionStore original = (BlockPartitionStore)Store(fixture);
		fixture.Entries.Clear(); // The seed has expired from the log, but may still be reserved by a reader.
		DataStorePartitionKey Key(int value) => new(Enumerable.Repeat((byte)value, 20).ToArray());
		fixture.BeforeReplay = async () =>
		{
			fixture.BeforeReplay = null;
			for (int i = 1; i <= 6; i++)
			{
				await fixture.Partition.InsertAsync(Key(i), Record((byte)i), true, default);
				Assert.IsTrue(await original.DrainAsync());
			}
		};
		TaskCompletionSource<BlockMaintenanceBudget.Lease> atSwap = new(TaskCreationOptions.RunContinuationsAsynchronously);
		DataStoreRebuildTestHooks.BeforeSwapAsync = () =>
		{
			BlockMaintenanceBudget.Lease? held = fixture.Budget.TryReserve(1);
			Assert.IsNotNull(held);
			atSwap.TrySetResult(held);
			return Task.CompletedTask;
		};
		Task<bool> rebuild = fixture.Partition.RebuildIfPendingAsync(cancellation.Token);
		try
		{
			using BlockMaintenanceBudget.Lease held = await atSwap.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.IsFalse(rebuild.IsCompleted, "Reconciliation must wait for packing capacity without abandoning the shadow.");
			Assert.AreSame(original, Store(fixture));
			Assert.IsNotNull(await fixture.ReadAsync().WaitAsync(TimeSpan.FromSeconds(5)), "Reads must not wait on the reconciliation budget.");
			if (cancel)
			{
				await cancellation.CancelAsync();
				await Assert.ThrowsAsync<OperationCanceledException>(() => rebuild.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.AreSame(original, Store(fixture));
				Assert.IsNotNull(fixture.Partition.GetPendingRebuild());
			}
			else
			{
				held.Dispose();
				Assert.IsTrue(await rebuild.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.AreNotSame(original, Store(fixture));
			}
			Assert.IsTrue(Store(fixture).TryGetValue(fixture.Key, out _), "The late read's expired value must survive publication.");
			Assert.AreEqual(7, Store(fixture).Count);
			Assert.AreEqual(7L * DataStoreRefRecord.Serialize(Record(1)).Length, TrackedBytes(fixture));
			// The exclusive mutation lease must be released on either outcome.
			await fixture.Partition.InsertAsync(Key(1), Record(1), false, default).WaitAsync(TimeSpan.FromSeconds(5));
		}
		finally
		{
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
			if (atSwap.Task.IsCompletedSuccessfully)
			{
				(await atSwap.Task).Dispose();
			}
			await cancellation.CancelAsync();
			try
			{
				await rebuild.WaitAsync(TimeSpan.FromSeconds(5));
			}
			catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
			{
			}
		}
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
		if (disk)
		{
			fixture.AssertSpoolsEmpty();
		}
	}

	[TestMethod]
	public async Task ReconciliationCapacityFailureKeepsServingStoreAndReleasesShadowAsync()
	{
		await using Fixture fixture = new(block: true, maxRecords: 1);
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		IPartitionRecordStore original = Store(fixture);
		DataStorePartitionKey replayed = new(Enumerable.Repeat((byte)1, 20).ToArray());
		DataStorePartitionKey written = new(Enumerable.Repeat((byte)2, 20).ToArray());
		fixture.Entries.Clear();
		fixture.Entries.Add((DataStoreSegmentId.NewId(), replayed, DataStoreRefRecord.Serialize(Record(2))));
		fixture.BeforeReplay = async () =>
		{
			fixture.BeforeReplay = null;
			await fixture.Partition.DeleteAsync(fixture.Key, default);
			await fixture.Partition.InsertAsync(written, Record(3), true, default);
		};
		await Assert.ThrowsExactlyAsync<PartitionCapacityException>(() => fixture.Partition.RebuildIfPendingAsync(default));
		Assert.AreSame(original, Store(fixture));
		Assert.AreEqual(1, original.Count);
		Assert.IsTrue(original.TryGetValue(written, out DataStorePartitionValue value));
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(3)), value.GetFirstRow());
		Assert.IsNotNull(fixture.Partition.GetPendingRebuild());
		Assert.AreEqual((long)value.GetFirstRow().Length, TrackedBytes(fixture));
		fixture.AssertSpoolsEmpty();
		fixture.Entries.Clear();
		fixture.Entries.Add((DataStoreSegmentId.NewId(), written, value.GetFirstRow()));
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		Assert.IsNull(fixture.Partition.GetPendingRebuild());
		fixture.AssertSpoolsEmpty();
	}

	private static IPartitionRecordStore Store(Fixture fixture) => (IPartitionRecordStore)typeof(DataStoreTablePartition<DataStoreRefRecord>)
		.GetField("_store", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(fixture.Partition)!;

	private static long TrackedBytes(Fixture fixture) => (long)typeof(DataStoreTablePartition<DataStoreRefRecord>)
		.GetField("_trackedBytes", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(fixture.Partition)!;

	[TestMethod]
	public void DiskRebuildDefaultsAreEnabledAndBounded()
	{
		DiskBackedRebuildSettings settings = new();
		Assert.IsTrue(settings.Enabled);
		Assert.IsTrue(settings.HasValidLimits());
		settings.MaxSpoolBytes = 0;
		Assert.IsFalse(settings.HasValidLimits());
	}

	private static DataStoreRefRecord Record(byte value) => new(new BlobId(new byte[20]), new byte[] { value });

	private sealed class Fixture : IAsyncDisposable
	{
		private readonly ServiceProvider _provider;
		private readonly DataStoreRefreshService _refreshes;
		public string TempPayloadRoot { get; } = Path.Combine(Path.GetTempPath(), "jupiter-ref-spool-test-" + Guid.NewGuid().ToString("N"));
		public DataStorePartitionKey Key { get; } = new(new byte[20]);
		public List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> Entries { get; } = new();
		public Func<Task>? BeforeReplay { get; set; }
		public DataStoreSettings Settings { get; } = new()
		{
			BackgroundReadRefreshEnabled = true,
			CompactPartitionsEnabled = true,
			DiskBackedRebuild = new()
			{
				MaxSpoolBytes = 1024,
				MaxConcurrentSpoolBytes = 2048,
			},
		};
		public BlockMaintenanceBudget Budget { get; } = new();
		public DataStoreTablePartition<DataStoreRefRecord> Partition { get; }

		public Fixture(bool compact = true, bool block = false, int? maxRecords = null, int pendingEntries = 65536)
		{
			Settings.BlockPartitions.Enabled = block;
			Settings.BlockPartitions.PendingEntries = pendingEntries;
			IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == Settings);
			_refreshes = new(options, NullLogger<DataStoreRefreshService>.Instance);
			Mock<IDataStoreTableLog> log = new();
			log.Setup(x => x.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>()))
				.Returns((DataStoreSegmentId? _, Action<DataStoreSegmentId, Exception>? _, CancellationToken token) => ReplayAsync(token));
			log.Setup(x => x.RunGarbageCollectionAsync(It.IsAny<CancellationToken>())).ReturnsAsync(1);
			log.Setup(x => x.FlushAsync()).Returns(Task.CompletedTask);
			log.Setup(x => x.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
			log.Setup(x => x.DropPartitionAsync(It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
			Mock<IDataStoreTableLogService> logs = new();
			logs.Setup(x => x.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>())).Returns(log.Object);
			ServiceCollection services = new();
			services.AddLogging();
			services.Configure<BufferedPayloadOptions>(o => o.FilesystemTempPayloadRoot = TempPayloadRoot);
			services.AddSingleton(options);
			services.AddSingleton(Budget);
			services.AddSingleton(logs.Object);
			services.AddSingleton(_refreshes);
			services.AddSingleton(TracerProvider.Default.GetTracer("disk-rebuild-tests"));
			_provider = services.BuildServiceProvider();
			Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(Record(1))));
			PartitionStoreSelection selection = PartitionStoreSelection.Resolve(Settings, hasSortKey: false, compactEnabled: compact);
			if (maxRecords.HasValue)
			{
				selection = selection with { BlockOptions = selection.BlockOptions with { MaxPartitionRecords = maxRecords.Value } };
			}
			Partition = new(_provider, new KeyspaceId("test"), TableType.Ref, "bucket", selection);
		}

		private async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> ReplayAsync([EnumeratorCancellation] CancellationToken token)
		{
			(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)[] captured = Entries.ToArray();
			if (BeforeReplay != null)
			{
				await BeforeReplay();
			}
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in captured)
			{
				token.ThrowIfCancellationRequested();
				yield return (segment, key, payload);
			}
			await Task.CompletedTask;
		}

		public Task<DataStorePartitionValue?> ReadAsync() => Partition.FindAsync(Key, false, false, default);
		public void AssertSpoolsEmpty()
		{
			Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(TempPayloadRoot)).Length);
			Assert.AreEqual((0L, 0L, 0), Budget.Usage);
		}
		public async ValueTask DisposeAsync()
		{
			await _refreshes.DisposeAsync();
			Partition.Dispose();
			await _provider.DisposeAsync();
			if (Directory.Exists(TempPayloadRoot))
			{
				Directory.Delete(TempPayloadRoot, true);
			}
		}
	}
}
