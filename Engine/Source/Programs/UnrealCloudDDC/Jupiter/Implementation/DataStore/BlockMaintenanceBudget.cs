// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

/// <summary>
/// Service-owned admission for block construction, maintenance and payload reads in separate pools.
/// Reservations precede allocation; retired blocks pinned by readers consume the same allowance.
/// This bounds the covered work, not the process's total managed heap. The scheduler is restart-selected.
/// </summary>
internal sealed class BlockMaintenanceBudget(long maxBytes = 256L * 1024 * 1024, int maxOperations = 1, bool useFifoAdmission = false)
{
	// Standalone evaluation fallback. Production stores receive their service-owned budget.
	internal static BlockMaintenanceBudget Shared { get; } = new();
	// Guards charges, queue membership and lease/waiter state. Never acquires an outer owner lock.
	private readonly Lock _gate = new();
	internal const int ColdWriteBufferBytes = 1024 * 1024;
	private long _scratchBytes;
	private long _retiredBytes;
	private int _operations;
	private TaskCompletionSource? _available;
	private readonly LinkedList<Waiter> _waiters = new();
	private int _legacyWaitingOperations;
	public int WaitingOperations
	{
		get
		{
			if (!UseFifoAdmission)
			{
				return Volatile.Read(ref _legacyWaitingOperations);
			}
			lock (_gate)
			{
				return _waiters.Count;
			}
		}
	}
	public bool UseFifoAdmission { get; } = useFifoAdmission;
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

	/// <summary>Nonblocking admission. In FIFO mode, never bypasses an older queued reservation.</summary>
	public Lease? TryReserve(long bytes) => TryReserve(bytes, allowOversizedRecord: false);

	private void ValidateRequest(long bytes, bool allowOversizedRecord)
	{
		ArgumentOutOfRangeException.ThrowIfNegative(bytes);
		if (bytes > MaxBytes && !allowOversizedRecord)
		{
			throw new InvalidOperationException($"Block maintenance needs {bytes} bytes, exceeding its {MaxBytes} byte scratch allowance.");
		}
	}

	private Lease? TryReserve(long bytes, bool allowOversizedRecord)
	{
		ValidateRequest(bytes, allowOversizedRecord);
		lock (_gate)
		{
			return _waiters.Count == 0 ? TryReserveWithinLock(bytes) : null;
		}
	}

	// Caller holds _gate and has validated the oversized-record allowance.
	private Lease? TryReserveWithinLock(long bytes)
	{
		// An indivisible durable record remains loadable, but only after all other charges drain.
		if (bytes > MaxBytes ? _operations != 0 || _scratchBytes != 0 || _retiredBytes != 0
			: _operations >= _maxOperations || bytes > MaxBytes - _scratchBytes - _retiredBytes)
		{
			return null;
		}
		Lease lease = new(this, bytes);
		_scratchBytes += bytes;
		_operations++;
		return lease;
	}

	/// <summary>
	/// Waits without replaying the input after contention. An explicitly allowed oversized record
	/// requires exclusive admission. Once granted, the caller owns the lease even if cancellation races.
	/// </summary>
	public ValueTask<Lease> ReserveAsync(long bytes, CancellationToken token, bool allowOversizedRecord = false) =>
		UseFifoAdmission ? ReserveFifoAsync(bytes, allowOversizedRecord, token) : ReserveLegacyAsync(bytes, allowOversizedRecord, token);

	private async ValueTask<Lease> ReserveFifoAsync(long bytes, bool allowOversizedRecord, CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		ValidateRequest(bytes, allowOversizedRecord);
		Waiter waiter;
		lock (_gate)
		{
			token.ThrowIfCancellationRequested();
			Lease? lease = _waiters.Count == 0 ? TryReserveWithinLock(bytes) : null;
			if (lease != null)
			{
				return lease;
			}
			waiter = new(this, bytes, token);
			waiter.Node = _waiters.AddLast(waiter);
		}
		// Registration may invoke inline, or arrive after a grant. Neither registration nor its
		// disposal may run under _gate, since the callback also acquires it.
		await using CancellationTokenRegistration registration = waiter.Token.UnsafeRegister(static state =>
		{
			Waiter pending = (Waiter)state!;
			pending.Owner.Cancel(pending);
		}, waiter);
		return await waiter.Completion.Task;
	}

