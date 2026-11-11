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

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UnavailableUpdateAfterRestartPreparationLaunchesAFreshProcess(bool consumedByAnotherLauncher)
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			Program.ConsumeUpdateRestartRequest();
			try
			{
				SelfUpdateState state = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(state.UpdateDir.FullName);
				File.WriteAllText(Path.Combine(state.UpdateDir.FullName, "payload.txt"), "staged deployment");
				state.UpdateVersion = "staged";
				NullToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
				await using SelfUpdateService service = new SelfUpdateService(new NullHordeClientProvider(), new SelfUpdateDeploySettings(),
					NullLogger<SelfUpdateService>.Instance, telemetry, new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal"));
				Assert.True(await service.PrepareRestartAsync(state.IsUpdatePending, () => Program.RequestUpdateRestart(), CancellationToken.None));

				int updaterAttempts = 0;
				int applicationRuns = 0;
				int freshLaunches = 0;
				bool disposed = false;
				int result = Program.RunWithSelfUpdate(
					() => ++updaterAttempts > 1 && state.TryLaunchLatest(),
					() =>
					{
						Assert.Equal(1, ++applicationRuns);
						Program.RunApplicationLifetime(() => { }, () =>
						{
							disposed = true;
							if (consumedByAnotherLauncher)
							{
								Directory.Move(state.UpdateDir.FullName, state.LatestDir.FullName);
								File.WriteAllText(Path.Combine(updateRoot.FullName, "Update.json"), """{"latestVersion":"staged"}""");
							}
							else
							{
								Directory.Delete(state.UpdateDir.FullName, recursive: true);
							}
						}, () => Task.CompletedTask);
						return 0;
					},
					() => Program.ShouldRestartForUpdate(state.IsUpdatePending(), Program.ConsumeUpdateRestartRequest()),
					() =>
					{
						Assert.True(disposed);
						freshLaunches++;
						return true;
					});

				Assert.Equal(0, result);
				Assert.Equal(2, updaterAttempts);
				Assert.Equal(1, applicationRuns);
				Assert.Equal(1, freshLaunches);
				Assert.False(state.IsUpdatePending());
			}
			finally
			{
				Program.ConsumeUpdateRestartRequest();
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void SuccessfulUpdaterLaunchDoesNotLaunchAnExtraProcess(bool afterApplication)
		{
			int updaterAttempts = 0;
			int applicationRuns = 0;
			int result = Program.RunWithSelfUpdate(
				() => ++updaterAttempts == (afterApplication ? 2 : 1),
				() => { applicationRuns++; return 0; },
				() => true,
				() => throw new InvalidOperationException("A successful updater must not also launch the current application."));

			Assert.Equal(0, result);
			Assert.Equal(afterApplication ? 1 : 0, applicationRuns);
			Assert.Equal(afterApplication ? 2 : 1, updaterAttempts);
		}

		[Fact]
		public void PendingUpdateWithoutExplicitRestartPreservesApplicationExit()
		{
			int updaterAttempts = 0;
			int result = Program.RunWithSelfUpdate(
				() => { updaterAttempts++; return false; },
				() => 7,
				() => Program.ShouldRestartForUpdate(updatePending: true, restartRequested: false),
				() => throw new InvalidOperationException("An ordinary exit must not restart the application."));

			Assert.Equal(7, result);
			Assert.Equal(1, updaterAttempts);
		}

		[Fact]
		public void FailedFreshProcessRestartDoesNotReinitializeTheApplication()
		{
			int applicationRuns = 0;
			Assert.Throws<InvalidOperationException>(() => Program.RunWithSelfUpdate(
				() => false,
				() => { Assert.Equal(1, ++applicationRuns); return 0; },
				() => true,
				() => false));
			Assert.Equal(1, applicationRuns);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void UpdateMutexTimeoutPreservesMetadataAndPayload(bool duringConstruction)
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				string mutexName = $"UnrealToolbox-Test-{Guid.NewGuid()}";
				TimeSpan timeout = TimeSpan.FromMilliseconds(50);
				DirectoryReference baseDir = new DirectoryReference(updateRoot.FullName);
				SelfUpdateState state = new SelfUpdateState(baseDir, Array.Empty<string>(), mutexName, timeout);
				string configFile = Path.Combine(updateRoot.FullName, "Update.json");
				const string Metadata = """{"latestVersion":"current","updateVersion":"staged"}""";
				File.WriteAllText(configFile, Metadata);
				Directory.CreateDirectory(state.LatestDir.FullName);
				Directory.CreateDirectory(state.UpdateDir.FullName);
				string currentPayload = Path.Combine(state.LatestDir.FullName, "payload.txt");
				string stagedPayload = Path.Combine(state.UpdateDir.FullName, "payload.txt");
				File.WriteAllText(currentPayload, "current deployment");
				File.WriteAllText(stagedPayload, "staged deployment");

				using SingleInstanceMutex owner = new SingleInstanceMutex(mutexName);
				Assert.True(owner.Wait(TimeSpan.Zero));
				Task<Exception?> attempt = Task.Run(() => Record.Exception(() =>
				{
					if (duringConstruction)
					{
						_ = new SelfUpdateState(baseDir, Array.Empty<string>(), mutexName, timeout);
					}
					else
					{
						state.TryLaunchLatest();
					}
				}));
				Assert.True(attempt.Wait(TimeSpan.FromSeconds(5)));
				Assert.IsType<SelfUpdateMutexTimeoutException>(attempt.Result);
				Assert.Equal(Metadata, File.ReadAllText(configFile));
				Assert.Equal("current deployment", File.ReadAllText(currentPayload));
				Assert.Equal("staged deployment", File.ReadAllText(stagedPayload));
			}
			finally
			{
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task StaleResidentPreservesPromotedMetadataWhenPublishingNextUpdate(bool useVersionSetter)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			Assert.False(fixture.CreateState().TryLaunchLatest());
			string promotedMetadata = File.ReadAllText(fixture.ConfigPath);
			using System.Text.Json.JsonDocument promoted = System.Text.Json.JsonDocument.Parse(promotedMetadata);
			string? launchApp = promoted.RootElement.GetProperty("launchApp").GetString();
			Assert.False(String.IsNullOrEmpty(launchApp));
			await using SelfUpdateService service = fixture.CreateService();
			if (useVersionSetter)
			{
				StagingFixture.WritePayload(resident.UpdateDir, "C");
				resident.UpdateVersion = "C";
			}
			else
			{
				await service.StageDeploymentAsync(resident, "C", "3.0.0", "1.0.0", (directory, _) =>
				{
					StagingFixture.WritePayload(directory, "C");
					return Task.CompletedTask;
				}, CancellationToken.None);
			}
			SelfUpdateState reloaded = fixture.CreateState();
			Assert.Equal("B", reloaded.LatestVersion);
			Assert.Equal("C", reloaded.UpdateVersion);
			Assert.Equal("B", StagingFixture.ReadPayload(reloaded.LatestDir));
			Assert.Equal("C", StagingFixture.ReadPayload(reloaded.UpdateDir));
			using System.Text.Json.JsonDocument published = System.Text.Json.JsonDocument.Parse(File.ReadAllText(fixture.ConfigPath));
			Assert.Equal(launchApp, published.RootElement.GetProperty("launchApp").GetString());
		}

		[Fact]
		public async Task PromotionDuringExtractionUsesOnlyTheCompletePendingPayload()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			await using SelfUpdateService service = fixture.CreateService();
			TaskCompletionSource<DirectoryReference> started = new TaskCompletionSource<DirectoryReference>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finish = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task staging = service.StageDeploymentAsync(resident, "C", "3.0.0", "1.0.0", async (directory, token) =>
			{
				StagingFixture.WritePayload(directory, "partial C");
				started.SetResult(directory);
				await finish.Task.WaitAsync(token);
				StagingFixture.WritePayload(directory, "complete C");
			}, CancellationToken.None);
			bool assertionFailed = false;
			try
			{
				DirectoryReference stagingDir = await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.NotEqual(resident.UpdateDir, stagingDir);
				Assert.Equal(fixture.Root.FullName, Path.GetDirectoryName(stagingDir.FullName));
				Assert.True(File.Exists(stagingDir.FullName + ".lock"));
				await using SelfUpdateService otherService = fixture.CreateService();
				await otherService.StageDeploymentAsync(fixture.CreateState(), "B", "2.0.0", "1.0.0", (_, _) =>
					throw new InvalidOperationException("Already pending B must not be extracted."), CancellationToken.None);
				Assert.Equal("partial C", StagingFixture.ReadPayload(stagingDir));
				Assert.True(File.Exists(stagingDir.FullName + ".lock"));
				SelfUpdateState launcher = fixture.CreateState();
				Assert.False(launcher.TryLaunchLatest());
				Assert.Equal("B", launcher.LatestVersion);
				Assert.Equal("B", StagingFixture.ReadPayload(launcher.LatestDir));
				Assert.Equal("partial C", StagingFixture.ReadPayload(stagingDir));
				Assert.False(Directory.Exists(launcher.UpdateDir.FullName));
				finish.SetResult();
				await staging.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal("complete C", StagingFixture.ReadPayload(resident.UpdateDir));
				Assert.Equal("B", fixture.CreateState().LatestVersion);
				Assert.False(Directory.Exists(stagingDir.FullName));
				Assert.False(File.Exists(stagingDir.FullName + ".lock"));
			}
			catch
			{
				assertionFailed = true;
				throw;
			}
			finally
			{
				finish.TrySetResult();
				Exception? cleanupFailure = await Record.ExceptionAsync(() => staging);
				if (!assertionFailed && cleanupFailure != null)
				{
					System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(cleanupFailure).Throw();
				}
			}
		}

		[Fact]
		public async Task RefreshedEligibilitySkipsPromotedDeploymentAndPreservesResidentRestart()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			Assert.False(fixture.CreateState().TryLaunchLatest());
			Assert.True(resident.ShouldUpdateTo("2.0.0"));
			Assert.False(resident.ShouldStageUpdate("B", "2.0.0"));
			Assert.Equal("B", resident.LatestVersion);
			Assert.Equal("B", resident.UpdateVersion);
			await using SelfUpdateService service = fixture.CreateService();
			await service.StageDeploymentAsync(resident, "B", "2.0.0", "1.0.0", (_, _) =>
				throw new InvalidOperationException("An already promoted deployment must not be extracted."), CancellationToken.None);
			Assert.Equal("B", StagingFixture.ReadPayload(resident.LatestDir));
			Assert.False(Directory.Exists(resident.UpdateDir.FullName));
			Assert.Null(fixture.CreateState().UpdateVersion);
			int restartRequests = 0;
			Assert.True(await service.PrepareRestartAsync(resident.IsUpdatePending, () => restartRequests++, CancellationToken.None));
			Assert.Equal(1, restartRequests);
			Assert.True(Program.ShouldRestartForUpdate(resident.IsUpdatePending(), restartRequested: true));
			Assert.False(resident.TryLaunchLatest());
			Assert.False(resident.IsUpdatePending());
			Assert.Null(resident.UpdateVersion);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PublicationRechecksDeploymentPublishedByAnotherResident(bool promote)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			await using SelfUpdateService service = fixture.CreateService();
			DirectoryReference? privateDirectory = null;
			await service.StageDeploymentAsync(resident, "C", "3.0.0", "1.0.0", (directory, _) =>
			{
				privateDirectory = directory;
				StagingFixture.WritePayload(directory, "losing C");
				SelfUpdateState other = fixture.CreateState();
				DirectoryReference otherDirectory = DirectoryReference.Combine(new DirectoryReference(fixture.Root.FullName), "other-publisher");
				StagingFixture.WritePayload(otherDirectory, "winning C");
				Assert.True(other.TryPublishUpdate(otherDirectory, "C", "3.0.0", CancellationToken.None));
				if (promote)
				{
					Assert.False(other.TryLaunchLatest());
				}
				return Task.CompletedTask;
			}, CancellationToken.None);
			SelfUpdateState reloaded = fixture.CreateState();
			Assert.Equal("winning C", StagingFixture.ReadPayload(promote ? reloaded.LatestDir : reloaded.UpdateDir));
			Assert.Equal("C", promote ? reloaded.LatestVersion : reloaded.UpdateVersion);
			Assert.NotNull(privateDirectory);
			Assert.False(Directory.Exists(privateDirectory.FullName));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FailedOrCanceledExtractionPreservesPendingUpdateAndCleansPrivatePayload(bool cancel)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			string originalMetadata = File.ReadAllText(fixture.ConfigPath);
			await using SelfUpdateService service = fixture.CreateService();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			DirectoryReference? privateDirectory = null;
			Exception? failure = await Record.ExceptionAsync(() => service.StageDeploymentAsync(resident, "C", "3.0.0", "1.0.0", (directory, token) =>
			{
				privateDirectory = directory;
				StagingFixture.WritePayload(directory, "partial C");
				if (cancel)
				{
					cancellation.Cancel();
					return Task.CompletedTask;
				}
				throw new IOException("Extraction failed.");
			}, cancellation.Token));
			if (cancel)
			{
				Assert.IsAssignableFrom<OperationCanceledException>(failure);
			}
			else
			{
				Assert.IsType<IOException>(failure);
			}
			Assert.Equal(originalMetadata, File.ReadAllText(fixture.ConfigPath));
			Assert.Equal("B", fixture.CreateState().UpdateVersion);
			Assert.Equal("A", StagingFixture.ReadPayload(resident.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(resident.UpdateDir));
			Assert.NotNull(privateDirectory);
			Assert.False(Directory.Exists(privateDirectory.FullName));
			Assert.False(File.Exists(privateDirectory.FullName + ".lock"));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void StagingMutexTimeoutPreservesMetadataAndBothPayloads(bool useVersionSetter)
		{
			using StagingFixture fixture = new StagingFixture();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			SelfUpdateState resident = fixture.CreateState();
			string originalMetadata = File.ReadAllText(fixture.ConfigPath);
			DirectoryReference stagingDir = DirectoryReference.Combine(new DirectoryReference(fixture.Root.FullName), "private-C");
			StagingFixture.WritePayload(stagingDir, "C");
			using SingleInstanceMutex owner = new SingleInstanceMutex(fixture.MutexName);
			Assert.True(owner.Wait(TimeSpan.Zero));
			Task<Exception?> attempt = Task.Run(() => Record.Exception(() =>
			{
				if (useVersionSetter)
				{
					resident.UpdateVersion = "C";
				}
				else
				{
					resident.TryPublishUpdate(stagingDir, "C", "3.0.0", cancellation.Token);
				}
			}));
			Assert.True(attempt.Wait(TimeSpan.FromSeconds(5)));
			Assert.IsType<SelfUpdateMutexTimeoutException>(attempt.Result);
			Assert.Equal(originalMetadata, File.ReadAllText(fixture.ConfigPath));
			Assert.Equal("A", StagingFixture.ReadPayload(resident.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(resident.UpdateDir));
			Assert.Equal("C", StagingFixture.ReadPayload(stagingDir));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void FailedPublicationRestoresPreviousPendingPayload(bool failRetirement)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			DirectoryReference stagingDir = DirectoryReference.Combine(new DirectoryReference(fixture.Root.FullName), "private-C");
			DirectoryReference retiredDir = new DirectoryReference(stagingDir.FullName + ".old");
			if (failRetirement)
			{
				StagingFixture.WritePayload(stagingDir, "C");
				StagingFixture.WritePayload(retiredDir, "unrelated obstruction");
			}

			Assert.ThrowsAny<IOException>(() => resident.TryPublishUpdate(stagingDir, "C", "3.0.0", CancellationToken.None));

			SelfUpdateState reloaded = fixture.CreateState();
			Assert.Equal("A", reloaded.LatestVersion);
			Assert.Equal("B", reloaded.UpdateVersion);
			Assert.Equal("A", StagingFixture.ReadPayload(reloaded.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(reloaded.UpdateDir));
			using System.Text.Json.JsonDocument metadata = System.Text.Json.JsonDocument.Parse(File.ReadAllText(fixture.ConfigPath));
			Assert.Equal("old-launcher", metadata.RootElement.GetProperty("launchApp").GetString());
			if (failRetirement)
			{
				Assert.Equal("C", StagingFixture.ReadPayload(stagingDir));
				Assert.Equal("unrelated obstruction", StagingFixture.ReadPayload(retiredDir));
			}
			else
			{
				Assert.False(Directory.Exists(retiredDir.FullName));
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public void FinalPublicationWriteFailureRestoresPreviousUpdateOrPreservesOriginalFailure(bool failRollback, bool failLogging)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			using FileStream lease = resident.CreateStagingLease(out DirectoryReference stagingDir);
			DirectoryReference retiredDir = new DirectoryReference(stagingDir.FullName + ".old");
			StagingFixture.WritePayload(stagingDir, "C");
			string obstruction = fixture.ConfigPath + ".incoming";
			IOException rollbackFailure = new IOException("Rollback move failed.");
			using FailingLogListener? listener = failLogging ? new FailingLogListener() : null;
			bool rollbackAttempted = false;
			Exception? failure = Record.Exception(() => resident.TryPublishUpdate(stagingDir, "C", "3.0.0", (source, target) =>
			{
				if (source == resident.UpdateDir && target == stagingDir)
				{
					rollbackAttempted = true;
					Directory.Delete(obstruction);
					if (failRollback)
					{
						throw rollbackFailure;
					}
				}
				DirectoryReference.Move(source, target);
				if (source == stagingDir && target == resident.UpdateDir)
				{
					Directory.CreateDirectory(obstruction);
				}
			}, CancellationToken.None));

			Assert.NotNull(failure);
			Assert.True(failure is IOException or UnauthorizedAccessException);
			Assert.NotSame(rollbackFailure, failure);
			Assert.Contains(obstruction, failure.Message, StringComparison.Ordinal);
			// FileTransaction can be inlined, but the original I/O frames must survive rollback.
			Assert.Contains("System.IO.", failure.StackTrace, StringComparison.Ordinal);
			Assert.True(rollbackAttempted);
			Assert.Equal("A", StagingFixture.ReadPayload(resident.LatestDir));
			if (failRollback)
			{
				lease.Dispose();
				resident.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
				Assert.Equal("B", StagingFixture.ReadPayload(retiredDir));
				Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			}
			else
			{
				SelfUpdateState reloaded = fixture.CreateState();
				Assert.Equal("A", reloaded.LatestVersion);
				Assert.Equal("B", reloaded.UpdateVersion);
				Assert.Equal("B", StagingFixture.ReadPayload(reloaded.UpdateDir));
				Assert.Equal("C", StagingFixture.ReadPayload(stagingDir));
				Assert.False(Directory.Exists(retiredDir.FullName));
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void UpdateMutexContentionLaunchesFallbackWithoutRepeatingApplication(bool duringConstruction)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			int applicationRuns = 0;
			int fallbackLaunches = 0;
			int updaterAttempts = 0;
			using SingleInstanceMutex owner = new SingleInstanceMutex(fixture.MutexName);
			Assert.True(owner.Wait(TimeSpan.Zero));
			Task<int> attempt = Task.Run(() => Program.RunWithUpdateTimeoutFallback(() =>
			{
				if (duringConstruction)
				{
					fixture.CreateState();
					throw new InvalidOperationException("Construction should time out while the update mutex is held.");
				}
				return Program.RunWithSelfUpdate(
					() => ++updaterAttempts > 1 && resident.TryLaunchLatest(),
					() => { applicationRuns++; return 0; },
					() => true,
					() => throw new InvalidOperationException("Mutex contention should use the timeout fallback."));
			}, () => { fallbackLaunches++; return true; }));
			Assert.True(attempt.Wait(TimeSpan.FromSeconds(5)));
			Assert.Equal(0, attempt.Result);
			Assert.Equal(duringConstruction ? 0 : 1, applicationRuns);
			Assert.Equal(1, fallbackLaunches);
			Assert.Equal("A", StagingFixture.ReadPayload(resident.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(resident.UpdateDir));
		}

		[Fact]
		public void UpdateTimeoutFallbackOnlyHandlesMutexTimeoutAndPreservesFailedFallbackException()
		{
			TimeoutException unrelated = new TimeoutException("Unrelated timeout.");
			Assert.Same(unrelated, Record.Exception(() => Program.RunWithUpdateTimeoutFallback(() => throw unrelated,
				() => throw new InvalidOperationException("Unrelated timeouts must not launch a fallback."))));
			SelfUpdateMutexTimeoutException contention = new SelfUpdateMutexTimeoutException();
			int attempts = 0;
			Assert.Same(contention, Record.Exception(() => Program.RunWithUpdateTimeoutFallback(() => throw contention,
				() => { attempts++; return false; })));
			Assert.Equal(1, attempts);
		}

		[Fact]
		public void LoggingIoFailureDoesNotPreventUpdateRecoveryOrReplaceItsFailure()
		{
			using FailingLogListener listener = new FailingLogListener();
			SelfUpdateMutexTimeoutException timeout = new SelfUpdateMutexTimeoutException();
			int attempts = 0;
			Assert.Equal(0, Program.RunWithUpdateTimeoutFallback(() => throw timeout, () => { attempts++; return true; }));
			Assert.Equal(1, attempts);
			Assert.Same(timeout, Record.Exception(() => Program.RunWithUpdateTimeoutFallback(() => throw timeout, () => false)));

			using StagingFixture fixture = new StagingFixture();
			FileReference currentAssembly = new FileReference(typeof(Program).Assembly.Location);
			Assert.False(SelfUpdateState.TryLaunchWithoutUpdate(new DirectoryReference(fixture.Root.FullName), currentAssembly, Array.Empty<string>(),
				(_, _) => throw new IOException("Launch failed")));
		}

		sealed class FailingLogListener : TraceListener
		{
			public FailingLogListener() => Trace.Listeners.Add(this);
			public override void Write(string? message) => throw new IOException("Disk full", unchecked((int)0x80070070));
			public override void WriteLine(string? message) => Write(message);

			protected override void Dispose(bool disposing)
			{
				if (disposing)
				{
					Trace.Listeners.Remove(this);
				}
				base.Dispose(disposing);
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public void UpdateTimeoutFallbackSelectsExternalLauncherAndPreservesArguments(bool fromLatest, bool alreadyDisabled)
		{
			DirectoryInfo root = Directory.CreateTempSubdirectory("UnrealToolbox-Fallback-");
			try
			{
				DirectoryReference baseDir = new DirectoryReference(Path.Combine(root.FullName, "update-base"));
				Directory.CreateDirectory(baseDir.FullName);
				string installedPath = Path.Combine(root.FullName, "installed.dll");
				File.WriteAllText(installedPath, "fixture");
				FileReference currentAssembly = new FileReference(fromLatest ? Path.Combine(baseDir.FullName, "Latest", "app.dll") : installedPath);
				File.WriteAllText(Path.Combine(baseDir.FullName, "Update.json"), System.Text.Json.JsonSerializer.Serialize(new { launchApp = installedPath }));
				string[] args = alreadyDisabled ? new[] { "-Settings", "-nOuPdAtE" } : new[] { "-Settings" };
				int launches = 0;
				Assert.True(SelfUpdateState.TryLaunchWithoutUpdate(baseDir, currentAssembly, args, (path, forwardedArgs) =>
				{
					launches++;
					Assert.Equal(installedPath, path);
					Assert.Equal(alreadyDisabled ? args : new[] { "-Settings", "-NoUpdate" }, forwardedArgs);
					return true;
				}));
				Assert.Equal(1, launches);
			}
			finally
			{
				root.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData("missing")]
		[InlineData("relative")]
		[InlineData("inside")]
		[InlineData("malformed")]
		[InlineData("absent")]
		public void UpdateTimeoutFallbackRejectsInvalidSavedLaunchers(string invalidKind)
		{
			DirectoryInfo root = Directory.CreateTempSubdirectory("UnrealToolbox-Fallback-");
			try
			{
				DirectoryReference baseDir = new DirectoryReference(Path.Combine(root.FullName, "update-base"));
				Directory.CreateDirectory(baseDir.FullName);
				FileReference currentAssembly = FileReference.Combine(baseDir, "Latest", "app.dll");
				string launcher = invalidKind switch
				{
					"relative" => "app.dll",
					"inside" => Path.Combine(baseDir.FullName, "resident.dll"),
					_ => Path.Combine(root.FullName, "missing.dll")
				};
				if (invalidKind == "inside")
				{
					File.WriteAllText(launcher, "fixture");
				}
				if (invalidKind != "absent")
				{
					File.WriteAllText(Path.Combine(baseDir.FullName, "Update.json"), invalidKind == "malformed" ? "{" : System.Text.Json.JsonSerializer.Serialize(new { launchApp = launcher }));
				}
				bool launched = false;
				Assert.False(SelfUpdateState.TryLaunchWithoutUpdate(baseDir, currentAssembly, Array.Empty<string>(),
					(_, _) => { launched = true; return true; }));
				Assert.False(launched);
			}
			finally
			{
				root.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData("")]
		[InlineData(".dead")]
		[InlineData(".old.dead")]
		public async Task NextUpdateCheckReclaimsAbandonedLeaseBackedPayloads(string suffix)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + suffix), "abandoned payload");
			}
			await using SelfUpdateService service = fixture.CreateService();
			await service.StageDeploymentAsync(state, "B", "2.0.0", "1.0.0", (_, _) =>
				throw new InvalidOperationException("An unchanged pending deployment must not be extracted."), CancellationToken.None);
			Assert.False(Directory.Exists(stagingDir.FullName + suffix));
			Assert.False(File.Exists(stagingDir.FullName + ".lock"));
			Assert.Equal("A", StagingFixture.ReadPayload(state.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(state.UpdateDir));
		}

		[Fact]
		public void StagingSweepPreservesRecoveryPayloadsAndUnmarkedDirectories()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + ".old"), "recovery payload");
			}
			DirectoryReference unmarked = new DirectoryReference(state.UpdateDir.FullName + $"-{Guid.NewGuid():N}");
			DirectoryReference unrelated = new DirectoryReference(state.UpdateDir.FullName + "-not-a-guid");
			StagingFixture.WritePayload(unmarked, "legacy staging");
			StagingFixture.WritePayload(new DirectoryReference(unmarked.FullName + ".dead"), "unmarked tombstone");
			StagingFixture.WritePayload(unrelated, "unrelated payload");
			File.WriteAllText(unrelated.FullName + ".lock", "unrelated marker");

			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);

			Assert.Equal("recovery payload", StagingFixture.ReadPayload(new DirectoryReference(stagingDir.FullName + ".old")));
			Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			Assert.Equal("legacy staging", StagingFixture.ReadPayload(unmarked));
			Assert.Equal("unmarked tombstone", StagingFixture.ReadPayload(new DirectoryReference(unmarked.FullName + ".dead")));
			Assert.Equal("unrelated payload", StagingFixture.ReadPayload(unrelated));
			Assert.Equal("unrelated marker", File.ReadAllText(unrelated.FullName + ".lock"));
			Assert.Equal("A", StagingFixture.ReadPayload(state.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(state.UpdateDir));
		}

		[Fact]
		public async Task SuccessfulPublicationRetainsCleanupMarkerUntilOldPayloadCanBeRemoved()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			await using SelfUpdateService service = fixture.CreateService();
			DirectoryReference? stagingDir = null;
			await service.StageDeploymentAsync(state, "C", "3.0.0", "1.0.0", (directory, _) =>
			{
				stagingDir = directory;
				StagingFixture.WritePayload(directory, "C");
				File.WriteAllText(directory.FullName + ".old.dead", "cleanup obstruction");
				return Task.CompletedTask;
			}, CancellationToken.None);

			Assert.NotNull(stagingDir);
			DirectoryReference retiredDir = new DirectoryReference(stagingDir.FullName + ".old");
			Assert.Equal("C", fixture.CreateState().UpdateVersion);
			Assert.Equal("C", StagingFixture.ReadPayload(state.UpdateDir));
			Assert.Equal("B", StagingFixture.ReadPayload(retiredDir));
			Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
			Assert.Equal("B", StagingFixture.ReadPayload(retiredDir));
			Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			Assert.Equal("cleanup obstruction", File.ReadAllText(stagingDir.FullName + ".old.dead"));

			File.Delete(stagingDir.FullName + ".old.dead");
			await service.StageDeploymentAsync(state, "C", "3.0.0", "1.0.0", (_, _) =>
				throw new InvalidOperationException("The committed deployment must not be extracted again."), CancellationToken.None);
			Assert.False(Directory.Exists(retiredDir.FullName));
			Assert.False(File.Exists(stagingDir.FullName + ".lock"));
			Assert.Equal("A", StagingFixture.ReadPayload(state.LatestDir));
			Assert.Equal("C", StagingFixture.ReadPayload(state.UpdateDir));
			Assert.Equal("C", fixture.CreateState().UpdateVersion);
		}

		[Theory]
		[InlineData("")]
		[InlineData("00")]
		[InlineData("02")]
		[InlineData("0100")]
		[InlineData("0101")]
		public void UnknownStagingMarkerPreservesRecoveryPayloadAndLease(string markerHex)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				lease.Write(Convert.FromHexString(markerHex));
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + ".old"), "recovery payload");
			}
			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
			Assert.Equal("recovery payload", StagingFixture.ReadPayload(new DirectoryReference(stagingDir.FullName + ".old")));
			Assert.Equal(Convert.FromHexString(markerHex), File.ReadAllBytes(stagingDir.FullName + ".lock"));
		}

		[Fact]
		public void InaccessibleStagingLeaseDoesNotPreventLaterPublishedCleanup()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Requires Windows read-only file access behavior.");
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			for (int index = 0; index < 2; index++)
			{
				using FileStream lease = state.CreateStagingLease(out DirectoryReference stagingDir);
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + ".old"), "retired payload");
				SelfUpdateState.MarkStagingPublished(lease, NullLogger<SelfUpdateService>.Instance);
			}
			List<FileReference> leaseFiles = new List<FileReference>(DirectoryReference.EnumerateFiles(new DirectoryReference(fixture.Root.FullName), "Update-*.lock"));
			Assert.Equal(2, leaseFiles.Count);
			string inaccessibleLease = leaseFiles[0].FullName;
			string laterLease = leaseFiles[1].FullName;
			string inaccessibleStaging = inaccessibleLease.Substring(0, inaccessibleLease.Length - ".lock".Length);
			string laterStaging = laterLease.Substring(0, laterLease.Length - ".lock".Length);
			File.SetAttributes(inaccessibleLease, FileAttributes.ReadOnly);
			try
			{
				Assert.Throws<UnauthorizedAccessException>(() =>
				{
					using FileStream blocked = File.Open(inaccessibleLease, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
				});
				List<FileReference> enumeration = new List<FileReference>(DirectoryReference.EnumerateFiles(new DirectoryReference(fixture.Root.FullName), "Update-*.lock"));
				Assert.Equal(inaccessibleLease, enumeration[0].FullName);
				state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
				Assert.Equal("retired payload", StagingFixture.ReadPayload(new DirectoryReference(inaccessibleStaging + ".old")));
				Assert.True(File.Exists(inaccessibleLease));
				Assert.False(Directory.Exists(laterStaging + ".old"));
				Assert.False(File.Exists(laterLease));
			}
			finally
			{
				File.SetAttributes(inaccessibleLease, FileAttributes.Normal);
			}
		}

		[Fact]
		public void StagingLeaseProtectsAttemptBeforeItsDirectoryExists()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				Assert.False(Directory.Exists(stagingDir.FullName));
				state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
				Assert.True(File.Exists(stagingDir.FullName + ".lock"));
				StagingFixture.WritePayload(stagingDir, "live extraction");
				state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
				Assert.Equal("live extraction", StagingFixture.ReadPayload(stagingDir));
			}
			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
			Assert.False(Directory.Exists(stagingDir.FullName));
			Assert.False(File.Exists(stagingDir.FullName + ".lock"));
		}

		[Theory]
		[InlineData("")]
		[InlineData(".dead")]
		[InlineData(".old.dead")]
		public void UnfinishedStagingCleanupRetainsLeaseForNextSweep(string suffix)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + suffix), "cleanup pending");
			}
			SelfUpdateState.DeleteStagingLeaseIfClean(stagingDir, NullLogger<SelfUpdateService>.Instance);
			Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
			Assert.False(File.Exists(stagingDir.FullName + ".lock"));
			Assert.False(Directory.Exists(stagingDir.FullName + suffix));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void CancellationInterruptsUpdateMutexWaitWithoutMutatingPendingDeployment(bool publish)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = new SelfUpdateState(new DirectoryReference(fixture.Root.FullName), Array.Empty<string>(),
				fixture.MutexName, TimeSpan.FromSeconds(30), currentVersion: "1.0.0");
			DirectoryReference stagingDir = DirectoryReference.Combine(new DirectoryReference(fixture.Root.FullName), "private-C");
			StagingFixture.WritePayload(stagingDir, "C");
			string originalMetadata = File.ReadAllText(fixture.ConfigPath);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			using ManualResetEventSlim attempting = new ManualResetEventSlim();
			using SingleInstanceMutex owner = new SingleInstanceMutex(fixture.MutexName);
			Assert.True(owner.Wait(TimeSpan.Zero));
			Task<Exception?> attempt = Task.Run(() => Record.Exception(() =>
			{
				attempting.Set();
				if (publish)
				{
					state.TryPublishUpdate(stagingDir, "C", "3.0.0", cancellation.Token);
				}
				else
				{
					state.ShouldStageUpdate("C", "3.0.0", cancellation.Token);
				}
			}));
			try
			{
				Assert.True(attempting.Wait(TimeSpan.FromSeconds(5)));
				Assert.False(attempt.Wait(TimeSpan.FromMilliseconds(100)));
				cancellation.Cancel();
				Assert.True(attempt.Wait(TimeSpan.FromSeconds(3)), "Cancellation must finish while the update mutex is still held.");
				Assert.IsAssignableFrom<OperationCanceledException>(attempt.Result);
				Assert.Equal(originalMetadata, File.ReadAllText(fixture.ConfigPath));
				Assert.Equal("A", StagingFixture.ReadPayload(state.LatestDir));
				Assert.Equal("B", StagingFixture.ReadPayload(state.UpdateDir));
				Assert.Equal("C", StagingFixture.ReadPayload(stagingDir));
			}
			finally
			{
				cancellation.Cancel();
				owner.Release();
				attempt.GetAwaiter().GetResult();
			}
		}

		static SelfUpdateState CreateIsolatedUpdateState(DirectoryInfo updateRoot)
			=> new SelfUpdateState(new DirectoryReference(updateRoot.FullName), Array.Empty<string>(),
				$"UnrealToolbox-Test-{updateRoot.Name}", TimeSpan.FromSeconds(5));

		sealed class StagingFixture : IDisposable
		{
			public DirectoryInfo Root { get; } = Directory.CreateTempSubdirectory("UnrealToolbox-Staging-");
			public string MutexName { get; } = $"UnrealToolbox-Test-{Guid.NewGuid()}";
			public string ConfigPath => Path.Combine(Root.FullName, "Update.json");

			public StagingFixture()
			{
				File.WriteAllText(ConfigPath, """{"latestVersion":"A","updateVersion":"B","launchApp":"old-launcher"}""");
				SelfUpdateState state = CreateState();
				WritePayload(state.LatestDir, "A");
				WritePayload(state.UpdateDir, "B");
			}

			public SelfUpdateState CreateState()
				=> new SelfUpdateState(new DirectoryReference(Root.FullName), Array.Empty<string>(), MutexName, TimeSpan.FromMilliseconds(100), currentVersion: "1.0.0");

			public SelfUpdateService CreateService()
			{
				NullToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
				return new SelfUpdateService(new NullHordeClientProvider(), new SelfUpdateDeploySettings(), NullLogger<SelfUpdateService>.Instance,
					telemetry, new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.0.0", "internal"));
			}

			public static void WritePayload(DirectoryReference directory, string contents)
			{
				Directory.CreateDirectory(directory.FullName);
				File.WriteAllText(Path.Combine(directory.FullName, "payload.txt"), contents);
			}

			public static string ReadPayload(DirectoryReference directory) => File.ReadAllText(Path.Combine(directory.FullName, "payload.txt"));

			public void Dispose() => Root.Delete(recursive: true);
		}

		[Fact]
		public void CloseCommandDoesNotInitializeOrLaunchTheUpdater()
		{
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-Close" }, isSupported: true));
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-cLoSe" }, isSupported: true));
			Assert.True(Program.ShouldCreateSelfUpdateState(Array.Empty<string>(), isSupported: true));
		}

		// Automatic tool updates wait while this reports a staged update. A gap during the replacement would let a tool update start.
		[Fact]
		public void StagedUpdateStaysPendingWhileANewerUpdateReplacesIt()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			using FileStream lease = resident.CreateStagingLease(out DirectoryReference stagingDir);
			StagingFixture.WritePayload(stagingDir, "C");
			int moves = 0;
			Assert.True(resident.TryPublishUpdate(stagingDir, "C", "3.0.0", (source, target) =>
			{
				moves++;
				Assert.True(resident.IsUpdatePending());
				DirectoryReference.Move(source, target);
			}, CancellationToken.None));
			Assert.Equal(2, moves);
			Assert.True(resident.IsUpdatePending());
			Assert.Equal("C", resident.UpdateVersion);
		}

		// A copy with no self-update state, such as one started with -NoUpdate, must still see the user's staged Toolbox update.
		[Fact]
		public void NoUpdateStartStillSeesAStagedUpdate()
		{
			Assert.True(Program.ShouldReadStagedUpdate(new[] { "-NoUpdate" }, isSupported: true));
			Assert.True(Program.ShouldReadStagedUpdate(Array.Empty<string>(), isSupported: true));
			Assert.False(Program.ShouldReadStagedUpdate(new[] { "-Close" }, isSupported: true));
			Assert.False(Program.ShouldReadStagedUpdate(new[] { "-NoUpdate", "-DataDir=fixture" }, isSupported: true));
			Assert.False(Program.ShouldReadStagedUpdate(new[] { "-NoUpdate" }, isSupported: false));

			using StagingFixture fixture = new StagingFixture();
			DirectoryReference baseDir = new DirectoryReference(fixture.Root.FullName);
			Assert.True(SelfUpdateState.IsUpdateStaged(baseDir));
			File.WriteAllText(fixture.ConfigPath, """{"latestVersion":"B","launchApp":"old-launcher"}""");
			Assert.False(SelfUpdateState.IsUpdateStaged(baseDir));
			File.Delete(fixture.ConfigPath);
			Assert.False(SelfUpdateState.IsUpdateStaged(baseDir));
		}

		// A browser link must not be able to act as a command line option, even when it escapes its quotes.
		[Theory]
		[InlineData(new[] { "-quiet", "--", "unreal-toolbox://tools/example-tool?source=Horde" }, "unreal-toolbox://tools/example-tool?source=Horde")]
		[InlineData(new[] { "-quiet", "--", "unreal-toolbox://tools/example-tool", "-Close", "" }, null)]
		[InlineData(new[] { "-quiet", "--", "-Close" }, "-Close")]
		[InlineData(new[] { "-quiet", "--" }, null)]
		public void UrlHandlerArgumentsNeverBecomeOptions(string[] args, string? expectedUrl)
		{
			(string[] options, string? launchUrl) = Program.SplitLaunchArguments(args);

			Assert.Equal(new[] { "-quiet" }, options);
			Assert.Equal(expectedUrl, launchUrl);
			Assert.True(Program.ShouldCreateSelfUpdateState(options, isSupported: true));
		}

		[Fact]
		public void CommandLinesWithoutTheMarkerAreUnchanged()
		{
			string[] args = { "-Settings", "-Url=horde-artifact://example" };

			Assert.Equal((args, (string?)null), Program.SplitLaunchArguments(args));
		}

		[Fact]
		public void ProtocolCommandPutsTheUrlAloneAfterTheEndOfOptionsMarker()
		{
			string exe = @"C:\Program Files\Unreal Toolbox\UnrealToolbox.exe";
			string[] command = CommandLineArguments.Split(App.GetProtocolCommand(exe));

			Assert.Equal(exe, command[0]);
			(string[] options, string? launchUrl) = Program.SplitLaunchArguments(command[1..]);
			Assert.Equal("%1", launchUrl);
			Assert.Contains("-quiet", options);
		}

		[Fact]
		public void UpdateTimeoutFallbackKeepsNoUpdateAheadOfTheLaunchUrl()
		{
			DirectoryInfo root = Directory.CreateTempSubdirectory("UnrealToolbox-Fallback-");
			try
			{
				DirectoryReference baseDir = new DirectoryReference(Path.Combine(root.FullName, "update-base"));
				Directory.CreateDirectory(baseDir.FullName);
				string installedPath = Path.Combine(root.FullName, "installed.dll");
				File.WriteAllText(installedPath, "fixture");
				string url = "unreal-toolbox://tools/example-tool?source=Horde";
				string[]? forwarded = null;

				Assert.True(SelfUpdateState.TryLaunchWithoutUpdate(baseDir, new FileReference(installedPath), new[] { "-quiet", "--", url }, (_, args) =>
				{
					forwarded = args;
					return true;
				}));

				(string[] options, string? launchUrl) = Program.SplitLaunchArguments(forwarded!);
				Assert.Equal(url, launchUrl);
				Assert.Equal(new[] { "-quiet", "-NoUpdate" }, options);
			}
			finally
			{
				root.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void MissingStagedUpdatePreservesTheCurrentDeployment(bool failLogging)
		{
			using FailingLogListener? listener = failLogging ? new FailingLogListener() : null;
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				File.WriteAllText(Path.Combine(updateRoot.FullName, "Update.json"), """{"latestVersion":"current","updateVersion":"missing"}""");
				SelfUpdateState state = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(state.LatestDir.FullName);
				string payload = Path.Combine(state.LatestDir.FullName, "payload.txt");
				File.WriteAllText(payload, "current deployment");

				Assert.False(state.TryLaunchLatest());

				Assert.Equal("current deployment", File.ReadAllText(payload));
				Assert.Equal("current", state.LatestVersion);
				Assert.False(state.IsUpdatePending());
				SelfUpdateState reloaded = CreateIsolatedUpdateState(updateRoot);
				Assert.Equal("current", reloaded.LatestVersion);
				Assert.False(reloaded.IsUpdatePending());
			}
			finally
			{
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task LaunchersRefreshStateBeforePromotingTheSameUpdate(bool concurrently)
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				SelfUpdateState first = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(first.UpdateDir.FullName);
				File.WriteAllText(Path.Combine(first.UpdateDir.FullName, "payload.txt"), "new deployment");
				first.UpdateVersion = "new";
				SelfUpdateState second = CreateIsolatedUpdateState(updateRoot);

				if (concurrently)
				{
					bool[] launched = await Task.WhenAll(Task.Run(first.TryLaunchLatest), Task.Run(second.TryLaunchLatest));
					Assert.All(launched, result => Assert.False(result));
				}
				else
				{
					Assert.False(first.TryLaunchLatest());
					Assert.False(second.TryLaunchLatest());
				}

				Assert.Equal("new deployment", File.ReadAllText(Path.Combine(first.LatestDir.FullName, "payload.txt")));
				Assert.False(Directory.Exists(first.UpdateDir.FullName));
				Assert.Equal("new", first.LatestVersion);
				Assert.Equal("new", second.LatestVersion);
				Assert.False(first.IsUpdatePending());
				Assert.False(second.IsUpdatePending());
				SelfUpdateState reloaded = CreateIsolatedUpdateState(updateRoot);
				Assert.Equal("new", reloaded.LatestVersion);
				Assert.False(reloaded.IsUpdatePending());
			}
			finally
			{
				updateRoot.Delete(recursive: true);
			}
		}

		[Fact]
		public void DeletedUpdateMetadataDoesNotPromoteCachedState()
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				SelfUpdateState state = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(state.UpdateDir.FullName);
				string payload = Path.Combine(state.UpdateDir.FullName, "payload.txt");
				File.WriteAllText(payload, "uncommitted deployment");
				state.UpdateVersion = "stale";
				File.Delete(Path.Combine(updateRoot.FullName, "Update.json"));

				Assert.False(state.TryLaunchLatest());

				Assert.Equal("uncommitted deployment", File.ReadAllText(payload));
				Assert.False(Directory.Exists(state.LatestDir.FullName));
				Assert.False(state.IsUpdatePending());
				Assert.Null(state.LatestVersion);
			}
			finally
			{
				updateRoot.Delete(recursive: true);
			}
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
				SelfUpdateState updateState = CreateIsolatedUpdateState(updateRoot);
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
				SelfUpdateState updateState = CreateIsolatedUpdateState(updateRoot);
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
				SelfUpdateState nextLaunchState = CreateIsolatedUpdateState(updateRoot);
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
		public void CloseResendsItsSignalUntilTheRunningInstanceExits()
		{
			string mutexName = $"UnrealToolbox-Test-{Guid.NewGuid()}";
			using SingleInstanceMutex runningInstance = new SingleInstanceMutex(mutexName);
			Assert.True(runningInstance.Wait(TimeSpan.Zero));
			using SemaphoreSlim resent = new SemaphoreSlim(0);

			Task<bool> closeTask = Task.Run(() => Program.WaitForCurrentInstanceToExit(mutexName, TimeSpan.FromSeconds(30), resendClose: () => resent.Release()));
			try
			{
				Assert.True(resent.Wait(TimeSpan.FromSeconds(10)));

				runningInstance.Release();
				Assert.True(closeTask.Result);
			}
			finally
			{
				runningInstance.Release();
			}
		}

		[Theory]
		[InlineData("dotnet", true)]
		[InlineData("DOTNET", true)]
		[InlineData("UnrealToolbox", false)]
		public void CloseOnlyMatchesRunningInstancesByNameOutsideTheSharedDotNetHost(string processName, bool shared)
		{
			Assert.Equal(shared, Program.IsSharedDotNetHost(processName));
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

		[Theory]
		[InlineData(false, true)]
		[InlineData(true, false)]
		public void CloseResendsOnEveryPlatformWithoutNamedEvents(bool isWindows, bool expected)
		{
			Assert.Equal(expected, Program.ShouldResendClose(isWindows));
		}

		[Fact]
		public void SignalRuntimeDirectoryIsXdgOnLinuxAndTheUserCacheOnMac()
		{
			Assert.Equal("/run/user/1000", Program.GetSignalRuntimeDirectory(isMacOS: false, "/run/user/1000", "/var/folders/xx/yy/C/"));
			Assert.Equal("/var/folders/xx/yy/C/", Program.GetSignalRuntimeDirectory(isMacOS: true, "/run/user/1000", "/var/folders/xx/yy/C/"));
			Assert.Null(Program.GetSignalRuntimeDirectory(isMacOS: true, "/run/user/1000", null));
		}

		[Fact]
		public void DeepMacDataDirectoryUsesTheUserCacheDirectoryForItsSocket()
		{
			Assert.SkipWhen(OperatingSystem.IsWindows(), "Unix socket paths.");
			DirectoryReference deep = new DirectoryReference("/Users/user/" + new string('d', 100));

			FileReference socketFile = Program.GetSignalSocketFile(deep, Program.GetSignalRuntimeDirectory(isMacOS: true, null, "/var/folders/xx/yy/C/"));

			Assert.Equal(new DirectoryReference("/var/folders/xx/yy/C/"), socketFile.Directory);
			Assert.Equal(FileReference.Combine(deep, "Signals.sock"), Program.GetSignalSocketFile(deep, Program.GetSignalRuntimeDirectory(isMacOS: true, null, "")));
			Assert.Equal(FileReference.Combine(deep, "Signals.sock"), Program.GetSignalSocketFile(deep, Program.GetSignalRuntimeDirectory(isMacOS: true, null, "relative/C")));
		}

		[Fact]
		public void DarwinUserCacheDirectoryIsAPrivateAbsoluteDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS(), "confstr(_CS_DARWIN_USER_CACHE_DIR) is macOS only.");

			string? directory = Program.GetDarwinUserCacheDirectory();

			Assert.NotNull(directory);
			Assert.True(Path.IsPathFullyQualified(directory));
			Assert.True(Directory.Exists(directory));
			Assert.Equal(UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute, File.GetUnixFileMode(directory));
		}
	}
}
