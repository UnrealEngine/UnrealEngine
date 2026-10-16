// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Buffers;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

/// <summary>
/// Service-owned, nonblocking maintenance admission for the block engine. Reservations precede allocation;
/// retired blocks still pinned by a reader consume the same allowance. Callers retain pending work on denial.
/// This bounds maintenance scratch, not foreground admission or the process's total managed heap.
/// </summary>
internal sealed class BlockMaintenanceBudget(long maxBytes = 256L * 1024 * 1024, int maxOperations = 1)
{
	// Standalone evaluation fallback. Production stores receive their service-owned budget.
	internal static BlockMaintenanceBudget Shared { get; } = new();
	private readonly Lock _gate = new();
	internal const int ColdWriteBufferBytes = 1024 * 1024;
	private long _scratchBytes;
	private long _retiredBytes;
	private int _operations;
	private TaskCompletionSource? _available;
	private int _waitingOperations;
	public int WaitingOperations => Volatile.Read(ref _waitingOperations);
	public long MaxBytes { get; } = maxBytes > 0 ? maxBytes : throw new ArgumentOutOfRangeException(nameof(maxBytes));
	private readonly int _maxOperations = maxOperations > 0 ? maxOperations : throw new ArgumentOutOfRangeException(nameof(maxOperations));

	// Only the 1 MiB bucket is used, bounding idle retention separately from active scratch.
	private readonly ArrayPool<byte> _coldWriteBuffers = ArrayPool<byte>.Create(ColdWriteBufferBytes, maxOperations);

	internal byte[] RentColdWriteBuffer() => _coldWriteBuffers.Rent(ColdWriteBufferBytes);

	internal void ReturnColdWriteBuffer(byte[] buffer) => _coldWriteBuffers.Return(buffer);

	public (long ScratchBytes, long RetiredBytes, int Operations) Usage
	{
		get
		{
			lock (_gate)
			{
				return (_scratchBytes, _retiredBytes, _operations);
			}
		}
	}

	public Lease? TryReserve(long bytes) => TryReserve(bytes, allowOversizedRecord: false);

	private Lease? TryReserve(long bytes, bool allowOversizedRecord)
	{
		ArgumentOutOfRangeException.ThrowIfNegative(bytes);
		bool oversized = bytes > MaxBytes;
		if (oversized && !allowOversizedRecord)
		{
			throw new InvalidOperationException($"Block maintenance needs {bytes} bytes, exceeding its {MaxBytes} byte scratch allowance.");
		}
		lock (_gate)
		{
			// An indivisible record already admitted to the durable log must remain loadable. Charge
			// its full construction size, but admit it only after all other work and retired readers drain.
			if (oversized ? _operations != 0 || _scratchBytes != 0 || _retiredBytes != 0
				: _operations >= _maxOperations || bytes > MaxBytes - _scratchBytes - _retiredBytes)
			{
				return null;
			}
			Lease lease = new(this, bytes);
			_scratchBytes += bytes;
			_operations++;
			return lease;
		}
	}

	/// <summary>
	/// Waits for private construction scratch without replaying the input after temporary contention.
	/// Only construction of a single record may exceed the byte allowance, with exclusive admission.
	/// </summary>
	public async ValueTask<Lease> ReserveAsync(long bytes, CancellationToken token, bool allowOversizedRecord = false)
	{
		while (true)
		{
			token.ThrowIfCancellationRequested();
			Task available;
			lock (_gate)
			{
				Lease? lease = TryReserve(bytes, allowOversizedRecord);
				if (lease != null)
				{
					return lease;
				}
				_available ??= new(TaskCreationOptions.RunContinuationsAsynchronously);
				available = _available.Task;
			}
			Interlocked.Increment(ref _waitingOperations);
			try
			{
				await available.WaitAsync(token);
			}
			finally
			{
				Interlocked.Decrement(ref _waitingOperations);
			}
		}
	}

	private void NotifyWaiters()
	{
		TaskCompletionSource? available = _available;
		_available = null;
		available?.TrySetResult();
	}

	internal void AddRetired(long bytes, Lease? coverage = null)
	{
		lock (_gate)
		{
			_retiredBytes += bytes;
			// A retiring source/destination may already be covered by the active scratch lease.
			// Transfer its charge atomically, rather than counting that array in both totals.
			if (coverage != null && coverage.IsActive && ReferenceEquals(coverage.Budget, this))
			{
				coverage.CoveredBytes += bytes;
				_scratchBytes -= bytes;
			}
			if (bytes < 0)
			{
				NotifyWaiters();
			}
		}
	}

	internal sealed class Lease(BlockMaintenanceBudget owner, long bytes) : IDisposable
	{
		internal BlockMaintenanceBudget Budget => owner;
		internal bool IsActive { get; private set; } = true;
		internal long CoveredBytes { get; set; }
		public void Dispose()
		{
			lock (owner._gate)
			{
				if (!IsActive)
				{
					return;
				}
				IsActive = false;
				owner._scratchBytes -= bytes - CoveredBytes;
				owner._operations--;
				owner.NotifyWaiters();
			}
		}
	}
}
