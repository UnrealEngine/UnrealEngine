// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Theory]
		[InlineData(false, 0)]
		[InlineData(false, 7)]
		[InlineData(true, 0)]
		[InlineData(true, 7)]
		public async Task CancellingStartedActionPreservesOwnershipUntilTerminalResult(bool uninstall, int exitCode)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses inert PowerShell actions with a child process.");

			ToolId toolId = new ToolId("cancelled-native-action");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			string markers = CreateNativeActionMarkers(exitCode);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory => WriteNativeAction(directory, markers, uninstall));
			await using ToolCatalog catalog = CreateCatalog(() => { });
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelled native action", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			if (uninstall)
			{
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				item.Uninstall();
			}
			ToolCatalog.DeploymentTask action = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			string deploymentDirectory = Path.Combine(_toolsDir.FullName, toolId.ToString(), deployment.Id.ToString());
			try
			{
				await WaitForNativeActionMarkerAsync(markers, "started.txt");
				catalog.UpdateMainThread();
				if (uninstall)
				{
					action.Cancel();
				}
				else
				{
					item.Cancel();
				}
				await Task.Delay(200);

				Assert.False(action.IsCompleted, "Cancellation must retain ownership of the running action and its child.");
				catalog.UpdateMainThread();
				Assert.False(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				Assert.False(catalog.CleanupOnce(), "Cleanup must retry after the active deployment finishes.");
				Assert.True(File.Exists(Path.Combine(deploymentDirectory, "resource.txt")));
				item.Install();
				Assert.Same(action, GetDeploymentTask(catalog, toolId));

				ReleaseNativeAction(markers);
				await WaitForDeploymentTaskAsync(action);
				await WaitForNativeActionExitAsync(markers);
				catalog.UpdateMainThread();
				Assert.True(File.Exists(Path.Combine(markers, "completed.txt")), "The child must finish using its deployment resources.");
				if (exitCode == 0)
				{
					Assert.Equal(uninstall, item.Current == null);
					Assert.Null(item.Pending);
				}
				else
				{
					Assert.Equal(!uninstall, item.Current == null);
					PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
					Assert.True(pending.Failed);
					Assert.Contains("7", pending.Message, StringComparison.Ordinal);
					Assert.True(catalog.CleanupOnce());
					Assert.Equal(uninstall, Directory.Exists(deploymentDirectory));

					File.WriteAllText(Path.Combine(markers, "result.txt"), "0");
					if (uninstall)
					{
						item.Uninstall();
					}
					else
					{
						item.Install();
					}
					await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
					catalog.UpdateMainThread();
					Assert.Equal(uninstall, item.Current == null);
					Assert.Null(item.Pending);
				}
				Assert.True(catalog.CleanupOnce());
				Assert.Equal(!uninstall, Directory.Exists(deploymentDirectory));
			}
			finally
			{
				ReleaseNativeAction(markers);
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				await WaitForNativeActionExitAsync(markers);
			}
		}

		[Theory]
		[InlineData(0)]
		[InlineData(7)]
		public async Task QueuedSuccessorProtectsStartedActionUntilItsTerminalResult(int exitCode)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses inert PowerShell actions with a child process.");

			ToolId toolId = new ToolId("queued-native-action");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			string markers = CreateNativeActionMarkers(exitCode);
			MarketplaceToolDeployment initial = MakeMarketplaceDeployment("0000000000000000000000a1", "1.0");
			MarketplaceToolDeployment running = MakeMarketplaceDeployment("0000000000000000000000a2", "2.0", directory => WriteNativeAction(directory, markers, uninstall: false));
			TaskCompletionSource successorExtracted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment successor = MakeMarketplaceDeployment("0000000000000000000000a3", "3.0", _ => successorExtracted.TrySetResult());
			await using ToolCatalog catalog = CreateCatalog(() => { });
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Queued native action", latest: initial, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.AutoUpdate = true;
			ApplyAndFlush(catalog, MakeTool(toolId, "Queued native action", latest: running, source: source));
			ToolCatalog.DeploymentTask predecessorTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			try
			{
				await WaitForNativeActionMarkerAsync(markers, "started.txt");
				ApplyAndFlush(catalog, MakeTool(toolId, "Queued native action", latest: successor, source: source));
				ToolCatalog.DeploymentTask successorTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
				Assert.NotSame(predecessorTask, successorTask);
				Assert.Equal(successor.Id, item.Pending?.Deployment?.Id);
				await Task.Delay(200);

				Assert.False(successorExtracted.Task.IsCompleted, "A queued successor must await the started predecessor's terminal result.");
				Assert.False(predecessorTask.IsCompleted);
				Assert.False(catalog.CleanupOnce());
				string runningDirectory = Path.Combine(_toolsDir.FullName, toolId.ToString(), running.Id.ToString());
				Assert.True(File.Exists(Path.Combine(runningDirectory, "resource.txt")), "Replacing Pending must not expose the predecessor's resources to cleanup.");
				ReleaseNativeAction(markers);
				await WaitForDeploymentTaskAsync(successorTask);
				catalog.UpdateMainThread();
				Assert.True(File.Exists(Path.Combine(markers, "completed.txt")));
				Assert.True(successorExtracted.Task.IsCompleted);
				Assert.Equal(successor.Id, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
				Assert.Null(item.Pending);
				Assert.True(catalog.CleanupOnce());
				Assert.False(Directory.Exists(runningDirectory));
			}
			finally
			{
				ReleaseNativeAction(markers);
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				await WaitForNativeActionExitAsync(markers);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task CancelledActionBeforeLaunchStartsNoProcess(bool elevated)
		{
			RecordingProcessRunner runner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(runner);
			ApplyAndFlush(catalog, MakeTool(new ToolId("prestart-cancelled-action"), "Prestart cancelled action"));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			ToolCommand command = new ToolCommand { FileName = "action.exe" };
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			MethodInfo runCommand = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task<int> result = Assert.IsAssignableFrom<Task<int>>(runCommand.Invoke(catalog, new object[] { item, command, _tempRoot.FullName, elevated, true, null!, cancellation.Token }));

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => result);
			Assert.Null(runner.AwaitableLaunch);
		}

		[Fact]
		public async Task ManagedCommandUpdateRetainsWorkingActivationAfterFailureAndCleanup()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses inert PowerShell activation actions.");

			ToolId toolId = new ToolId("recoverable-managed-activation");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			string activationRoot = Path.Combine(_tempRoot.FullName, "Activation");
			Directory.CreateDirectory(activationRoot);
			MarketplaceToolDeployment initial = MakeMarketplaceDeployment("0000000000000000000000b1", "1.0", directory => WriteManagedActivationActions(directory, activationRoot));
			MarketplaceToolDeployment replacement = MakeMarketplaceDeployment("0000000000000000000000b2", "2.0", directory => WriteManagedActivationActions(directory, activationRoot));
			await using ToolCatalog catalog = CreateCatalog(() => { });
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Recoverable managed activation", latest: initial, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			string initialDirectory = Assert.IsType<DirectoryReference>(Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Dir).FullName;
			string pointer = Path.Combine(activationRoot, "current.txt");
			Assert.Equal(initialDirectory, File.ReadAllText(pointer));

			File.WriteAllText(Path.Combine(activationRoot, "fail.txt"), "fail after changing the current pointer");
			ApplyAndFlush(catalog, MakeTool(toolId, "Recoverable managed activation", latest: replacement, source: source));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.Equal(initial.Id, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
			Assert.False(File.Exists(Path.Combine(activationRoot, "uninstalled.txt")), "The host must select updateCommand without removing the working version.");
			Assert.Equal(initialDirectory, File.ReadAllText(pointer));
			Assert.True(catalog.CleanupOnce());
			Assert.True(Directory.Exists(initialDirectory));
			Assert.False(Directory.Exists(Path.Combine(_toolsDir.FullName, toolId.ToString(), replacement.Id.ToString())));
			item.Run();
			await WaitForNativeActionMarkerAsync(activationRoot, "launched.txt");
			Assert.Equal(initialDirectory, File.ReadAllText(Path.Combine(activationRoot, "launched.txt")));
			await WaitForNativeActionExitAsync(activationRoot);
			// The child can exit before the launcher helper and host release their leases.
			Stopwatch launchExitTimeout = Stopwatch.StartNew();
			while (true)
			{
				using IDisposable? mutation = ToolLaunchLease.TryAcquireMutation(_configFile.Directory.FullName, toolId.ToString());
				if (mutation != null)
				{
					break;
				}
				Assert.True(launchExitTimeout.Elapsed < TimeSpan.FromSeconds(30), "The managed launch did not release its lease after exit.");
				await Task.Delay(25);
			}

			File.Delete(Path.Combine(activationRoot, "fail.txt"));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			CurrentToolDeploymentInfo replacementCurrent = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			string replacementDirectory = Assert.IsType<DirectoryReference>(replacementCurrent.Dir).FullName;
			Assert.False(item.Pending?.Failed == true, item.Pending?.Message);
			Assert.Equal(replacement.Id, replacementCurrent.Id);
			Assert.Null(item.Pending);
			Assert.Equal(replacementDirectory, File.ReadAllText(pointer));
			Assert.False(File.Exists(Path.Combine(activationRoot, "uninstalled.txt")));
			Assert.True(catalog.CleanupOnce());
			Assert.False(Directory.Exists(initialDirectory));
			Assert.True(File.Exists(Path.Combine(replacementDirectory, "run-target.txt")));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task OrderlyRestartWaitsForStartedActionAndPersistsTerminalState(bool uninstall)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses inert PowerShell actions with a child process.");

			ToolId toolId = new ToolId("shutdown-native-action");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			string markers = CreateNativeActionMarkers(0);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory => WriteNativeAction(directory, markers, uninstall));
			await using (ToolCatalog catalog = CreateCatalog(() => { }))
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, MakeTool(toolId, "Shutdown native action", latest: deployment, source: source));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
				if (uninstall)
				{
					await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
					catalog.UpdateMainThread();
					item.Uninstall();
				}
				try
				{
					await WaitForNativeActionMarkerAsync(markers, "started.txt");
					Task stopping = catalog.StopAsync(CancellationToken.None);
					await Task.Delay(200);
					Assert.False(stopping.IsCompleted, "Orderly shutdown must await the started mutating action.");
					Assert.False(catalog.CleanupOnce());
					ReleaseNativeAction(markers);
					await stopping.WaitAsync(TimeSpan.FromSeconds(30));
					Assert.True(File.Exists(Path.Combine(markers, "completed.txt")));
				}
				finally
				{
					ReleaseNativeAction(markers);
					await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
					await WaitForNativeActionExitAsync(markers);
				}
			}

			await using ToolCatalog restarted = CreateCatalog();
			restarted.UpdateMainThread();
			IToolCatalogItem restoredItem = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Equal(uninstall, restoredItem.Current == null);
			Assert.Null(restoredItem.Pending);
			if (!uninstall)
			{
				Assert.Equal(deployment.Id, Assert.IsType<CurrentToolDeploymentInfo>(restoredItem.Current).Id);
			}
		}

		[Theory]
		[InlineData("json")]
		[InlineData("invalid-data")]
		[InlineData("timeout")]
		[InlineData("io")]
		[InlineData("access")]
		public async Task CleanupContinuesAfterLaunchRegistrationFailure(string failure)
		{
			ToolId firstId = new ToolId("cleanup-invalid-registration");
			ToolId secondId = new ToolId("cleanup-later-tool");
			bool failRegistration = true;
			bool removedLaterRegistration = false;
			await using ToolCatalog catalog = CreateCleanupCatalog(remove: id =>
			{
				if (id == firstId.ToString() && failRegistration)
				{
					Exception exception = failure switch
					{
						"json" => new JsonException("Invalid registration JSON."),
						"invalid-data" => new InvalidDataException("Unsupported registration state."),
						"timeout" => new TimeoutException("Registration state mutex is busy."),
						"io" => new IOException("Registration state is unavailable."),
						_ => new UnauthorizedAccessException("Registration state is inaccessible."),
					};
					throw exception;
				}
				removedLaterRegistration |= id == secondId.ToString();
			});
			ApplyAndFlush(catalog, MakeTool(firstId, "Invalid registration"), MakeTool(secondId, "Later tool"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000000c1"));
			DirectoryReference firstDirectory = CreateManagedStagingDirectory(firstId, deploymentId);
			DirectoryReference secondDirectory = CreateManagedStagingDirectory(secondId, deploymentId);

			Assert.False(catalog.CleanupOnce());
			Assert.True(removedLaterRegistration);
			Assert.False(DirectoryReference.Exists(firstDirectory));
			Assert.False(DirectoryReference.Exists(secondDirectory));

			failRegistration = false;
			Assert.True(catalog.CleanupOnce(), "A failed registration cleanup must release its per-tool ownership.");
		}

		[Fact]
		public async Task CleanupContinuesAfterToolMutationLeaseIoFailure()
		{
			ToolId blockedId = new ToolId("cleanup-blocked-lease");
			ToolId laterId = new ToolId("cleanup-available-lease");
			await using ToolCatalog catalog = CreateCleanupCatalog();
			ApplyAndFlush(catalog, MakeTool(blockedId, "Blocked lease"), MakeTool(laterId, "Available lease"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000000c2"));
			DirectoryReference blockedDirectory = CreateManagedStagingDirectory(blockedId, deploymentId);
			DirectoryReference laterDirectory = CreateManagedStagingDirectory(laterId, deploymentId);
			string blockedLeaseDirectory = Path.GetDirectoryName(ManagedToolLaunchRegistration.GetLauncherPath(_tempRoot.FullName, blockedId.ToString(), "app"))!;
			Directory.CreateDirectory(Path.GetDirectoryName(blockedLeaseDirectory)!);
			File.WriteAllText(blockedLeaseDirectory, "A file blocks creation of this tool's lease directory.");

			Assert.False(catalog.CleanupOnce());
			Assert.True(DirectoryReference.Exists(blockedDirectory));
			Assert.False(DirectoryReference.Exists(laterDirectory));

			File.Delete(blockedLeaseDirectory);
			Assert.True(catalog.CleanupOnce(), "Lease IO failure must release cleanup ownership for the next pass.");
			Assert.False(DirectoryReference.Exists(blockedDirectory));
		}

		[Fact]
		public async Task RegistrationCleanupAllowsCatalogRefreshAndOtherToolsWhileRecreatedItemWaits()
		{
			ToolId cleaningId = new ToolId("cleanup-recreated-item");
			ToolId otherId = new ToolId("cleanup-independent-item");
			TaskCompletionSource cleanupStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim releaseCleanup = new ManualResetEventSlim();
			await using ToolCatalog catalog = CreateCleanupCatalog(remove: id =>
			{
				if (id == cleaningId.ToString())
				{
					cleanupStarted.TrySetResult();
					if (!releaseCleanup.Wait(TimeSpan.FromSeconds(30)))
					{
						throw new TimeoutException("The test did not release registration cleanup.");
					}
				}
			});
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment();
			MarketplaceTool cleaningTool = MakeTool(cleaningId, "Cleaning tool", latest: deployment, source: source);
			MarketplaceTool otherTool = MakeTool(otherId, "Independent tool", latest: deployment, source: source);
			ApplyAndFlush(catalog, cleaningTool, otherTool);
			IToolCatalogItem originalItem = ((IToolCatalog)catalog).Items.Single(item => item.Id == cleaningId);
			Task<bool> cleanup = Task.Run(catalog.CleanupOnce);
			Task? refresh = null;
			try
			{
				await cleanupStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				refresh = Task.Run(() =>
				{
					catalog.SetMarketplaceTools(new[] { otherTool }, new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
					catalog.UpdateMainThread();
				});
				await refresh.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.DoesNotContain(((IToolCatalog)catalog).Items, item => item.Id == cleaningId);
				ApplyAndFlush(catalog, cleaningTool, otherTool);
				IToolCatalogItem recreatedItem = ((IToolCatalog)catalog).Items.Single(item => item.Id == cleaningId);
				IToolCatalogItem otherItem = ((IToolCatalog)catalog).Items.Single(item => item.Id == otherId);
				Assert.NotSame(originalItem, recreatedItem);
				await recreatedItem.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
				await otherItem.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, otherId));
				catalog.UpdateMainThread();
				Assert.Equal(deployment.Id, otherItem.Current?.Id);
				Assert.Null(otherItem.Pending);
				Assert.False(GetDeploymentTaskIsCompleted(GetDeploymentTask(catalog, cleaningId)));
				Assert.Null(recreatedItem.Current);

				releaseCleanup.Set();
				await cleanup.WaitAsync(TimeSpan.FromSeconds(30));
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, cleaningId));
				catalog.UpdateMainThread();
				Assert.Equal(deployment.Id, recreatedItem.Current?.Id);
				Assert.Null(recreatedItem.Pending);
				Assert.True(DirectoryReference.Exists(Assert.IsType<DirectoryReference>(recreatedItem.Current?.Dir)));
			}
			finally
			{
				releaseCleanup.Set();
				await cleanup.WaitAsync(TimeSpan.FromSeconds(30));
				if (refresh != null)
				{
					await refresh.WaitAsync(TimeSpan.FromSeconds(30));
				}
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task ManagedOperationQueuedDuringCleanupWaitsAndSupportsPublicCancellation(bool uninstall, bool cancel)
		{
			ToolId cleaningId = new ToolId("cleanup-queued-operation");
			ToolId otherId = new ToolId("cleanup-other-operation");
			string cleaningDirectory = ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, cleaningId).FullName;
			TaskCompletionSource cleanupStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim releaseCleanup = new ManualResetEventSlim();
			int cleanupArmed = 0;
			int cleanupEntered = 0;
			int cleanupOwnsFiles = 0;
			int extractions = 0;
			await using ToolCatalog catalog = CreateCleanupCatalog(pathProbe: path =>
			{
				if (Volatile.Read(ref cleanupArmed) != 0 && ManagedToolStorage.IsSamePath(path, cleaningDirectory)
					&& Interlocked.CompareExchange(ref cleanupEntered, 1, 0) == 0)
				{
					Volatile.Write(ref cleanupOwnsFiles, 1);
					cleanupStarted.TrySetResult();
					try
					{
						if (!releaseCleanup.Wait(TimeSpan.FromSeconds(30)))
						{
							throw new TimeoutException("The test did not release directory cleanup.");
						}
					}
					finally
					{
						Volatile.Write(ref cleanupOwnsFiles, 0);
					}
				}
				return ManagedToolStorage.ProbePath(path);
			});
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			MarketplaceToolDeployment initial = MakeMarketplaceDeployment("0000000000000000000000d1", "1");
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("0000000000000000000000d2", "2", _ =>
			{
				Assert.Equal(0, Volatile.Read(ref cleanupOwnsFiles));
				Interlocked.Increment(ref extractions);
			});
			MarketplaceToolDeployment other = MakeMarketplaceDeployment("0000000000000000000000d3", "1");
			ApplyAndFlush(catalog, MakeTool(cleaningId, "Queued operation", latest: initial, source: source), MakeTool(otherId, "Independent operation", latest: other, source: source));
			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(candidate => candidate.Id == cleaningId);
			IToolCatalogItem otherItem = ((IToolCatalog)catalog).Items.Single(candidate => candidate.Id == otherId);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, cleaningId));
			ApplyAndFlush(catalog, MakeTool(cleaningId, "Queued operation", latest: next, source: source), MakeTool(otherId, "Independent operation", latest: other, source: source));
			DirectoryReference initialDirectory = Assert.IsType<DirectoryReference>(item.Current?.Dir);
			DirectoryReference obsoleteDirectory = CreateManagedStagingDirectory(cleaningId, new ToolDeploymentId(BinaryId.Parse("0000000000000000000000d0")));
			TaskCompletionSource prepared = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void OnItemChanged()
			{
				ToolDeploymentId operationId = uninstall ? initial.Id : next.Id;
				if (item.Pending is { Failed: false, Deployment: not null } pending && pending.Deployment.Id == operationId)
				{
					prepared.TrySetResult();
				}
			}
			item.OnItemChanged += OnItemChanged;
			Volatile.Write(ref cleanupArmed, 1);
			Task<bool> cleanup = Task.Run(catalog.CleanupOnce);
			try
			{
				await cleanupStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				if (uninstall)
				{
					item.Uninstall();
				}
				else
				{
					item.Install();
				}
				await prepared.Task.WaitAsync(TimeSpan.FromSeconds(5));
				object operation = GetDeploymentTask(catalog, cleaningId);
				await otherItem.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, otherId));
				catalog.UpdateMainThread();
				Assert.Equal(other.Id, otherItem.Current?.Id);
				Assert.False(GetDeploymentTaskIsCompleted(operation));
				Assert.True(DirectoryReference.Exists(initialDirectory));
				Assert.Equal(0, Volatile.Read(ref extractions));

				if (cancel)
				{
					item.Cancel();
					await WaitForDeploymentTaskAsync(operation);
					catalog.UpdateMainThread();
					Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
					Assert.Equal("Cancelled.", item.Pending?.Message);
					Assert.Equal(initial.Id, item.Current?.Id);
					Assert.False(cleanup.IsCompleted);
					Assert.Null(ToolLaunchLease.TryAcquireMutation(_tempRoot.FullName, cleaningId.ToString()));
					if (uninstall)
					{
						item.Uninstall();
					}
					else
					{
						item.Install();
					}
					object successor = GetDeploymentTask(catalog, cleaningId);
					Assert.NotSame(operation, successor);
					operation = successor;
				}

				releaseCleanup.Set();
				await cleanup.WaitAsync(TimeSpan.FromSeconds(30));
				await WaitForDeploymentTaskAsync(operation);
				catalog.UpdateMainThread();
				Assert.Equal(uninstall, item.Current == null);
				Assert.Null(item.Pending);
				Assert.Equal(uninstall ? 0 : 1, Volatile.Read(ref extractions));
				if (!uninstall)
				{
					Assert.Equal(next.Id, item.Current?.Id);
					Assert.True(DirectoryReference.Exists(Assert.IsType<DirectoryReference>(item.Current?.Dir)));
				}
				Assert.True(catalog.CleanupOnce());
				Assert.False(DirectoryReference.Exists(obsoleteDirectory));
				Assert.False(DirectoryReference.Exists(initialDirectory));
			}
			finally
			{
				releaseCleanup.Set();
				await cleanup.WaitAsync(TimeSpan.FromSeconds(30));
				item.OnItemChanged -= OnItemChanged;
			}
		}

		ToolCatalog CreateCleanupCatalog(Action<string>? remove = null, ManagedToolPathProbe? pathProbe = null)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("cleanup-test");
			return new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, requestCleanup: () => { }, processRunner: new RecordingProcessRunner(),
				managedToolPathProbe: pathProbe, toolProcessIdProbe: _ => null, prepareLaunchRegistration: (_, _) => { },
				completeLaunchRegistration: (_, _) => { }, removeLaunchRegistration: remove ?? (_ => { }));
		}

		string CreateNativeActionMarkers(int exitCode)
		{
			string markers = Path.Combine(_tempRoot.FullName, "NativeAction");
			Directory.CreateDirectory(markers);
			File.WriteAllText(Path.Combine(markers, "result.txt"), exitCode.ToString(System.Globalization.CultureInfo.InvariantCulture));
			return markers;
		}

		static void WriteNativeAction(DirectoryInfo directory, string markers, bool uninstall)
		{
			File.WriteAllText(Path.Combine(directory.FullName, "resource.txt"), "required by the child after cancellation");
			File.WriteAllText(Path.Combine(directory.FullName, "action.ps1"), """
				param([string]$MarkerRoot)
				[IO.File]::WriteAllText((Join-Path $MarkerRoot 'parent.txt'), [string]$PID)
				$arguments = '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + (Join-Path $PSScriptRoot 'child.ps1') + '" -MarkerRoot "' + $MarkerRoot + '"'
				$child = Start-Process -FilePath (Join-Path $PSHOME 'powershell.exe') -ArgumentList $arguments -WindowStyle Hidden -PassThru
				$child.WaitForExit()
				exit [int](Get-Content -LiteralPath (Join-Path $MarkerRoot 'result.txt'))
				""");
			File.WriteAllText(Path.Combine(directory.FullName, "child.ps1"), """
				param([string]$MarkerRoot)
				[IO.File]::WriteAllText((Join-Path $MarkerRoot 'started.txt'), [string]$PID)
				$timer = [Diagnostics.Stopwatch]::StartNew()
				while (!(Test-Path -LiteralPath (Join-Path $MarkerRoot 'release.txt'))) {
				    if ($timer.Elapsed.TotalSeconds -gt 25) { exit 125 }
				    Start-Sleep -Milliseconds 25
				}
				if (!(Test-Path -LiteralPath (Join-Path $PSScriptRoot 'resource.txt'))) { exit 126 }
				[IO.File]::WriteAllText((Join-Path $MarkerRoot 'completed.txt'), 'completed')
				""");
			ToolCommand action = new ToolCommand
			{
				FileName = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"),
				Arguments = new List<string> { "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", "action.ps1", "-MarkerRoot", markers },
			};
			ToolConfig config = new ToolConfig
			{
				Hidden = true,
				InstallCommand = uninstall ? null : action,
				UninstallCommand = uninstall ? action : null,
			};
			File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
		}

		static async Task WaitForNativeActionMarkerAsync(string markers, string name)
		{
			string path = Path.Combine(markers, name);
			Stopwatch timeout = Stopwatch.StartNew();
			while (!File.Exists(path) && timeout.Elapsed < TimeSpan.FromSeconds(30))
			{
				await Task.Delay(25);
			}
			Assert.True(File.Exists(path), $"The inert action did not write {name} in time.");
		}

		static void WriteManagedActivationActions(DirectoryInfo directory, string activationRoot)
		{
			File.WriteAllText(Path.Combine(directory.FullName, "activation-root.txt"), activationRoot);
			File.WriteAllText(Path.Combine(directory.FullName, "run-target.txt"), "runnable fixture");
			File.WriteAllText(Path.Combine(directory.FullName, "toolbox-install.ps1"), """
				$root = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'activation-root.txt') -Raw
				$pointer = Join-Path $root 'current.txt'
				$previous = if (Test-Path -LiteralPath $pointer) { Get-Content -LiteralPath $pointer -Raw } else { $null }
				[IO.File]::WriteAllText($pointer, $PSScriptRoot)
				if (Test-Path -LiteralPath (Join-Path $root 'fail.txt')) {
				    [IO.File]::WriteAllText($pointer, $previous)
				    exit 7
				}
				exit 0
				""");
			File.WriteAllText(Path.Combine(directory.FullName, "toolbox-uninstall.ps1"), """
				$root = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'activation-root.txt') -Raw
				[IO.File]::WriteAllText((Join-Path $root 'uninstalled.txt'), 'removed')
				Remove-Item -LiteralPath (Join-Path $root 'current.txt') -ErrorAction SilentlyContinue
				""");
			File.WriteAllText(Path.Combine(directory.FullName, "toolbox-run.ps1"), """
				$root = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'activation-root.txt') -Raw
				[IO.File]::WriteAllText((Join-Path $root 'parent.txt'), [string]$PID)
				$target = Get-Content -LiteralPath (Join-Path $root 'current.txt') -Raw
				if (!(Test-Path -LiteralPath (Join-Path $target 'run-target.txt'))) { exit 8 }
				[IO.File]::WriteAllText((Join-Path $root 'launched.txt'), $target)
				""");
			string powershell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
			ToolCommand install = new ToolCommand
			{
				FileName = powershell,
				Arguments = new List<string> { "-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden", "-File", "toolbox-install.ps1" },
			};
			ToolConfig config = new ToolConfig
			{
				Hidden = true,
				InstallCommand = install,
				UpdateCommand = install,
				UninstallCommand = new ToolCommand
				{
					FileName = powershell,
					Arguments = new List<string> { "-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden", "-File", "toolbox-uninstall.ps1" },
				},
				RunCommand = new ToolCommand
				{
					FileName = powershell,
					Arguments = new List<string> { "-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden", "-File", "toolbox-run.ps1" },
				},
			};
			File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
		}

		static void ReleaseNativeAction(string markers)
			=> File.WriteAllText(Path.Combine(markers, "release.txt"), "complete");

		static async Task WaitForNativeActionExitAsync(string markers)
		{
			string parentFile = Path.Combine(markers, "parent.txt");
			if (!File.Exists(parentFile))
			{
				return;
			}
			int processId = Int32.Parse(File.ReadAllText(parentFile), System.Globalization.CultureInfo.InvariantCulture);
			try
			{
				using Process process = Process.GetProcessById(processId);
				await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(30));
			}
			catch (ArgumentException)
			{
				// The inert parent already exited after releasing its child.
			}
		}
	}
}
