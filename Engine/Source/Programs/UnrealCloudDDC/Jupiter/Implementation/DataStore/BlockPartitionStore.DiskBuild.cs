// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace Jupiter.DataStore;

internal sealed partial class BlockPartitionStore
{
	public Task<long> BulkLoadFromDiskAsync(
		IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries,
		DiskBackedRebuildSettings settings, string tempPayloadRoot, ILogger logger, CancellationToken token,
		Func<Stream, Stream>? decorate = null)
	{
		(long generation, long version) = CaptureBulkLoadVersion();
		return PartitionDiskBuild.BuildAsync(entries, settings, tempPayloadRoot, logger,
			(sorted, spool, cancellation) => PackFromSpoolAsync(sorted, spool, generation, version, cancellation),
			token, decorate, _options.MaxPartitionRecords);
	}

	private async Task<long> PackFromSpoolAsync(PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> sorted,
		PartitionReplaySpool spool, long generation, long version, CancellationToken token)
	{
		BlockPartitionStore built = new(_settings, _options, _budget);
		try
		{
			token.ThrowIfCancellationRequested();
			int count = sorted.Length;
			PartitionBuildArray<int> readOrder = new(count, token);
			for (int i = 0; i < count; i++)
			{
				token.ThrowIfCancellationRequested();
				readOrder[i] = i;
			}
			// Pack in file order so each surviving payload is read once, sequentially, into its final block.
			// The independent directory remains in key order for bottom-up construction.
			readOrder.Sort((left, right) => sorted[left].Value.Offset.CompareTo(sorted[right].Value.Offset), token);
			BlockRecordIndex<Location>.SortedBuilder directory = new(count, _options.MaxPartitionRecords, token);
			for (int first = 0; first < count;)
			{
				token.ThrowIfCancellationRequested();
				int rows = 0, bytes = 0;
				while (first + rows < count && rows < _options.MaxBlockRecords)
				{
					int length = sorted[readOrder[first + rows]].Value.Length;
					if (rows != 0 && (long)bytes + length > _options.TargetBlockBytes)
					{
						break;
					}
					bytes = checked(bytes + length);
					rows++;
				}
				long scratch = (long)bytes + (long)rows * (Unsafe.SizeOf<Row>() + Unsafe.SizeOf<BlockRecordIndex<Location>.Entry>());
				using BlockMaintenanceBudget.Lease reservation = await _budget.ReserveAsync(scratch, token, allowOversizedRecord: rows == 1);
				byte[] payload = new byte[bytes];
				Row[] metadata = new Row[rows];
				long id = Interlocked.Increment(ref s_nextBlockId);
				int offset = 0;
				for (int row = 0; row < rows; row++)
				{
					int position = readOrder[first + row];
					(DataStorePartitionKey key, PartitionSpoolEntry entry) = sorted[position];
					await spool.ReadExactlyAsync(entry.Offset, payload.AsMemory(offset, entry.Length), token);
					metadata[row] = new(key, entry.Ticks, offset, entry.Length, entry.Finalized);
					directory.Set(position, new(key, new(id, row)));
					offset += entry.Length;
				}
				built.AddBlock(new(id, payload, metadata, _budget) { LiveBytes = bytes, LiveRows = rows });
				built._logicalBytes += bytes;
				built._packedBytes += bytes;
				built._flushCopiedBytes += bytes;
				built._flushCount++;
				first += rows;
			}
			built._index = directory.Build(token);
			BeforeBulkPublish?.Invoke();
			return PublishBulkLoad(built, generation, version, null, token);
		}
		catch
		{
			built.Clear();
			throw;
		}
	}
}
