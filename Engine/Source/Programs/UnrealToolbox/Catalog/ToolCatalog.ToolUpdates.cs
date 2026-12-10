// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		internal ToolUpdateResponse HandleToolUpdate(ToolUpdateRequest request,
			Func<int[], IToolUpdateProcessWait>? createProcessWait = null, TimeSpan? exitTimeout = null)
		{
			// Match StopAsync's lock order so an accepted task is included in shutdown.
			lock (_lifecycleLockObject)
			{
				if (_stopTask != null)
				{
					return new ToolUpdateResponse(false, "shutting_down", "Toolbox is shutting down. Reopen Toolbox before requesting an update.", request.ToolId);
				}
				return HandleToolUpdateWhileRunning(request, createProcessWait, exitTimeout);
			}
		}

		ToolUpdateResponse HandleToolUpdateWhileRunning(ToolUpdateRequest request,
			Func<int[], IToolUpdateProcessWait>? createProcessWait, TimeSpan? exitTimeout)
		{
			if (request.Operation is not ("status" or "update") || String.IsNullOrWhiteSpace(request.ToolId)
				|| request.ToolId.Length > 256)
			{
				return new ToolUpdateResponse(false, "invalid_request", "Expected a status or update request with a tool ID.");
			}
			if (request.Operation == "status" && _refreshState.IsRefreshing)
			{
				return new ToolUpdateResponse(true, "refreshing", "Toolbox is refreshing the catalog.", request.ToolId);
			}
			lock (_workerThreadLockObject)
			{
				if (!_items.TryGetValue(new ToolId(request.ToolId), out Item? item))
				{
					return new ToolUpdateResponse(false, "not_found", "Tool is not in the Toolbox catalog.", request.ToolId);
				}
				ItemState state = item._state;
				bool busy = item._deploymentTask is { IsCompleted: false } || state.Pending is { Failed: false };
				bool available = state.Current != null && state.LatestMarketplace is { IsCached: false }
					&& !state.LifecycleTransitionBlocked
					&& state.LatestMarketplace.Id != state.Current.Id && !HasObservedLatestVersion(state)
					&& String.IsNullOrWhiteSpace(state.LifecycleError) && String.IsNullOrWhiteSpace(state.MarketplaceRefreshError) && !busy;
				string? installBlockReason = GetFirstInstallBlockReason(item, busy);
				ToolUpdateResponse status = new ToolUpdateResponse(true, busy ? "busy" : "ready", "Toolbox catalog status.",
					request.ToolId, state.ObservedVersion ?? state.Current?.Version, state.LatestMarketplace?.Version,
					state.LatestMarketplace?.Id.ToString(), available, installBlockReason == null, installBlockReason);
				if (request.Operation == "status")
				{
					if (!String.IsNullOrWhiteSpace(state.MarketplaceRefreshError))
					{
						return status with { Ok = false, State = "unavailable", Message = state.MarketplaceRefreshError };
					}
					return status;
				}
				if (!available || request.DeploymentId != status.DeploymentId)
				{
					return status with { Ok = false, State = "unavailable", Message = "The requested update is no longer available. Refresh Toolbox and try again." };
				}
				bool managedPortable = IsInstalledManagedPortable(state);
				// Keep fresh installs and externally owned updates on their existing paths.
				if (!_isWindows() || !(managedPortable || (state.IsManifestMsi && state.HasValidManifestMsiPolicy && state.CurrentMsiManualInstall)))
				{
					return status with { Ok = false, State = "unsupported", Message = "Deferred updates require an installed Windows managed application ZIP or manifest MSI with manualInstall enabled." };
				}
				if (request.WaitPids == null || request.WaitPids.Length == 0 || request.WaitPids.Length > 64
					|| request.WaitPids.Any(id => id <= 0 || id == Environment.ProcessId))
				{
					return status with { Ok = false, State = "invalid_request", Message = "Supply application process IDs to wait for before updating." };
				}
				if (IsMsiLifecycleBlocked(state) || !TryBeginMsiLifecycleOperation(item))
				{
					return status with { Ok = false, State = "blocked", Message = "Resolve the MSI lifecycle error in Toolbox first." };
				}
				string? managedRoot = null;
				if (UsesManagedRoot(item) && !TryGetPersistedManagedRoot(item, requireWritable: true, out managedRoot, out string? error))
				{
					return status with { Ok = false, State = "blocked", Message = error ?? "The managed tools folder is unavailable." };
				}

				IToolUpdateProcessWait processWait;
				try
				{
					processWait = (createProcessWait ?? (ids => new ToolUpdateProcessWait(ids)))(request.WaitPids);
				}
				catch (Win32Exception exception)
				{
					_logger.LogWarning(exception, "Could not capture application processes {ProcessIds} for tool {ToolId}", request.WaitPids, item.Id);
					return exception.NativeErrorCode == 5
						? status with { Ok = false, State = "process_access_denied", Message = "Toolbox does not have permission to wait for an application process. No update was queued. Close the application's remaining processes, then request the update again." }
						: status with { Ok = false, State = "process_capture_failed", Message = "Toolbox could not capture the application processes. No update was queued. Check Toolbox logs before trying again." };
				}
				MarketplaceToolDeployment deployment = state.LatestMarketplace!;
				ToolDeploymentInfo deploymentInfo = new ToolDeploymentInfo(deployment.Id, deployment.Version);
				bool customRoot = !ManagedToolStorage.IsSamePath(managedRoot ?? _toolsDir.FullName, _toolsDir.FullName);
				PendingToolDeploymentInfo? previousPending = item._state.Pending;
				PendingToolDeploymentInfo waitingForExit = new PendingToolDeploymentInfo(false, "Waiting for application to exit...", deploymentInfo);
				try
				{
					UpdateStateAndNotify(item, current => current with { Pending = waitingForExit });
					item._deploymentTask = new DeploymentTask(deploymentInfo, CreateManagedActivity(item, deploymentInfo,
						ToolActivityKind.Update, ToolActivityOrigin.Application, async cancellationToken =>
					{
						using (processWait)
						{
							using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
							timeout.CancelAfter(exitTimeout ?? TimeSpan.FromMinutes(2));
							try
							{
								await processWait.WaitAsync(timeout.Token);
								if (managedPortable)
								{
									// The command launcher releases its lease just after its child exits.
									while (true)
									{
										using IDisposable? lease = ToolLaunchLease.TryAcquireMutation(LaunchDataDirectory, item.Id.ToString());
										if (lease != null)
										{
											break;
										}
										await Task.Delay(100, timeout.Token);
									}
								}
								cancellationToken.ThrowIfCancellationRequested();
							}
							catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
							{
								UpdateStateAndNotify(item, current => current with { Pending = new PendingToolDeploymentInfo(true,
									"Cancelled. No update was installed.", deploymentInfo) });
								_logger.LogInformation("Deferred update of tool {ToolId} was cancelled while waiting for application exit", item.Id);
								throw;
							}
							catch (OperationCanceledException) when (timeout.IsCancellationRequested)
							{
								MarkActivity(item, ToolActivityOutcome.Failed, ToolActivityReason.WaitTimedOut);
								UpdateStateAndNotify(item, current => current with { Pending = new PendingToolDeploymentInfo(true,
									"Application did not exit. No update was installed. Close it and retry.", deploymentInfo) });
								_logger.LogInformation("Deferred update of tool {ToolId} timed out waiting for application exit", item.Id);
								return;
							}
							catch (Exception exception)
							{
								MarkActivity(item, ToolActivityOutcome.Failed, ToolActivityReason.WaitFailed);
								UpdateStateAndNotify(item, current => current with { Pending = new PendingToolDeploymentInfo(true,
									"Unable to verify application exit. No update was installed. Check Toolbox logs and retry.", deploymentInfo, ShowLogLink: true) });
								_logger.LogWarning(exception, "Deferred update of tool {ToolId} could not wait for application exit", item.Id);
								return;
							}
							await UpdateMarketplaceDeploymentAsync(item, deployment, deploymentInfo, managedRoot, customRoot, null, requestedByMcp: false, isAutomaticUpdate: false, cancellationToken);
							// Validation can return before replacing the wait state. Preserve later MSI recovery states.
							UpdateStateAndNotify(item, current => ReferenceEquals(current.Pending, waitingForExit)
								? current with { Pending = waitingForExit with { Failed = true, Message = current.LifecycleError ?? "The update could not start. Check Toolbox and retry." } }
								: current);
						}
					}), item._deploymentTask, customRoot);
				}
				catch
				{
					try
					{
						UpdateStateAndNotify(item, current => ReferenceEquals(current.Pending, waitingForExit)
							? current with { Pending = previousPending }
							: current);
					}
					finally
					{
						processWait.Dispose();
					}
					throw;
				}
				return status with { State = "queued", Message = "Update queued. Installation will start after the supplied application processes exit.", UpdateAvailable = false };
			}
		}

		// Catalog eligibility only. Download, package and install-location validation still happen during installation.
		string? GetFirstInstallBlockReason(Item item, bool busy)
		{
			ItemState state = item._state;
			if (state.LifecycleTransitionBlocked)
			{
				return "The lifecycle owner changed. Confirm an explicit transition before changing the installation.";
			}
			if (busy || state.IsSaving)
			{
				return "Wait for the current Toolbox operation to finish.";
			}
			if (state.SaveRecovery != null || IsMsiLifecycleBlocked(state) || !String.IsNullOrWhiteSpace(state.LifecycleError))
			{
				return state.LifecycleError ?? "Resolve the tool's recovery state in Toolbox first.";
			}
			if (!String.IsNullOrWhiteSpace(state.MarketplaceRefreshError))
			{
				return state.MarketplaceRefreshError;
			}
			if (state.Current != null)
			{
				return "This tool is already installed in Toolbox.";
			}
			if (state.LatestMarketplace is not { IsCached: false }
				|| item.Id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
			{
				if (state.MarketplaceSource != null && _marketplaceRefreshErrors.TryGetValue(state.MarketplaceSource, out string? refreshError))
				{
					return refreshError;
				}
				return "No live installable deployment is available. Refresh the Toolbox catalog.";
			}
			return null;
		}
	}
}
