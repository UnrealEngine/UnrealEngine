// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

internal sealed partial class BlockPartitionStore
{
	private readonly HashSet<DataStorePartitionKey> _reservedKeys = new();
	private WriteReservationState? _spareWriteReservation;
	private long _reservedBytes;
	private int _reservedEntries;
	private int _activeReservations;
	private long _reservedDirectBytes;
	private long PendingReservedBytes => _reservedBytes - _reservedDirectBytes;
	private int PendingReservedEntries => _reservedEntries - (_reservedDirectBytes == 0 ? 0 : 1);
	private long _pendingSince;
	private bool _packingRequested;
	private bool _reclaimRequested;
	private bool _reclaimAgain;
	private long _reclaimRequestVersion;
	private bool _packingPressure;
	private Queue<long>? _reclaimCandidates;
	private string _flushTrigger = "cadence";

	/// <summary>
	/// The partition holds a keyed mutation lease until publication and fences replacement against that lease.
	/// Reserve before the durable append; rejection leaves the log and serving state untouched.
	/// </summary>
	internal WriteReservation ReserveWrite(DataStorePartitionKey key, byte[]? payload, DateTime? comparedWriteTime = null, bool compared = false, DataStoreReplayDiagnostics? diagnostics = null)
	{
		lock (_gate)
		{
			bool newKey = payload != null && !_index.TryGetValue(key, out _);
			if (newKey)
			{
				EnsureRecordCapacity();
			}
			// Metadata-only writes need no pending storage. The keyed lease prevents deletion/overwrite until commit.
			DateTime? matchingPayloadWriteTimeUtc = compared ? comparedWriteTime : payload != null ? GetMatchingPayloadWriteTime(key, payload, diagnostics) : null;
			bool unchanged = matchingPayloadWriteTimeUtc.HasValue;
			bool direct = !unchanged && _options.MaxPendingBytes != long.MaxValue && payload != null && payload.LongLength > Math.Min(_options.MaxPendingBytes, _options.TargetBlockBytes);
			// Packing can consume the previous pending entry while the append awaits. Reserve the full
			// replacement so publication remains possible even if that entry is packed in the meantime.
			long bytes = unchanged ? 0 : payload?.LongLength ?? 0;
			int entries = unchanged || (payload == null && !_index.TryGetValue(key, out _)) ? 0 : 1;
			// Direct publication does not use the pending buffer. Allow one oversized reservation alongside
			// bounded ordinary work, including reservations already appending to the durable log.
			bool entriesFull = entries != 0 && entries > _options.MaxPendingEntries - _pending.Count - PendingReservedEntries;
			bool bytesFull = bytes != 0 && bytes > _options.MaxPendingBytes - _pendingBytes - PendingReservedBytes;
			long retiredBytes = direct && _reservedDirectBytes == 0 ? _budget.Usage.RetiredBytes : 0;
			bool pressure = direct ? _reservedDirectBytes != 0 || retiredBytes >= _budget.MaxBytes : entriesFull || bytesFull;
			if (pressure)
			{
				RequestPacking(direct ? "cadence" : "pressure");
				_coordinator?.RecordAdmission(_options.Table, "pending_pressure");
				string message = direct
					? _reservedDirectBytes != 0
						? $"Block partition oversized write admission is blocked by an existing oversized write reservation ({_reservedDirectBytes} bytes reserved); retry after that write completes."
						: $"Block partition oversized write admission is blocked by reader-retained storage ({retiredBytes} bytes retained, maintenance limit {_budget.MaxBytes} bytes); retry after readers release storage."
					: PendingCapacityMessage(entriesFull, bytesFull, entries, bytes);
				throw new PartitionAdmissionException(message);
			}
			if (newKey && !_reservedKeys.Add(key))
			{
				throw new InvalidOperationException("Concurrent admission for the same key requires a keyed mutation lease.");
			}
			WriteReservationState state = _spareWriteReservation ?? new(this);
			long version = checked(state.Version + 1);
			_spareWriteReservation = null;
			state.Key = key;
			state.Payload = payload;
			state.Generation = _generation;
			state.Bytes = bytes;
			state.Entries = entries;
			state.NewKey = newKey;
			state.Direct = direct;
			state.MatchingPayloadWriteTimeUtc = matchingPayloadWriteTimeUtc;
			state.Version = version;
			state.Active = true;
			_activeReservations++;
			_reservedBytes += bytes;
			_reservedEntries += entries;
			if (direct)
			{
				_reservedDirectBytes = bytes;
			}
			RefreshPackingPressure();
			return new(state, version);
		}
	}

