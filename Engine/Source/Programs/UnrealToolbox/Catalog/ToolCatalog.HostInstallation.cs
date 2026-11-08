// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		readonly IExternalHostInstallAdapterResolver? _externalHostAdapters;

		void EnsureHostUpdateApplicationClosed(ItemState state, ToolOwnedToolDescriptor descriptor, bool isAutomaticUpdate, CancellationToken cancellationToken)
		{
			ToolRuntimeStatus status = ToolRuntimeStatus.Unknown;
			if (GetRuntimeExecutablePath(state) is string executable)
			{
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { executable },
					_processSnapshot.Observe(true, cancellationToken), descriptor.Platform == "windows",
					HasInterpreterRuntime(state) ? new[] { executable } : Array.Empty<string>(), cancellationToken);
				status = statuses[executable];
			}
			if (isAutomaticUpdate && status != ToolRuntimeStatus.NotRunning)
			{
				throw new ExternalHostInstallRefusedException($"Automatic update postponed. Toolbox will retry when it can confirm that {descriptor.Name} is closed.");
			}
			if (status == ToolRuntimeStatus.Running)
			{
				throw new ExternalHostInstallRefusedException($"{descriptor.Name} is running. Finish your session and close it, then try Update again.");
			}
			if (status == ToolRuntimeStatus.Unknown)
			{
				throw new ExternalHostInstallRefusedException($"Toolbox could not verify whether {descriptor.Name} is closed. Close it, then refresh status before updating.");
			}
		}

		async Task<ExternalHostInstallPlan?> PrepareHostInstallAsync(Item item, CancellationToken cancellationToken, string routeId = "default", bool isUpdate = false)
		{
			ToolOwnedIntegration? integration = GetItemStateSnapshot(item).ToolOwnedIntegration;
			if (integration == null || _externalHostAdapters == null || HasExternalMutation(GetItemStateSnapshot(item)))
			{
				return null;
			}
			ToolOwnedToolDescriptor descriptor = integration.ReadDescriptor();
			if (descriptor.ContractVersion != 2 || descriptor.ExternalInstallation?.AdapterId is not string adapterId
				|| !_externalHostAdapters.IsAvailable(adapterId, descriptor.Platform))
			{
				return null;
			}
			await RefreshExternalInstallationAsync(item, cancellationToken).ConfigureAwait(false);
			ExternalHostInstallPlan plan;
			if (isUpdate)
			{
				ItemState observed = GetItemStateSnapshot(item);
				if (!CreateToolOwnedInfo(observed, integration).CanUpdate || observed.ExternalObservation is not ExternalToolObservation observation)
				{
					throw new ExternalHostInstallRefusedException("A fresh update for the selected installation is unavailable. Refresh status before updating.");
				}
				plan = await _externalHostAdapters.PrepareUpdateAsync(descriptor, integration.ProfileIdentity.SnapshotKey, observation, cancellationToken).ConfigureAwait(false);
			}
			else
			{
				plan = await _externalHostAdapters.PrepareAsync(descriptor, integration.ProfileIdentity.SnapshotKey, routeId, cancellationToken).ConfigureAwait(false);
			}
			if (plan.IsUpdate != isUpdate)
			{
				throw new ExternalHostInstallRefusedException("The adapter returned a plan for a different action.");
			}
			lock (_workerThreadLockObject)
			{
				if (!_items.TryGetValue(item.Id, out Item? current) || !ReferenceEquals(current, item)
					|| !ReferenceEquals(item._state.ToolOwnedIntegration, integration) || HasExternalMutation(item._state))
				{
					return null;
				}
				item._hostInstallPlan = plan;
			}
			return plan;
		}

		Task<bool> RequestHostInstallAsync(Item item, ExternalHostInstallPlan plan, Guid? confirmedPreviousOperation, CancellationToken cancellationToken, bool isAutomaticUpdate = false)
		{
			cancellationToken.ThrowIfCancellationRequested();
			lock (_workerThreadLockObject)
			{
				if (!ReferenceEquals(item._hostInstallPlan, plan) || !plan.CanInstall || plan.ExpiresAt <= DateTimeOffset.UtcNow || plan.ToolId != item.Id.ToString())
				{
					return Task.FromResult(false);
				}
				return RequestExternalOperationAsync(item, plan.IsUpdate ? ExternalToolOperationKind.Update : ExternalToolOperationKind.Install, plan.IntegrationRevision,
					confirmedPreviousOperation, false, plan.SnapshotKey, hostPlan: plan, cancellationToken: cancellationToken, isAutomaticUpdate: isAutomaticUpdate).WaitAsync(cancellationToken);
			}
		}

		async Task<bool> RunHostInstallAsync(Item item, ToolOwnedIntegration integration, ExternalToolOperation operation,
			ExternalHostInstallPlan plan, CancellationTokenSource cancellation)
		{
			long startedTimestamp = Stopwatch.GetTimestamp();
			string outcome = "failed";
			bool started = false;
			bool executionReturned = false;
			bool installerLockAcquired = false;
			string action = plan.IsUpdate ? "update" : "installation";
			IAsyncDisposable? aiMutationLease = null;
			RecordExternalActivity(item, newOperation: true);
			try
			{
				await SaveStateAsync(cancellation.Token).ConfigureAwait(false);
				aiMutationLease = await _externalHostAdapters!.AcquireMutationLeaseAsync(plan, cancellation.Token).ConfigureAwait(false);
				SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Preparing, "Waiting for other installation or removal work to finish.");
				await _msiSemaphore.WaitAsync(cancellation.Token).ConfigureAwait(false);
				installerLockAcquired = true;
				SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Preparing, $"Preparing the official {action}.");
				await RefreshExternalInstallationAsync(item, cancellation.Token).ConfigureAwait(false);
				ItemState state = GetItemStateSnapshot(item);
				if (!ReferenceEquals(state.ToolOwnedIntegration, integration) || state.LifecycleTransitionBlocked || plan.ExpiresAt <= DateTimeOffset.UtcNow
					|| operation.IsAutomaticUpdate && !IsAutomaticUpdateEnabled(item))
				{
					throw new ExternalHostInstallRefusedException("The confirmed installation plan changed or expired. Prepare and confirm a new plan.");
				}
				if (!plan.IsUpdate && state.ExternalObservation is { Presence: ExternalToolPresence.Present, IsStale: false, LastSuccessfulObservation: not null } existing
					&& existing.Installations.Any(candidate => candidate.IsUsable))
				{
					SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Completed, "An existing usable installation was found. No installer was run.");
					await SaveStateAsync(CancellationToken.None).ConfigureAwait(false);
					outcome = "confirmed";
					return true;
				}
				if (plan.IsUpdate && state.ExternalObservation is not { Presence: ExternalToolPresence.Present, IsStale: false })
				{
					throw new ExternalHostInstallRefusedException("The selected installation could not be freshly verified before updating.");
				}
				if (!plan.IsUpdate && state.ExternalObservation?.Presence != ExternalToolPresence.Absent && plan.AdapterId != "gateway")
				{
					throw new ExternalHostInstallRefusedException("Installation evidence is unknown. Refresh status before installing.");
				}
				await _externalHostAdapters.RevalidateAsync(plan, cancellation.Token).ConfigureAwait(false);
				if (plan.IsUpdate && !await CloseApplicationBeforeUpdateAsync(item, cancellation.Token).ConfigureAwait(false))
				{
					EnsureHostUpdateApplicationClosed(GetItemStateSnapshot(item), integration.ReadDescriptor(), operation.IsAutomaticUpdate, cancellation.Token);
					throw new ExternalHostInstallRefusedException(operation.IsAutomaticUpdate
						? $"Automatic update postponed. Toolbox will retry after {integration.Name} closes."
						: $"Update postponed. Close {integration.Name}, then try Update again.");
				}
				cancellation.Token.ThrowIfCancellationRequested();
				void EnsureConfirmedPlanCurrent()
				{
					cancellation.Token.ThrowIfCancellationRequested();
					lock (_workerThreadLockObject)
					{
						if (!ReferenceEquals(item._state.ToolOwnedIntegration, integration) || item._state.LifecycleTransitionBlocked || plan.ExpiresAt <= DateTimeOffset.UtcNow
							|| operation.IsAutomaticUpdate && !IsAutomaticUpdateEnabled(item))
						{
							throw new ExternalHostInstallRefusedException("The confirmed installation plan changed before launch. Prepare a new plan.");
						}
					}
					if (plan.IsUpdate)
					{
						EnsureHostUpdateApplicationClosed(GetItemStateSnapshot(item), integration.ReadDescriptor(), operation.IsAutomaticUpdate, cancellation.Token);
					}
				}
				void RecordMutationStarted()
				{
					started = true;
					SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Running, $"The confirmed official {action} is running.", true,
						updateTarget: plan.IsUpdate ? GetHostUpdateTarget(state) : null);
				}
				void MutationStarted()
				{
					EnsureConfirmedPlanCurrent();
					RecordMutationStarted();
				}
				async Task<int> RunInstallerAsync(CapturedLaunch launch, CancellationToken token)
				{
					token.ThrowIfCancellationRequested();
					EnsureConfirmedPlanCurrent();
					ThrowIfCommandRunsMsiexec(launch.Executable, launch.Executable, launch.Arguments, requestedByMcp: false, logger: _logger);
					await using IAwaitableProcessHandle handle = _processRunner.Start(launch);
					RecordMutationStarted();
					await SaveStateInBackgroundAsync().ConfigureAwait(false);
					return await handle.WaitForExitAsync(_externalOperationsShutdown.Token).ConfigureAwait(false);
				}
				ExternalHostInstallExecutionResult result = await _externalHostAdapters.ExecuteAsync(plan, RunInstallerAsync, MutationStarted, cancellation.Token).ConfigureAwait(false);
				executionReturned = true;
				outcome = result.ExitCode != 0 ? "failed" : "unverified";
				SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.AwaitingObservation, "Installer returned. Checking the exact package and usable launcher.");
				await RefreshExternalInstallationAsync(item, _externalOperationsShutdown.Token).ConfigureAwait(false);
				ExternalToolObservation? after = GetItemStateSnapshot(item).ExternalObservation;
				bool observed = after != null && _externalHostAdapters.IsResultObserved(plan, after);
				ExternalToolOperationStatus status = result.ExitCode != 0 ? ExternalToolOperationStatus.Failed
					: observed && result.CompletionTracked ? ExternalToolOperationStatus.Completed : ExternalToolOperationStatus.Unknown;
				string verificationGuidance = plan.IsUpdate
					? $"Toolbox could not verify the update to {integration.Name}. Finish any open updater, then select Refresh status."
					: after?.Presence switch
					{
						ExternalToolPresence.Absent => $"Toolbox could not find {integration.Name}. Finish any open setup window, then select Refresh status.",
						ExternalToolPresence.Present => $"Toolbox found {integration.Name}, but could not verify this installation. Finish any open setup window, then select Refresh status.",
						_ => $"Toolbox could not check {integration.Name}. Select Refresh status, or open the log if the check fails again.",
					};
				SetExternalOperation(item, operation.Id, status, result.ExitCode != 0
					? result.Message ?? $"The official installer exited with code {result.ExitCode}. Installation evidence is shown separately."
					: status == ExternalToolOperationStatus.Completed ? "The selected package and usable launcher were freshly verified. Configuration, sign-in and access remain separate steps."
					: result.Message ?? verificationGuidance);
				await SaveStateAsync(CancellationToken.None).ConfigureAwait(false);
				outcome = result.ExitCode != 0 ? "failed" : status == ExternalToolOperationStatus.Completed ? "confirmed" : "unverified";
				return status == ExternalToolOperationStatus.Completed;
			}
			catch (OperationCanceledException)
			{
				outcome = "cancelled";
				if (started)
				{
					await ObserveHostAfterFailureAsync(item).ConfigureAwait(false);
				}
				SetExternalOperation(item, operation.Id, started ? ExternalToolOperationStatus.Unknown : ExternalToolOperationStatus.Failed,
					started ? $"The {action} may have partial effects. Refresh status before retrying." : $"The {action} was cancelled before mutation.");
				await SaveStateInBackgroundAsync().ConfigureAwait(false);
				return false;
			}
			catch (Exception exception)
			{
				if (!executionReturned)
				{
					outcome = !started && (exception is InvalidOperationException or InvalidDataException || IsExpectedRefusal(exception)) ? "refused" : "failed";
				}
				if (started)
				{
					await ObserveHostAfterFailureAsync(item).ConfigureAwait(false);
				}
				SetExternalOperation(item, operation.Id, started ? ExternalToolOperationStatus.Unknown : ExternalToolOperationStatus.Failed,
					exception is ExternalHostInstallRefusedException || IsExpectedRefusal(exception) ? exception.Message : "The official installation could not be verified. Refresh status or use the owner's guidance.");
				_logger.LogWarning("Fixed host installation failed. Mutation started: {Started}. Refusal: {Refusal}", started,
					exception is ExternalHostInstallRefusedException refusal ? refusal.Message : "unclassified");
				await SaveStateInBackgroundAsync().ConfigureAwait(false);
				return false;
			}
			finally
			{
				try
				{
					ToolboxTelemetryEvent? telemetryEvent = plan.IsUpdate ? null : _telemetryEventBuilder.CreateAiToolActionCompleted(item.Id.ToString(), "installHost", outcome,
						(long)Math.Max(0, Stopwatch.GetElapsedTime(startedTimestamp).TotalMilliseconds));
					if (telemetryEvent != null)
					{
						_telemetry.Record(telemetryEvent);
					}
				}
				catch (Exception)
				{
					// Diagnostics delivery cannot change the retained operation's result or release its owner early.
				}
				// The AI owner remains reserved until the installed identity and terminal result have been published.
				if (installerLockAcquired)
				{
					_msiSemaphore.Release();
				}
				if (aiMutationLease != null)
				{
					await aiMutationLease.DisposeAsync().ConfigureAwait(false);
				}
				lock (_workerThreadLockObject)
				{
					if (ReferenceEquals(item._externalOperationCancellation, cancellation))
					{
						item._externalOperationCancellation = null;
						item._hostInstallPlan = null;
					}
				}
				cancellation.Dispose();
			}
		}

		async Task ObserveHostAfterFailureAsync(Item item)
		{
			if (_externalOperationsShutdown.IsCancellationRequested)
			{
				return;
			}
			try
			{
				await RefreshExternalInstallationAsync(item, _externalOperationsShutdown.Token).ConfigureAwait(false);
			}
			catch (Exception)
			{
				_logger.LogWarning("Fresh host evidence remained unavailable after fixed host installation");
			}
		}
	}
}
