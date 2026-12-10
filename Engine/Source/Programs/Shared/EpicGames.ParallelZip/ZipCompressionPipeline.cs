// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.IO.Compression;
using System.IO.Hashing;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.ParallelZip;

/// <summary>
/// Reads and compresses an archive's blocks across a pool of threads, handing them to the writer in archive order.
/// </summary>
/// <remarks>
/// One reader thread walks the entries and hands blocks to a queue of worker threads; the caller's own thread acts as the
/// writer and pulls finished slots back out in order via <see cref="AcquireAsync"/>. Slots are recycled through a fixed ring,
/// so the reader blocks once it is far enough ahead of the writer, which is what bounds memory use.
/// </remarks>
internal sealed class ZipCompressionPipeline : IAsyncDisposable
{
	/// <summary>
	/// Constructor.
	/// </summary>
	/// <param name="plans">Entries to compress, in archive order</param>
	/// <param name="chunkSize">Size of the blocks files are split into</param>
	/// <param name="slotCount">Number of slots in the ring</param>
	/// <param name="workerCount">Number of compression threads</param>
	/// <param name="cancellationToken">Cancellation token for the operation</param>
	public ZipCompressionPipeline(ZipEntryPlan[] plans, int chunkSize, int slotCount, int workerCount, CancellationToken cancellationToken)
	{
		_plans = plans;
		_chunkSize = chunkSize;
		_workerCount = workerCount;

		// One source covers both ways the pipeline can stop: the caller cancelling, and a worker failing. Linking it to the
		// caller's token here rather than per block also means the reader and the workers observe caller cancellation
		// directly, instead of only noticing once the writer unwinds.
		_cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);