	internal ValueTask<WriteReservation> ReserveWriteAsync(DataStorePartitionKey key, byte[]? payload, CancellationToken token)
		=> ReserveWriteAsync(key, payload, null, token);

	internal async ValueTask<WriteReservation> ReserveWriteAsync(DataStorePartitionKey key, byte[]? payload, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
	{
		if (!UsesPayloadFiles || payload == null)
		{
			return ReserveWrite(key, payload, diagnostics: diagnostics);
		}
		while (true)
		{
			token.ThrowIfCancellationRequested();
			using ReadLease? read = CaptureRead(key);
			bool matches = read != null && await read.MatchesPayloadAsync(payload, diagnostics, token);
			WriteReservation reservation;
			lock (_gate)
			{
				if (read != null ? !read.MatchesCurrent(this, key) : _index.TryGetValue(key, out _))
				{
					if (diagnostics != null)
					{
						diagnostics.Revalidations++;
					}
					continue;
				}
				reservation = ReserveWrite(key, payload, matches ? read!.LastLogWriteTimeUtc : null, compared: true);
			}
			try
			{
				if (!matches && _options.MaxPendingBytes != long.MaxValue && payload.LongLength > Math.Min(_options.MaxPendingBytes, _options.TargetBlockBytes))
				{
					byte[] header = new byte[_options.PayloadHeaderLength];
					CopyPayloadHeader(payload, payload.Length, header);
					BlockPayloadRow row = new(BlockPayloadChecksum.Compute(payload));
					await using BlockPayloadStorage.Writer writer = await _payloadStorage!.CreateAsync(payload.Length, _residentPayload, token);
					await writer.Stream.WriteAsync(payload, token);
					reservation.SetPrepared(await writer.CompleteAsync(token), row, header);
				}
				return reservation;
			}
			catch
			{
				reservation.Dispose();
				throw;
			}
		}
	}

	private DateTime? GetMatchingPayloadWriteTime(DataStorePartitionKey key, byte[] payload, DataStoreReplayDiagnostics? diagnostics)
	{
		if (_pending.TryGetValue(key, out Pending pending))
		{
			return pending.Payload != null && MatchesResidentPayload(pending.Payload, payload, diagnostics) ? new DateTime(pending.Ticks, DateTimeKind.Utc) : null;
		}
		if (!_index.TryGetValue(key, out Location location))
		{
			return null;
		}
		Block block = _blocks[location.BlockId];
		Row row = block.Rows[location.Row];
		return block.IsResident && MatchesResidentPayload(block.Payload.AsSpan(row.Offset, row.Length), payload, diagnostics) ? new DateTime(row.Ticks, DateTimeKind.Utc) : null;
	}

	private static bool MatchesResidentPayload(ReadOnlySpan<byte> previous, byte[] payload, DataStoreReplayDiagnostics? diagnostics)
	{
		using DataStoreReplayDiagnostics.Timing timing = diagnostics?.Measure(DataStoreReplayStage.Comparison) ?? default;
		if (diagnostics != null)
		{
			diagnostics.Comparisons++;
			if (previous.Length != payload.Length)
			{
				diagnostics.FilterMismatches++;
			}
			else
			{
				diagnostics.ResidentComparisons++;
			}
		}
		bool matches = previous.SequenceEqual(payload);
		if (matches && diagnostics != null)
		{
			diagnostics.PayloadMatches++;
		}
		return matches;
	}

	// Only one idle state is retained per partition. The value handle carries a version so copies cannot
	// publish or release a later reservation after this state is reused. All access is under the owner's gate.
	internal sealed class WriteReservationState(BlockPartitionStore owner)
	{
		internal BlockPartitionStore Owner { get; } = owner;
		internal DataStorePartitionKey Key;
		internal byte[]? Payload;
		internal long Generation, Version, Bytes;
		internal int Entries;
		internal bool NewKey, Active, Direct;
		internal DateTime? MatchingPayloadWriteTimeUtc;
		internal BlockPayloadStorage.PayloadFile? Prepared;
		internal BlockPayloadRow PreparedRow;
		internal byte[]? PreparedHeader;
	}

	internal readonly struct WriteReservation(WriteReservationState state, long version) : IDisposable
	{
		/// <summary>
		/// Log timestamp captured during admission when the resident payload matches. The caller's keyed mutation
		/// lease protects this observation through publication, so insert comparisons need no separate payload copy.
		/// </summary>
		internal DateTime? MatchingPayloadWriteTimeUtc
		{
			get
			{
				if (state == null)
				{
					return null;
				}
				lock (state.Owner._gate)
				{
					return IsActive ? state.MatchingPayloadWriteTimeUtc : null;
				}
			}
		}

		internal void SetPrepared(BlockPayloadStorage.PayloadFile file, BlockPayloadRow row, byte[] header)
		{
			lock (state.Owner._gate)
			{
				if (!IsActive)
				{
					file.Retire();
					throw new InvalidOperationException("Paged write was invalidated during preparation.");
				}
				state.Prepared = file;
				state.PreparedRow = row;
				state.PreparedHeader = header;
			}
		}

		private bool IsActive => state.Active && version == state.Version && state.Generation == state.Owner._generation;
		internal long Publish(DataStorePartitionValue? value)
		{
			if (state == null)
			{
				throw new InvalidOperationException("Block write reservation is empty.");
			}
			BlockPartitionStore owner = state.Owner;
			lock (owner._gate)
			{
				if (!IsActive || (value != null && !ReferenceEquals(state.Payload, value.Value.GetFirstRow())))
				{
					throw new InvalidOperationException("Block write reservation no longer matches its store or payload.");
				}
				DataStorePartitionKey key = state.Key;
				bool matches = state.MatchingPayloadWriteTimeUtc.HasValue;
				BlockPayloadStorage.PayloadFile? prepared = state.Prepared;
				BlockPayloadRow preparedRow = state.PreparedRow;
				byte[]? preparedHeader = state.PreparedHeader;
				state.Prepared = null;
				Dispose();
				try
				{
					return value == null ? owner.Remove(key, deferMerge: true) : owner.UpsertCore(key, value.Value, true, matches, prepared, preparedRow, preparedHeader);
				}
				catch
				{
					prepared?.Retire();
					throw;
				}
			}
		}
		public void Dispose()
		{
			if (state == null)
			{
				return;
			}
			BlockPartitionStore owner = state.Owner;
			lock (owner._gate)
			{
				if (!state.Active || version != state.Version)
				{
					return;
				}
				if (state.Generation == owner._generation)
				{
					owner._activeReservations--;
					owner._reservedBytes -= state.Bytes;
					owner._reservedEntries -= state.Entries;
					if (state.Direct)
					{
						owner._reservedDirectBytes = 0;
					}
					if (state.NewKey)
					{
						owner._reservedKeys.Remove(state.Key);
					}
					owner._spareWriteReservation ??= state;
					owner.RefreshPackingPressure();
				}
				state.Active = false;
				state.Prepared?.Retire();
				state.Prepared = null;
				state.PreparedHeader = null;
				state.Payload = null;
				state.MatchingPayloadWriteTimeUtc = null;
				state.Key = default;
			}
		}
	}

	private void CheckPendingCapacity(DataStorePartitionKey key, int bytes)
	{
		int entries = _pending.ContainsKey(key) ? 0 : 1;
		long previousBytes = _pending.TryGetValue(key, out Pending old) ? old.Payload?.Length ?? 0 : 0;
		bool entriesFull = entries > _options.MaxPendingEntries - _pending.Count - PendingReservedEntries;
		bool bytesFull = bytes - previousBytes > _options.MaxPendingBytes - _pendingBytes - PendingReservedBytes;
		if (entriesFull || bytesFull)
		{
			RequestPacking("pressure");
			throw new PartitionAdmissionException(PendingCapacityMessage(entriesFull, bytesFull, entries, bytes - previousBytes));
		}
	}

	private string PendingCapacityMessage(bool entriesFull, bool bytesFull, int additionalEntries, long additionalBytes)
	{
		string limits = entriesFull ? bytesFull ? "pending entry and byte limits" : "pending entry limit" : "pending byte limit";
		return $"Block partition {limits} would be exceeded (entries: {_pending.Count} pending, {PendingReservedEntries} reserved, {additionalEntries} additional, limit {_options.MaxPendingEntries}; bytes: {_pendingBytes} pending, {PendingReservedBytes} reserved, {additionalBytes} additional, limit {_options.MaxPendingBytes}); retry after packing makes progress.";
	}

	private void RequestPacking(string trigger)
	{
		_packingRequested = true;
		_flushTrigger = trigger;
		RefreshPackingPressure(trigger == "pressure");
		if (_pending.Count == 0 && !(_readerHandoff?.HasPendingHandoff ?? false))
		{
			return; // Reservations alone cannot be packed; publication retains the requested cadence.
		}
		_coordinator?.SchedulePacking(this, RetryPackingAsync, _packingPressure, _options.Table, _options.Keyspace, _options.Prefix);
	}

	// Store gate held. Ordinary reservations count; oversized direct writes never consume pending space.
	private void RefreshPackingPressure(bool rejected = false)
	{
		long bytes = _pendingBytes + PendingReservedBytes;
		long entries = (long)_pending.Count + PendingReservedEntries;
		bool high = AtHighWatermark(bytes, _options.MaxPendingBytes, long.MaxValue)
			|| AtHighWatermark(entries, _options.MaxPendingEntries, int.MaxValue);
		bool low = AtLowWatermark(bytes, _options.MaxPendingBytes, long.MaxValue)
			&& AtLowWatermark(entries, _options.MaxPendingEntries, int.MaxValue);
		bool pressure = _pending.Count != 0 && (rejected || high || (_packingPressure && !low));
		if (pressure != _packingPressure)
		{
			_packingPressure = pressure;
			_coordinator?.SetPackingPressure(this, pressure);
		}
	}

	private static bool AtHighWatermark(long used, long limit, long unlimited) => limit != unlimited && used >= limit - limit / 4;
	private static bool AtLowWatermark(long used, long limit, long unlimited) => limit == unlimited || used <= limit / 2;

	internal bool PackingUnderPressure
	{
		get
		{
			lock (_gate)
			{
				return _packingPressure;
			}
		}
	}

	/// <summary>Packs one pending block for a background replay or private rebuild that needs room to continue.</summary>
	internal bool TryPackPending(CancellationToken token)
	{
		if (UsesPayloadFiles)
		{
			throw new InvalidOperationException("Paged maintenance requires the asynchronous API.");
		}
		return CompleteResident(TryPackPendingAsync(token));
	}

	internal ValueTask<bool> TryPackPendingAsync(CancellationToken token) => TryPackPendingAsync(Timeout.InfiniteTimeSpan, token);

	internal async ValueTask<bool> TryPackPendingAsync(TimeSpan waitLimit, CancellationToken token)
	{
		if (!_maintenance.TryEnter())
		{
			return false;
		}
		try
		{
			if (_readerHandoff?.HasPendingHandoff ?? false)
			{
				if (!WaitForReaders(waitLimit, token))
				{
					return false;
				}
			}
			long generation, version;
			lock (_gate)
			{
				if (_pending.Count == 0)
				{
					return false;
				}
				generation = _generation;
				version = _version;
			}
			BlockOperationResult result = await FlushBlockAsync(generation, version, waitLimit, token);
			return result.Progress && !result.HandoffPending;
		}
		finally
		{
			_maintenance.Exit();
		}
	}

	private void QueueReclamationRetry(long generation)
	{
		lock (_gate)
		{
			if (_generation != generation)
			{
				return;
			}
			_reclaimAgain |= _reclaimRequested;
			_reclaimRequested = true;
			_reclaimCandidates ??= new Queue<long>(_blocks.Keys);
			if (_pending.Count != 0)
			{
				RequestPacking(_flushTrigger);
			}
			_coordinator?.ScheduleReclamation(this, RetryReclamationAsync, _options.Table, _options.Keyspace, _options.Prefix);
		}
	}

	private TimeSpan ScheduledHandoffLimit => _coordinator?.ReaderHandoffWaitLimit ?? TimeSpan.FromMilliseconds(100);

	private async Task<BlockRetryOutcome> RetryPackingAsync(CancellationToken token)
	{
		if (!_maintenance.TryEnter())
		{
			return BlockRetryOutcome.StoreBusy;
		}
		try
		{
			if ((_readerHandoff?.HasPendingHandoff ?? false) && !WaitForReaders(ScheduledHandoffLimit, token))
			{
				return BlockRetryOutcome.ReaderHandoff;
			}
			long generation, version;
			lock (_gate)
			{
				generation = _generation;
				version = _version;
			}
			BlockOperationResult result = await FlushBlockAsync(generation, version, ScheduledHandoffLimit, token);
			lock (_gate)
			{
				if (_generation != generation)
				{
					return BlockRetryOutcome.Complete;
				}
				RefreshPackingPressure();
				if (result.HandoffPending)
				{
					return BlockRetryOutcome.ReaderHandoff;
				}
				if (!result.Progress)
				{
					return BlockRetryOutcome.BudgetDenied;
				}
				if (_pending.Count != 0)
				{
					return BlockRetryOutcome.More;
				}
				_packingRequested = false;
				_pendingSince = _writes = 0;
				_pending.Clear();
				return BlockRetryOutcome.Complete;
			}
		}
		finally
		{
			_maintenance.Exit();
		}
	}

	private async Task<BlockRetryOutcome> RetryReclamationAsync(CancellationToken token)
	{
		if (!_maintenance.TryEnter())
		{
			return BlockRetryOutcome.StoreBusy;
		}
		try
		{
			if ((_readerHandoff?.HasPendingHandoff ?? false) && !WaitForReaders(ScheduledHandoffLimit, token))
			{
				return BlockRetryOutcome.ReaderHandoff;
			}
			long generation, candidate;
			Queue<long>? candidates;
			lock (_gate)
			{
				generation = _generation;
				candidates = _reclaimCandidates;
				if (!_reclaimRequested)
				{
					return BlockRetryOutcome.Complete;
				}
				if (candidates == null || candidates.Count == 0)
				{
					if (_reclaimAgain)
					{
						_reclaimAgain = false;
						_reclaimCandidates = new Queue<long>(_blocks.Keys);
						return BlockRetryOutcome.More;
					}
					_reclaimRequested = false;
					_reclaimCandidates = null;
					if (_pending.Count == 0)
					{
						_pending.TrimExcess();
					}
					return BlockRetryOutcome.Complete;
				}
				candidate = candidates.Peek();
			}
			// Revalidate each source location during publication, even with continuing pending writes.
			BlockOperationResult result = await CompactBlockAsync(candidate, generation, ScheduledHandoffLimit, token);
			lock (_gate)
			{
				if (_generation != generation || !ReferenceEquals(candidates, _reclaimCandidates))
				{
					return BlockRetryOutcome.Complete;
				}
				if (result.Finished)
				{
					candidates.Dequeue();
				}
				return result.HandoffPending ? BlockRetryOutcome.ReaderHandoff : result.Progress ? BlockRetryOutcome.More : BlockRetryOutcome.BudgetDenied;
			}
		}
		finally
		{
			_maintenance.Exit();
		}
	}

	internal (long ReservedBytes, int ReservedEntries, double AgeSeconds) GetAdmissionStatistics()
	{
		lock (_gate)
		{
			return (_reservedBytes, _reservedEntries, _pendingSince == 0 ? 0 : Stopwatch.GetElapsedTime(_pendingSince).TotalSeconds);
		}
	}
}