	private enum WaiterState { Waiting, Granted, Canceled }

	private sealed class Waiter(BlockMaintenanceBudget owner, long bytes, CancellationToken token)
	{
		internal BlockMaintenanceBudget Owner { get; } = owner;
		internal long Bytes { get; } = bytes;
		internal CancellationToken Token { get; } = token;
		internal TaskCompletionSource<Lease> Completion { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal LinkedListNode<Waiter>? Node { get; set; }
		internal WaiterState State { get; set; }
		internal Lease? GrantedLease { get; set; }
	}

	private void Cancel(Waiter waiter)
	{
		List<Waiter>? selected;
		lock (_gate)
		{
			if (waiter.State != WaiterState.Waiting)
			{
				return; // A grant wins over later cancellation; its consumer owns disposal.
			}
			waiter.State = WaiterState.Canceled;
			_waiters.Remove(waiter.Node!);
			waiter.Node = null;
			selected = SelectWaiters();
		}
		waiter.Completion.TrySetCanceled(waiter.Token);
		CompleteWaiters(selected);
	}

	private async ValueTask<Lease> ReserveLegacyAsync(long bytes, bool allowOversizedRecord, CancellationToken token)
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
			Interlocked.Increment(ref _legacyWaitingOperations);
			try
			{
				await available.WaitAsync(token);
			}
			finally
			{
				Interlocked.Decrement(ref _legacyWaitingOperations);
			}
		}
	}

	// Caller holds _gate. Select terminal results and charge grants before publishing completions.
	private List<Waiter>? SelectWaiters()
	{
		if (!UseFifoAdmission)
		{
			TaskCompletionSource? available = _available;
			_available = null;
			available?.TrySetResult();
			return null;
		}
		List<Waiter>? selected = null;
		while (_waiters.First != null)
		{
			Waiter waiter = _waiters.First.Value;
			// Cancellation can be visible before its callback is registered or able to acquire _gate.
			if (waiter.Token.IsCancellationRequested)
			{
				waiter.State = WaiterState.Canceled;
			}
			else
			{
				Lease? lease = TryReserveWithinLock(waiter.Bytes);
				if (lease == null)
				{
					break; // Do not starve a large head by admitting smaller successors.
				}
				waiter.GrantedLease = lease;
				waiter.State = WaiterState.Granted;
			}
			_waiters.RemoveFirst();
			waiter.Node = null;
			(selected ??= new()).Add(waiter);
		}
		return selected;
	}

	private static void CompleteWaiters(List<Waiter>? selected)
	{
		if (selected != null)
		{
			foreach (Waiter waiter in selected)
			{
				if (waiter.State == WaiterState.Canceled)
				{
					waiter.Completion.TrySetCanceled(waiter.Token);
				}
				else
				{
					waiter.Completion.TrySetResult(waiter.GrantedLease!);
				}
			}
		}
	}

	internal void AddRetired(long bytes, Lease? coverage = null)
	{
		List<Waiter>? selected = null;
		lock (_gate)
		{
			_retiredBytes += bytes;
			// Transfer covered arrays atomically instead of charging scratch and retirement twice.
			if (coverage != null && coverage.IsActive && ReferenceEquals(coverage.Budget, this))
			{
				coverage.CoveredBytes += bytes;
				_scratchBytes -= bytes;
			}
			if (bytes < 0)
			{
				selected = SelectWaiters();
			}
		}
		CompleteWaiters(selected);
	}

	internal sealed class Lease(BlockMaintenanceBudget owner, long bytes) : IDisposable
	{
		internal BlockMaintenanceBudget Budget => owner;
		internal bool IsActive { get; private set; } = true;
		internal long CoveredBytes { get; set; }
		public void Dispose()
		{
			List<Waiter>? selected;
			lock (owner._gate)
			{
				if (!IsActive)
				{
					return;
				}
				IsActive = false;
				owner._scratchBytes -= bytes - CoveredBytes;
				owner._operations--;
				selected = owner.SelectWaiters();
			}
			CompleteWaiters(selected);
		}
	}
}