		_slots = new ZipChunkSlot[slotCount];
		for (int idx = 0; idx < slotCount; idx++)
		{
			_slots[idx] = new ZipChunkSlot((int)ZipFormat.DeflateUpperBound(chunkSize));
		}
	}

	/// <summary>
	/// Time the reader spent waiting for the writer to free a slot, which means output bandwidth is the bottleneck.
	/// </summary>
	public TimeSpan ReaderStallTime => ToTimeSpan(Interlocked.Read(ref _readerStallTicks));

	/// <summary>
	/// Time the writer spent waiting for a worker to fill a slot, which means compression is the bottleneck.
	/// </summary>
	public TimeSpan WriterStallTime => ToTimeSpan(Interlocked.Read(ref _writerStallTicks));

	/// <summary>
	/// Starts the reader and the workers.
	/// </summary>
	/// <remarks>
	/// These are long lived loops that block on file reads for the whole life of the archive, so they get dedicated
	/// threads rather than thread pool ones. Parking a worker per core on the pool for the duration would leave nothing
	/// for anything else the process wanted to run, and a worker count above the core count would then be throttled by
	/// the pool's thread injection rate instead of starting at once.
	/// </remarks>
	public void Start()
	{
		_tasks.Add(Task.Factory.StartNew(ReadLoop, _cancellationSource.Token, TaskCreationOptions.LongRunning, TaskScheduler.Default));
		for (int idx = 0; idx < _workerCount; idx++)
		{
			_tasks.Add(Task.Factory.StartNew(CompressLoop, _cancellationSource.Token, TaskCreationOptions.LongRunning, TaskScheduler.Default));
		}
	}

	/// <summary>
	/// Takes the next slot in archive order, blocking until a worker has filled it.
	/// </summary>
	public async ValueTask<ZipChunkSlot> AcquireAsync()
	{
		ZipChunkSlot slot = _slots[_sequence % _slots.Length];
		_sequence++;

		long start = Stopwatch.GetTimestamp();
		try
		{
			await slot.Ready.WaitAsync(_cancellationSource.Token);
		}
		catch (OperationCanceledException)
		{
			// A worker or the reader has failed; surface that failure rather than the cancellation.
			ThrowIfFailed();
			throw;
		}
		finally
		{
			_writerStallTicks += Stopwatch.GetTimestamp() - start;
		}

		ThrowIfFailed();
		return slot;
	}

	/// <summary>
	/// Rethrows the first failure recorded by the reader or a worker, if there was one.
	/// </summary>
	public void ThrowIfFailed()
	{
		Exception? error = Volatile.Read(ref _error);
		if (error != null)
		{
			throw new AggregateException("Failed to write zip archive", error);
		}
	}

	/// <summary>
	/// Stops the reader and the workers, waits for them to exit, then frees the ring. The wait has to come first: the
	/// slots hold the semaphores and buffers those loops are still using.
	/// </summary>
	public async ValueTask DisposeAsync()
	{
		await _cancellationSource.CancelAsync();

		try
		{
			await Task.WhenAll(_tasks);
		}
		catch (Exception)
		{
			// The loops record their own failures for Acquire to surface, so there is no exception here worth keeping. A
			// task can also be cancelled before it starts, if a worker failed while Start was still creating the others,
			// and letting that escape would replace the real failure with a bare cancellation.
		}

		// Blocks still queued when the workers stopped were never taken, so nothing has dropped their reference to the
		// entry's file. Left undone, the input files stay open for the rest of the process. Only reachable after the wait
		// above, by which point no worker can be competing for the queue.
		while (_queue.TryTake(out ZipChunkSlot? queued))
		{
			queued.Job.SharedFile?.Release();
		}

		foreach (ZipChunkSlot slot in _slots)
		{
			slot.Dispose();
		}
		_queue.Dispose();
		_cancellationSource.Dispose();
	}

	/// <summary>
	/// Number of entries the reader opens at a time. Large enough that the parallel open pays for its overhead, small
	/// enough that the extra open handles stay negligible.
	/// </summary>
	private const int OpenBatchSize = 256;

	private readonly ZipEntryPlan[] _plans;
	private readonly int _chunkSize;
	private readonly int _workerCount;
	private readonly ZipChunkSlot[] _slots;
	private readonly BlockingCollection<ZipChunkSlot> _queue = [];
	private readonly CancellationTokenSource _cancellationSource;
	private readonly List<Task> _tasks = [];

	private Exception? _error;
	private long _sequence;
	private long _readerStallTicks;
	private long _writerStallTicks;

	/// <summary>
	/// Converts a sum of <see cref="Stopwatch.GetTimestamp"/> deltas into a duration. Stopwatch counts in its own
	/// frequency, which only matches the hundred nanosecond tick TimeSpan expects on Windows; on Linux and macOS it
	/// counts nanoseconds, so treating one as the other would report durations a hundred times too long.
	/// </summary>
	private static TimeSpan ToTimeSpan(long stopwatchTicks) => TimeSpan.FromSeconds((double)stopwatchTicks / Stopwatch.Frequency);

	private void Fail(Exception ex)
	{
		Interlocked.CompareExchange(ref _error, ex, null);
		_cancellationSource.Cancel();
	}

	[SuppressMessage("Reliability", "CA2000:Dispose objects before losing scope", Justification = "Ownership of the handle passes to the reference counted ZipSharedFileHandle, which closes it once the entry's last block has been compressed")]
	private void ReadLoop()
	{
		CancellationToken token = _cancellationSource.Token;
		long sequence = 0;
		try
		{
			ZipSharedFileHandle?[] batch = new ZipSharedFileHandle?[OpenBatchSize];

			for (int batchStart = 0; batchStart < _plans.Length; batchStart += OpenBatchSize)
			{
				int batchCount = Math.Min(OpenBatchSize, _plans.Length - batchStart);
				Array.Clear(batch);

				try
				{
					OpenBatch(batchStart, batchCount, batch);

					for (int idx = 0; idx < batchCount; idx++)
					{
						ZipSharedFileHandle? sharedFile = batch[idx];
						if (sharedFile == null)
						{
							continue;
						}

						// Ownership moves to Dispatch before the call, not after it. Dispatch releases the references for any
						// blocks it fails to queue, so leaving the entry in the batch would have the cleanup below close a
						// handle that blocks already in flight are still reading from.
						batch[idx] = null;

						ZipEntryPlan plan = _plans[batchStart + idx];
						sequence = Dispatch(plan, sharedFile, sequence, token);
					}
				}
				catch
				{
					// Handles opened for entries this batch never got to dispatch would otherwise stay open until
					// finalization, since nothing will ever release their references.
					foreach (ZipSharedFileHandle? sharedFile in batch)
					{
						sharedFile?.Handle.Dispose();
					}
					throw;
				}
			}

			_queue.CompleteAdding();
		}
		catch (OperationCanceledException)
		{
			// The writer has already failed or finished; nothing more to do.
		}
		catch (Exception ex)
		{
			Fail(ex);
		}
	}

	/// <summary>
	/// Opens the files for a run of entries.
	/// </summary>
	/// <remarks>
	/// Opening a file costs tens of microseconds, so at high entry counts doing it one at a time on the reader makes that
	/// thread the pipeline's limit: over 350,000 files it measured 27.6us each serially against 4.1us spread over the
	/// cores. Entries are opened a batch at a time rather than all at once so that no more than a batch of handles is
	/// held beyond those already in flight.
	/// </remarks>
	private void OpenBatch(int batchStart, int batchCount, ZipSharedFileHandle?[] batch)
	{
		Parallel.For(0, batchCount, idx =>
		{
			ZipEntryPlan plan = _plans[batchStart + idx];
			if (plan.ChunkCount > 0)
			{
				// Closed by whichever worker finishes the entry's last block, so it is reference counted rather than scoped.
				batch[idx] = new ZipSharedFileHandle(
					File.OpenHandle(plan.File.FullName, FileMode.Open, FileAccess.Read, FileShare.Read, FileOptions.SequentialScan),
					plan.ChunkCount);
			}
		});
	}

	/// <summary>
	/// Queues every block of one entry, in order, and returns the sequence number the next entry starts at.
	/// </summary>
	private long Dispatch(ZipEntryPlan plan, ZipSharedFileHandle sharedFile, long sequence, CancellationToken token)
	{
		int dispatched = 0;
		try
		{
			for (; dispatched < plan.ChunkCount; dispatched++)
			{
				ZipChunkSlot slot = _slots[sequence % _slots.Length];
				sequence++;

				long start = Stopwatch.GetTimestamp();
				slot.Free.Wait(token);
				Interlocked.Add(ref _readerStallTicks, Stopwatch.GetTimestamp() - start);

				long offset = (long)dispatched * _chunkSize;
				slot.Job = new ZipChunkJob(
					sharedFile,
					offset,
					(int)Math.Min(_chunkSize, plan.Length - offset),
					IsLastChunk: dispatched == plan.ChunkCount - 1,
					Store: plan.Method == ZipFormat.MethodStore,
					Level: plan.Level);

				_queue.Add(slot, token);
			}
		}
		catch
		{
			// Blocks that were never queued will never release their reference, so account for them here or the handle
			// stays open until finalization.
			for (int idx = dispatched; idx < plan.ChunkCount; idx++)
			{
				sharedFile.Release();
			}
			throw;
		}

		return sequence;
	}

	private void CompressLoop()
	{
		byte[] input = GC.AllocateUninitializedArray<byte>(_chunkSize);
		try
		{
			foreach (ZipChunkSlot slot in _queue.GetConsumingEnumerable(_cancellationSource.Token))
			{
				ZipChunkJob job = slot.Job;
				try
				{
					ReadExactly(job.SharedFile.Handle, input.AsSpan(0, job.Length), job.FileOffset);

					slot.Output.SetLength(0);

					int outputLength;
					if (job.Store)
					{
						slot.Output.Write(input, 0, job.Length);
						outputLength = job.Length;
					}
					else
					{
						outputLength = Deflate(input.AsSpan(0, job.Length), slot.Output, job.Level, job.IsLastChunk);
					}

					slot.Result = new ZipChunkResult(Crc32.HashToUInt32(input.AsSpan(0, job.Length)), outputLength);
				}
				catch (Exception ex)
				{
					// Recorded before the slot is published, because the finally below wakes the writer whether this block
					// succeeded or not. Were the failure recorded afterwards, the writer could wake, find no error yet, and
					// emit whatever this slot still held from the block that used it last.
					Fail(ex);
					throw;
				}
				finally
				{
					job.SharedFile.Release();
					slot.Ready.Release();
				}
			}
		}
		catch (OperationCanceledException)
		{
			// Shutting down.
		}
		catch (Exception ex)
		{
			Fail(ex);
		}
	}

	/// <summary>
	/// Reads an exact number of bytes from a file at a given offset.
	/// </summary>
	private static void ReadExactly(SafeFileHandle handle, Span<byte> buffer, long offset)
	{
		while (!buffer.IsEmpty)
		{
			int read = RandomAccess.Read(handle, buffer, offset);
			if (read == 0)
			{
				throw new EndOfStreamException($"File was truncated while being added to a zip archive (offset {offset}, {buffer.Length} bytes remaining)");
			}
			buffer = buffer[read..];
			offset += read;
		}
	}

	/// <summary>
	/// Compresses one block. Every block but the last in an entry is terminated with a sync flush, which byte aligns the
	/// deflate stream without closing it, so the blocks can simply be concatenated.
	/// </summary>
	private static int Deflate(ReadOnlySpan<byte> input, MemoryStream output, CompressionLevel level, bool isLastChunk)
	{
		int length;

		DeflateStream stream = new(output, level, leaveOpen: true);
		try
		{
			stream.Write(input);

			if (isLastChunk)
			{
				// Disposing emits the final block, completing the entry's deflate stream.
				stream.Dispose();
			}
			else
			{
				stream.Flush();
			}

			length = (int)output.Length;
		}
		finally
		{
			// For a non-final block this appends a final block past the length recorded above, which the writer ignores.
			stream.Dispose();
		}

		return length;
	}
}
