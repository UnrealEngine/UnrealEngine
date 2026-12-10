// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public class SelfUpdateTelemetryTests
	{
		[Fact]
		public void RecordStageCreatesReviewedSelfUpdatePayload()
		{
			CapturingTelemetry telemetry = new("session-1");
			ToolboxTelemetryEventBuilder builder = new("session-1", "1.2.3", "internal");
			using LoggerFactory loggerFactory = new();

			SelfUpdateService.RecordSelfUpdateStage(
				telemetry,
				builder,
				loggerFactory.CreateLogger<SelfUpdateService>(),
				ToolboxTelemetrySelfUpdateStage.Download,
				success: true,
				fromVersion: "1.2.3",
				toVersion: "1.2.4",
				durationMs: 42,
				ToolboxTelemetryErrorKind.None);

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(ToolboxTelemetryEventNames.SelfUpdateStageCompleted, telemetryEvent.EventName);
			Assert.Equal("download", telemetryEvent.Properties["stage"]);
			Assert.Equal(true, telemetryEvent.Properties["success"]);
			Assert.Equal("1.2.3", telemetryEvent.Properties["fromVersion"]);
			Assert.Equal("1.2.4", telemetryEvent.Properties["toVersion"]);
			Assert.Equal(42L, telemetryEvent.Properties["durationMs"]);
			Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
		}

		[Fact]
		public void RestartTelemetryRecordsStagedDeploymentVersionRatherThanDeploymentId()
		{
			DirectoryInfo updateDirectory = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				File.WriteAllText(Path.Combine(updateDirectory.FullName, "Version.json"), """{"version":"1.2.4"}""");
				CapturingTelemetry telemetry = new("session-1");
				ToolboxTelemetryEventBuilder builder = new("session-1", "1.2.3", "internal");
				using LoggerFactory loggerFactory = new();

				SelfUpdateService.RecordRestartRequested(
					telemetry,
					builder,
					loggerFactory.CreateLogger<SelfUpdateService>(),
					"1.2.3",
					new DirectoryReference(updateDirectory.FullName));

				ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
				Assert.Equal("relaunch", telemetryEvent.Properties["stage"]);
				Assert.Equal("1.2.4", telemetryEvent.Properties["toVersion"]);
			}
			finally
			{
				updateDirectory.Delete(recursive: true);
			}
		}

		[Fact]
		public async Task RestartWaitsForStagingAndPreventsLaterUpdateMutation()
		{
			using SentryTestScope sentry = new SentryTestScope();
			CapturingTelemetry telemetry = new("session-1");
			ToolboxTelemetryEventBuilder builder = new("session-1", "1.2.3", "internal");
			using LoggerFactory loggerFactory = new();
			await using SelfUpdateService service = new SelfUpdateService(
				new NullHordeClientProvider(),
				new SelfUpdateDeploySettings(),
				loggerFactory.CreateLogger<SelfUpdateService>(),
				telemetry,
				builder, sentry.Sentry);
			TaskCompletionSource stagingStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finishStaging = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool updatePending = false;
			int restartRecords = 0;
			bool laterStagingRan = false;

			Task<bool> stagingTask = service.RunStagingOperationAsync(async cancellationToken =>
			{
				stagingStarted.SetResult();
				await finishStaging.Task.WaitAsync(cancellationToken);
				updatePending = true;
			}, CancellationToken.None);
			await stagingStarted.Task;

			Task<bool> restartTask = service.PrepareRestartAsync(
				() => updatePending,
				() => restartRecords++,
				CancellationToken.None);
			Assert.False(restartTask.IsCompleted);
			await sentry.FlushAsync();
			Assert.Empty(sentry.Transport.Transactions);

			finishStaging.SetResult();
			Assert.True(await stagingTask);
			Assert.True(await restartTask);
			Assert.Equal(1, restartRecords);

			Assert.False(await service.RunStagingOperationAsync(_ =>
			{
				laterStagingRan = true;
				return Task.CompletedTask;
			}, CancellationToken.None));
			Assert.False(laterStagingRan);
			await sentry.FlushAsync();
			JsonElement transaction = Assert.Single(sentry.Transport.Transactions);
			Assert.Equal("self_update.restart_prepare", transaction.GetProperty("transaction").GetString());
			Assert.Equal("ok", transaction.GetProperty("contexts").GetProperty("trace").GetProperty("status").GetString());
			JsonElement waiting = Assert.Single(transaction.GetProperty("spans").EnumerateArray());
			Assert.Equal("self_update.wait", waiting.GetProperty("op").GetString());
			Assert.Equal("ok", waiting.GetProperty("status").GetString());
			Assert.Empty(sentry.Transport.Events);
		}

		[Fact]
		public async Task ShutdownWaitsForPendingRestartBeforeDisposingUpdateStateLock()
		{
			CapturingTelemetry telemetry = new("session-1");
			ToolboxTelemetryEventBuilder builder = new("session-1", "1.2.3", "internal");
			using LoggerFactory loggerFactory = new();
			SelfUpdateService service = new SelfUpdateService(
				new NullHordeClientProvider(),
				new SelfUpdateDeploySettings(),
				loggerFactory.CreateLogger<SelfUpdateService>(),
				telemetry,
				builder);
			TaskCompletionSource stagingStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finishStaging = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task<bool> stagingTask = service.RunStagingOperationAsync(async cancellationToken =>
			{
				stagingStarted.SetResult();
				await finishStaging.Task.WaitAsync(cancellationToken);
			}, CancellationToken.None);
			await stagingStarted.Task;

			Task<bool> restartTask = service.PrepareRestartAsync(() => true, () => { }, CancellationToken.None);
			Task shutdownTask = service.DisposeAsync().AsTask();
			Assert.False(restartTask.IsCompleted);
			Assert.False(shutdownTask.IsCompleted);
			Assert.False(await service.PrepareRestartAsync(() => true, () => { }, CancellationToken.None));

			finishStaging.SetResult();
			Assert.True(await stagingTask);
			Assert.True(await restartTask);
			await shutdownTask;

			Assert.False(await service.PrepareRestartAsync(() => true, () => { }, CancellationToken.None));
		}

		[Fact]
		public void RecordStageDoesNotThrowWhenTelemetrySinkFails()
		{
			ThrowingTelemetry telemetry = new("session-1");
			ToolboxTelemetryEventBuilder builder = new("session-1", "1.2.3", "internal");
			using LoggerFactory loggerFactory = new();

			SelfUpdateService.RecordSelfUpdateStage(
				telemetry,
				builder,
				loggerFactory.CreateLogger<SelfUpdateService>(),
				ToolboxTelemetrySelfUpdateStage.Check,
				success: false,
				fromVersion: "1.2.3",
				toVersion: null,
				durationMs: 7,
				ToolboxTelemetryErrorKind.Auth);
		}

		[Fact]
		public void ClassifyErrorMapsSelfUpdateFailures()
		{
			Assert.Equal(ToolboxTelemetryErrorKind.Timeout, SelfUpdateService.ClassifySelfUpdateError(new TimeoutException()));
			Assert.Equal(ToolboxTelemetryErrorKind.Network, SelfUpdateService.ClassifySelfUpdateError(new HttpRequestException()));
			Assert.Equal(ToolboxTelemetryErrorKind.Auth, SelfUpdateService.ClassifySelfUpdateError(new UnauthorizedAccessException()));
			Assert.Equal(ToolboxTelemetryErrorKind.Unknown, SelfUpdateService.ClassifySelfUpdateError(new InvalidOperationException()));
		}

		private sealed class CapturingTelemetry(string sessionId) : IToolboxTelemetry
		{
			public string SessionId { get; } = sessionId;
			public List<ToolboxTelemetryEvent> Events { get; } = [];

			public void Record(ToolboxTelemetryEvent telemetryEvent)
			{
				Events.Add(telemetryEvent);
			}

			public Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken)
			{
				return Task.CompletedTask;
			}

			public ValueTask DisposeAsync()
			{
				return ValueTask.CompletedTask;
			}
		}

		private sealed class ThrowingTelemetry(string sessionId) : IToolboxTelemetry
		{
			public string SessionId { get; } = sessionId;

			public void Record(ToolboxTelemetryEvent telemetryEvent)
			{
				throw new InvalidOperationException("record failure");
			}

			public Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken)
			{
				return Task.CompletedTask;
			}

			public ValueTask DisposeAsync()
			{
				return ValueTask.CompletedTask;
			}
		}
	}
}
