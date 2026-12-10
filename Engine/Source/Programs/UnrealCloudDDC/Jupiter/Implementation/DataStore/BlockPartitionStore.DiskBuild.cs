// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Hashing;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace Jupiter.DataStore;

internal sealed partial class BlockPartitionStore
{
	// Four-byte packing keeps the temporary sort metadata at 12 bytes per surviving record.
	[StructLayout(LayoutKind.Sequential, Pack = 4)]
	private readonly record struct SpoolReadEntry(long Offset, int Position);

	internal static PartitionBuildArray<int> CreateSpoolReadOrder(
		PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> sorted, CancellationToken token)
	{
		// Compare cached offsets directly instead of repeatedly looking them up in the wider key-ordered metadata.
		PartitionBuildArray<SpoolReadEntry> entries = new(sorted.Length, token);
		for (int i = 0; i < sorted.Length; i++)
		{
			token.ThrowIfCancellationRequested();
			entries[i] = new(sorted[i].Value.Offset, i);
		}
		entries.Sort(static (left, right) => left.Offset.CompareTo(right.Offset), token);
		PartitionBuildArray<int> readOrder = new(sorted.Length, token);
		for (int i = 0; i < sorted.Length; i++)
		{
			token.ThrowIfCancellationRequested();
			readOrder[i] = entries[i].Position;
		}
		return readOrder;
	}

	public Task<long> BulkLoadFromDiskAsync<TObjectType>(
		IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries,
		DiskBackedRebuildSettings settings, string tempPayloadRoot, ILogger logger,
		Func<Stream, Stream>? decorate = null, CancellationToken token = default) where TObjectType : struct, IDataStoreTableObject<TObjectType>
	{
		(long generation, long version) = CaptureBulkLoadVersion();
		return PartitionDiskBuild.BuildAsync<TObjectType>(entries, settings, tempPayloadRoot, logger,
			(sorted, spool, cancellation) => PackFromSpoolAsync(sorted, spool, generation, version, cancellation),
			token, decorate, _options.MaxPartitionRecords);
	}

