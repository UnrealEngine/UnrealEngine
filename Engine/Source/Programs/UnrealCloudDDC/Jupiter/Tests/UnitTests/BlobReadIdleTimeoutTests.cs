// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common.Implementation;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class BlobReadIdleTimeoutTests
{
	private static readonly TimeSpan Deadline = TimeSpan.FromSeconds(10);
	private static readonly Tracer Tracer = TracerProvider.Default.GetTracer("IdleReadTests");

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task PendingReadCancelsAndResponseStaysTerminalAsync(bool arrayOverload)
	{
		bool settled = false;
		int reads = 0;
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using CallbackStream source = new(async (_, token) =>
		{
			reads++;
			try
			{
				await release.Task.WaitAsync(token);
				return 0;
			}
			finally
			{
				settled = true;
			}
		});
		await using BlobReadIdleTimeoutStream stream = new(source, TimeSpan.FromMilliseconds(100), CancellationToken.None);
		byte[] buffer = new byte[8];
		Task<int> read = arrayOverload ? stream.ReadAsync(buffer, 0, buffer.Length, CancellationToken.None) : stream.ReadAsync(buffer.AsMemory()).AsTask();
		try
		{
			await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => read.WaitAsync(Deadline));
			Assert.IsTrue(settled);
			read = stream.ReadAsync(buffer.AsMemory()).AsTask();
			await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => read.WaitAsync(Deadline));
			Assert.AreEqual(1, reads);
			Assert.AreEqual(0L, stream.BytesRead);
		}
		finally
		{
			release.TrySetResult();
			await DrainAsync(read);
		}
	}

	[TestMethod]
	public async Task QueuedTimeoutFromCompletedReadCannotCancelNextReadAsync()
	{
		QueuedTimerProvider clock = new();
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		CancellationToken secondToken = default;
		int reads = 0;
		await using CallbackStream source = new(async (buffer, token) =>
		{
			if (++reads == 2)
			{
				secondToken = token;
				entered.SetResult();
				await release.Task.WaitAsync(token);
			}
			buffer.Span[0] = 1;
			return 1;
		});
		await using BlobReadIdleTimeoutStream stream = new(source, TimeSpan.FromSeconds(1), clock, CancellationToken.None);
		Assert.AreEqual(1, await stream.ReadAsync(new byte[1].AsMemory()));
		Task<int> secondRead = stream.ReadAsync(new byte[1].AsMemory()).AsTask();
		try
		{
			await entered.Task.WaitAsync(Deadline);
			clock.Callbacks[0]();
			Assert.IsFalse(secondToken.IsCancellationRequested);
			Assert.IsFalse(secondRead.IsCompleted);
			clock.Callbacks[1]();
			await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => secondRead.WaitAsync(Deadline));
		}
		finally
		{
			release.TrySetResult();
			await DrainAsync(secondRead);
		}
	}

	[TestMethod]
	public async Task ProgressAndTimeBetweenReadsDoNotExpireTheResponseAsync()
	{
		await using CallbackStream source = new(async (buffer, token) =>
		{
			await Task.Delay(50, token);
			buffer.Span[0] = 1;
			return 1;
		});
		await using BlobReadIdleTimeoutStream stream = new(source, TimeSpan.FromMilliseconds(500), CancellationToken.None);
		byte[] bytes = new byte[12];
		Assert.AreEqual(0, await stream.ReadAsync(Memory<byte>.Empty));
		await stream.ReadExactlyAsync(bytes).AsTask().WaitAsync(Deadline);
		// A caller can spend longer than the read deadline writing the preceding buffer to disk.
		await Task.Delay(700);
		Assert.AreEqual(1, await stream.ReadAsync(bytes.AsMemory()));
		Assert.AreEqual(13L, stream.BytesRead);
	}

	[TestMethod]
	public async Task ProgressOnAnotherResponseDoesNotExtendAnIdleReadAsync()
	{
		QueuedTimerProvider idleClock = new();
		QueuedTimerProvider healthyClock = new();
		TaskCompletionSource progressed = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using CallbackStream stalled = new(async (_, token) =>
		{
			await release.Task.WaitAsync(token);
			return 0;
		});
		int reads = 0;
		await using CallbackStream progressing = new(async (buffer, token) =>
		{
			if (++reads == 2)
			{
				progressed.SetResult();
				await release.Task.WaitAsync(token);
			}
			buffer.Span[0] = 1;
			return 1;
		});
		await using BlobReadIdleTimeoutStream idle = new(stalled, TimeSpan.FromSeconds(1), idleClock, CancellationToken.None);
		await using BlobReadIdleTimeoutStream healthy = new(progressing, TimeSpan.FromSeconds(1), healthyClock, CancellationToken.None);
		Task<int> idleRead = idle.ReadAsync(new byte[1].AsMemory()).AsTask();
		Task progress = healthy.ReadExactlyAsync(new byte[2]).AsTask();
		try
		{
			await progressed.Task.WaitAsync(Deadline);
			Assert.AreEqual(1L, healthy.BytesRead);
			idleClock.Callbacks[0]();
			await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => idleRead.WaitAsync(Deadline));
			Assert.IsFalse(progress.IsCompleted);
			release.TrySetResult();
			await progress.WaitAsync(Deadline);
			Assert.AreEqual(2L, healthy.BytesRead);
		}
		finally
		{
			release.TrySetResult();
			await DrainAsync(Task.WhenAll(idleRead, progress));
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CancellationPreservesOperationCancellationAsync(bool cancelReadToken)
	{
		using CancellationTokenSource operation = new();
		using CancellationTokenSource readCancellation = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using CallbackStream source = new(async (_, token) =>
		{
			entered.SetResult();
			await Task.Delay(Timeout.InfiniteTimeSpan, token);
			return 0;
		});
		await using BlobReadIdleTimeoutStream stream = new(source, TimeSpan.FromSeconds(30), operation.Token);
		Task<int> read = stream.ReadAsync(new byte[1].AsMemory(), readCancellation.Token).AsTask();
		await entered.Task.WaitAsync(Deadline);
		await (cancelReadToken ? readCancellation : operation).CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => read.WaitAsync(Deadline));
	}

	[TestMethod]
	public async Task NoncooperativeReadRetainsItsBufferUntilItSettlesAsync()
	{
		TaskCompletionSource canceled = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using CallbackStream source = new(async (buffer, token) =>
		{
			await using CancellationTokenRegistration registration = token.Register(() => canceled.TrySetResult());
			await release.Task;
			buffer.Span[0] = 42;
			return 1;
		});
		await using BlobReadIdleTimeoutStream stream = new(source, TimeSpan.FromMilliseconds(100), CancellationToken.None);
		Task<MemoryBufferedPayload> buffering = MemoryBufferedPayload.CreateAsync(Tracer, stream, 1, null, CancellationToken.None);
		try
		{
			await canceled.Task.WaitAsync(Deadline);
			Assert.IsFalse(buffering.IsCompleted);
			Assert.IsFalse(source.Disposed);
		}
		finally
		{
			release.TrySetResult();
			await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => buffering.WaitAsync(Deadline));
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RepeatedPartialBufferFailuresRemoveFilesWithoutCountingPayloadsAsync(bool filesystem)
	{
		string root = Path.Combine(Path.GetTempPath(), "idle-buffer-" + Guid.NewGuid().ToString("N"));
		Directory.CreateDirectory(root);
		using Meter meter = new("idle-buffer-" + Guid.NewGuid().ToString("N"));
		long bufferedBytes = 0;
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, owner) =>
		{
			if (instrument.Meter == meter)
			{
				owner.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((_, measurement, _, _) => Interlocked.Add(ref bufferedBytes, measurement));
		listener.Start();
		UpDownCounter<long> counter = meter.CreateUpDownCounter<long>("buffered");
		try
		{
			for (int attempt = 0; attempt < 3; attempt++)
			{
				int reads = 0;
				TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
				await using CallbackStream source = new(async (buffer, token) =>
				{
					if (reads++ == 0)
					{
						buffer.Span[0] = 7;
						return 1;
					}
					await release.Task.WaitAsync(token);
					return 0;
				});
				await using BlobReadIdleTimeoutStream stream = new(source, TimeSpan.FromMilliseconds(100), CancellationToken.None);
				async Task BufferAsync()
				{
					using IBufferedPayload payload = filesystem
						? await FilesystemBufferedPayload.CreateAsync(Tracer, stream, root, "partial", NullLogger.Instance, CancellationToken.None)
						: await MemoryBufferedPayload.CreateAsync(Tracer, stream, 8, counter, CancellationToken.None);
				}
				Task buffering = BufferAsync();
				try
				{
					await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => buffering.WaitAsync(Deadline));
				}
				finally
				{
					release.TrySetResult();
					await DrainAsync(buffering);
				}
				Assert.AreEqual(1L, stream.BytesRead);
				Assert.AreEqual(0L, bufferedBytes);
				Assert.HasCount(0, Directory.GetFiles(root));
			}
			await using MemoryStream healthy = new(new byte[] { 1, 2, 3 });
			using FilesystemBufferedPayload successful = await FilesystemBufferedPayload.CreateAsync(Tracer, healthy, root, "healthy", NullLogger.Instance, CancellationToken.None);
			Assert.AreEqual(3L, successful.Length);
			Assert.HasCount(1, Directory.GetFiles(root));
		}
		finally
		{
			try
			{
				Assert.HasCount(0, Directory.GetFiles(root));
			}
			finally
			{
				Directory.Delete(root, true);
			}
		}
	}

	private static async Task DrainAsync(Task task)
	{
		try
		{
			await task.WaitAsync(Deadline);
		}
		catch when (task.IsCompleted)
		{
			// Cleanup observes failures already checked by the test body.
		}
	}

	private sealed class QueuedTimerProvider : TimeProvider
	{
		public List<Action> Callbacks { get; } = new();

		public override ITimer CreateTimer(TimerCallback callback, object? state, TimeSpan dueTime, TimeSpan period)
		{
			// Capture a callback already dispatched to the pool, which disposal cannot retract.
			Callbacks.Add(() => callback(state));
			return Mock.Of<ITimer>();
		}
	}

	private sealed class CallbackStream : StreamWrapper
	{
		private readonly Func<Memory<byte>, CancellationToken, ValueTask<int>> _read;
		public CallbackStream(Func<Memory<byte>, CancellationToken, ValueTask<int>> read) : base(Stream.Null) => _read = read;
		public bool Disposed { get; private set; }
		public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default) => _read(buffer, cancellationToken);
		public override void Close()
		{
			Disposed = true;
			base.Close();
		}
	}
}
