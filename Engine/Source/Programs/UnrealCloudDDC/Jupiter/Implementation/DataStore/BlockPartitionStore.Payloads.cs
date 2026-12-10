// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		internal ReadOnlySpan<byte> Header => _header.Span;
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
			=> ReadAsync(foreground, false, null, token);

		internal ValueTask<DataStorePartitionValue> ReadForMergeAsync(CancellationToken token)
			=> ReadAsync(false, true, null, token);

		internal ValueTask<DataStorePartitionValue> ReadForReplayAsync(DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
			=> ReadAsync(false, true, diagnostics, token);

		private async ValueTask<DataStorePartitionValue> ReadAsync(bool foreground, bool forMerge, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
		{
			token.ThrowIfCancellationRequested();
			if (_store == null || _block!.IsResident)
			{
				return ReadResident();
			}
			_store.AfterReadCapture?.Invoke();
			byte[] payload = forMerge
				? await _store._payloadStorage!.ReadWithoutCachePromotionAsync(_block.File!, _row.Offset, _row.Length, _payloadRow!.Value.Checksum, diagnostics, token)
				: await _store._payloadStorage!.ReadAsync(_block.File!, _row.Offset, _row.Length, _payloadRow!.Value.Checksum, foreground, token);
			return new(payload, IsFinalized, LastLogWriteTimeUtc);
		}
		internal ValueTask<bool> MatchesPayloadAsync(byte[] payload, CancellationToken token)
			=> MatchesPayloadAsync(payload, null, token);

		internal ValueTask<bool> MatchesPayloadAsync(byte[] payload, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
			=> MatchesPayloadAsync(payload, null, diagnostics, token);

		internal ValueTask<bool> MatchesPayloadAsync(byte[] payload, BlockPayloadChecksum checksum, CancellationToken token)
			=> MatchesPayloadAsync(payload, checksum, null, token);

		private async ValueTask<bool> MatchesPayloadAsync(byte[] payload, BlockPayloadChecksum? checksum, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
		{
			using DataStoreReplayDiagnostics.Timing timing = diagnostics?.Measure(DataStoreReplayStage.Comparison) ?? default;
			token.ThrowIfCancellationRequested();
			if (diagnostics != null)
			{
				diagnostics.Comparisons++;
			}
			if (Length != payload.Length || (_payloadRow.HasValue && _payloadRow.Value.Checksum != (checksum ?? BlockPayloadChecksum.Compute(payload))))
			{
				if (diagnostics != null)
				{
					diagnostics.FilterMismatches++;
				}
				return false;
			}
			bool matches;
			if (_store == null || _block!.IsResident)
			{
				if (diagnostics != null)
				{
					diagnostics.ResidentComparisons++;
				}
				matches = ReadResident().GetFirstRow().AsSpan().SequenceEqual(payload);
			}
			else
			{
				_store.AfterReadCapture?.Invoke();
				byte[] previous = await _store._payloadStorage!.ReadWithoutCachePromotionAsync(_block.File!, _row.Offset, _row.Length, _payloadRow!.Value.Checksum, diagnostics, token);
				// Checksums are only a filter. Exact equality permits metadata-only publication.
				matches = previous.AsSpan().SequenceEqual(payload);
			}
			if (matches && diagnostics != null)
			{
				diagnostics.PayloadMatches++;
			}
			return matches;
		}

		public void Dispose()
		{
			_header = default;
			Interlocked.Exchange(ref _block, null)?.Release();
		}
	}
}
