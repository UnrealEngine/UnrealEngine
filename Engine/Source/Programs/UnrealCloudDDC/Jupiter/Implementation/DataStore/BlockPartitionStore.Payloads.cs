// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

internal readonly record struct PartitionRecordMetadata(ReadOnlyMemory<byte> Header, int PayloadLength, DateTime LastLogWriteTimeUtc, bool IsFinalized);

/// <summary>Metadata and a complete serialized value are distinct, so a metadata projection cannot be logged.</summary>
internal readonly record struct PartitionReadResult(DataStorePartitionValue? Value, PartitionRecordMetadata? Metadata)
{
	internal bool Found => Value.HasValue || Metadata.HasValue;
}

internal sealed partial class BlockPartitionStore
{
	private void CopyPayloadHeader(ReadOnlySpan<byte> serialized, int serializedLength, Span<byte> destination)
	{
		_options.ValidatePayloadHeader?.Invoke(serialized, serializedLength);
		serialized[.._options.PayloadHeaderLength].CopyTo(destination);
	}

	internal bool ContainsKey(DataStorePartitionKey key)
	{
		lock (_gate)
		{
			return _index.TryGetValue(key, out _);
		}
	}

	internal sealed class ReadLease : IDisposable
	{
		private readonly BlockPartitionStore? _store;
		private Block? _block;
		private readonly Row _row;
		private readonly BlockPayloadRow? _payloadRow;
		private readonly DataStorePartitionValue _pending;
		private ReadOnlyMemory<byte> _header;
		internal ReadLease(DataStorePartitionValue pending, ReadOnlyMemory<byte> header)
		{
			_pending = pending;
			_header = header;
		}
		internal ReadLease(BlockPartitionStore store, Block block, Row row, BlockPayloadRow? payloadRow, ReadOnlyMemory<byte> header)
		{
			_store = store;
			_block = block;
			_row = row;
			_payloadRow = payloadRow;
			_header = header;
		}
		internal bool MatchesCurrent(BlockPartitionStore store, DataStorePartitionKey key)
		{
			if (store._pending.TryGetValue(key, out Pending pending))
			{
				return _store == null && ReferenceEquals(pending.Payload, _pending.GetFirstRow())
					&& pending.Ticks == _pending.LastLogWriteTimeUtc.Ticks && pending.Finalized == _pending.IsFinalized;
			}
			return _store != null && _block != null && store._index.TryGetValue(key, out Location location)
				&& location.BlockId == _block.Id && _block.Rows[location.Row] == _row;
		}

		internal DateTime LastLogWriteTimeUtc => _store == null ? _pending.LastLogWriteTimeUtc : new DateTime(_row.Ticks, DateTimeKind.Utc);
		internal bool IsFinalized => _store == null ? _pending.IsFinalized : _row.Finalized;
		internal int Length => _store == null ? _pending.GetFirstRow().Length : _row.Length;
		internal PartitionRecordMetadata Metadata => new(_header.ToArray(), Length, LastLogWriteTimeUtc, IsFinalized);

		internal DataStorePartitionValue ReadResident()
		{
			if (_store == null)
			{
				return _pending;
			}
			_store.AfterReadCapture?.Invoke();
			return new(_block!.Payload.AsSpan(_row.Offset, _row.Length).ToArray(), IsFinalized, LastLogWriteTimeUtc);
		}
		internal ValueTask<DataStorePartitionValue> ReadAsync(bool foreground, CancellationToken token)
			=> ReadAsync(foreground, false, token);

		internal ValueTask<DataStorePartitionValue> ReadForMergeAsync(CancellationToken token)
			=> ReadAsync(false, true, token);

		private async ValueTask<DataStorePartitionValue> ReadAsync(bool foreground, bool forMerge, CancellationToken token)
		{
			token.ThrowIfCancellationRequested();
			if (_store == null || _block!.IsResident)
			{
				return ReadResident();
			}
			_store.AfterReadCapture?.Invoke();
			byte[] payload = forMerge
				? await _store._payloadStorage!.ReadWithoutCachePromotionAsync(_block.File!, _row.Offset, _row.Length, _payloadRow!.Value.Checksum, token)
				: await _store._payloadStorage!.ReadAsync(_block.File!, _row.Offset, _row.Length, _payloadRow!.Value.Checksum, foreground, token);
			return new(payload, IsFinalized, LastLogWriteTimeUtc);
		}
		internal ValueTask<bool> MatchesPayloadAsync(byte[] payload, CancellationToken token)
			=> MatchesPayloadAsync(payload, _payloadRow.HasValue && Length == payload.Length ? BlockPayloadChecksum.Compute(payload) : default, token);

		internal async ValueTask<bool> MatchesPayloadAsync(byte[] payload, BlockPayloadChecksum checksum, CancellationToken token)
		{
			token.ThrowIfCancellationRequested();
			if (Length != payload.Length || (_payloadRow.HasValue && _payloadRow.Value.Checksum != checksum))
			{
				return false;
			}
			if (_store == null || _block!.IsResident)
			{
				return ReadResident().GetFirstRow().AsSpan().SequenceEqual(payload);
			}
			_store.AfterReadCapture?.Invoke();
			byte[] previous = await _store._payloadStorage!.ReadWithoutCachePromotionAsync(_block.File!, _row.Offset, _row.Length, _payloadRow!.Value.Checksum, token);
			// A matching checksum is only a filter; exact bytes decide whether the durable append is needed.
			return previous.AsSpan().SequenceEqual(payload);
		}

		public void Dispose()
		{
			_header = default;
			Interlocked.Exchange(ref _block, null)?.Release();
		}
	}
}
