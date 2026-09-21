// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Jupiter.Common.Implementation;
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
	[DataRow(false)]
	[DataRow(true)]
	public async Task DisabledOrDictionaryRebuildDoesNotRequireDiskAsync(bool compact)
	{
		await using Fixture fixture = new(compact);
		fixture.Settings.DiskBackedRebuild.Enabled = !compact;
		fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = 0;
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		Assert.IsNotNull(await fixture.ReadAsync());
	}

	[TestMethod]
	[DataRow("missing")]
	[DataRow("update")]
	[DataRow("delete")]
	public async Task DiskRebuildPreservesPendingReadWithoutResurrectingDeletedDataAsync(string replay)
	{
		await using Fixture fixture = new();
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
	[DataRow("drop")]
	[DataRow("dehydrate")]
	[DataRow("cancel")]
	[DataRow("write")]
	public async Task DiskRebuildHonorsChangesBeforeSwapAsync(string change)
	{
		await using Fixture fixture = new();
		using CancellationTokenSource cancellation = new();
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		bool hookRan = false;
		DataStoreRebuildTestHooks.BeforeSwapAsync = async () =>
		{
			hookRan = true;
			if (change == "drop") { await fixture.Partition.DropPartitionAsync(default); }
			if (change == "dehydrate") { Assert.IsFalse(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default)); }
			if (change == "cancel") { await cancellation.CancelAsync(); }
			if (change == "write") { await fixture.Partition.InsertAsync(fixture.Key, Record(2), true, default); }
		};
		try
		{
			Assert.AreEqual(change is "write" or "dehydrate", await fixture.Partition.RebuildIfPendingAsync(cancellation.Token));
			Assert.IsTrue(hookRan);
			if (change == "drop")
			{
				Assert.IsNull(await fixture.ReadAsync(), "the discarded generation must not be published");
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
	public async Task SpoolFailureKeepsServingStoreAndPendingCleanupAsync()
	{
		await using Fixture fixture = new();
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
		public DataStoreTablePartition<DataStoreRefRecord> Partition { get; }

		public Fixture(bool compact = true)
		{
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
			services.AddSingleton(logs.Object);
			services.AddSingleton(_refreshes);
			services.AddSingleton(TracerProvider.Default.GetTracer("disk-rebuild-tests"));
			_provider = services.BuildServiceProvider();
			Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(Record(1))));
			Partition = new(_provider, new KeyspaceId("test"), TableType.Ref, "bucket", compactPartitions: compact);
		}

		private async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> ReplayAsync([EnumeratorCancellation] CancellationToken token)
		{
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in Entries.ToArray())
			{
				token.ThrowIfCancellationRequested();
				yield return (segment, key, payload);
			}
			await Task.CompletedTask;
		}

		public Task<DataStorePartitionValue?> ReadAsync() => Partition.FindAsync(Key, false, false, default);
		public void AssertSpoolsEmpty() => Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(TempPayloadRoot)).Length);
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
