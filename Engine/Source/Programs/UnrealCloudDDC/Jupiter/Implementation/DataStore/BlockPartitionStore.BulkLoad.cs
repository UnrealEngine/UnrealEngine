// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

internal sealed record BlockBulkLoadStatistics(double ReplayMs, double ResolveAndSortMs, double PackMs,
	double IndexMs, double PublishMs, long SourcePayloadBytes, long PackedPayloadBytes);

internal sealed partial class BlockPartitionStore
{
	/// <summary>Stage timings for the most recent in-memory load; disk builds use shared rebuild telemetry.</summary>
	public BlockBulkLoadStatistics? LastBulkLoad { get; private set; }

	public Task<long> BulkLoadAsync<TObjectType>(IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries) where TObjectType : struct, IDataStoreTableObject<TObjectType>
		=> UsesPayloadFiles ? BulkLoadFromDiskAsync<TObjectType>(entries, _settings.CurrentValue.DiskBackedRebuild, _payloadStorage!.ReplayRoot, _payloadStorage.Logger) : BulkLoadPayloadsAsync<TObjectType>(async append =>
		{
			await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in entries)
			{
				append(key, value.IsDeleted() ? ReadOnlySpan<byte>.Empty : value.GetFirstRow(), value.LastLogWriteTimeUtc.Ticks, value.IsFinalized);
			}
		});

	Task<long> IPartitionPayloadStore.BulkLoadPayloadsAsync<TObjectType>(Func<PartitionPayloadConsumer, Task> replay, CancellationToken token)
		=> BulkLoadPayloadsAsync<TObjectType>(replay, token);

	/// <summary>
	/// Resolves borrowed payloads in private construction storage, then packs survivors and bulk-builds the index.
	/// The replay arena and final store coexist during packing, as in compact cold hydration. The maintenance
	/// budget bounds individual packing scratch; it does not bound the arena or the total cold-load footprint.
	/// </summary>
	internal async Task<long> BulkLoadPayloadsAsync<TObjectType>(Func<PartitionPayloadConsumer, Task> replay, CancellationToken token = default) where TObjectType : struct, IDataStoreTableObject<TObjectType>
	{
		token.ThrowIfCancellationRequested();
		if (UsesPayloadFiles)
		{
			throw new InvalidOperationException("Paged hydration requires the owned asynchronous disk replay path.");
		}
		(long generation, long version) = CaptureBulkLoadVersion();
		using PartitionReplayBuffer buffer = new(20);
		long sourceBytes = 0;
		long started = Stopwatch.GetTimestamp();
		await replay((DataStorePartitionKey key, ReadOnlySpan<byte> payload, long ticks, bool finalized) =>
		{
			token.ThrowIfCancellationRequested();
			buffer.AddPayload<TObjectType>(key, payload, ticks, finalized);
			sourceBytes += payload.Length;
		});
		double replayMs = Stopwatch.GetElapsedTime(started).TotalMilliseconds;
		token.ThrowIfCancellationRequested();
		started = Stopwatch.GetTimestamp();
		KeyValuePair<DataStorePartitionKey, PartitionReplayBuffer.PackedEntry>[] entries = buffer.TakeEntries(_options.MaxPartitionRecords);
		int count = entries.Length;
		ulong[] prefixes = ArrayPool<ulong>.Shared.Rent(count);
		int[]? order = null;
		BlockPartitionStore built = new(_settings, _options, _budget, null, _payloadStorage);
		try
		{
			order = ArrayPool<int>.Shared.Rent(count);
			for (int i = 0; i < count; i++)
			{
				prefixes[i] = entries[i].Key.Prefix;
				order[i] = i;
			}
			CompactPartitionStore.SortInitialPrefixes(prefixes, order, count, token);
			BulkKeyComparer? comparer = null;
			for (int i = 0; i < count;)
			{
				token.ThrowIfCancellationRequested();
				int end = i + 1;
				while (end < count && prefixes[end] == prefixes[i])
				{
					end++;
				}
				if (end - i > 1)
				{
					comparer ??= new(entries);
					Array.Sort(order, i, end - i, comparer);
				}
				i = end;
			}
			double sortMs = Stopwatch.GetElapsedTime(started).TotalMilliseconds;
			started = Stopwatch.GetTimestamp();
			BlockRecordIndex.Entry[] directory = new BlockRecordIndex.Entry[count];
			for (int first = 0; first < count;)
			{
				token.ThrowIfCancellationRequested();
				int rows = 0, bytes = 0;
				while (first + rows < count && rows < _options.MaxBlockRecords)
				{
					int length = entries[order[first + rows]].Value.Length;
					if (rows != 0 && (long)bytes + length > _options.TargetBlockBytes)
					{
						break;
					}
					bytes = checked(bytes + length);
					rows++;
				}
				long scratch = 2L * bytes + (long)rows * (Unsafe.SizeOf<Row>() + Unsafe.SizeOf<BlockRecordIndex.Entry>());
				using BlockMaintenanceBudget.Lease reservation = await _budget.ReserveAsync(scratch, token, allowOversizedRecord: rows == 1);
				byte[] payload = new byte[bytes];
				Row[] metadata = new Row[rows];
				long id = Interlocked.Increment(ref s_nextBlockId);
				int offset = 0;
				for (int row = 0; row < rows; row++)
				{
					token.ThrowIfCancellationRequested();
					(DataStorePartitionKey key, PartitionReplayBuffer.PackedEntry entry) = entries[order[first + row]];
					buffer.CopyTo(entry.Offset, payload.AsSpan(offset, entry.Length));
					metadata[row] = new(key, entry.Ticks, offset, entry.Length, entry.Finalized);
					directory[first + row] = new(key, new(id, row));
					offset += entry.Length;
				}
				built.AddBlock(new(id, payload, metadata, _budget) { LiveBytes = bytes, LiveRows = rows });
				built._logicalBytes += bytes;
				built._packedBytes += bytes;
				built._flushCopiedBytes += bytes;
				built._flushCount++;
				first += rows;
			}
			double packMs = Stopwatch.GetElapsedTime(started).TotalMilliseconds;
			started = Stopwatch.GetTimestamp();
			built._index = BlockRecordIndex.FromSorted(directory, _options.MaxPartitionRecords, token);
			double indexMs = Stopwatch.GetElapsedTime(started).TotalMilliseconds;
			// Release arena references before publication, including when a caller retains the completed task.
			buffer.Dispose();
			BeforeBulkPublish?.Invoke();
			BlockBulkLoadStatistics statistics = new(replayMs, sortMs, packMs, indexMs, 0, sourceBytes, built._packedBytes);
			return PublishBulkLoad(built, generation, version, statistics, token);
		}
		catch
		{
			built.Clear();
			throw;
		}
		finally
		{
			ArrayPool<ulong>.Shared.Return(prefixes);
			if (order != null)
			{
				ArrayPool<int>.Shared.Return(order);
			}
		}
	}

	private (long Generation, long Version) CaptureBulkLoadVersion()
	{
		lock (_gate)
		{
			if (_index.Count != 0 || _activeReservations != 0)
			{
				throw new InvalidOperationException("Bulk loading requires an empty, exclusively owned store.");
			}
			return (_generation, _version);
		}
	}

	private long PublishBulkLoad(BlockPartitionStore built, long generation, long version, BlockBulkLoadStatistics? statistics, CancellationToken token)
	{
		long started = Stopwatch.GetTimestamp();
		lock (_gate)
		{
			token.ThrowIfCancellationRequested();
			if (_generation != generation || _version != version || _activeReservations != 0)
			{
				throw new InvalidOperationException("The store changed during bulk loading.");
			}
			long nextVersion = checked(_version + 1);
			if (statistics != null)
			{
				statistics = statistics with { PublishMs = Stopwatch.GetElapsedTime(started).TotalMilliseconds };
			}
			// Transfer ownership, leaving no payload references in a completed private builder task.
			(_index, built._index) = (built._index, _index);
			(_blocks, built._blocks) = (built._blocks, _blocks);
			(_pending, built._pending) = (built._pending, _pending);
			_logicalBytes = built._logicalBytes;
			AdjustPendingBytes(-_pendingBytes);
			_packedBytes = built._packedBytes;
			_physicalBytes = built._physicalBytes;
			_metadataBytes = built._metadataBytes;
			_version = nextVersion;
			_generation++;
			_writes = _retryAfter = 0;
			_flushCount += built._flushCount;
			_flushCopiedBytes += built._flushCopiedBytes;
			LastBulkLoad = statistics;
			return _logicalBytes;
		}
	}

	private sealed class BulkKeyComparer(KeyValuePair<DataStorePartitionKey, PartitionReplayBuffer.PackedEntry>[] entries) : IComparer<int>
	{
		public int Compare(int x, int y) => entries[x].Key.CompareTo(entries[y].Key);
	}
}
