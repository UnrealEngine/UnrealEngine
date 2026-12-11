// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Amazon.S3;
using Amazon.S3.Model;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using DownloadFixture = Jupiter.Tests.Unit.S3DataStoreDownloadTests.DownloadFixture;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreS3RetryTests
{
	[TestMethod]
	[DataRow("SlowDown", HttpStatusCode.ServiceUnavailable, 2)]
	[DataRow("503 SlowDown", HttpStatusCode.ServiceUnavailable, 2)]
	[DataRow("TooManyRequests", HttpStatusCode.TooManyRequests, 2)]
	[DataRow("", HttpStatusCode.TooManyRequests, 2)]
	[DataRow("SlowDown", HttpStatusCode.InternalServerError, 1)]
	[DataRow("AccessDenied", HttpStatusCode.ServiceUnavailable, 1)]
	[DataRow("RequestTimeout", HttpStatusCode.RequestTimeout, 1)]
	public async Task OnlyRecognizedThrottlesGetOneAdditionalSdkCallAsync(string errorCode, HttpStatusCode status, int expectedCalls)
	{
		using DownloadFixture fixture = new();
		AmazonS3Exception failure = new("S3 failure") { ErrorCode = errorCode, StatusCode = status };
		fixture.FailWith(failure);
		Task<bool> operation = fixture.DownloadAsync();
		if (expectedCalls == 2)
		{
			await fixture.Clock.BackoffScheduled.Task.WaitAsync(TimeSpan.FromSeconds(10));
			fixture.Clock.Advance(TimeSpan.FromSeconds(5));
		}
		Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<AmazonS3Exception>(() => operation.WaitAsync(TimeSpan.FromSeconds(10))));
		fixture.Client.Verify(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()), Times.Exactly(expectedCalls));
	}

	[TestMethod]
	public async Task CancellationDuringBackoffDoesNotStartAnotherSdkCallAsync()
	{
		using DownloadFixture fixture = new();
		fixture.FailWith(Throttle());
		using CancellationTokenSource cancellation = new();
		Task<bool> operation = fixture.DownloadAsync(cancellation.Token);
		await fixture.Clock.BackoffScheduled.Task.WaitAsync(TimeSpan.FromSeconds(10));
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => operation.WaitAsync(TimeSpan.FromSeconds(10)));
		fixture.Clock.Advance(TimeSpan.FromMinutes(1));
		fixture.Client.Verify(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	public async Task CancellationDuringSdkCallStillPropagatesAsync()
	{
		using DownloadFixture fixture = new();
		using CancellationTokenSource cancellation = new();
		fixture.Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()))
			.Returns(async (string _, string _, CancellationToken token) =>
			{
				await Task.Delay(Timeout.InfiniteTimeSpan, token).WaitAsync(TimeSpan.FromSeconds(10), CancellationToken.None);
				return new GetObjectResponse();
			});
		Task<bool> operation = fixture.DownloadAsync(cancellation.Token);
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => operation.WaitAsync(TimeSpan.FromSeconds(10)));
		fixture.Client.Verify(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	public async Task AlreadyCancelledOperationDoesNotCallSdkAsync()
	{
		using DownloadFixture fixture = new();
		await Assert.ThrowsAsync<OperationCanceledException>(() => fixture.DownloadAsync(new CancellationToken(canceled: true)));
		fixture.Client.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task ScopeCompletionCancelsOutstandingReadsAndRestoresBoundedPolicyAsync()
	{
		using DownloadFixture fixture = new();
		using CancellationTokenSource cancellation = new();
		fixture.Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()))
			.Returns(async (string _, string _, CancellationToken token) =>
			{
				await Task.Delay(Timeout.InfiniteTimeSpan, token).WaitAsync(TimeSpan.FromSeconds(10), CancellationToken.None);
				return new GetObjectResponse();
			});
		Task<bool> outstanding;
		Task<bool> inherited;
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using (AmazonS3Store.DataStoreStartupScope scope = new(cancellation.Token))
		{
			outstanding = fixture.DownloadAsync();
			inherited = Task.Run(async () =>
			{
				await release.Task.WaitAsync(TimeSpan.FromSeconds(10));
				return await fixture.DownloadAsync();
			});
		}
		await Assert.ThrowsAsync<OperationCanceledException>(() => outstanding.WaitAsync(TimeSpan.FromSeconds(10)));
		fixture.Client.Invocations.Clear();
		fixture.FailWith(Throttle());
		release.SetResult();
		fixture.Clock.Advance(await fixture.Clock.WaitForBackoffAsync());
		await Assert.ThrowsExactlyAsync<AmazonS3Exception>(() => inherited.WaitAsync(TimeSpan.FromSeconds(10)));
		fixture.Client.Verify(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()), Times.Exactly(2),
			"Captured execution contexts must not retain unlimited retries after startup ends.");
	}

	internal static AmazonS3Exception Throttle() => new("Please reduce your request rate.") { ErrorCode = "SlowDown", StatusCode = HttpStatusCode.ServiceUnavailable };
}

/// <summary>Manually advances retry delays without waiting on wall time.</summary>
internal sealed class S3RetryTestClock : TimeProvider
{
	private readonly Lock _lock = new();
	private readonly List<(long due, Action fire)> _timers = new();
	private long _ticks;
	private readonly Channel<TimeSpan> _backoffs = Channel.CreateUnbounded<TimeSpan>();
	public TaskCompletionSource BackoffScheduled { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
	public override long TimestampFrequency => TimeSpan.TicksPerSecond;
	public override long GetTimestamp() => Interlocked.Read(ref _ticks);

	public override ITimer CreateTimer(TimerCallback callback, object? state, TimeSpan dueTime, TimeSpan period)
	{
		int disposed = 0;
		Mock<ITimer> timer = new();
		timer.Setup(instance => instance.Dispose()).Callback(() => Interlocked.Exchange(ref disposed, 1));
		lock (_lock)
		{
			_timers.Add((dueTime == Timeout.InfiniteTimeSpan ? long.MaxValue : _ticks + dueTime.Ticks, () =>
			{
				if (Interlocked.Exchange(ref disposed, 1) == 0)
				{
					callback(state);
				}
			}));
		}
		if (dueTime >= TimeSpan.FromSeconds(1) && dueTime <= TimeSpan.FromSeconds(30))
		{
			Assert.IsTrue(dueTime >= TimeSpan.FromSeconds(1));
			BackoffScheduled.TrySetResult();
			_backoffs.Writer.TryWrite(dueTime);
		}
		return timer.Object;
	}

	public Task<TimeSpan> WaitForBackoffAsync() => _backoffs.Reader.ReadAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(10));

	public void Advance(TimeSpan elapsed)
	{
		List<Action> callbacks;
		lock (_lock)
		{
			_ticks += elapsed.Ticks;
			callbacks = _timers.Where(timer => timer.due <= _ticks).Select(timer => timer.fire).ToList();
			_timers.RemoveAll(timer => timer.due <= _ticks);
		}
		foreach (Action callback in callbacks)
		{
			callback();
		}
	}
}
