// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using HordeServer.Auditing;
using HordeServer.Server;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace HordeServer.Tests.Auditing;

[TestClass]
public class AuditLogTests
{
	[TestMethod]
	public async Task DisposeAsyncDrainsQueuedMessagesAsync()
	{
		int writeCount = 0;
		AuditLog<int> auditLog = CreateAuditLog(TimeSpan.FromSeconds(1.0), _ =>
		{
			Interlocked.Increment(ref writeCount);
			return Task.CompletedTask;
		});

		auditLog[123].LogInformation("Test audit message");
		await auditLog.DisposeAsync();

		Assert.AreEqual(1, writeCount);
	}

	[TestMethod]
	public async Task DisposeAsyncIsBoundedWhenWriteStallsAsync()
	{
		TaskCompletionSource writeStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource releaseWrite = new(TaskCreationOptions.RunContinuationsAsynchronously);
		CancellationToken writeCancellationToken = default;
		await using AuditLog<int> auditLog = CreateAuditLog(TimeSpan.FromMilliseconds(50.0), cancellationToken =>
		{
			writeCancellationToken = cancellationToken;
			writeStarted.TrySetResult();
			return releaseWrite.Task;
		});

		auditLog[123].LogInformation("Stalled audit message");
		await writeStarted.Task.WaitAsync(TimeSpan.FromSeconds(2.0));
		Stopwatch timer = Stopwatch.StartNew();
		await Assert.ThrowsExactlyAsync<TimeoutException>(async () => await auditLog.DisposeAsync());
		timer.Stop();

		Assert.IsTrue(writeCancellationToken.IsCancellationRequested);
		Assert.IsTrue(timer.Elapsed < TimeSpan.FromSeconds(2.0));
		releaseWrite.TrySetResult();
	}

	[TestMethod]
	public async Task DisposeAsyncDoesNotThrowWhenStalledWriterHonorsCancellationAsync()
	{
		TaskCompletionSource writeStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using AuditLog<int> auditLog = CreateAuditLog(TimeSpan.FromMilliseconds(50.0), async cancellationToken =>
		{
			writeStarted.TrySetResult();
			await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
		});

		auditLog[123].LogInformation("Stalled audit message");
		await writeStarted.Task.WaitAsync(TimeSpan.FromSeconds(2.0));
		Stopwatch timer = Stopwatch.StartNew();
		await auditLog.DisposeAsync();
		timer.Stop();

		Assert.IsTrue(timer.Elapsed < TimeSpan.FromSeconds(2.0));
	}

	[TestMethod]
	public async Task DisposeAsyncReportsWriterFailureAsync()
	{
		InvalidOperationException expectedException = new("Write failed");
		await using AuditLog<int> auditLog = CreateAuditLog(TimeSpan.FromSeconds(1.0), _ => Task.FromException(expectedException));
		auditLog[123].LogInformation("Failing audit message");

		InvalidOperationException exception = await Assert.ThrowsExactlyAsync<InvalidOperationException>(async () => await auditLog.DisposeAsync());
		Assert.AreSame(expectedException, exception);
	}

	[TestMethod]
	public async Task FlushAsyncFailsWhenWriterFailsAsync()
	{
		InvalidOperationException expectedException = new("Write failed");
		TaskCompletionSource writeStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource releaseWrite = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using AuditLog<int> auditLog = CreateAuditLog(TimeSpan.FromSeconds(1.0), async _ =>
		{
			writeStarted.TrySetResult();
			await releaseWrite.Task;
			throw expectedException;
		});

		auditLog[123].LogInformation("Failing audit message");
		await writeStarted.Task.WaitAsync(TimeSpan.FromSeconds(2.0));

		// Queued while the batch is being written, so it is not part of the batch that fails
		Task flushTask = auditLog.FlushAsync(CancellationToken.None);
		releaseWrite.TrySetResult();

		InvalidOperationException exception = await Assert.ThrowsExactlyAsync<InvalidOperationException>(async () => await flushTask.WaitAsync(TimeSpan.FromSeconds(2.0)));
		Assert.AreSame(expectedException, exception);

		// Once the writer has stopped, later flushes fail instead of waiting on a queue nothing reads
		ChannelClosedException closedException = await Assert.ThrowsExactlyAsync<ChannelClosedException>(async () => await auditLog.FlushAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(2.0)));
		Assert.AreSame(expectedException, closedException.InnerException);

		await Assert.ThrowsExactlyAsync<InvalidOperationException>(async () => await auditLog.DisposeAsync());
	}

	[TestMethod]
	public async Task FlushAsyncCompletesWhileWriterIsDrainingAsync()
	{
		// Flushing straight after logging races the writer's drain of the queue; a flush whose wake-up was drained
		// by a batch that had already claimed the pending completion source used to wait forever. The interleaving
		// cannot be forced, so this is a stress test. The race needs the writer and the flushing thread running at the
		// same time, so there is one worker per core, and small machines run more flushes per worker to compensate.
		int workers = Environment.ProcessorCount;
		int iterations = Math.Max(2000, 128000 / workers);
		await Parallel.ForEachAsync(Enumerable.Range(0, workers), new ParallelOptions { MaxDegreeOfParallelism = workers }, async (worker, cancellationToken) =>
		{
			await using AuditLog<int> auditLog = CreateAuditLog(TimeSpan.FromSeconds(5.0), _ => Task.CompletedTask);
			for (int idx = 0; idx < iterations; idx++)
			{
				auditLog[worker].LogInformation("Audit message {Index}", idx);
				await auditLog.FlushAsync(cancellationToken).WaitAsync(TimeSpan.FromSeconds(5.0), cancellationToken);
			}
		});
	}

	private static AuditLog<int> CreateAuditLog(TimeSpan shutdownTimeout, Func<CancellationToken, Task> writeMessagesAsync)
	{
		// The mocked IMongoService returns no collection, so writes must always be overridden
		Mock<IMongoService> mongoService = new();
		return new AuditLog<int>(mongoService.Object, "AuditLogTests", "Subject", NullLogger.Instance, shutdownTimeout, writeMessagesAsync);
	}
}