	private async Task<long> PackFromSpoolAsync(PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> sorted,
		PartitionReplaySpool spool, long generation, long version, CancellationToken token)
	{
		BlockPartitionStore built = new(_settings, _options, _budget, null, _payloadStorage);
		try
		{
			token.ThrowIfCancellationRequested();
			int count = sorted.Length;
			// Pack in file order so each surviving payload is read once, sequentially, into its final block.
			// The independent directory remains in key order for bottom-up construction.
			PartitionBuildArray<int> readOrder = CreateSpoolReadOrder(sorted, token);
			BlockRecordIndex.SortedBuilder directory = new(count, _options.MaxPartitionRecords, token);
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
				long scratch = (UsesPayloadFiles ? (long)Math.Max(_options.PayloadHeaderLength, Math.Min(bytes, 1024 * 1024)) + Math.Min(bytes, BlockMaintenanceBudget.ColdWriteBufferBytes) : bytes) + (long)rows * (Unsafe.SizeOf<Row>() + Unsafe.SizeOf<BlockRecordIndex.Entry>() + (UsesPayloadFiles ? Unsafe.SizeOf<BlockPayloadRow>() + _options.PayloadHeaderLength : 0));
				using BlockMaintenanceBudget.Lease reservation = await _budget.ReserveAsync(scratch, token, allowOversizedRecord: rows == 1);
				if (UsesPayloadFiles)
				{
					await PackColdBlockAsync(built, sorted, readOrder, directory, spool, first, rows, bytes, token);
					first += rows;
					continue;
				}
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
	private async Task PackColdBlockAsync(BlockPartitionStore built,
		PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> sorted, PartitionBuildArray<int> readOrder,
		BlockRecordIndex.SortedBuilder directory, PartitionReplaySpool spool, int first, int count, int bytes, CancellationToken token)
	{
		bool reuseOutput = bytes >= BlockMaintenanceBudget.ColdWriteBufferBytes;
		byte[] output = reuseOutput ? _budget.RentColdWriteBuffer() : new byte[bytes];
		try
		{
			await using BlockPayloadStorage.Writer writer = await _payloadStorage!.CreateAsync(bytes, _residentPayload, token);
			byte[] buffer = new byte[Math.Max(_options.PayloadHeaderLength, Math.Min(bytes, 1024 * 1024))];
			int buffered = 0;
			Row[] rows = new Row[count];
			BlockPayloadRow[] payloadRows = new BlockPayloadRow[count];
			byte[] headers = new byte[checked(count * _options.PayloadHeaderLength)];
			long id = Interlocked.Increment(ref s_nextBlockId);
			int offset = 0;
			long windowOffset = -1;
			int windowLength = 0;
			PartitionSpoolEntry last = sorted[readOrder[first + count - 1]].Value;
			long lastEnd = last.Offset + last.Length;
			XxHash3? hash = null;
			for (int row = 0; row < count; row++)
			{
				token.ThrowIfCancellationRequested();
				int position = readOrder[first + row];
				(DataStorePartitionKey key, PartitionSpoolEntry entry) = sorted[position];
				BlockPayloadChecksum checksum = default;
				for (int copied = 0; copied < entry.Length;)
				{
					long positionInSpool = entry.Offset + copied;
					int required = copied == 0 ? Math.Max(1, _options.PayloadHeaderLength) : 1;
					if (positionInSpool < windowOffset || positionInSpool + required > windowOffset + windowLength)
					{
						windowOffset = positionInSpool;
						windowLength = (int)Math.Min(buffer.Length, lastEnd - windowOffset);
						await spool.ReadExactlyAsync(windowOffset, buffer.AsMemory(0, windowLength), token);
					}
					int bufferOffset = (int)(positionInSpool - windowOffset);
					int length = Math.Min(windowLength - bufferOffset, entry.Length - copied);
					if (copied == 0)
					{
						CopyPayloadHeader(buffer.AsSpan(bufferOffset, length), entry.Length, headers.AsSpan(row * _options.PayloadHeaderLength, _options.PayloadHeaderLength));
					}
					if (length == entry.Length)
					{
						// Most rows fit in the read window; avoid incremental state and reset costs for them.
						checksum = BlockPayloadChecksum.Compute(buffer.AsSpan(bufferOffset, length));
					}
					else
					{
						hash ??= new XxHash3();
						hash.Append(buffer.AsSpan(bufferOffset, length));
						if (copied + length == entry.Length)
						{
							checksum = new(hash.GetCurrentHashAsUInt64());
							hash.Reset();
						}
					}
					// Omit superseded spool gaps while coalescing surviving bytes into bounded writes.
					for (int written = 0; written < length;)
					{
						int chunk = Math.Min(output.Length - buffered, length - written);
						buffer.AsSpan(bufferOffset + written, chunk).CopyTo(output.AsSpan(buffered));
						buffered += chunk;
						written += chunk;
						if (buffered == output.Length)
						{
							await writer.Stream.WriteAsync(output, token);
							buffered = 0;
						}
					}
					copied += length;
				}
				rows[row] = new(key, entry.Ticks, offset, entry.Length, entry.Finalized);
				payloadRows[row] = new(checksum);
				directory.Set(position, new(key, new(id, row)));
				offset += entry.Length;
			}
			if (buffered != 0)
			{
				await writer.Stream.WriteAsync(output.AsMemory(0, buffered), token);
			}
			BlockPayloadStorage.PayloadFile file = await writer.CompleteAsync(token);
			try
			{
				built.AddBlock(new(id, null, rows, _budget, file, payloadRows, headers) { LiveRows = count, LiveBytes = bytes });
			}
			catch
			{
				file.Retire();
				throw;
			}
			built._logicalBytes += bytes;
			built._packedBytes += bytes;
			built._flushCopiedBytes += bytes;
			built._flushCount++;
		}
		finally
		{
			if (reuseOutput)
			{
				_budget.ReturnColdWriteBuffer(output);
			}
		}
	}
}
