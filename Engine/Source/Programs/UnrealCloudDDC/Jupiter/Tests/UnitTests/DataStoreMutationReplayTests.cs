// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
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
public class DataStoreMutationReplayTests
{
	[TestMethod]
	[DataRow(0, false)]
	[DataRow(1, false)]
	[DataRow(1, true)]
	[DataRow(2, false)]
	[DataRow(2, true)]
	[DataRow(3, true)]
	public async Task MutationContractEnablesReplayForAnotherRecordLayoutAsync(int engine, bool disk)
	{
		string root = Path.Combine(Path.GetTempPath(), "mutation-replay-" + Guid.NewGuid().ToString("N"));
		DataStorePartitionKey key = new(new byte[20]);
		DataStoreSegmentId first = new(0, 1, 1, 1);
		DataStoreSegmentId second = new(0, 2, 1, 1);
		MutationRecord newer = Record(2, 20);
		MutationRecord older = Record(1, 10);
		List<(DataStoreSegmentId, DataStorePartitionKey, byte[])> entries = new()
		{
			(first, key, MutationRecord.Serialize(newer)),
			(second, key, MutationRecord.Serialize(older)),
		};
		ReplayLog log = new(engine == 3 ? TableType.Ref : TableType.Blob, entries);
		DataStoreSettings settings = new()
		{
			CompactPartitionsEnabled = engine != 0,
			DehydrationEnabled = true,
			DiskBackedRebuild = new() { Enabled = disk },
			BlockPartitions = new() { Enabled = engine >= 2, PayloadPaging = new() { Enabled = engine == 3, RootDir = Path.Combine(root, "payloads") } },
		};
		ServiceCollection services = new();
		services.AddLogging();
		services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(options => options.CurrentValue == settings));
		services.Configure<BufferedPayloadOptions>(options => options.FilesystemTempPayloadRoot = Path.Combine(root, "temp"));
		services.AddSingleton<BlockPayloadStorage>();
		services.AddSingleton(TracerProvider.Default.GetTracer("mutation-replay-tests"));
		services.AddSingleton(Mock.Of<IDataStoreTableLogService>(logs => logs.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == log));
		try
		{
			await using ServiceProvider provider = services.BuildServiceProvider();
			// Ref selects the existing paged storage layout; the record contract and bytes are unrelated to Ref.
			using DataStoreTablePartition<MutationRecord> partition = new(provider, new KeyspaceId("mutation-tests"),
				log.Type, "partition", settings.CompactPartitionsEnabled);
			await CheckAsync(newer, first);
			MutationRecord refreshed = newer with { Metadata = newer.Metadata with { FreshnessUtcTicks = newer.Metadata.FreshnessUtcTicks + 1 } };
			entries.Clear();
			entries.Add((second, key, MutationRecord.Serialize(refreshed)));
			entries.Add((second, key, MutationRecord.Serialize(older)));
			await partition.IncrementallyHydrateAsync(second, default);
			await CheckAsync(refreshed, second);
			await partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await partition.RebuildIfPendingAsync(default));
			await CheckAsync(refreshed, second);
			Assert.IsTrue(await partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			await CheckAsync(refreshed, second);
			Assert.AreEqual(0, log.Appends);

			async Task CheckAsync(MutationRecord expected, DataStoreSegmentId age)
			{
				DataStorePartitionValue? value = await partition.ReadWithoutRefreshAsync(key, default);
				Assert.IsNotNull(value);
				CollectionAssert.AreEqual(MutationRecord.Serialize(expected), value.Value.GetFirstRow());
				Assert.AreEqual(age.AsTimeOffset().UtcDateTime, value.Value.LastLogWriteTimeUtc);
			}
		}
		finally
		{
			if (Directory.Exists(root))
			{
				Directory.Delete(root, true);
			}
		}
	}

	[TestMethod]
	[DataRow(0, 0)]
	[DataRow(1, 0)]
	[DataRow(1, 1)]
	[DataRow(1, 2)]
	[DataRow(2, 0)]
	[DataRow(2, 1)]
	[DataRow(2, 2)]
	public async Task ReplayUsesTheGenericRecordContractAsync(int engine, int path)
	{
		IOptionsMonitor<DataStoreSettings> settings = Mock.Of<IOptionsMonitor<DataStoreSettings>>(options => options.CurrentValue == new DataStoreSettings());
		IPartitionRecordStore store = engine switch
		{
			0 => new DictionaryRecordStore(),
			1 => new CompactPartitionStore(settings),
			_ => new BlockPartitionStore(settings),
		};
		string root = Path.Combine(Path.GetTempPath(), "generic-replay-" + Guid.NewGuid());
		DataStorePartitionKey key = new(new byte[20]);
		byte[] newer = MutationRecord.Serialize(Record(2, 20));
		byte[] older = MutationRecord.Serialize(Record(1, 10));
		(DataStorePartitionKey Key, DataStorePartitionValue Value)[] entries = { (key, new(newer, false)), (key, new(older, false)) };
		try
		{
			await CheckAsync<ReplayTestRecord>(older);
			await CheckAsync<MutationRecord>(newer);
			await CheckAsync<DataStoreCidRecord>(older);
			await CheckAsync<MutationRecord>(newer);
		}
		finally
		{
			store.Clear();
			if (Directory.Exists(root))
			{
				Directory.Delete(root, true);
			}
		}

		async Task CheckAsync<TRecord>(byte[] expected) where TRecord : struct, IDataStoreTableObject<TRecord>
		{
			if (path == 0)
			{
				await store.BulkLoadAsync<TRecord>(entries.ToAsyncEnumerable());
			}
			else if (path == 1)
			{
				await ((IPartitionPayloadStore)store).BulkLoadPayloadsAsync<TRecord>(append =>
				{
					foreach ((DataStorePartitionKey entryKey, DataStorePartitionValue entryValue) in entries)
					{
						append(entryKey, entryValue.GetFirstRow(), entryValue.LastLogWriteTimeUtc.Ticks, entryValue.IsFinalized);
					}
					return Task.CompletedTask;
				}, default);
			}
			else
			{
				await ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<TRecord>(entries.ToAsyncEnumerable(), new(), root, NullLogger.Instance);
			}
			Assert.IsTrue(store.TryGetValue(key, out DataStorePartitionValue value));
			CollectionAssert.AreEqual(expected, value.GetFirstRow());
			store.Clear();
		}
	}

	[TestMethod]
	public void ReplayUsesRecordReducerAndConservativeAge()
	{
		MutationRecord newer = Record(2, 20);
		MutationRecord olderFinalized = newer with { Metadata = newer.Metadata with { FreshnessUtcTicks = newer.Metadata.FreshnessUtcTicks - 1, IsFinalized = true } };
		MutationRecord refreshed = newer with { Metadata = newer.Metadata with { FreshnessUtcTicks = newer.Metadata.FreshnessUtcTicks + 1 } };
		DataStorePartitionValue resident = new(MutationRecord.Serialize(newer), false, new DateTime(100, DateTimeKind.Utc));
		DataStorePartitionValue finalized = PartitionReplayBuffer.ResolveValue<MutationRecord>(resident, new(MutationRecord.Serialize(olderFinalized), true, new DateTime(200, DateTimeKind.Utc)));
		DataStorePartitionValue combined = PartitionReplayBuffer.ResolveValue<MutationRecord>(finalized, new(MutationRecord.Serialize(refreshed), false, new DateTime(300, DateTimeKind.Utc)));
		MutationRecord expected = MutationRecord.Merge(MutationRecord.Merge(newer, olderFinalized).Record, refreshed).Record;
		CollectionAssert.AreEqual(MutationRecord.Serialize(expected), combined.GetFirstRow());
		Assert.AreEqual(100L, combined.LastLogWriteTimeUtc.Ticks);
		Assert.IsTrue(combined.IsFinalized);
		Assert.ThrowsExactly<InvalidDataException>(() => PartitionReplayBuffer.ResolveValue<MutationRecord>(resident, new(MutationRecord.Serialize(Record(2, 30)), false)));
	}

	[TestMethod]
	public void InsertOnlyImportDoesNotEnableMutationReplay()
	{
		Assert.AreEqual(DataStoreMergeCapabilities.InsertOnly, DataStoreCidRecord.MergeCapabilities);
		Assert.AreEqual(0, PartitionReplayBuffer.GetMergeHeaderLength<DataStoreCidRecord>());
	}

	[TestMethod]
	public void MutationReplayRejectsHeadersAboveItsSupportedBound()
	{
		Assert.ThrowsExactly<InvalidOperationException>(() => PartitionReplayBuffer.GetMergeHeaderLength<OversizedHeaderRecord>());
	}

	private readonly struct OversizedHeaderRecord : IDataStoreTableObject<OversizedHeaderRecord>
	{
		public static DataStoreMergeCapabilities MergeCapabilities => DataStoreMergeCapabilities.Mutation;
		static int IDataStoreTableObject<OversizedHeaderRecord>.MergeHeaderLength => PartitionReplayBuffer.MaxMergeHeaderLength + 1;
		public static byte[] Serialize(OversizedHeaderRecord record) => throw new NotSupportedException();
		public static void Deserialize(byte[] payload, out OversizedHeaderRecord record) => throw new NotSupportedException();
		public static bool HasSortKey() => false;
		public static byte[] GetSortKey(OversizedHeaderRecord record) => Array.Empty<byte>();
	}

	private static MutationRecord Record(byte mutation, int value)
	{
		byte[] id = new byte[12];
		id[^1] = mutation;
		return new(value, new(new CbObjectId(id), new DateTime(2026, 1, 1).Ticks, false, false));
	}

	private sealed class ReplayLog(TableType type, List<(DataStoreSegmentId, DataStorePartitionKey, byte[])> entries) : IDataStoreTableLog, IDataStoreHydrationSource
	{
		public TableType Type => type;
		public KeyspaceId Keyspace => new("mutation-tests");
		public string Prefix => "partition";
		public bool ReadRecentValueSupported => false;
		public int Appends { get; private set; }
		public IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null,
			Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default)
			=> entries.ToArray().ToAsyncEnumerable();
		public Task ReplayPayloadsAsync(DataStorePayloadSink sink, DataStoreSegmentId? startSegment = null,
			Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default)
		{
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in entries)
			{
				sink.Invoke(segment, key, payload);
			}
			return Task.CompletedTask;
		}
		public Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
		{
			Appends++;
			return Task.CompletedTask;
		}
		public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key) => Task.FromResult<byte[]?>(null);
		public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken) => Task.FromResult(1);
		public Task FlushAsync() => Task.CompletedTask;
		public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken) => Task.CompletedTask;
		public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default) => Task.CompletedTask;
		public Task DropPartitionAsync(CancellationToken cancellationToken) => Task.CompletedTask;
	}

	// A different header layout exercises the contract without any Ref serializer, hash or offset.
	private readonly record struct MutationRecord(int Value, DataStoreMergeMetadata Metadata) : IDataStoreTableObject<MutationRecord>
	{
		private const int HeaderLength = sizeof(int) + DataStoreMergeMetadata.SerializedLength;
		public static DataStoreMergeCapabilities MergeCapabilities => DataStoreMergeCapabilities.Mutation | DataStoreMergeCapabilities.Freshness | DataStoreMergeCapabilities.StickyFinalization;
		public static int PayloadHeaderLength => sizeof(int);
		static int IDataStoreTableObject<MutationRecord>.MergeHeaderLength => HeaderLength;
		static MutationRecord IDataStoreTableObject<MutationRecord>.ReadMergeHeader(ReadOnlySpan<byte> header, int serializedLength)
			=> new(BinaryPrimitives.ReadInt32LittleEndian(header), DataStoreMergeMetadata.Read(header[sizeof(int)..]));
		static DataStoreMergeMetadata IDataStoreTableObject<MutationRecord>.GetMergeMetadata(MutationRecord record) => record.Metadata;
		static void IDataStoreTableObject<MutationRecord>.WriteMergeMetadata(Span<byte> header, DataStoreMergeMetadata metadata)
			=> metadata.Write(header[sizeof(int)..]);
		public static byte[] Serialize(MutationRecord record)
		{
			byte[] payload = new byte[HeaderLength + sizeof(int)];
			BinaryPrimitives.WriteInt32LittleEndian(payload, record.Value);
			record.Metadata.Write(payload.AsSpan(sizeof(int)));
			BinaryPrimitives.WriteInt32LittleEndian(payload.AsSpan(HeaderLength), record.Value);
			return payload;
		}
		public static void Deserialize(byte[] payload, out MutationRecord record)
		{
			record = new(BinaryPrimitives.ReadInt32LittleEndian(payload), DataStoreMergeMetadata.Read(payload.AsSpan(sizeof(int))));
			Assert.AreEqual(record.Value, BinaryPrimitives.ReadInt32LittleEndian(payload.AsSpan(HeaderLength)));
		}
		public static DataStoreMergeResult<MutationRecord> Merge(MutationRecord? resident, MutationRecord incoming)
		{
			if (resident is not { } current)
			{
				return new(incoming, true);
			}
			DataStoreMergeMetadata metadata = current.Metadata.Merge(incoming.Metadata, current.Value == incoming.Value);
			MutationRecord selected = incoming.Metadata.MutationId.CompareTo(current.Metadata.MutationId) > 0 ? incoming : current;
			MutationRecord merged = selected with { Metadata = metadata };
			return new(merged, merged != current);
		}
		public static (bool IsDeleted, bool IsFinalized) ReadStorageState(ReadOnlySpan<byte> payload, bool legacyFinalized)
		{
			DataStoreMergeMetadata metadata = DataStoreMergeMetadata.Read(payload[sizeof(int)..]);
			return (metadata.IsDeleted, metadata.IsFinalized);
		}
		public static bool HasSortKey() => false;
		public static byte[] GetSortKey(MutationRecord record) => Array.Empty<byte>();
	}
}
