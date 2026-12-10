// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DirectPayloadTests
{
	private const int BufferSize = 256;

	[TestMethod]
	[DataRow(0, 256)]
	[DataRow(1, 256)]
	[DataRow(30, 256)]
	[DataRow(200, 256)]
	[DataRow(200, 7)]
	[DataRow(200, 1)]
	public async Task BorrowedReplayOwnsStoredBytesAndBoundsBuffersAsync(int count, int maxRead)
	{
		List<(DataStorePartitionKey Key, byte[] Payload)> entries = Entries(count);
		using TrackingPool pool = new TrackingPool();
		CompactPartitionStore store = Store();
		await using (TestFile stream = new TestFile(Segment(entries)) { MaxReadSize = maxRead })
		await using (DataStoreObjectStreamReader reader = Reader(stream))
		await using (DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(default, pool))
		{
			await store.BulkLoadPayloadsAsync<ReplayTestRecord>(append => prepared.ReplayAsync(new DataStorePayloadSink((DataStoreSegmentId segment, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => append(key, payload, 1234, true))));
		}
		Assert.AreEqual(0, pool.OutstandingBytes);
		Assert.IsTrue(pool.PeakBytes <= BufferSize * 3, $"Unexpected buffer peak: {pool.PeakBytes}");
		Dictionary<DataStorePartitionKey, byte[]> expected = new Dictionary<DataStorePartitionKey, byte[]>();
		foreach ((DataStorePartitionKey key, byte[] payload) in entries)
		{
			if (payload.Length == 0)
			{
				expected.Remove(key);
			}
			else
			{
				expected[key] = payload;
			}
		}
		Assert.AreEqual(expected.Count, store.Count);
		foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in store.Enumerate())
		{
			CollectionAssert.AreEqual(expected[key], value.GetFirstRow());
			Assert.AreEqual(1234L, value.LastLogWriteTimeUtc.Ticks);
			Assert.IsTrue(value.IsFinalized);
		}
		Assert.AreEqual(expected.Count == 0 ? 0L : 1L, store.MergeCount);
	}

	[TestMethod]
	[DataRow(255)]
	[DataRow(256)]
	[DataRow(257)]
	public async Task ThresholdAndOwnedPayloadCompatibilityAsync(int length)
	{
		List<(DataStorePartitionKey Key, byte[] Payload)> entries = new List<(DataStorePartitionKey, byte[])> { (Key(1), new byte[length - 40]) };
		byte[] bytes = Segment(entries);
		List<(DataStorePartitionKey Key, byte[] Payload)> owned = await ReadOwnedAsync(bytes);
		List<(DataStorePartitionKey Key, byte[] Payload)> borrowed = await ReadBorrowedAsync(bytes);
		AssertEntries(owned, borrowed);
		// Mutating an owned iterator result cannot alter another entry or the original input.
		owned[0].Payload.AsSpan().Fill(0xff);
		Assert.IsTrue(borrowed[0].Payload.All(value => value == 0));
	}

	[TestMethod]
	[DataRow(false, -1)]
	[DataRow(false, int.MaxValue)]
	[DataRow(true, -1)]
	[DataRow(true, int.MaxValue)]
	public async Task MalformedLengthPreservesDeliveredPrefixAsync(bool streaming, int length)
	{
		List<(DataStorePartitionKey Key, byte[] Payload)> entries = Entries(streaming ? 40 : 2);
		byte[] bytes = Segment(entries);
		using MemoryStream data = new MemoryStream();
		data.Write(bytes);
		data.Write(Key(200).ToByteArray());
		using (BinaryWriter writer = new BinaryWriter(data, System.Text.Encoding.UTF8, leaveOpen: true))
		{
			writer.Write(length);
		}
		int delivered = 0;
		await using TestFile stream = new TestFile(data.ToArray());
		await using DataStoreObjectStreamReader reader = Reader(stream);
		await using DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(default);
		await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => prepared.ReplayAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) =>
		{
			Assert.AreEqual(entries[delivered].Key, key);
			CollectionAssert.AreEqual(entries[delivered++].Payload, payload.ToArray());
		})));
		Assert.AreEqual(entries.Count, delivered);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(15)]
	[DataRow(16)]
	[DataRow(30)]
	[DataRow(65)]
	public async Task TruncatedInputMatchesOwnedReaderAsync(int length)
	{
		byte[] data = Segment(Entries(3))[..length];
		List<(DataStorePartitionKey Key, byte[] Payload)> owned = new List<(DataStorePartitionKey, byte[])>();
		List<(DataStorePartitionKey Key, byte[] Payload)> direct = new List<(DataStorePartitionKey, byte[])>();
		Exception? ownedError = null;
		Exception? directError = null;
		try
		{
			owned = await ReadOwnedAsync(data);
		}
		catch (Exception exception)
		{
			ownedError = exception;
		}
		try
		{
			direct = await ReadBorrowedAsync(data);
		}
		catch (Exception exception)
		{
			directError = exception;
		}
		Assert.AreEqual(ownedError?.GetType(), directError?.GetType());
		AssertEntries(owned, direct);
	}

	[TestMethod]
	[DataRow(220, true)]
	[DataRow(240, true)]
	[DataRow(256, false)]
	public async Task StreamingTruncatedTailMatchesOwnedReaderAsync(int firstRecordSize, bool corrupt)
	{
		byte[] data = Segment(new List<(DataStorePartitionKey, byte[])>
		{
			(Key(1), new byte[firstRecordSize - 24]),
			(Key(2), new byte[100])
		})[..(CbObjectStreamHeader.HeaderSize + BufferSize + 30)];
		List<(DataStorePartitionKey Key, byte[] Payload)> owned = new List<(DataStorePartitionKey, byte[])>();
		List<(DataStorePartitionKey Key, byte[] Payload)> direct = new List<(DataStorePartitionKey, byte[])>();
		async Task ReadAsync(bool borrowed)
		{
			await using TestFile stream = new TestFile(data);
			await using DataStoreObjectStreamReader reader = Reader(stream);
			if (borrowed)
			{
				await using DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(default);
				await prepared.ReplayAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => direct.Add((key, payload.ToArray()))));
			}
			else
			{
				await foreach ((DataStorePartitionKey key, byte[] payload) in reader.GetObjectBuffersAsync(default))
				{
					owned.Add((key, payload));
				}
			}
		}
		foreach (bool borrowed in new[] { false, true })
		{
			if (corrupt)
			{
				await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => ReadAsync(borrowed));
			}
			else
			{
				await ReadAsync(borrowed);
			}
		}
		Assert.AreEqual(1, owned.Count);
		AssertEntries(owned, direct);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ChangedLengthFallsBackBeforeDeliveryAsync(bool truncate)
	{
		byte[] initial = Segment(Entries(2));
		byte[] replacement = Segment(Entries(truncate ? 1 : 50));
		await using TestFile stream = new TestFile(initial);
		stream.BeforeFirstRead = file =>
		{
			file.SetLength(0);
			file.Write(replacement);
			file.Position = 0;
		};
		await using DataStoreObjectStreamReader reader = Reader(stream);
		await using DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(default);
		List<(DataStorePartitionKey Key, byte[] Payload)> actual = new List<(DataStorePartitionKey, byte[])>();
		await prepared.ReplayAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => actual.Add((key, payload.ToArray()))));
		AssertEntries(await ReadOwnedAsync(replacement), actual);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task SinkFailureWaitsForReadBeforeReturningBuffersAsync(bool cancel)
	{
		using TrackingPool pool = new TrackingPool();
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		await using TestFile stream = new TestFile(Segment(Entries(100))) { DelayReadNumber = 3 };
		await using DataStoreObjectStreamReader reader = Reader(stream);
		InvalidStreamException expected = new InvalidStreamException("consumer failure");
		DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(cancellation.Token, pool);
		Task replay = prepared.ReplayAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) =>
		{
			if (cancel)
			{
				cancellation.Cancel();
				cancellation.Token.ThrowIfCancellationRequested();
			}
			throw expected;
		}));
		await stream.DelayedReadStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.IsFalse(replay.IsCompleted, "replay must observe the outstanding read before propagating a sink failure");
		Assert.IsTrue(pool.OutstandingBytes >= BufferSize * 2);
		stream.ReleaseRead.SetResult();
		if (cancel)
		{
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => replay);
		}
		else
		{
			Assert.AreSame(expected, await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => replay));
		}
		await prepared.DisposeAsync();
		Assert.AreEqual(0, pool.OutstandingBytes);
		Assert.AreEqual(0, stream.ReadsInFlight);
	}

	[TestMethod]
	public async Task AbandonedPrefetchWaitsForItsReadAsync()
	{
		using TrackingPool pool = new TrackingPool();
		await using TestFile stream = new TestFile(Segment(Entries(100))) { DelayReadNumber = 2 };
		await using DataStoreObjectStreamReader reader = Reader(stream);
		DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(default, pool);
		await stream.DelayedReadStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
		Task dispose = prepared.DisposeAsync().AsTask();
		Assert.IsFalse(dispose.IsCompleted);
		Assert.AreEqual(BufferSize, pool.OutstandingBytes);
		stream.ReleaseRead.SetResult();
		await dispose.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual(0, stream.ReadsInFlight);
		Assert.AreEqual(0, pool.OutstandingBytes);
	}

	[TestMethod]
	public async Task FailedDirectBulkLoadPublishesNothingAndCanRetryAsync()
	{
		CompactPartitionStore store = Store();
		byte[] buffer = new byte[75];
		await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => store.BulkLoadPayloadsAsync<ReplayTestRecord>(append =>
		{
			for (int index = 0; index < 300; index++)
			{
				buffer.AsSpan().Fill((byte)index);
				append(Key(index % 10), buffer.AsSpan(0, index % 74 + 1), index, index % 2 == 0);
			}
			throw new InvalidStreamException("failed after slot reuse");
		}));
		Assert.AreEqual(0, store.Count);
		Assert.AreEqual(0L, store.MergeCount);
		long size = await store.BulkLoadPayloadsAsync<ReplayTestRecord>(append =>
		{
			append(Key(1), buffer, 10, false);
			return Task.CompletedTask;
		});
		buffer.AsSpan().Fill(0);
		Assert.AreEqual(75L, size);
		Assert.AreEqual(1L, store.MergeCount);
		DataStorePartitionValue value = store.Enumerate().Single().Item2;
		Assert.IsFalse(value.IsFinalized);
		Assert.AreEqual(10L, value.LastLogWriteTimeUtc.Ticks);
		Assert.AreEqual((byte)43, value.GetFirstRow()[0]);
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => store.BulkLoadPayloadsAsync<ReplayTestRecord>(_ => Task.CompletedTask));
	}

	[TestMethod]
	[DataRow(false, false, false)]
	[DataRow(false, false, true)]
	[DataRow(true, false, false)]
	[DataRow(true, false, true)]
	[DataRow(true, true, false)]
	[DataRow(true, true, true)]
	public async Task PartitionSelectsBorrowedReplayForFullPackedLoadsAsync(bool compact, bool diskRebuild, bool block)
	{
		await using PartitionFixture fixture = new PartitionFixture(compact, diskRebuild, block);
		Type expected = !compact ? typeof(DictionaryRecordStore) : block ? typeof(BlockPartitionStore) : typeof(CompactPartitionStore);
		void AssertEngine() => Assert.AreEqual(expected, fixture.Partition.GetType().GetField("_store", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(fixture.Partition)!.GetType());
		AssertEngine();
		await fixture.Partition.EnsureHydrationAsync(default);
		Assert.AreEqual(compact ? 1 : 0, fixture.Log.DirectReplays);
		Assert.AreEqual(compact ? 0 : 1, fixture.Log.OwnedReplays);
		Assert.IsTrue(fixture.Partition.IsHydrated);
		Assert.IsFalse(fixture.Partition.IsEmpty);
		Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		await fixture.Partition.EnsureHydrationAsync(default);
		Assert.AreEqual(compact ? 2 : 0, fixture.Log.DirectReplays);
		int owned = fixture.Log.OwnedReplays;
		await fixture.Partition.IncrementallyHydrateAsync(fixture.Log.Segment, default);
		Assert.AreEqual(owned + 1, fixture.Log.OwnedReplays);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		Assert.AreEqual(owned + 2, fixture.Log.OwnedReplays);
		Assert.AreEqual(compact ? 2 : 0, fixture.Log.DirectReplays);
		AssertEngine();
	}

	[TestMethod]
	public async Task ConsumerFormatExceptionFaultsPartitionGateAndAllowsRetryAsync()
	{
		await using PartitionFixture fixture = new PartitionFixture(true, false);
		InvalidStreamException expected = new InvalidStreamException("injected consumer failure");
		fixture.Log.BeforeReplay = sink =>
		{
			// Inject at the real consumer boundary without adding a production fault-injection API.
			System.Reflection.FieldInfo consumer = typeof(DataStorePayloadSink).GetFields(System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)
				.Single(field => field.FieldType == typeof(DataStorePayloadConsumer));
			consumer.SetValue(sink, new DataStorePayloadConsumer((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => throw expected));
		};
		Assert.AreSame(expected, await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => fixture.Partition.EnsureHydrationAsync(default)));
		Assert.IsFalse(fixture.Partition.IsHydrated);
		Assert.IsTrue(fixture.Partition.IsEmpty);
		fixture.Log.BeforeReplay = null;
		await fixture.Partition.EnsureHydrationAsync(default);
		Assert.IsTrue(fixture.Partition.IsHydrated);
		Assert.IsFalse(fixture.Partition.IsEmpty);
		Assert.AreEqual(2, fixture.Log.DirectReplays);
	}

	private sealed class PartitionFixture : IAsyncDisposable
	{
		private readonly Microsoft.Extensions.DependencyInjection.ServiceProvider _provider;
		private readonly string _directory = Directory.CreateTempSubdirectory("jupiter-direct-partition-").FullName;
		public ReplayLog Log { get; } = new ReplayLog();
		public DataStoreTablePartition<Jupiter.Implementation.Blob.DataStoreBlobRecord> Partition { get; }
		public PartitionFixture(bool compact, bool disk, bool block = false)
		{
			DataStoreSettings settings = new DataStoreSettings { BackgroundReadRefreshEnabled = false };
			settings.DiskBackedRebuild.Enabled = disk;
			settings.BlockPartitions.Enabled = block;
			Microsoft.Extensions.DependencyInjection.ServiceCollection services = new Microsoft.Extensions.DependencyInjection.ServiceCollection();
			services.AddLogging();
			services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(monitor => monitor.CurrentValue == settings));
			services.AddSingleton(Mock.Of<IDataStoreTableLogService>(logs => logs.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == Log));
			services.AddSingleton(OpenTelemetry.Trace.TracerProvider.Default.GetTracer("direct-payload-tests"));
			services.Configure<Jupiter.Common.Implementation.BufferedPayloadOptions>(options => options.FilesystemTempPayloadRoot = _directory);
			_provider = services.BuildServiceProvider();
			Partition = new DataStoreTablePartition<Jupiter.Implementation.Blob.DataStoreBlobRecord>(_provider, new KeyspaceId("direct-test"), TableType.Blob, "00", compact);
		}
		public async ValueTask DisposeAsync()
		{
			Partition.Dispose();
			await _provider.DisposeAsync();
			Directory.Delete(_directory, true);
		}
	}

	private sealed class ReplayLog : IDataStoreTableLog, IDataStoreHydrationSource
	{
		public DataStoreSegmentId Segment { get; } = DataStoreSegmentId.NewId();
		public int DirectReplays { get; private set; }
		public int OwnedReplays { get; private set; }
		public Action<DataStorePayloadSink>? BeforeReplay { get; set; }
		private readonly byte[] _payload = Jupiter.Implementation.Blob.DataStoreBlobRecord.Serialize(new Jupiter.Implementation.Blob.DataStoreBlobRecord(new EpicGames.Core.IoHash(new byte[20]), 1, 1));
		public Task ReplayPayloadsAsync(DataStorePayloadSink sink, DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default)
		{
			DirectReplays++;
			BeforeReplay?.Invoke(sink);
			sink.Invoke(Segment, Key(1), _payload);
			return Task.CompletedTask;
		}
		public async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, [System.Runtime.CompilerServices.EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			OwnedReplays++;
			await Task.CompletedTask;
			yield return (Segment, Key(1), _payload);
		}
		public Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default) => Task.CompletedTask;
		public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key) => Task.FromResult<byte[]?>(null);
		public Task FlushAsync() => Task.CompletedTask;
		public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken) => Task.CompletedTask;
		public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default) => Task.CompletedTask;
		public Task DropPartitionAsync(CancellationToken cancellationToken) => Task.CompletedTask;
		public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken) => Task.FromResult(1);
		public TableType Type => TableType.Blob;
		public KeyspaceId Keyspace => new KeyspaceId("direct-test");
		public string Prefix => "00";
		public bool ReadRecentValueSupported => false;
	}

	[TestMethod]
	public async Task SynchronousDeliveryDoesNotAllocatePerRecordAsync()
	{
		const int SmallRecordCount = 20;
		const int LargeRecordCount = 5000;
		// Warm up the full delivery loop before measuring either input size.
		for (int warmup = 0; warmup < 3; warmup++)
		{
			await MeasureSynchronousDeliveryAllocationAsync(LargeRecordCount);
		}

		long minimumSmallAllocation = long.MaxValue;
		long minimumLargeAllocation = long.MaxValue;
		// Minimum samples exclude isolated allocation spikes; the difference excludes fixed per-replay overhead.
		for (int sample = 0; sample < 5; sample++)
		{
			long smallAllocation = await MeasureSynchronousDeliveryAllocationAsync(SmallRecordCount);
			long largeAllocation = await MeasureSynchronousDeliveryAllocationAsync(LargeRecordCount);
			minimumSmallAllocation = Math.Min(minimumSmallAllocation, smallAllocation);
			minimumLargeAllocation = Math.Min(minimumLargeAllocation, largeAllocation);
			Console.WriteLine($"Synchronous payload delivery sample {sample + 1}: {SmallRecordCount} records, {smallAllocation} bytes; {LargeRecordCount} records, {largeAllocation} bytes.");
		}
		long allocationGrowth = minimumLargeAllocation - minimumSmallAllocation;
		Console.WriteLine($"Minimum delivery allocations: {minimumSmallAllocation} / {minimumLargeAllocation} bytes; growth: {allocationGrowth} bytes.");
		Assert.IsTrue(allocationGrowth < 2048, $"Delivery allocation grew by {allocationGrowth} bytes between {SmallRecordCount} and {LargeRecordCount} records.");
	}

	private static async Task<long> MeasureSynchronousDeliveryAllocationAsync(int count)
	{
		List<(DataStorePartitionKey Key, byte[] Payload)> entries = new List<(DataStorePartitionKey, byte[])>();
		for (int index = 0; index < count; index++)
		{
			entries.Add((Key(index), new byte[] { 42 }));
		}
		await using TestFile stream = new TestFile(Segment(entries)) { SynchronousReads = true };
		await using DataStoreObjectStreamReader reader = new DataStoreObjectStreamReader(stream, 128 * 1024, new KeyspaceId("test"), TableType.Blob, "00", DataStoreSegmentId.Zero);
		await using DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(default);
		int delivered = 0;
		DataStorePayloadSink sink = new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => delivered++);
		// The file reads completed synchronously before measurement. This measures only delivery on this thread,
		// independently of the profiler's unreliable process-wide server-GC allocation counter.
		long before = GC.GetAllocatedBytesForCurrentThread();
		Task replay = prepared.ReplayAsync(sink);
		long allocated = GC.GetAllocatedBytesForCurrentThread() - before;
		Assert.IsTrue(replay.IsCompletedSuccessfully);
		await replay;
		Assert.AreEqual(count, delivered);
		return allocated;
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CancellationAtDeliveryStopsReplayAndReleasesBuffersAsync(bool streaming)
	{
		using TrackingPool pool = new TrackingPool();
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		await using TestFile stream = new TestFile(Segment(Entries(streaming ? 100 : 2)));
		await using DataStoreObjectStreamReader reader = Reader(stream);
		int delivered = 0;
		await using (DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(cancellation.Token, pool))
		{
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => prepared.ReplayAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) =>
			{
				delivered++;
				cancellation.Cancel();
			})));
		}
		Assert.AreEqual(1, delivered);
		Assert.AreEqual(0, pool.OutstandingBytes);
	}

	[TestMethod]
	public async Task RedisWrapperForwardsBorrowedReplayAsync()
	{
		string root = Directory.CreateTempSubdirectory("jupiter-payload-redis-").FullName;
		try
		{
			string directory = Path.Combine(root, "Blob", "test", "00");
			Directory.CreateDirectory(directory);
			List<(DataStorePartitionKey Key, byte[] Payload)> expected = Entries(10);
			await File.WriteAllBytesAsync(Path.Combine(directory, DataStoreSegmentId.NewId() + ".bulk"), Segment(expected));
			IOptionsMonitor<DataStoreSettings> settings = Mock.Of<IOptionsMonitor<DataStoreSettings>>(monitor => monitor.CurrentValue == new DataStoreSettings { RootDir = root });
			ServiceCollection services = new ServiceCollection();
			services.AddLogging();
			services.AddSingleton(settings);
			services.AddSingleton(Mock.Of<IOptionsMonitor<GCSettings>>(monitor => monitor.CurrentValue == new GCSettings()));
			services.AddSingleton(Mock.Of<IDataStoreObjectStore>());
			await using ServiceProvider provider = services.BuildServiceProvider();
			using RedisDataStoreTableLog log = new RedisDataStoreTableLog(provider, settings, Mock.Of<StackExchange.Redis.IConnectionMultiplexer>(),
				Microsoft.Extensions.Logging.Abstractions.NullLogger<RedisDataStoreTableLog>.Instance, OpenTelemetry.Trace.TracerProvider.Default.GetTracer("payload-tests"),
				Mock.Of<Jupiter.Implementation.ICloudEventPublisher>(), Mock.Of<Jupiter.Implementation.ICloudEventSource>(), new KeyspaceId("test"), TableType.Blob, "00");
			List<(DataStorePartitionKey Key, byte[] Payload)> actual = new List<(DataStorePartitionKey, byte[])>();
			await ((IDataStoreHydrationSource)log).ReplayPayloadsAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => actual.Add((key, payload.ToArray()))));
			AssertEntries(expected, actual);
		}
		finally
		{
			Directory.Delete(root, true);
		}
	}

	[TestMethod]
	[DataRow(0, 0, false)]
	[DataRow(4, 3, false)]
	[DataRow(8, 255, true)]
	public async Task HeaderValidationMatchesOwnedReaderAsync(int offset, int replacement, bool valid)
	{
		byte[] data = Segment(Entries(2));
		data[offset] = (byte)replacement;
		if (valid)
		{
			AssertEntries(await ReadOwnedAsync(data), await ReadBorrowedAsync(data));
		}
		else
		{
			await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => ReadOwnedAsync(data));
			await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => ReadBorrowedAsync(data));
		}
	}

	[TestMethod]
	[DataRow(256)]
	[DataRow(131072)]
	public async Task ActiveStreamingAndPrefetchHaveABoundedCombinedReservationAsync(int bufferSize)
	{
		using TrackingPool pool = new TrackingPool();
		byte[] data = Segment(Entries(10000));
		await using TestFile first = new TestFile(data);
		await using TestFile next = new TestFile(data);
		await using DataStoreObjectStreamReader firstReader = new DataStoreObjectStreamReader(first, bufferSize, new KeyspaceId("test"), TableType.Ref, "00", DataStoreSegmentId.Zero);
		await using DataStoreObjectStreamReader nextReader = new DataStoreObjectStreamReader(next, bufferSize, new KeyspaceId("test"), TableType.Ref, "00", DataStoreSegmentId.Zero);
		int delivered = 0;
		await using (DataStoreObjectStreamReader.PreparedPayloadRead active = firstReader.PreparePayloadRead(default, pool))
		await using (DataStoreObjectStreamReader.PreparedPayloadRead pending = nextReader.PreparePayloadRead(default, pool))
		{
			await active.ReplayAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => delivered++));
			Assert.AreEqual(10000, delivered);
			Assert.IsTrue(pool.PeakBytes <= bufferSize * 4);
		}
		Assert.AreEqual(0, pool.OutstandingBytes);
		Console.WriteLine($"Active stream plus prefetch: buffer {bufferSize}, peak reserved bytes {pool.PeakBytes}.");
	}

	private static CompactPartitionStore Store() => new CompactPartitionStore(Mock.Of<IOptionsMonitor<DataStoreSettings>>(monitor => monitor.CurrentValue == new DataStoreSettings()), payloadChunkShift: 4);
	private static DataStorePartitionKey Key(int value)
	{
		byte[] bytes = new byte[20];
		BinaryPrimitives.WriteInt32LittleEndian(bytes, value);
		return new DataStorePartitionKey(bytes);
	}
	private static DataStoreObjectStreamReader Reader(FileStream stream) => new DataStoreObjectStreamReader(stream, BufferSize, new KeyspaceId("test"), TableType.Ref, "00", DataStoreSegmentId.Zero);
	private static List<(DataStorePartitionKey Key, byte[] Payload)> Entries(int count)
	{
		List<(DataStorePartitionKey, byte[])> entries = new List<(DataStorePartitionKey, byte[])>();
		for (int index = 0; index < count; index++)
		{
			byte[] payload = new byte[index % 13 == 0 ? 0 : 1 + index % 173];
			payload.AsSpan().Fill((byte)index);
			entries.Add((Key(index % 31), payload));
		}
		return entries;
	}
	private static byte[] Segment(List<(DataStorePartitionKey Key, byte[] Payload)> entries)
	{
		using MemoryStream stream = new MemoryStream();
		new CbObjectStreamHeader().WriteToStream(stream);
		using BinaryWriter writer = new BinaryWriter(stream);
		foreach ((DataStorePartitionKey key, byte[] payload) in entries)
		{
			writer.Write(key.ToByteArray());
			writer.Write(payload.Length);
			writer.Write(payload);
		}
		return stream.ToArray();
	}
	private static async Task<List<(DataStorePartitionKey Key, byte[] Payload)>> ReadOwnedAsync(byte[] data)
	{
		await using TestFile stream = new TestFile(data);
		await using DataStoreObjectStreamReader reader = Reader(stream);
		List<(DataStorePartitionKey, byte[])> entries = new List<(DataStorePartitionKey, byte[])>();
		await foreach ((DataStorePartitionKey key, byte[] payload) in reader.GetObjectBuffersAsync(default))
		{
			entries.Add((key, payload));
		}
		return entries;
	}
	private static async Task<List<(DataStorePartitionKey Key, byte[] Payload)>> ReadBorrowedAsync(byte[] data)
	{
		await using TestFile stream = new TestFile(data);
		await using DataStoreObjectStreamReader reader = Reader(stream);
		await using DataStoreObjectStreamReader.PreparedPayloadRead prepared = reader.PreparePayloadRead(default);
		List<(DataStorePartitionKey, byte[])> entries = new List<(DataStorePartitionKey, byte[])>();
		await prepared.ReplayAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => entries.Add((key, payload.ToArray()))));
		return entries;
	}
	private static void AssertEntries(List<(DataStorePartitionKey Key, byte[] Payload)> expected, List<(DataStorePartitionKey Key, byte[] Payload)> actual)
	{
		Assert.AreEqual(expected.Count, actual.Count);
		for (int index = 0; index < expected.Count; index++)
		{
			Assert.AreEqual(expected[index].Key, actual[index].Key);
			CollectionAssert.AreEqual(expected[index].Payload, actual[index].Payload);
		}
	}

	private sealed class TestFile : FileStream
	{
		private int _reads;
		public int ReadsInFlight { get; private set; }
		public int MaxReadSize { get; init; } = int.MaxValue;
		public int DelayReadNumber { get; init; }
		public bool SynchronousReads { get; init; }
		public Action<FileStream>? BeforeFirstRead { get; set; }
		public TaskCompletionSource DelayedReadStarted { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		public TaskCompletionSource ReleaseRead { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		public TestFile(byte[] bytes) : base(Path.Combine(Path.GetTempPath(), $"jupiter-payload-{Guid.NewGuid():N}.bulk"), FileMode.CreateNew, FileAccess.ReadWrite, FileShare.ReadWrite, 1, FileOptions.Asynchronous | FileOptions.DeleteOnClose)
		{
			Write(bytes);
			Position = 0;
		}
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			ReadsInFlight++;
			try
			{
				BeforeFirstRead?.Invoke(this);
				BeforeFirstRead = null;
				if (++_reads == DelayReadNumber)
				{
					DelayedReadStarted.SetResult();
					await ReleaseRead.Task; // Deliberately ignores cancellation to verify observation before buffer release.
				}
				if (SynchronousReads)
				{
					return base.Read(buffer.Span[..Math.Min(buffer.Length, MaxReadSize)]);
				}
				return await base.ReadAsync(buffer[..Math.Min(buffer.Length, MaxReadSize)], cancellationToken);
			}
			finally
			{
				ReadsInFlight--;
			}
		}
	}

	private sealed class TrackingPool : MemoryPool<byte>
	{
		public int OutstandingBytes { get; private set; }
		public int PeakBytes { get; private set; }
		public override int MaxBufferSize => int.MaxValue;
		public override IMemoryOwner<byte> Rent(int minBufferSize = -1)
		{
			OutstandingBytes += minBufferSize;
			PeakBytes = Math.Max(PeakBytes, OutstandingBytes);
			return new Owner(this, minBufferSize);
		}
		protected override void Dispose(bool disposing) { }
		private sealed class Owner(TrackingPool pool, int size) : IMemoryOwner<byte>
		{
			private readonly byte[] _bytes = new byte[size];
			private bool _disposed;
			public Memory<byte> Memory => !_disposed ? _bytes : throw new ObjectDisposedException(nameof(Owner));
			public void Dispose()
			{
				Assert.IsFalse(_disposed);
				_disposed = true;
				_bytes.AsSpan().Fill(0xff);
				pool.OutstandingBytes -= _bytes.Length;
			}
		}
	}
}
