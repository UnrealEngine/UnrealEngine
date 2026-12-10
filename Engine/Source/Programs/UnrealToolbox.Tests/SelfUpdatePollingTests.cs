// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class SelfUpdatePollingTests
	{
		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task FailedRequestWaitsForNormalIntervalThenAllowsAnotherSuccessfulPoll(bool requestTimedOut)
		{
			await using SelfUpdateService service = CreateService();
			using CancellationTokenSource shutdown = new CancellationTokenSource();
			using CancellationTokenSource request = CancellationTokenSource.CreateLinkedTokenSource(shutdown.Token);
			request.Cancel();
			Exception failure = requestTimedOut
				? new TaskCanceledException("HTTP request timed out", new TimeoutException(), request.Token)
				: new HttpRequestException("Connection interrupted");
			TaskCompletionSource firstDelayEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finishFirstDelay = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondDelayEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int checkCount = 0;
			int successfulCheckCount = 0;
			int delayCount = 0;

			Task polling = service.CheckForUpdatesAsync(
				_ =>
				{
					checkCount++;
					if (checkCount == 1)
					{
						return Task.FromException(failure);
					}

					successfulCheckCount++;
					return Task.CompletedTask;
				},
				async (interval, cancellationToken) =>
				{
					Assert.Equal(TimeSpan.FromMinutes(3), interval);
					Assert.Equal(shutdown.Token, cancellationToken);
					delayCount++;
					if (delayCount == 1)
					{
						firstDelayEntered.SetResult();
						await finishFirstDelay.Task.WaitAsync(cancellationToken);
					}
					else
					{
						secondDelayEntered.SetResult();
						await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
					}
				},
				shutdown.Token);
			try
			{
				Task firstOutcome = await Task.WhenAny(firstDelayEntered.Task, polling).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Same(firstDelayEntered.Task, firstOutcome);
				Assert.False(shutdown.IsCancellationRequested);
				Assert.False(polling.IsCompleted);
				Assert.Equal(1, checkCount);
				Assert.Equal(0, successfulCheckCount);

				finishFirstDelay.SetResult();
				Task secondOutcome = await Task.WhenAny(secondDelayEntered.Task, polling).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Same(secondDelayEntered.Task, secondOutcome);
				Assert.Equal(2, checkCount);
				Assert.Equal(1, successfulCheckCount);
				Assert.Equal(2, delayCount);

				shutdown.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => polling.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(2, checkCount);
				Assert.Equal(2, delayCount);
			}
			finally
			{
				shutdown.Cancel();
				try
				{
					await polling.WaitAsync(TimeSpan.FromSeconds(5));
				}
				catch (OperationCanceledException)
				{
				}
			}
		}

		[Fact]
		public async Task ShutdownDuringRequestStopsWithoutWaitingOrPollingAgain()
		{
			await using SelfUpdateService service = CreateService();
			using CancellationTokenSource shutdown = new CancellationTokenSource();
			TaskCompletionSource checkEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int checkCount = 0;
			int delayCount = 0;

			Task polling = service.CheckForUpdatesAsync(
				async cancellationToken =>
				{
					checkCount++;
					checkEntered.SetResult();
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				},
				(_, cancellationToken) =>
				{
					delayCount++;
					return Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				},
				shutdown.Token);
			try
			{
				await checkEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(polling.IsCompleted);

				shutdown.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => polling.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(1, checkCount);
				Assert.Equal(0, delayCount);
			}
			finally
			{
				shutdown.Cancel();
				try
				{
					await polling.WaitAsync(TimeSpan.FromSeconds(5));
				}
				catch (OperationCanceledException)
				{
				}
			}
		}

		[Fact]
		public void HttpRequestTimeoutIsClassifiedAsTimeoutWithOrWithoutInnerException()
		{
			using CancellationTokenSource request = new CancellationTokenSource();
			request.Cancel();

			Assert.Equal(ToolboxTelemetryErrorKind.Timeout, SelfUpdateService.ClassifySelfUpdateError(
				new TaskCanceledException("HTTP request timed out", new TimeoutException(), request.Token)));
			Assert.Equal(ToolboxTelemetryErrorKind.Timeout, SelfUpdateService.ClassifySelfUpdateError(new TaskCanceledException()));
		}

		static SelfUpdateService CreateService()
		{
			NullToolboxTelemetry telemetry = new NullToolboxTelemetry("polling-test-session");
			return new SelfUpdateService(
				new NullHordeClientProvider(),
				new SelfUpdateDeploySettings(),
				NullLogger<SelfUpdateService>.Instance,
				telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal"));
		}
	}
}
