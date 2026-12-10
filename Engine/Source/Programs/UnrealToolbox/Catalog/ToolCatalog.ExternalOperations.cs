// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		readonly CancellationTokenSource _externalOperationsShutdown = new CancellationTokenSource();
		bool _externalOperationsStopping;

		static bool HasExternalMutation(ItemState state)
			=> state.ExternalProcessRunning || state.ExternalOperation?.Status is ExternalToolOperationStatus.Preparing or ExternalToolOperationStatus.Running or ExternalToolOperationStatus.AwaitingObservation;

		static bool NeedsExternalRetryConfirmation(ExternalToolOperation? operation)
			=> operation?.Status is ExternalToolOperationStatus.Unknown or ExternalToolOperationStatus.HandoffOpened;

		ToolOwnedToolInfo CreateToolOwnedInfo(ItemState state, ToolOwnedIntegration integration)
		{
			ToolOwnedToolDescriptor descriptor = integration.ReadDescriptor();
			bool fixedAdapterAvailable = descriptor.ContractVersion == 2 && descriptor.ExternalInstallation?.AdapterId is string adapterId
				&& _externalHostAdapters?.IsAvailable(adapterId, descriptor.Platform) == true;
			bool canMutate = !state.LifecycleTransitionBlocked && !HasExternalMutation(state);
			return new ToolOwnedToolInfo(descriptor.ExternalInstallation!.OwnerName, integration.Revision,
				state.ExternalObservation ?? new ExternalToolObservation(), state.ToolOwnedSourceAvailable,
				descriptor.ExternalInstallation.ManagementUrl, state.ExternalOperation, state.ExternalProcessRunning,
				canMutate && state.ExternalObservation?.Presence == ExternalToolPresence.Absent
					&& (fixedAdapterAvailable || descriptor.ContractVersion == 1 && (descriptor.InstallCommand != null || descriptor.ExternalInstallation.SetupUrl != null)),
				canMutate && state.ExternalObservation?.Presence == ExternalToolPresence.Present && descriptor.UninstallCommand != null, integration.ProfileIdentity.SnapshotKey,
				!HasExternalMutation(state) && state.ExternalObservation?.LastConfirmedPresence == ExternalToolPresence.Present,
				descriptor.ExternalInstallation.SourceName)
			{
				OpensSetupPage = descriptor.ContractVersion == 1 && descriptor.InstallCommand == null && descriptor.ExternalInstallation.SetupUrl != null,
				RequiresInstallPlan = descriptor.ContractVersion == 2,
				SupportsUpdate = SupportsHostUpdates(state),
				CanUpdate = canMutate && state.ToolOwnedSourceAvailable && SupportsHostUpdates(state) && state.ExternalObservation?.HasUpdate == true,
			};
		}

		async Task<bool> DismissExternalFailureAsync(Item item, Guid operationId, CancellationToken cancellationToken)
		{
			await _stateWriteSemaphore.WaitAsync(cancellationToken).ConfigureAwait(false);
			try
			{
				cancellationToken.ThrowIfCancellationRequested();
				ItemState previous;
				lock (_workerThreadLockObject)
				{
					previous = item._state;
					if (_externalOperationsStopping || previous.ToolOwnedIntegration == null || HasExternalMutation(previous)
						|| previous.ExternalOperation is not { Status: ExternalToolOperationStatus.Failed } operation || operation.Id != operationId)
					{
						return false;
					}
					item._state = previous with { ExternalOperation = null };
				}
				try
				{
					await SaveStateContentsAsync(CancellationToken.None).ConfigureAwait(false);
				}
				catch
				{
					UpdateStateAndNotify(item, state => state.ExternalOperation == null && ReferenceEquals(state.ToolOwnedIntegration, previous.ToolOwnedIntegration)
						? state with { ExternalOperation = previous.ExternalOperation } : state);
					throw;
				}
				PostMainThreadUpdate();
				return true;
			}
			finally
			{
				_stateWriteSemaphore.Release();
			}
		}

		Task<bool> RequestExternalOperationAsync(Item item, ExternalToolOperationKind kind, string expectedRevision, Guid? confirmedPreviousOperation, bool confirmedRemoval, string? expectedSnapshotKey = null, bool requestedByMcp = false, ExternalHostInstallPlan? hostPlan = null, bool isAutomaticUpdate = false, CancellationToken cancellationToken = default)
		{
			Task<bool> task;
			lock (_workerThreadLockObject)
			{
				ItemState state = item._state;
				if (_externalOperationsStopping || !_items.TryGetValue(item.Id, out Item? current) || !ReferenceEquals(current, item)
					|| state.ToolOwnedIntegration is not ToolOwnedIntegration integration
					|| state.LifecycleTransitionBlocked || integration.Revision != expectedRevision
					|| (expectedSnapshotKey != null && integration.ProfileIdentity.SnapshotKey != expectedSnapshotKey)
					|| item._externalOperationTask is { IsCompleted: false } || HasExternalMutation(state)
					|| (kind == ExternalToolOperationKind.Remove && (!confirmedRemoval || expectedSnapshotKey == null))
					|| (kind == ExternalToolOperationKind.Remove && GetCurrentDependentNames(item.Id).Count != 0)
					|| (NeedsExternalRetryConfirmation(state.ExternalOperation) && confirmedPreviousOperation != state.ExternalOperation!.Id)
					|| !Enum.IsDefined(kind))
				{
					_logger.LogInformation("Rejected owner operation {Intent} for {ToolId}: state changed, confirmation missing, or an owner process is still running", kind, item.Id);
					return Task.FromResult(false);
				}
				ToolOwnedToolDescriptor descriptor = integration.ReadDescriptor();
				if (hostPlan == null && kind is not (ExternalToolOperationKind.Install or ExternalToolOperationKind.Remove)
					|| descriptor.ContractVersion == 1 && (!_isWindows() || hostPlan != null)
					|| descriptor.ContractVersion == 2 && (hostPlan == null || kind != (hostPlan.IsUpdate ? ExternalToolOperationKind.Update : ExternalToolOperationKind.Install) || requestedByMcp
						|| !ReferenceEquals(item._hostInstallPlan, hostPlan) || _externalHostAdapters == null))
				{
					return Task.FromResult(false);
				}
				if (isAutomaticUpdate && (kind != ExternalToolOperationKind.Update || !CanAutomaticallyUpdateHost(item)))
				{
					return Task.FromResult(false);
				}
				if (hostPlan == null && (kind == ExternalToolOperationKind.Install ? descriptor.InstallCommand == null && descriptor.ExternalInstallation!.SetupUrl == null : descriptor.UninstallCommand == null))
				{
					return Task.FromResult(false);
				}
				// Through MCP only the owner's setup page opens. Owner commands can run installers as administrator, so the user runs them in Toolbox.
				if (requestedByMcp && (kind != ExternalToolOperationKind.Install || descriptor.InstallCommand != null))
				{
					_logger.LogInformation("Refused an MCP request for owner operation {Intent} on {ToolId} because it runs an owner command", kind, item.Id);
					return Task.FromResult(false);
				}
				ExternalToolOperation operation = new ExternalToolOperation(Guid.NewGuid(), kind, integration.Revision,
					DateTimeOffset.UtcNow, ExternalToolOperationStatus.Preparing, kind == ExternalToolOperationKind.Update ? "Checking the selected update before owner handoff." : "Checking installation before owner handoff.")
				{
					IsAutomaticUpdate = isAutomaticUpdate,
				};
				CancellationTokenSource cancellation = CancellationTokenSource.CreateLinkedTokenSource(_externalOperationsShutdown.Token, cancellationToken);
				item._externalOperationCancellation = cancellation;
				item._state = state with { ExternalOperation = operation };
				task = Task.Run(() => hostPlan == null ? RunExternalOperationAsync(item, integration, operation, cancellation)
					: RunHostInstallAsync(item, integration, operation, hostPlan, cancellation));
				item._externalOperationTask = task;
			}
			PostMainThreadUpdate();
			return task;
		}

		async Task<bool> RunExternalOperationAsync(Item item, ToolOwnedIntegration integration, ExternalToolOperation operation, CancellationTokenSource cancellation)
		{
			RecordExternalActivity(item, newOperation: true);
			bool started = false;
			bool installerLockAcquired = false;
			try
			{
				// Persist intent before any browser or process can perform owner-controlled work.
				await SaveStateAsync(cancellation.Token);
				ToolOwnedToolDescriptor descriptor = integration.ReadDescriptor();
				ToolCommand? command = operation.Kind == ExternalToolOperationKind.Install ? descriptor.InstallCommand : descriptor.UninstallCommand;
				if (command != null)
				{
					// Owner installers can invoke MSI, so share the managed install and repair gate.
					SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Preparing, "Waiting for other installation or removal work to finish.");
					await _msiSemaphore.WaitAsync(cancellation.Token);
					installerLockAcquired = true;
				}
				await RefreshExternalInstallationAsync(item, cancellation.Token);
				ItemState state = GetItemStateSnapshot(item);
				if (!ReferenceEquals(state.ToolOwnedIntegration, integration) || state.LifecycleTransitionBlocked)
				{
					throw new InvalidOperationException("Integration metadata changed before handoff. Review the current action and try again.");
				}
				ExternalToolPresence presence = state.ExternalObservation?.Presence ?? ExternalToolPresence.Unknown;
				if (presence == ExternalToolPresence.Unknown)
				{
					throw new InvalidOperationException("The installation could not be checked. Refresh status before requesting owner setup or removal.");
				}
				if (ExternalOutcomeObserved(operation.Kind, presence))
				{
					SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Completed,
						operation.Kind == ExternalToolOperationKind.Install ? "An existing installation was found. Use Run." : "The application is already absent.");
					await SaveStateAsync(CancellationToken.None);
					return true;
				}

				cancellation.Token.ThrowIfCancellationRequested();
				if (command == null)
				{
					_processRunner.Start(new ShellOpenLaunch(descriptor.ExternalInstallation!.SetupUrl!));
					started = true;
					SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.HandoffOpened,
						"Owner setup opened. Complete setup there, then Refresh status. Opening the page does not confirm installation.");
					LogExternalOperation(integration, operation, "browser handoff opened");
					await SaveStateAsync(CancellationToken.None);
					return false;
				}

				string applicationDirectory = Path.GetDirectoryName(Environment.ExpandEnvironmentVariables(descriptor.ExternalInstallation!.ExecutablePath))!;
				string commandDirectory = operation.Kind == ExternalToolOperationKind.Install ? AppContext.BaseDirectory : applicationDirectory;
				ToolCommand expanded = ExpandExternalCommand(command);
				string workingDirectory = ToolCommand.ResolveWorkingDirectory(commandDirectory, expanded.WorkingDirectory);
				string executable = ToolCommand.ResolveExecutablePath(commandDirectory, workingDirectory, expanded.FileName);
				// MCP never reaches an owner command, so only the every-origin package rule applies here.
				ThrowIfCommandRunsMsiexec(expanded.FileName, executable, expanded.Arguments, requestedByMcp: false, logger: _logger);
				CapturedLaunch launch = new CapturedLaunch(executable, expanded.Arguments?.ToArray() ?? Array.Empty<string>(), new DirectoryReference(workingDirectory))
				{
					CreateNoWindow = false,
					WindowStyle = ProcessWindowStyle.Normal,
				};
				cancellation.Token.ThrowIfCancellationRequested();
				await using (IAwaitableProcessHandle handle = _processRunner.Start(launch))
				{
					started = true;
					SetExternalOperation(item, operation.Id,
						cancellation.IsCancellationRequested ? ExternalToolOperationStatus.Unknown : ExternalToolOperationStatus.Running,
						cancellation.IsCancellationRequested ? "Stopped waiting. The owner process is still running." : "The owner process is running. Follow its visible setup or removal guidance.", true);
					LogExternalOperation(integration, operation, "owner process started, interactive output remains in its window");
					await SaveStateInBackgroundAsync();
					// A user detaches the UI wait, while this monitor still prevents duplicate processes.
					int exitCode = await handle.WaitForExitAsync(_externalOperationsShutdown.Token);
					_logger.LogInformation("Owner process exited for {ToolId} source {Source} revision {Revision} intent {Intent} operation {OperationId} with code {ExitCode}",
						item.Id, integration.Source, operation.Revision, operation.Kind, operation.Id, exitCode);
					SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.AwaitingObservation, "Owner process exited. Checking installation evidence.");
					await RefreshExternalInstallationAsync(item, _externalOperationsShutdown.Token);
					if (exitCode != 0)
					{
						SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Failed,
							$"The owner process exited with code {exitCode}. Installation evidence is shown separately. Use the owner's guidance or Show Log.");
					}
					else if (ExternalOutcomeObserved(operation.Kind, GetItemStateSnapshot(item).ExternalObservation?.Presence ?? ExternalToolPresence.Unknown))
					{
						SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Completed,
							operation.Kind == ExternalToolOperationKind.Install ? "Application installation observed. The application owns any remaining setup." : "Application removal observed.");
					}
					else
					{
						SetExternalOperation(item, operation.Id, ExternalToolOperationStatus.Unknown,
							"The owner process exited, but completion is unconfirmed. Refresh status or use the owner's guidance before retrying.");
					}
				}
				await SaveStateAsync(CancellationToken.None);
				return GetItemStateSnapshot(item).ExternalOperation?.Status == ExternalToolOperationStatus.Completed;
			}
			catch (OperationCanceledException)
			{
				SetExternalOperation(item, operation.Id, started ? ExternalToolOperationStatus.Unknown : ExternalToolOperationStatus.Failed,
					started ? "Stopped waiting. Owner setup or removal may continue. Refresh status before a deliberate retry." : "The request was canceled or declined before owner handoff.");
				LogExternalOperation(integration, operation, started ? "wait detached, completion uncertain" : "canceled or declined before handoff");
				await SaveStateInBackgroundAsync();
				return false;
			}
			catch (Exception exception)
			{
				// A refusal explains itself, so its message replaces the generic one.
				string message = started ? "The handoff outcome could not be confirmed. Refresh status and use Show Log or the owner's guidance."
					: IsExpectedRefusal(exception) ? exception.Message : "Owner handoff could not start. Refresh status and use Show Log or the owner's guidance.";
				SetExternalOperation(item, operation.Id, started ? ExternalToolOperationStatus.Unknown : ExternalToolOperationStatus.Failed, message);
				_logger.LogWarning(exception, "Owner handoff failed for {ToolId} source {Source} revision {Revision} intent {Intent} operation {OperationId}, started {Started}",
					item.Id, integration.Source, operation.Revision, operation.Kind, operation.Id, started);
				await SaveStateInBackgroundAsync();
				return false;
			}
			finally
			{
				if (installerLockAcquired)
				{
					_msiSemaphore.Release();
				}
				lock (_workerThreadLockObject)
				{
					if (ReferenceEquals(item._externalOperationCancellation, cancellation))
					{
						item._externalOperationCancellation = null;
					}
				}
				cancellation.Dispose();
			}
		}

		static bool ExternalOutcomeObserved(ExternalToolOperationKind kind, ExternalToolPresence presence)
			=> kind switch
			{
				ExternalToolOperationKind.Install => presence == ExternalToolPresence.Present,
				ExternalToolOperationKind.Remove => presence == ExternalToolPresence.Absent,
				_ => false,
			};

		void SetExternalOperation(Item item, Guid id, ExternalToolOperationStatus status, string message, bool processRunning = false, string? updateTarget = null)
		{
			UpdateStateAndNotify(item, state => state.ExternalOperation?.Id == id
				? state with { ExternalOperation = state.ExternalOperation with { Status = status, Message = message, UpdateTarget = updateTarget ?? state.ExternalOperation.UpdateTarget }, ExternalProcessRunning = processRunning }
				: state);
			RecordExternalActivity(item);
		}

		void DetachExternalOperation(Item item)
		{
			lock (_workerThreadLockObject)
			{
				if (item._externalOperationTask is not { IsCompleted: false } || item._state.ExternalOperation is not ExternalToolOperation operation)
				{
					return;
				}
				item._externalOperationCancellation?.Cancel();
				if (item._state.ExternalProcessRunning)
				{
					item._state = item._state with { ExternalOperation = operation with { Status = ExternalToolOperationStatus.Unknown, Message = "Stopped waiting. The owner process is still running. Refresh status or follow its visible guidance." } };
				}
				_logger.LogInformation("Stopped waiting for owner operation {OperationId} for {ToolId}, process running {ProcessRunning}", operation.Id, item.Id, item._state.ExternalProcessRunning);
			}
			RecordExternalActivity(item);
			PostMainThreadUpdate();
			_ = SaveStateInBackgroundAsync();
		}

		void LogExternalOperation(ToolOwnedIntegration integration, ExternalToolOperation operation, string outcome)
			=> _logger.LogInformation("Owner handoff for {ToolId} source {Source} revision {Revision} intent {Intent} operation {OperationId}: {Outcome}",
				integration.ToolId, integration.Source, operation.Revision, operation.Kind, operation.Id, outcome);

		async Task StopExternalOperationsAsync()
		{
			Task[] tasks;
			lock (_workerThreadLockObject)
			{
				_externalOperationsStopping = true;
				tasks = _items.Values.Select(item => item._externalOperationTask).OfType<Task>().Concat(_automaticHostUpdates).ToArray();
			}
			await _externalOperationsShutdown.CancelAsync();
			await Task.WhenAll(tasks);
		}

		internal static ToolCommand ExpandExternalCommand(ToolCommand command)
			=> new ToolCommand
			{
				Name = command.Name,
				FileName = Environment.ExpandEnvironmentVariables(command.FileName),
				Arguments = command.Arguments?.ToList(),
				WorkingDirectory = command.WorkingDirectory == null ? null : Environment.ExpandEnvironmentVariables(command.WorkingDirectory),
				LaunchHelper = command.LaunchHelper,
			};
	}
}
