// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		readonly List<Task> _automaticHostUpdates = new List<Task>();

		static string? GetHostUpdateTarget(ItemState state)
			=> state.ExternalObservation?.LatestVersion ?? state.ExternalObservation?.Version;

		bool CanAutomaticallyUpdateHost(Item item)
		{
			ItemState state = item._state;
			return !_externalOperationsStopping && IsAutomaticUpdateEnabled(item)
				&& state.ToolOwnedIntegration is ToolOwnedIntegration integration && CreateToolOwnedInfo(state, integration).CanUpdate
				&& !NeedsExternalRetryConfirmation(state.ExternalOperation) && GetRuntimeStatus(state) is ToolRuntimeStatus.NotRunning or ToolRuntimeStatus.Running
				&& (state.ExternalOperation is not { Kind: ExternalToolOperationKind.Update, Status: ExternalToolOperationStatus.Failed } failed
					|| failed.UpdateTarget != GetHostUpdateTarget(state));
		}

		internal void QueueAutomaticHostUpdates()
		{
			lock (_workerThreadLockObject)
			{
				_automaticHostUpdates.RemoveAll(task => task.IsCompleted);
				foreach (Item item in _items.Values)
				{
					if (item._automaticHostUpdateTask is { IsCompleted: false } || !CanAutomaticallyUpdateHost(item))
					{
						continue;
					}
					Task task = Task.Run(() => UpdateHostAutomaticallyAsync(item));
					item._automaticHostUpdateTask = task;
					_automaticHostUpdates.Add(task);
				}
			}
		}

		async Task UpdateHostAutomaticallyAsync(Item item)
		{
			try
			{
				ExternalHostInstallPlan? plan = await PrepareHostInstallAsync(item, _externalOperationsShutdown.Token, isUpdate: true).ConfigureAwait(false);
				if (plan != null)
				{
					await RequestHostInstallAsync(item, plan, null, _externalOperationsShutdown.Token, isAutomaticUpdate: true).ConfigureAwait(false);
				}
			}
			catch (OperationCanceledException) when (_externalOperationsShutdown.IsCancellationRequested)
			{
			}
			catch (Exception)
			{
				_logger.LogWarning("The automatic host update could not be prepared. Review the tool's current status in Toolbox.");
			}
		}
	}
}
