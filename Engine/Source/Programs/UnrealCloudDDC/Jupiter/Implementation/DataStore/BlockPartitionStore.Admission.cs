// Copyright Epic Games, Inc. All Rights Reserved.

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
	private Queue<long>? _reclaimCandidates;
	private string _flushTrigger = "cadence";

	/// <summary>
	/// The partition holds a keyed mutation lease until publication and fences replacement against that lease.
	/// Reserve before the durable append; rejection leaves the log and serving state untouched.
	/// </summary>
	internal WriteReservation ReserveWrite(DataStorePartitionKey key, byte[]? payload)
	{
		lock (_gate)
		{
			bool newKey = payload != null && !_index.TryGetValue(key, out _);
			if (newKey)
			{
				EnsureRecordCapacity();
			}
			// Metadata-only writes need no pending storage. The keyed lease prevents deletion/overwrite until commit.
			DateTime? matchingPayloadWriteTimeUtc = payload != null ? GetMatchingPayloadWriteTime(key, payload) : null;
			bool unchanged = matchingPayloadWriteTimeUtc.HasValue;
			bool direct = !unchanged && _options.MaxPendingBytes != long.MaxValue && payload != null && payload.LongLength > Math.Min(_options.MaxPendingBytes, _options.TargetBlockBytes);
			// Packing can consume the previous pending entry while the append awaits. Reserve the full
			// replacement so publication remains possible even if that entry is packed in the meantime.
			long bytes = unchanged ? 0 : payload?.LongLength ?? 0;
			int entries = unchanged || (payload == null && !_index.TryGetValue(key, out _)) ? 0 : 1;
			// Direct publication does not use the pending buffer. Allow one oversized reservation alongside
			// bounded ordinary work, including reservations already appending to the durable log.
			bool pressure = direct
				? _reservedDirectBytes != 0 || _budget.Usage.RetiredBytes >= _budget.MaxBytes
				: (entries != 0 && entries > _options.MaxPendingEntries - _pending.Count - PendingReservedEntries)
					|| (bytes != 0 && bytes > _options.MaxPendingBytes - _pendingBytes - PendingReservedBytes);
			if (pressure)
			{
				RequestPacking("pressure");
				_coordinator?.RecordAdmission(_options.Table, "pending_pressure");
				throw new PartitionAdmissionException("Block partition pending storage is full; retry after packing makes progress.");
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
			return new(state, version);
		}
	}

	private DateTime? GetMatchingPayloadWriteTime(DataStorePartitionKey key, byte[] payload)
	{
		if (_pending.TryGetValue(key, out Pending pending))
		{
			return pending.Payload != null && pending.Payload.AsSpan().SequenceEqual(payload) ? new DateTime(pending.Ticks, DateTimeKind.Utc) : null;
		}
		if (!_index.TryGetValue(key, out Location location))
		{
			return null;
		}
		Block block = _blocks[location.BlockId];
		Row row = block.Rows[location.Row];
		return block.Payload.AsSpan(row.Offset, row.Length).SequenceEqual(payload) ? new DateTime(row.Ticks, DateTimeKind.Utc) : null;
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
				Dispose();
				return value == null ? owner.Remove(key, deferMerge: true) : owner.Upsert(key, value.Value, deferMerge: true);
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
				}
				state.Active = false;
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
		if (entries > _options.MaxPendingEntries - _pending.Count - PendingReservedEntries
			|| bytes - previousBytes > _options.MaxPendingBytes - _pendingBytes - PendingReservedBytes)
		{
			RequestPacking("pressure");
			throw new PartitionAdmissionException("Block partition pending storage is full; retry after packing makes progress.");
		}
	}

	private void RequestPacking(string trigger)
	{
		_packingRequested = true;
		_flushTrigger = trigger;
		_coordinator?.Schedule(this, RetryPackingAsync, _options.Table, _reclaimRequested ? "reclamation" : "packing", _options.Keyspace, _options.Prefix);
	}

	/// <summary>Packs one pending block for a background replay or private rebuild that needs room to continue.</summary>
	internal bool TryPackPending(CancellationToken token)
	{
		if (!_maintenance.TryEnter())
		{
			return false;
		}
		try
		{
			if (_readerHandoff?.HasPendingHandoff ?? false)
			{
				_readerHandoff.Wait(token);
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
			return FlushBlock(generation, version, token, out _);
		}
		finally
		{
			_maintenance.Exit();
		}
	}

	private void QueueReclamationRetry()
	{
		lock (_gate)
		{
			_reclaimRequested = true;
			_reclaimCandidates = new Queue<long>(_blocks.Keys);
			_coordinator?.Schedule(this, RetryPackingAsync, _options.Table, _reclaimRequested ? "reclamation" : "packing", _options.Keyspace, _options.Prefix);
		}
	}

	private Task<BlockRetryOutcome> RetryPackingAsync(CancellationToken token)
	{
		if (!_maintenance.TryEnter())
		{
			return Task.FromResult(BlockRetryOutcome.Deferred);
		}
		try
		{
			if (_readerHandoff?.HasPendingHandoff ?? false)
			{
				_readerHandoff.Wait(token);
			}
			long generation, version;
			lock (_gate)
			{
				generation = _generation;
				version = _version;
			}
			// One block per turn. Requeue at the tail so a large partition cannot monopolize the worker.
			if (!FlushBlock(generation, version, token, out _))
			{
				return Task.FromResult(BlockRetryOutcome.Deferred);
			}
			long candidate = 0;
			bool reclaimed = false;
			lock (_gate)
			{
				if (_pending.Count == 0 && _reclaimRequested)
				{
					if (_reclaimCandidates?.Count > 0)
					{
						candidate = _reclaimCandidates.Peek();
					}
					if (candidate == 0)
					{
						reclaimed = true;
						_reclaimRequested = false;
						_reclaimCandidates = null;
					}
				}
			}
			if (candidate != 0)
			{
				bool progress = CompactBlock(candidate, generation, token);
				lock (_gate)
				{
					if (progress && _reclaimCandidates?.Count > 0 && _reclaimCandidates.Peek() == candidate)
					{
						_reclaimCandidates.Dequeue();
					}
				}
				return Task.FromResult(progress ? BlockRetryOutcome.More : BlockRetryOutcome.Deferred);
			}
			lock (_gate)
			{
				bool finished = _pending.Count == 0;
				if (finished)
				{
					_packingRequested = false;
					_pendingSince = _writes = 0;
					_pending.Clear();
					if (reclaimed)
					{
						_pending.TrimExcess();
					}
				}
				return Task.FromResult(finished ? BlockRetryOutcome.Complete : BlockRetryOutcome.More);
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
