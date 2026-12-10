// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed partial class HostUpdateCatalogTests
	{
		[Theory]
		[InlineData("1.2.3-beta.1+build.4", "1.2.3-beta.1+build.5", true)]
		[InlineData("1.2.3", "1.2.3-beta.1", true)]
		[InlineData("1.2.3-beta.1", "1.2.3", false)]
		[InlineData("1.2.3-rc-9", "1.2.3-rc-10", true)]
		[InlineData("1.2.3-rc-10", "1.2.3-rc-9", false)]
		[InlineData("1.2.3-beta.999999999999999999999", "1.2.3-beta.1000000000000000000000", false)]
		[InlineData("1.2.3-beta.9", "1.2.3-beta.10", false)]
		[InlineData("1.2.3-beta.10", "1.2.3-beta.9", true)]
		[InlineData("1.2.3-9", "1.2.3-rc-1", false)]
		[InlineData("opaque", "opaque", false)]
		public async Task FreshUpdateComparisonUsesReleasePrecedence(string installed, string latest, bool upToDate)
		{
			UpdateAdapter adapter = new UpdateAdapter { Installed = installed, Latest = latest };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			if (upToDate || installed == "opaque")
			{
				ExternalHostInstallRefusedException refusal = await Assert.ThrowsAsync<ExternalHostInstallRefusedException>(() => item.PrepareHostUpdateAsync(CancellationToken.None));
				Assert.Equal(upToDate, refusal.AlreadyUpToDate);
			}
			else
			{
				Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			}
			Assert.Equal(0, adapter.Executions);
		}

		[Fact]
		public async Task FixedHostReleaseCheckKeepsTheTrustBudgetThroughItsEnclosingObservation()
		{
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			adapter.UpdateCheck = async (observation, token) =>
			{
				await Task.Delay(TimeSpan.FromSeconds(21), token);
				return observation with { LatestVersion = "3.0.0", LastSuccessfulUpdateCheck = DateTimeOffset.UtcNow };
			};
			await item.RefreshStatusAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));
			catalog.UpdateMainThread();
			Assert.Null(item.ToolOwned!.Observation.UpdateError);
			Assert.Equal("3.0.0", item.ToolOwned.Observation.LatestVersion);
			Assert.True(item.ToolOwned.Observation.HasUpdate);
			Assert.Equal(0, adapter.Executions);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FreshInstallerEvidenceSurvivesSupersededPublication(bool afterExecution)
		{
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalHostInstallPlan? plan = afterExecution ? await item.PrepareHostUpdateAsync(CancellationToken.None) : null;
			FieldInfo generation = item.GetType().GetField("_externalObservationGeneration")!;
			adapter.UpdateCheck = (observation, _) =>
			{
				if (!afterExecution || adapter.Executions != 0)
				{
					// A newer refresh owns publication while this operation still needs its own result.
					generation.SetValue(item, (long)generation.GetValue(item)! + 1);
				}
				return Task.FromResult(observation);
			};
			if (afterExecution)
			{
				Assert.True(await item.RequestHostInstallAsync(Assert.IsType<ExternalHostInstallPlan>(plan)));
				catalog.UpdateMainThread();
				Assert.Equal(ExternalToolOperationStatus.Completed, item.ToolOwned!.Operation!.Status);
				Assert.Equal(1, adapter.Executions);
			}
			else
			{
				Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
				Assert.Equal(0, adapter.Executions);
			}
		}

		[Fact]
		public async Task DeferredAutomaticUpdateHasACompletedLocalAttemptAndSurvivesRestart()
		{
			bool running = false;
			UpdateAdapter adapter = new UpdateAdapter { OnRevalidate = () => running = true };
			ToolProcessSnapshot processes = new ToolProcessSnapshot(_ => running
				? new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", adapter.ExecutablePath) } : Array.Empty<ToolProcessSnapshot.ProcessInfo>());
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings();
			policy.AutoUpdateAllowed[_chatGptDescriptor.Id] = true;
			await using ToolActivityStore history = new ToolActivityStore(new FileReference(Path.Combine(_directory.FullName, "Activity.json")), NullLogger<ToolActivityStore>.Instance);
			await history.Initialized;
			ExternalToolOperation deferred;
			await using (ToolCatalog catalog = Catalog(adapter, policy, activity: history, processSnapshot: processes))
			{
				IToolCatalogItem item = await ApplyAsync(catalog, _chatGptDescriptor);
				await catalog.SetAutoUpdateOverrideAsync(item.Id, true);
				catalog.QueueAutomaticHostUpdates();
				await WaitForAutomaticAsync(catalog);
				catalog.UpdateMainThread();
				deferred = Assert.IsType<ExternalToolOperation>(item.ToolOwned!.Operation);
				Assert.Equal(ExternalToolOperationStatus.Deferred, deferred.Status);
				Assert.Equal(0, adapter.Executions);
				ToolActivityRecord record = Assert.Single(history.GetRecords(item.Id));
				Assert.Equal(ToolActivityOutcome.Cancelled, record.Outcome);
				Assert.Equal(ToolActivityReason.Validation, record.Reason);
				Assert.NotNull(record.CompletedAtUtc);
			}
			await using ToolCatalog restarted = Catalog(adapter, policy, processSnapshot: processes);
			restarted.AutoUpdate = false;
			restarted.UpdateMainThread();
			IToolCatalogItem restored = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Equal(deferred, restored.ToolOwned!.Operation);
			Assert.Equal(0, adapter.Executions);
		}

		[Fact]
		public async Task UpdatePreparationDrainsAnOlderReadBeforeComparingTheRelease()
		{
			UpdateAdapter adapter = new UpdateAdapter { Latest = "1.0.0" };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			TaskCompletionSource captured = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			adapter.UpdateCheck = async (observation, token) =>
			{
				captured.TrySetResult();
				await release.Task.WaitAsync(token);
				return observation;
			};
			Task olderRead = item.RefreshStatusAsync(CancellationToken.None);
			try
			{
				await captured.Task.WaitAsync(TimeSpan.FromSeconds(5));
				adapter.Latest = "2.0.0";
				adapter.UpdateCheck = null;
				Task<ExternalHostInstallPlan?> preparation = item.PrepareHostUpdateAsync(CancellationToken.None);
				Assert.False(preparation.IsCompleted);
				release.TrySetResult();
				Assert.IsType<ExternalHostInstallPlan>(await preparation.WaitAsync(TimeSpan.FromSeconds(5)));
				await olderRead;
				Assert.Equal(0, adapter.Executions);
			}
			finally
			{
				release.TrySetResult();
			}
		}

		[Fact]
		public async Task InstallerCompletionCannotVerifyAnObservationCapturedBeforeItReturned()
		{
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			TaskCompletionSource execution = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finish = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource captured = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			adapter.ExecutionStarted = execution;
			adapter.ReleaseExecution = finish;
			Task<bool> installation = item.RequestHostInstallAsync(plan);
			try
			{
				await execution.Task.WaitAsync(TimeSpan.FromSeconds(5));
				adapter.UpdateCheck = async (observation, token) =>
				{
					captured.TrySetResult();
					await release.Task.WaitAsync(token);
					return observation;
				};
				Task olderRead = item.RefreshStatusAsync(CancellationToken.None);
				await captured.Task.WaitAsync(TimeSpan.FromSeconds(5));
				adapter.Observation = new ExternalToolObservation(ExternalToolPresence.Absent, LastSuccessfulObservation: DateTimeOffset.UtcNow);
				adapter.UpdateCheck = null;
				finish.TrySetResult();
				Assert.False(installation.IsCompleted);
				release.TrySetResult();
				Assert.False(await installation.WaitAsync(TimeSpan.FromSeconds(5)));
				await olderRead;
				catalog.UpdateMainThread();
				Assert.Equal(ExternalToolPresence.Absent, item.ToolOwned!.Observation.Presence);
				Assert.Equal(ExternalToolOperationStatus.Unknown, item.ToolOwned.Operation!.Status);
				Assert.DoesNotContain("freshly verified", item.ToolOwned.Operation.Message, StringComparison.OrdinalIgnoreCase);
				Assert.Equal(1, adapter.Executions);
			}
			finally
			{
				finish.TrySetResult();
				release.TrySetResult();
			}
		}
	}
}
