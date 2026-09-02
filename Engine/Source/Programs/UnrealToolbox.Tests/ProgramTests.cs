// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using DesktopNotifications;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public class ProgramTests
	{

		[Fact]
		public void ProcessDiagnosticsOutliveApplicationProviderAndCleanupFailures()
		{
			SentryTestScope scope = new SentryTestScope();
			Microsoft.Extensions.DependencyInjection.ServiceCollection services = new Microsoft.Extensions.DependencyInjection.ServiceCollection();
			Microsoft.Extensions.DependencyInjection.ServiceCollectionServiceExtensions.AddSingleton(services, scope.Sentry);
			Microsoft.Extensions.DependencyInjection.ServiceProvider provider = Microsoft.Extensions.DependencyInjection.ServiceCollectionContainerBuilderExtensions.BuildServiceProvider(services);
			IOException failure = new IOException("application cleanup failed");
			bool localLogsFlushed = false;
			Exception? actual = Record.Exception(() => Program.RunApplicationLifetime(
				() => { },
				() =>
				{
					provider.Dispose();
					Assert.True(Sentry.SentrySdk.IsEnabled);
					throw failure;
				},
				() =>
				{
					localLogsFlushed = true;
					return Task.CompletedTask;
				}));
			Assert.Same(failure, actual);
			Assert.True(localLogsFlushed);
			scope.Sentry.CaptureException(failure, "application lifetime", terminating: true);
			scope.Dispose();
			Assert.Single(scope.Transport.Events);
			Assert.Contains(scope.Transport.Sessions, session => session.TryGetProperty("status", out System.Text.Json.JsonElement status) && status.GetString() == "crashed");
			Assert.False(Sentry.SentrySdk.IsEnabled);
		}

		[Fact]
		public void ShutdownFlushDoesNotRequireTheUiSynchronizationContext()
		{
			TrackingSynchronizationContext context = new TrackingSynchronizationContext();
			SynchronizationContext? previous = SynchronizationContext.Current;
			bool flushed = false;
			try
			{
				SynchronizationContext.SetSynchronizationContext(context);
				Program.RunApplicationLifetime(
					() => Assert.Same(context, SynchronizationContext.Current),
					() => Assert.Same(context, SynchronizationContext.Current),
					async () =>
					{
						await Task.Yield();
						flushed = true;
					});
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previous);
			}

			Assert.True(flushed);
			Assert.Equal(0, context.PostCount);
		}

		sealed class TrackingSynchronizationContext : SynchronizationContext
		{
			public int PostCount;

			public override void Post(SendOrPostCallback callback, object? state)
			{
				Interlocked.Increment(ref PostCount);
				// Let a regression complete instead of hanging the test process.
				ThreadPool.QueueUserWorkItem(_ => callback(state));
			}
		}

		[Theory]
		[InlineData(false, false, false)]
		[InlineData(true, false, false)]
		[InlineData(false, true, false)]
		[InlineData(false, false, true)]
		[InlineData(true, true, true)]
		public void ShutdownAttemptsEveryStageAndPreservesAllFailures(bool runFails, bool disposeFails, bool flushFails)
		{
			bool[] shouldFail = { runFails, disposeFails, flushFails };
			Exception[] failures = { new InvalidOperationException("Application failed"), new IOException("Disposal failed"), new IOException("Flush failed") };
			List<int> calls = new List<int>();
			List<Exception> expected = new List<Exception>();
			void RunStage(int index)
			{
				calls.Add(index);
				if (shouldFail[index])
				{
					expected.Add(failures[index]);
					throw failures[index];
				}
			}

			Exception? actual = Record.Exception(() => Program.RunApplicationLifetime(() => RunStage(0), () => RunStage(1), () =>
			{
				RunStage(2);
				return Task.CompletedTask;
			}));

			Assert.Equal(new[] { 0, 1, 2 }, calls);
			if (expected.Count == 0)
			{
				Assert.Null(actual);
			}
			else if (expected.Count == 1)
			{
				Assert.Same(expected[0], actual);
			}
			else
			{
				Assert.Equal(expected, Assert.IsType<AggregateException>(actual).InnerExceptions);
			}
			Assert.All(expected, failure => Assert.Contains(nameof(RunStage), failure.StackTrace, StringComparison.Ordinal));
		}

		[Theory]
		[InlineData(true, true, true)]
		[InlineData(true, false, false)]
		[InlineData(false, true, false)]
		[InlineData(false, false, false)]
		public void UpdateRestartRequiresPendingUpdateAndExplicitUserIntent(bool updatePending, bool restartRequested, bool expectedRestart)
		{
			Assert.Equal(expectedRestart, Program.ShouldRestartForUpdate(updatePending, restartRequested));
		}

		[Fact]
		public void RestartRequestIsConsumedBeforeLaterExplicitExit()
		{
			Program.ConsumeUpdateRestartRequest();
			try
			{
				Assert.True(Program.RequestUpdateRestart());
				Assert.False(Program.RequestUpdateRestart());

				Assert.True(Program.ShouldRestartForUpdate(updatePending: true, Program.ConsumeUpdateRestartRequest()));
				Assert.False(Program.ShouldRestartForUpdate(updatePending: true, Program.ConsumeUpdateRestartRequest()));

				Assert.True(Program.RequestUpdateRestart());
			}
			finally
			{
				Program.ConsumeUpdateRestartRequest();
			}
		}

		[Fact]
		public void CloseCommandDoesNotInitializeOrLaunchTheUpdater()
		{
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-Close" }, isWindows: true));
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-cLoSe" }, isWindows: true));
			Assert.True(Program.ShouldCreateSelfUpdateState(Array.Empty<string>(), isWindows: true));
		}

		[Theory]
		[InlineData(null, null, false)]
		[InlineData("", null, false)]
		[InlineData("1.2.3", null, true)]
		[InlineData("1.2.3", "1.2.3", false)]
		[InlineData("1.2.4", "1.2.3", true)]
		public void UpdatePromptAppearsOnceForEachStagedVersion(string? updateVersion, string? promptedUpdateVersion, bool expectedPrompt)
		{
			HashSet<string> promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
			if (promptedUpdateVersion != null)
			{
				promptedUpdateVersions.Add(promptedUpdateVersion);
			}
			HashSet<string> promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);

			Assert.Equal(expectedPrompt, App.TryBeginUpdatePrompt(updateVersion, promptedUpdateVersions, promptingUpdateVersions));
		}

		[Fact]
		public void InFlightUpdatePromptsAreDeduplicatedAndOutOfOrderCompletionCannotRegress()
		{
			HashSet<string> promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
			HashSet<string> promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);

			Assert.True(App.TryBeginUpdatePrompt("1.2.3", promptedUpdateVersions, promptingUpdateVersions));
			Assert.False(App.TryBeginUpdatePrompt("1.2.3", promptedUpdateVersions, promptingUpdateVersions));
			Assert.True(App.TryBeginUpdatePrompt("1.2.4", promptedUpdateVersions, promptingUpdateVersions));

			App.CompleteUpdatePrompt("1.2.4", notificationShown: true, promptedUpdateVersions, promptingUpdateVersions);
			App.CompleteUpdatePrompt("1.2.3", notificationShown: true, promptedUpdateVersions, promptingUpdateVersions);

			Assert.False(App.TryBeginUpdatePrompt("1.2.4", promptedUpdateVersions, promptingUpdateVersions));
			Assert.False(App.TryBeginUpdatePrompt("1.2.3", promptedUpdateVersions, promptingUpdateVersions));
		}

		[Fact]
		public async Task StagedUpdateNotificationRestartFlowsThroughPreparationAndLaunchDecision()
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			Program.ConsumeUpdateRestartRequest();
			try
			{
				SelfUpdateState updateState = new SelfUpdateState(new DirectoryReference(updateRoot.FullName), Array.Empty<string>());
				Directory.CreateDirectory(updateState.UpdateDir.FullName);
				File.WriteAllText(Path.Combine(updateState.UpdateDir.FullName, "Version.json"), """{"version":"1.2.4"}""");
				updateState.UpdateVersion = "deployment-1.2.4";

				NullToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
				await using SelfUpdateService updateService = new SelfUpdateService(
					new NullHordeClientProvider(),
					new SelfUpdateDeploySettings(),
					NullLogger<SelfUpdateService>.Instance,
					telemetry,
					new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal"));
				await using ToolboxNotificationManager notificationManager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
				Notification? updateNotification = null;
				Task<bool>? restartPreparation = null;

				Assert.True(await notificationManager.ShowUpdateReadyNotificationAsync(
					App.GetAppVersion(updateState.UpdateDir.FullName, null),
					() => restartPreparation = updateService.PrepareRestartAsync(updateState.IsUpdatePending, () => Program.RequestUpdateRestart(), CancellationToken.None),
					(notification, _) =>
					{
						updateNotification = notification;
						return Task.CompletedTask;
					}));
				Assert.NotNull(updateNotification);
				Assert.Equal("Version 1.2.4 is ready to install.", updateNotification.Body);
				Assert.False(Program.ConsumeUpdateRestartRequest());

				notificationManager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);

				Assert.NotNull(restartPreparation);
				Assert.True(await restartPreparation);
				Assert.True(Program.ShouldRestartForUpdate(updateState.IsUpdatePending(), Program.ConsumeUpdateRestartRequest()));
				Assert.False(Program.ShouldRestartForUpdate(updateState.IsUpdatePending(), Program.ConsumeUpdateRestartRequest()));
			}
			finally
			{
				Program.ConsumeUpdateRestartRequest();
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task DeferringStagedUpdatePreservesItAcrossTheNextLaunch(bool chooseLater)
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			Program.ConsumeUpdateRestartRequest();
			try
			{
				SelfUpdateState updateState = new SelfUpdateState(new DirectoryReference(updateRoot.FullName), Array.Empty<string>());
				Directory.CreateDirectory(updateState.UpdateDir.FullName);
				File.WriteAllText(Path.Combine(updateState.UpdateDir.FullName, "Version.json"), """{"version":"1.2.4"}""");
				updateState.UpdateVersion = "deployment-1.2.4";
				await using ToolboxNotificationManager notificationManager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
				Notification? updateNotification = null;

				Assert.True(await notificationManager.ShowUpdateReadyNotificationAsync(
					App.GetAppVersion(updateState.UpdateDir.FullName, null),
					() => Program.RequestUpdateRestart(),
					(notification, _) =>
					{
						updateNotification = notification;
						return Task.CompletedTask;
					}));
				Assert.NotNull(updateNotification);

				if (chooseLater)
				{
					notificationManager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateLaterActionId);
				}
				else
				{
					notificationManager.HandleUpdateNotificationDismissal(updateNotification);
				}

				Assert.False(Program.ShouldRestartForUpdate(updateState.IsUpdatePending(), Program.ConsumeUpdateRestartRequest()));
				SelfUpdateState nextLaunchState = new SelfUpdateState(new DirectoryReference(updateRoot.FullName), Array.Empty<string>());
				Assert.True(nextLaunchState.IsUpdatePending());
				Assert.Equal("deployment-1.2.4", nextLaunchState.UpdateVersion);
				Assert.Equal("1.2.4", App.GetAppVersion(nextLaunchState.UpdateDir.FullName, null));
			}
			finally
			{
				Program.ConsumeUpdateRestartRequest();
				updateRoot.Delete(recursive: true);
			}
		}

		[Fact]
		public async Task UpdateNotificationDisplaysStagedVersionInsteadOfDeploymentId()
		{
			DirectoryInfo updateDirectory = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				File.WriteAllText(Path.Combine(updateDirectory.FullName, "Version.json"), """{"version":"1.2.4"}""");
				const string DeploymentId = "4f8a2c1e-1234-5678-9012-345678901234";
				HashSet<string> promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
				HashSet<string> promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
				await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);

				Assert.True(App.TryBeginUpdatePrompt(DeploymentId, promptedUpdateVersions, promptingUpdateVersions));
				string updateVersion = App.GetAppVersion(updateDirectory.FullName, null);
				bool notificationShown = await manager.ShowUpdateReadyNotificationAsync(
					updateVersion,
					() => { },
					(notification, _) =>
					{
						Assert.Equal("Version 1.2.4 is ready to install.", notification.Body);
						return Task.CompletedTask;
					});
				App.CompleteUpdatePrompt(DeploymentId, notificationShown, promptedUpdateVersions, promptingUpdateVersions);

				Assert.True(notificationShown);
				Assert.Contains(DeploymentId, promptedUpdateVersions);
				Assert.DoesNotContain(updateVersion, promptedUpdateVersions);
			}
			finally
			{
				updateDirectory.Delete(recursive: true);
			}
		}

		[Fact]
		public async Task NotificationShutdownWaitsForInFlightUpdatePromptAndRejectsNewPrompts()
		{
			ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			TaskCompletionSource finishNotification = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task<bool> notificationTask = manager.ShowUpdateReadyNotificationAsync(
				"1.2.4",
				() => { },
				(_, _) => finishNotification.Task);

			Task shutdownTask = manager.DisposeAsync().AsTask();
			Assert.False(shutdownTask.IsCompleted);
			Assert.False(await manager.ShowUpdateReadyNotificationAsync("1.2.5", () => { }, (_, _) => Task.CompletedTask));

			finishNotification.SetResult();
			Assert.True(await notificationTask);
			await shutdownTask;
		}

		[Fact]
		public async Task OnlyTheUpdateNotificationRestartButtonRequestsRestart()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			Notification? updateNotification = null;
			Notification unrelatedNotification = new Notification();
			int restartRequests = 0;

			bool promptShown = await manager.ShowUpdateReadyNotificationAsync(
				"1.2.3",
				() => restartRequests++,
				(notification, _) =>
				{
					updateNotification = notification;
					return Task.CompletedTask;
				});

			Assert.True(promptShown);
			Assert.NotNull(updateNotification);

			manager.HandleUpdateNotificationActivation(updateNotification, "default");
			manager.HandleUpdateNotificationActivation(unrelatedNotification, ToolboxNotificationManager.UpdateRestartActionId);
			Assert.Equal(0, restartRequests);

			manager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);
			Assert.Equal(1, restartRequests);
			manager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);
			Assert.Equal(1, restartRequests);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task DismissedUpdateNotificationsReleaseTheirRestartActions(bool chooseLater)
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			Notification? updateNotification = null;
			int restartRequests = 0;

			Assert.True(await manager.ShowUpdateReadyNotificationAsync(
				"1.2.3",
				() => restartRequests++,
				(notification, _) =>
				{
					updateNotification = notification;
					return Task.CompletedTask;
				}));
			Assert.NotNull(updateNotification);

			if (chooseLater)
			{
				manager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateLaterActionId);
			}
			else
			{
				manager.HandleUpdateNotificationDismissal(updateNotification);
			}
			manager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);

			Assert.Equal(0, restartRequests);
		}

		[Fact]
		public async Task FailedUpdateNotificationCanBeRetriedForTheSameVersion()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			HashSet<string> promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
			HashSet<string> promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
			const string UpdateVersion = "1.2.3";

			Assert.True(App.TryBeginUpdatePrompt(UpdateVersion, promptedUpdateVersions, promptingUpdateVersions));
			bool firstAttemptSucceeded = await manager.ShowUpdateReadyNotificationAsync(
				UpdateVersion,
				() => { },
				(_, _) => Task.FromException(new InvalidOperationException("Notification unavailable")));
			App.CompleteUpdatePrompt(UpdateVersion, firstAttemptSucceeded, promptedUpdateVersions, promptingUpdateVersions);

			Assert.False(firstAttemptSucceeded);
			Assert.True(App.TryBeginUpdatePrompt(UpdateVersion, promptedUpdateVersions, promptingUpdateVersions));

			bool secondAttemptSucceeded = await manager.ShowUpdateReadyNotificationAsync(
				UpdateVersion,
				() => { },
				(notification, _) =>
				{
					Assert.Equal("Update and Restart", notification.Buttons[0].Item1);
					Assert.Equal("Later", notification.Buttons[1].Item1);
					return Task.CompletedTask;
				});
			App.CompleteUpdatePrompt(UpdateVersion, secondAttemptSucceeded, promptedUpdateVersions, promptingUpdateVersions);

			Assert.True(secondAttemptSucceeded);
			Assert.False(App.TryBeginUpdatePrompt(UpdateVersion, promptedUpdateVersions, promptingUpdateVersions));
		}

		[Fact]
		public async Task FailedReplacementNotificationKeepsPreviousRestartAction()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			Notification? previousNotification = null;
			int previousRestartRequests = 0;
			int failedRestartRequests = 0;

			bool previousPromptShown = await manager.ShowUpdateReadyNotificationAsync(
				"1.2.3",
				() => previousRestartRequests++,
				(notification, _) =>
				{
					previousNotification = notification;
					return Task.CompletedTask;
				});
			bool replacementPromptShown = await manager.ShowUpdateReadyNotificationAsync(
				"1.2.4",
				() => failedRestartRequests++,
				(_, _) => Task.FromException(new InvalidOperationException("Notification unavailable")));

			Assert.True(previousPromptShown);
			Assert.False(replacementPromptShown);
			Assert.NotNull(previousNotification);

			manager.HandleUpdateNotificationActivation(previousNotification, ToolboxNotificationManager.UpdateRestartActionId);

			Assert.Equal(1, previousRestartRequests);
			Assert.Equal(0, failedRestartRequests);
		}

		[Fact]
		public async Task EarlierUpdateNotificationCanRestartAfterNewerVersionIsShown()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			Notification? previousNotification = null;
			int previousRestartRequests = 0;
			int newerRestartRequests = 0;

			Assert.True(await manager.ShowUpdateReadyNotificationAsync(
				"1.2.3",
				() => previousRestartRequests++,
				(notification, _) =>
				{
					previousNotification = notification;
					return Task.CompletedTask;
				}));
			Assert.True(await manager.ShowUpdateReadyNotificationAsync(
				"1.2.4",
				() => newerRestartRequests++,
				(_, _) => Task.CompletedTask));
			Assert.NotNull(previousNotification);

			await Task.Run(() => manager.HandleUpdateNotificationActivation(previousNotification, ToolboxNotificationManager.UpdateRestartActionId));

			Assert.Equal(1, previousRestartRequests);
			Assert.Equal(0, newerRestartRequests);
		}

		[AvaloniaFact]
		public void PendingUpdateActionSurvivesTrayMenuRebuilds()
		{
			NativeMenu menu = new NativeMenu();
			EventHandler restartRequested = (_, _) => { };

			App.AddUpdateMenuItem(menu, null, restartRequested);
			Assert.Empty(menu.Items);

			App.AddUpdateMenuItem(menu, "1.2.3", restartRequested);
			Assert.Equal("Update and Restart", Assert.IsType<NativeMenuItem>(Assert.Single(menu.Items)).Header);

			menu.Items.Clear();
			App.AddUpdateMenuItem(menu, "1.2.3", restartRequested);
			Assert.Equal("Update and Restart", Assert.IsType<NativeMenuItem>(Assert.Single(menu.Items)).Header);
		}

		[Fact]
		public void CloseWaitsForRunningInstanceToReleaseInstalledFiles()
		{
			string mutexName = $"UnrealToolbox-Test-{Guid.NewGuid()}";
			using SingleInstanceMutex runningInstance = new SingleInstanceMutex(mutexName);
			Assert.True(runningInstance.Wait(TimeSpan.Zero));

			Task<bool> closeTask = Task.Run(() => Program.WaitForCurrentInstanceToExit(mutexName, TimeSpan.FromSeconds(5)));
			try
			{
				Assert.False(closeTask.Wait(TimeSpan.FromMilliseconds(100)));

				runningInstance.Release();
				Assert.True(closeTask.Result);
			}
			finally
			{
				runningInstance.Release();
			}
		}

		[Fact]
		public void CloseDoesNotCompleteWhileTheRunningProcessIsStillAlive()
		{
			using Process runningProcess = Process.GetCurrentProcess();

			bool exited = Program.WaitForCurrentInstanceToExit(
				$"UnrealToolbox-Test-{Guid.NewGuid()}",
				TimeSpan.FromMilliseconds(100),
				new[] { runningProcess });

			Assert.False(exited);
		}
	}
}
