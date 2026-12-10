// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		readonly Dictionary<ToolId, int> _preferenceSaveTargets = new Dictionary<ToolId, int>();
		readonly HashSet<Task> _preferenceSaves = new HashSet<Task>();
		readonly ToolUpdatesDeploySettings _toolUpdates;
		readonly Func<bool> _isToolboxUpdatePending;

		bool SupportsUpdatePreference(ToolId id, ItemState state)
			=> !id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase)
				&& state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync
				&& state.InvalidToolOwnedState == null
				&& (state.ToolOwnedIntegration == null || SupportsHostUpdates(state));

		bool SupportsHostUpdates(ItemState state)
			=> state.ToolOwnedIntegration?.ReadDescriptor() is { ContractVersion: 2, ExternalInstallation.AdapterId: string adapterId } descriptor
				&& _externalHostAdapters?.SupportsUpdates(adapterId, descriptor.Platform) == true;

		string? GetAutoUpdatePolicyReason(ToolId id, ItemState state)
		{
			if (!_toolUpdates.AutoUpdateEnabled)
			{
				return "Automatic updates are disabled by deployment policy.";
			}
			bool approved = _toolUpdates.AutoUpdateAllowed != null
				&& (_toolUpdates.AutoUpdateAllowed.TryGetValue(id.ToString(), out bool allowed) ? allowed : state.ToolOwnedIntegration == null);
			if (!approved)
			{
				return "This tool's update source is not approved for automatic updates.";
			}
			// Only automatic updates wait for the restart. The user can still update a tool by hand.
			return _isToolboxUpdatePending() ? "Automatic updates are paused until Unreal Toolbox restarts to install its own update." : null;
		}

		partial void BlockAutomaticUpdate(ToolId id, ref bool blocked);

		bool IsAutomaticUpdateEnabled(Item item)
		{
			bool blocked = false;
			BlockAutomaticUpdate(item.Id, ref blocked);
			return !blocked && item._state.InvalidToolOwnedState == null && GetAutoUpdatePolicyReason(item.Id, item._state) == null
				&& (item._state.ToolOwnedIntegration == null || SupportsHostUpdates(item._state))
				&& (SupportsUpdatePreference(item.Id, item._state) ? item._state.AutoUpdateOverride ?? _autoUpdate : _autoUpdate);
		}

		bool? ReadAutoUpdateOverride(JsonItemState item)
		{
			if (item.AutoUpdateOverride is not JsonElement value || value.ValueKind == JsonValueKind.Null)
			{
				return null;
			}
			if (value.ValueKind is JsonValueKind.True or JsonValueKind.False)
			{
				return value.GetBoolean();
			}
			_logger.LogWarning("Ignoring an invalid automatic update preference for {ToolId}", item.Id);
			return null;
		}

		public Task SetAutoUpdateOverrideAsync(ToolId id, bool? value, CancellationToken cancellationToken = default)
		{
			TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			lock (_lifecycleLockObject)
			{
				lock (_workerThreadLockObject)
				{
					if (_projectContextRefreshStopping)
					{
						return Task.FromException(new InvalidOperationException("Toolbox is shutting down."));
					}
					if (!_items.TryGetValue(id, out Item? item) || !SupportsUpdatePreference(id, item._state))
					{
						return Task.FromException(new NotSupportedException("This tool does not support automatic update preferences."));
					}
					_preferenceSaveTargets[id] = _preferenceSaveTargets.GetValueOrDefault(id) + 1;
					_preferenceSaves.Add(completion.Task);
				}
			}
			_ = SaveUpdatePreferenceAsync(id, value, completion, cancellationToken);
			return completion.Task;
		}

		async Task SaveUpdatePreferenceAsync(ToolId id, bool? value, TaskCompletionSource completion, CancellationToken cancellationToken)
		{
			bool ownsWriteGate = false;
			try
			{
				await _stateWriteSemaphore.WaitAsync(cancellationToken).ConfigureAwait(false);
				ownsWriteGate = true;
				cancellationToken.ThrowIfCancellationRequested();
				Dictionary<ToolId, ExternalToolOperation>? externalActivity = _activity == null ? null : new Dictionary<ToolId, ExternalToolOperation>();
				byte[] data = GetStateData(preferenceToolId: id, preference: value, externalActivity: externalActivity);
				// A primary replacement is the commit boundary. Cancellation cannot roll back this phase.
				await _stateWriter(_configFile, data, CancellationToken.None).ConfigureAwait(false);
				lock (_workerThreadLockObject)
				{
					Item item = _items[id];
					item._state = item._state with { AutoUpdateOverride = value };
				}
				if (externalActivity != null)
				{
					RecordCommittedExternalActivity(externalActivity);
				}
				PostMainThreadUpdate();
				completion.TrySetResult();
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				completion.TrySetCanceled(cancellationToken);
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to save automatic update preference for {ToolId}", id);
				completion.TrySetException(exception);
			}
			finally
			{
				if (ownsWriteGate)
				{
					_stateWriteSemaphore.Release();
				}
				lock (_workerThreadLockObject)
				{
					if (--_preferenceSaveTargets[id] == 0)
					{
						_preferenceSaveTargets.Remove(id);
					}
					_preferenceSaves.Remove(completion.Task);
				}
			}
		}

		async Task DrainUpdatePreferenceSavesAsync()
		{
			Task[] pending;
			lock (_workerThreadLockObject)
			{
				pending = _preferenceSaves.ToArray();
			}
			try
			{
				await Task.WhenAll(pending).ConfigureAwait(false);
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Automatic update preference saves finished with errors during shutdown");
			}
		}
	}
}
