// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

/// <summary>One executing batch and one coalesced pending batch; the callers own execution and cancellation.</summary>
internal sealed class DataStoreReplayCoordinator
{
	private readonly Lock _gate = new();
	private DataStoreReplayBatch? _running;
	private DataStoreReplayBatch? _pending;
	private DataStoreSegmentId? _retrySegment;
	private long _generation;
	private bool _closed;
	private Action? _onIdle;

	internal async Task<bool> RunAsync(DataStoreSegmentId segment, bool packOnAdmission,
		Func<DataStoreReplayBatch, CancellationToken, Task<bool>> run, CancellationToken cancellationToken)
	{
		while (true)
		{
			cancellationToken.ThrowIfCancellationRequested();
			DataStoreReplayBatch batch;
			lock (_gate)
			{
				ObjectDisposedException.ThrowIf(_closed, this);
				batch = _pending ??= new(++_generation, segment);
				batch.Include(segment, packOnAdmission);
			}
			try
			{
				return await RunOrJoinAsync(batch, run, cancellationToken);
			}
			catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested && batch.Completion.Task.IsCanceled)
			{
				// A canceled owner must not abandon another caller's accepted announcement. Retry coverage
				// was saved before waking us; a live caller can take ownership without a detached worker.
			}
		}
	}

	/// <summary>Return null when busy; the maintenance caller retains responsibility for retrying later.</summary>
	internal async Task<bool?> TryRunAsync(DataStoreSegmentId segment, bool packOnAdmission,
		Func<DataStoreReplayBatch, CancellationToken, Task<bool>> run, CancellationToken cancellationToken)
	{
		cancellationToken.ThrowIfCancellationRequested();
		DataStoreReplayBatch batch;
		lock (_gate)
		{
			ObjectDisposedException.ThrowIf(_closed, this);
			if (_running != null)
			{
				return null;
			}
			batch = _pending ?? new(++_generation, segment);
			batch.Include(segment, packOnAdmission);
			StartBatch(batch);
		}
		return await ExecuteAsync(batch, run, cancellationToken);
	}

	// The gate is held so a maintenance try-start cannot race another caller taking ownership.
	private void StartBatch(DataStoreReplayBatch batch)
	{
		Debug.Assert(_running == null && (_pending == null || ReferenceEquals(_pending, batch)));
		_pending = null;
		_running = batch;
		if (_retrySegment != null)
		{
			batch.Rewind(_retrySegment.Value);
		}
	}

	private async Task<bool> RunOrJoinAsync(DataStoreReplayBatch batch,
		Func<DataStoreReplayBatch, CancellationToken, Task<bool>> run, CancellationToken cancellationToken)
	{
		while (!batch.Completion.Task.IsCompleted)
		{
			cancellationToken.ThrowIfCancellationRequested();
			bool execute = false;
			Task wait;
			lock (_gate)
			{
				if (batch.Completion.Task.IsCompleted)
				{
					break;
				}
				if (_running == null)
				{
					StartBatch(batch);
					execute = true;
				}
				wait = _running!.Completion.Task;
			}
			if (execute)
			{
				return await ExecuteAsync(batch, run, cancellationToken);
			}
			else
			{
				// Close can reject our batch while the preceding owner is still running. Observe either
				// completion without propagating the preceding batch's failure; ours is awaited below.
				await Task.WhenAny(wait, batch.Completion.Task).WaitAsync(cancellationToken);
			}
		}
		return await batch.Completion.Task.WaitAsync(cancellationToken);
	}

	private async Task<bool> ExecuteAsync(DataStoreReplayBatch batch,
		Func<DataStoreReplayBatch, CancellationToken, Task<bool>> run, CancellationToken cancellationToken)
	{
		bool result = false;
		Exception? failure = null;
		try
		{
			result = await run(batch, cancellationToken);
		}
		catch (Exception exception)
		{
			failure = exception;
		}
		Action? onIdle;
		lock (_gate)
		{
			// False means a rebuild accepted responsibility, so it also discharges this batch.
			_retrySegment = failure == null ? null : batch.Segment;
			_running = null;
			onIdle = _onIdle;
			_onIdle = null;
			if (failure is OperationCanceledException && cancellationToken.IsCancellationRequested)
			{
				batch.Completion.TrySetCanceled(cancellationToken);
			}
			else if (failure != null)
			{
				batch.Completion.TrySetException(failure);
				_ = batch.Completion.Task.Exception;
			}
			else
			{
				batch.Completion.TrySetResult(result);
			}
		}
		onIdle?.Invoke();
		return await batch.Completion.Task.WaitAsync(cancellationToken);
	}

	/// <summary>Reject new work and release partition resources only after the executing caller leaves them.</summary>
	internal void Close(Action onIdle)
	{
		lock (_gate)
		{
			if (_closed)
			{
				return;
			}
			_closed = true;
			if (_pending != null)
			{
				_pending.Completion.TrySetException(new ObjectDisposedException(nameof(DataStoreReplayCoordinator)));
				_ = _pending.Completion.Task.Exception;
				_pending = null;
			}
			if (_running != null)
			{
				_onIdle = onIdle;
				return;
			}
		}
		onIdle();
	}
}

internal sealed class DataStoreReplayBatch(long generation, DataStoreSegmentId segment)
{
	internal long Generation { get; } = generation;
	internal DataStoreSegmentId Segment { get; private set; } = segment;
	internal long QueuedAt { get; } = Stopwatch.GetTimestamp();
	internal long Requests { get; private set; }
	internal bool PackOnAdmission { get; private set; }
	internal TaskCompletionSource<bool> Completion { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);

	internal void Include(DataStoreSegmentId segment, bool packOnAdmission)
	{
		Rewind(segment);
		PackOnAdmission |= packOnAdmission;
		Requests++;
	}

	internal void Rewind(DataStoreSegmentId segment)
	{
		if (segment.CompareTo(Segment) < 0)
		{
			Segment = segment;
		}
	}
}
