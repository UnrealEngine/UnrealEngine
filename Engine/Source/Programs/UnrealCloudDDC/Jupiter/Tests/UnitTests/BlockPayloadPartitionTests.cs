// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common.Implementation;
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
[DoNotParallelize]
public class BlockPayloadPartitionTests
{
	private static DataStorePartitionKey Key => new(new byte[20]);
	private static DataStoreRefRecord Record(byte value) => new(new BlobId(new byte[20]), new byte[] { value });

	[TestMethod]
	public async Task RecentValueAndTombstoneTakePrecedenceOverUnavailablePayloadAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		foreach (string file in Directory.GetFiles(fixture.Root, "*.payload", SearchOption.AllDirectories))
		{
			File.Delete(file);
		}
		fixture.Recent = DataStoreRefRecord.Serialize(Record(2));
		PartitionReadResult full = await fixture.Partition.FindRecordAsync(Key, true, true, true, default);
		CollectionAssert.AreEqual(fixture.Recent, full.Value!.Value.GetFirstRow());
		PartitionReadResult metadata = await fixture.Partition.FindRecordAsync(Key, true, true, false, default);
		Assert.IsTrue(metadata.Metadata.HasValue);
		fixture.Recent = Array.Empty<byte>();
		Assert.IsFalse((await fixture.Partition.FindRecordAsync(Key, true, true, false, default)).Found);
		fixture.Recent = null;
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => fixture.Partition.FindRecordAsync(Key, true, true, true, default));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MetadataRetentionRefreshAppendsCompleteBytesWithoutWarmingAsync(bool background)
	{
		await using Fixture fixture = new(background);
		await fixture.LoadAsync(true);
		PartitionReadResult result = await fixture.Partition.FindRecordAsync(Key, false, true, false, default);
		Assert.IsTrue(result.Metadata.HasValue);
		if (background)
		{
			Assert.AreEqual(0, fixture.Appends.Count);
			// The only durable segment may already be collected; the queued read must survive the rebuild.
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(10));
		}
		Assert.AreEqual(1, fixture.Appends.Count);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(1)), fixture.Appends[0]);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		PartitionReadResult refreshed = await fixture.Partition.FindRecordAsync(Key, false, true, false, default);
		Assert.IsTrue(refreshed.Metadata!.Value.LastLogWriteTimeUtc > DateTime.UtcNow.AddMinutes(-1));
	}

	[TestMethod]
	public async Task ColdDuplicateWriteIsSuppressedButDifferentInlineBytesAreAppendedAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		await fixture.Partition.InsertAsync(Key, Record(1), true, default);
		Assert.AreEqual(0, fixture.Appends.Count);
		await fixture.Partition.InsertAsync(Key, Record(2), true, default);
		Assert.AreEqual(1, fixture.Appends.Count);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(2)), fixture.Appends[0]);
	}

	[TestMethod]
	public async Task FactoryPagesOnlyRefsAndSelectionSurvivesReloadAsync()
	{
		await using Fixture fixture = new();
		using DataStoreTablePartition<DataStoreBlobRecord> blobs = new(fixture.Provider, new("test"), TableType.Blob, "00", compactPartitions: true);
		using DataStoreTablePartition<DataStoreCidRecord> cids = new(fixture.Provider, new("test"), TableType.Cid, "00", compactPartitions: true);
		Assert.IsFalse(Store(blobs).UsesPayloadFiles);
		Assert.IsFalse(Store(cids).UsesPayloadFiles);
		Assert.IsTrue(fixture.Store.UsesPayloadFiles);
		fixture.Settings.BlockPartitions.PayloadPaging.Enabled = false;
		await fixture.LoadAsync(false);
		Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		Assert.IsTrue(fixture.Store.UsesPayloadFiles);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ResidentPayloadMetricTracksOwnershipIndependentlyOfLogicalSizeAsync(bool paged)
	{
		using PayloadMetrics metrics = new();
		string keyspace = "memory-" + Guid.NewGuid().ToString("N");
		await using Fixture fixture = new(paged: paged, keyspace: keyspace);
		byte[] payload = DataStoreRefRecord.Serialize(Record(1));
		await fixture.Partition.InsertAsync(Key, Record(1), true, default);
		Assert.AreEqual((long)payload.Length, metrics.Read("datastore.partition.size", keyspace));
		Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
		Assert.IsTrue(await fixture.Store.DrainAsync());
		Assert.AreEqual((long)payload.Length, metrics.Read("datastore.partition.size", keyspace));
		Assert.AreEqual(paged ? 0L : payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
		await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
		Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
		using (BlockPartitionStore.ReadLease captured = fixture.Store.CaptureRead(Key)!)
		{
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			Assert.AreEqual(0L, metrics.Read("datastore.partition.size", keyspace));
			Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace), "Retired blocks/cache must remain attributed until their payload ownership is released.");
			fixture.Storage.Sweep();
			Assert.AreEqual(paged ? 0L : payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			CollectionAssert.AreEqual(payload, (await captured.ReadAsync(true, default)).GetFirstRow());
		}
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
	}

	[TestMethod]
	public async Task ResidentPayloadMetricSeparatesKeyspacesAndAccountsForCacheEvictionAsync()
	{
		using PayloadMetrics metrics = new();
		string firstKeyspace = "memory-a-" + Guid.NewGuid().ToString("N");
		string secondKeyspace = "memory-b-" + Guid.NewGuid().ToString("N");
		await using Fixture first = new(keyspace: firstKeyspace, cacheBytes: 281);
		await using Fixture second = new(keyspace: secondKeyspace);
		byte[] keyBytes = new byte[20];
		keyBytes[0] = 1;
		DataStorePartitionKey otherKey = new(keyBytes);
		await first.Partition.InsertAsync(Key, Record(1), true, default);
		await first.Partition.InsertAsync(otherKey, Record(2), true, default);
		DataStoreRefRecord larger = new(new BlobId(new byte[20]), new byte[50]);
		await second.Partition.InsertAsync(Key, larger, true, default);
		Assert.IsTrue(await first.Store.DrainAsync());
		Assert.IsTrue(await second.Store.DrainAsync());
		Assert.AreEqual(50L, metrics.Read("datastore.partition.size", firstKeyspace));
		Assert.AreEqual(74L, metrics.Read("datastore.partition.size", secondKeyspace));
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", firstKeyspace));
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", secondKeyspace));
		await first.Partition.FindRecordAsync(Key, false, true, true, default);
		await second.Partition.FindRecordAsync(Key, false, true, true, default);
		Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", firstKeyspace));
		Assert.AreEqual(74L, metrics.Read("datastore.block.resident_payload_bytes", secondKeyspace));
		int misses = 0;
		first.Storage.BeforeRead = () => misses++;
		await first.Partition.FindRecordAsync(otherKey, false, true, true, default);
		await first.Partition.FindRecordAsync(Key, false, true, true, default);
		Assert.AreEqual(2, misses, "The first key must have been evicted to admit the second.");
		Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", firstKeyspace));
		Assert.AreEqual(50L, metrics.Read("datastore.partition.size", firstKeyspace));
		Assert.IsTrue(await first.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		first.Storage.Sweep();
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", firstKeyspace));
		Assert.AreEqual(74L, metrics.Read("datastore.block.resident_payload_bytes", secondKeyspace));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task HydrationAndRebuildKeepResidentPayloadMetricBalancedAsync(bool paged)
	{
		using PayloadMetrics metrics = new();
		string keyspace = "memory-rebuild-" + Guid.NewGuid().ToString("N");
		await using (Fixture fixture = new(paged: paged, keyspace: keyspace))
		{
			fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(Record(1))));
			await fixture.Partition.EnsureHydrationAsync(default);
			Assert.AreEqual(25L, metrics.Read("datastore.partition.size", keyspace));
			Assert.AreEqual(paged ? 0L : 25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
			Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			Assert.AreEqual(25L, metrics.Read("datastore.partition.size", keyspace));
			Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			fixture.Storage.Sweep();
			Assert.AreEqual(paged ? 0L : 25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
			Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
		}
		Assert.AreEqual(0L, metrics.Read("datastore.partition.size", keyspace));
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CopyingReaderKeepsRetiredPayloadMetricUntilReleaseAsync(bool shutdown)
	{
		using PayloadMetrics metrics = new();
		string keyspace = "memory-copy-" + Guid.NewGuid().ToString("N");
		string otherKeyspace = "memory-other-" + Guid.NewGuid().ToString("N");
		await using Fixture fixture = new(keyspace: keyspace);
		await using Fixture other = new(keyspace: otherKeyspace);
		await fixture.LoadAsync(false);
		await other.LoadAsync(false);
		await other.Partition.FindRecordAsync(Key, false, true, true, default);
		using BlockPartitionStore.ReadLease captured = fixture.Store.CaptureRead(Key)!;
		byte[] payload = (await captured.ReadAsync(true, default)).GetFirstRow();
		using ManualResetEventSlim release = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeCacheReadCopy = () =>
		{
			entered.SetResult();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<DataStorePartitionValue> read = Task.Run(async () => await captured.ReadAsync(true, default));
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			await Task.Run(() =>
			{
				if (shutdown)
				{
					fixture.Storage.Dispose();
				}
				fixture.Storage.Sweep();
			}).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(0L, metrics.Read("datastore.partition.size", keyspace));
			Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			release.Set();
			CollectionAssert.AreEqual(payload, (await read).GetFirstRow());
			Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", otherKeyspace));
			fixture.Storage.Sweep();
			Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", keyspace), "Final release must subtract the charge exactly once.");
		}
		finally
		{
			release.Set();
			await read;
		}
	}

	private sealed class PayloadMetrics : IDisposable
	{
		private readonly MeterListener _listener = new();
		private readonly object _gate = new();
		private readonly Dictionary<(string Name, string Keyspace), long> _values = new();
		internal PayloadMetrics()
		{
			_listener.InstrumentPublished = (instrument, listener) =>
			{
				if (instrument.Name is "datastore.partition.size" or "datastore.block.resident_payload_bytes")
				{
					listener.EnableMeasurementEvents(instrument);
				}
			};
			_listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
			{
				string? keyspace = null;
				bool isRef = false;
				foreach (KeyValuePair<string, object?> tag in tags)
				{
					if (tag.Key == "datastore.keyspace")
					{
						keyspace = tag.Value as string;
					}
					if (tag.Key == "datastore.table_type")
					{
						isRef = Equals(tag.Value, "Ref");
					}
				}
				if (keyspace != null && isRef)
				{
					lock (_gate)
					{
						(string Name, string Keyspace) key = (instrument.Name, keyspace);
						_values[key] = _values.GetValueOrDefault(key) + value;
					}
				}
			});
			_listener.Start();
		}
		internal long Read(string name, string keyspace)
		{
			lock (_gate)
			{
				return _values.GetValueOrDefault((name, keyspace));
			}
		}
		public void Dispose() => _listener.Dispose();
	}

	private static BlockPartitionStore Store<T>(DataStoreTablePartition<T> partition) where T : struct, IDataStoreTableObject<T>
		=> (BlockPartitionStore)partition.GetType().GetField("_store", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(partition)!;

	private sealed class Fixture : IAsyncDisposable
	{
		internal string Root { get; } = Path.Combine(Path.GetTempPath(), "jupiter-payload-partition-" + Guid.NewGuid().ToString("N"));
		internal ServiceProvider Provider { get; }
		internal DataStoreSettings Settings { get; }
		internal DataStoreTablePartition<DataStoreRefRecord> Partition { get; }
		internal BlockPartitionStore Store => BlockPayloadPartitionTests.Store(Partition);
		internal BlockPayloadStorage Storage => Provider.GetRequiredService<BlockPayloadStorage>();
		internal DataStoreRefreshService Refreshes => Provider.GetRequiredService<DataStoreRefreshService>();
		internal List<byte[]> Appends { get; } = new();
		internal List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> Entries { get; } = new();
		internal byte[]? Recent { get; set; }

		internal Fixture(bool background = false, bool paged = true, string keyspace = "test", long cacheBytes = 8L * 1024 * 1024 * 1024)
		{
			Settings = new()
			{
				BackgroundReadRefreshEnabled = background, CompactPartitionsEnabled = true, DehydrationEnabled = true,
				BlockPartitions = new() { Enabled = true, PayloadPaging = new() { Enabled = paged, RootDir = Root, MaxDiskBytes = 1024 * 1024, MaxResidentBytes = cacheBytes } },
			};
			Mock<IDataStoreTableLog> log = new();
			log.SetupGet(x => x.ReadRecentValueSupported).Returns(true);
			log.Setup(x => x.ReadRecentValueAsync(It.IsAny<DataStorePartitionKey>())).ReturnsAsync(() => Recent);
			log.Setup(x => x.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>())).Returns(ReplayEntriesAsync());
			log.Setup(x => x.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>())).Returns((DataStorePartitionKey _, byte[] payload, CancellationToken _) =>
			{
				Appends.Add(payload);
				return Task.CompletedTask;
			});
			log.Setup(x => x.RunGarbageCollectionAsync(It.IsAny<CancellationToken>())).ReturnsAsync(1);
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == Settings));
			services.Configure<BufferedPayloadOptions>(o => o.FilesystemTempPayloadRoot = Root + "-temp");
			services.AddSingleton<BlockPayloadStorage>();
			services.AddSingleton<DataStoreRefreshService>();
			services.AddSingleton(TracerProvider.Default.GetTracer("paging-tests"));
			services.AddSingleton(Mock.Of<IDataStoreTableLogService>(l => l.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == log.Object));
			Provider = services.BuildServiceProvider();
			Partition = new(Provider, new(keyspace), TableType.Ref, "bucket", compactPartitions: true);
		}

		internal async Task LoadAsync(bool expired)
		{
			await Partition.EnsureHydrationAsync(default);
			Store.Upsert(Key, new(DataStoreRefRecord.Serialize(Record(1)), true, expired ? DateTime.UtcNow.AddDays(-8) : DateTime.UtcNow), deferMerge: true);
			Assert.IsTrue(await Store.DrainAsync());
		}

		private async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> ReplayEntriesAsync()
		{
			await Task.CompletedTask;
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in Entries)
			{
				yield return (segment, key, payload);
			}
		}

		public async ValueTask DisposeAsync()
		{
			await Refreshes.StopAsync(default);
			Partition.Dispose();
			Storage.Sweep();
			await Provider.DisposeAsync();
			if (Directory.Exists(Root))
			{
				Directory.Delete(Root, true);
			}
			if (Directory.Exists(Root + "-temp"))
			{
				Directory.Delete(Root + "-temp", true);
			}
		}
	}
}
