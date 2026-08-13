// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics;
using System.Threading;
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

	private static AuditLog<int> CreateAuditLog(TimeSpan shutdownTimeout, Func<CancellationToken, Task> writeMessagesAsync)
	{
		// The mocked IMongoService returns no collection, so writes must always be overridden
		Mock<IMongoService> mongoService = new();
		return new AuditLog<int>(mongoService.Object, "AuditLogTests", "Subject", NullLogger.Instance, shutdownTimeout, writeMessagesAsync);
	}
}
