// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using DesktopNotifications;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	sealed record ToolboxNotificationAction(string Id, string Label, Func<CancellationToken, Task> ExecuteAsync);

	interface IToolboxActionableNotifications
	{
		Task<bool> ShowActionableNotificationAsync(string key, string title, string body, IReadOnlyList<ToolboxNotificationAction> actions, Func<CancellationToken, Task> openAsync, DateTimeOffset? expiresAtUtc = null, CancellationToken cancellationToken = default);
		void InvalidateActionableNotification(string key);
	}

	partial class ToolboxNotificationManager : IToolboxActionableNotifications
	{
		// DesktopNotifications.Windows normalizes a toast body click to this action ID.
		internal const string ActionableOpenActionId = "default";

		readonly Dictionary<string, ActionableNotificationRegistration> _actionableNotificationsByKey = new Dictionary<string, ActionableNotificationRegistration>(StringComparer.Ordinal);
		readonly Dictionary<Notification, ActionableNotificationRegistration> _actionableNotifications = new Dictionary<Notification, ActionableNotificationRegistration>(ReferenceEqualityComparer.Instance);
		readonly List<Task> _actionableNotificationOperations = new List<Task>();
		ActionableNotificationBackend? _actionablePlatformManager;

		sealed class ActionableNotificationRegistration
		{
			public required string Key { get; init; }
			public required Notification Notification { get; init; }
			public required Dictionary<string, Func<CancellationToken, Task>> Actions { get; init; }
			public required Func<CancellationToken, Task> OpenAsync { get; init; }
			public required CancellationTokenSource CancellationSource { get; init; }
			public required TimeProvider TimeProvider { get; init; }
			public required DateTimeOffset? ExpiresAtUtc { get; init; }
			public Func<Notification, Task>? HideNotificationAsync { get; init; }
			public TaskCompletionSource DisplayFinished { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public CancellationTokenRegistration CancellationRegistration { get; set; }
			public Task CallbackTask { get; set; } = Task.CompletedTask;
			public bool Retired { get; set; }
		}

		public Task<bool> ShowActionableNotificationAsync(string key, string title, string body, IReadOnlyList<ToolboxNotificationAction> actions, Func<CancellationToken, Task> openAsync, DateTimeOffset? expiresAtUtc = null, CancellationToken cancellationToken = default)
		{
			lock (_updateNotificationLock)
			{
				ActionableNotificationBackend? platformManager = _actionablePlatformManager;
				return platformManager == null || _disposing
					? Task.FromResult(false)
					: ShowActionableNotificationAsync(key, title, body, actions, openAsync, platformManager.ShowNotification, platformManager.HideNotification, expiresAtUtc, cancellationToken: cancellationToken);
			}
		}

		internal Task<bool> ShowActionableNotificationAsync(string key, string title, string body, IReadOnlyList<ToolboxNotificationAction> actions, Func<CancellationToken, Task> openAsync, Func<Notification, DateTimeOffset?, Task> showNotification, Func<Notification, Task>? hideNotification = null, DateTimeOffset? expiresAtUtc = null, TimeProvider? timeProvider = null, CancellationToken cancellationToken = default)
		{
			ArgumentException.ThrowIfNullOrEmpty(key);
			ArgumentNullException.ThrowIfNull(title);
			ArgumentNullException.ThrowIfNull(body);
			ArgumentNullException.ThrowIfNull(actions);
			ArgumentNullException.ThrowIfNull(openAsync);
			ArgumentNullException.ThrowIfNull(showNotification);
			if (actions.Count > 3)
			{
				throw new ArgumentException("A notification supports at most three actions.", nameof(actions));
			}

			Notification notification = new Notification { Title = title, Body = body };
			Dictionary<string, Func<CancellationToken, Task>> callbacks = new Dictionary<string, Func<CancellationToken, Task>>(StringComparer.Ordinal);
			foreach (ToolboxNotificationAction action in actions)
			{
				ArgumentNullException.ThrowIfNull(action);
				ArgumentNullException.ThrowIfNull(action.Id);
				ArgumentNullException.ThrowIfNull(action.Label);
				ArgumentNullException.ThrowIfNull(action.ExecuteAsync);
				// Platform IDs must not collide with the body activation ID or expose caller IDs.
				string platformActionId = Guid.NewGuid().ToString("N");
				notification.Buttons.Add((action.Label, platformActionId));
				callbacks.Add(platformActionId, action.ExecuteAsync);
			}

			lock (_updateNotificationLock)
			{
				if (_disposing)
				{
					return Task.FromResult(false);
				}
				cancellationToken.ThrowIfCancellationRequested();
				TimeProvider clock = timeProvider ?? TimeProvider.System;
				if (expiresAtUtc <= clock.GetUtcNow())
				{
					return Task.FromResult(false);
				}
				if (_actionableNotificationsByKey.TryGetValue(key, out ActionableNotificationRegistration? previous))
				{
					RetireActionableNotification(previous, hideNotification: true);
				}

				ActionableNotificationRegistration registration = new ActionableNotificationRegistration
				{
					Key = key,
					Notification = notification,
					Actions = callbacks,
					OpenAsync = openAsync,
					CancellationSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken),
					TimeProvider = clock,
					ExpiresAtUtc = expiresAtUtc,
					HideNotificationAsync = hideNotification
				};
				_actionableNotificationsByKey.Add(key, registration);
				_actionableNotifications.Add(notification, registration);
				registration.CancellationRegistration = registration.CancellationSource.Token.Register(() =>
				{
					lock (_updateNotificationLock)
					{
						RetireActionableNotification(registration, hideNotification: true);
					}
				});
				Task<bool> displayTask = DisplayActionableNotificationAsync(registration, showNotification);
				TrackActionableNotificationOperation(displayTask);
				return displayTask;
			}
		}

		public void InvalidateActionableNotification(string key)
		{
			lock (_updateNotificationLock)
			{
				if (_actionableNotificationsByKey.TryGetValue(key, out ActionableNotificationRegistration? registration))
				{
					RetireActionableNotification(registration, hideNotification: true);
				}
			}
		}

		async Task<bool> DisplayActionableNotificationAsync(ActionableNotificationRegistration registration, Func<Notification, DateTimeOffset?, Task> showNotification)
		{
			try
			{
				registration.CancellationSource.Token.ThrowIfCancellationRequested();
				await showNotification(registration.Notification, registration.ExpiresAtUtc);
				registration.CancellationSource.Token.ThrowIfCancellationRequested();
				return true;
			}
			catch (OperationCanceledException)
			{
				lock (_updateNotificationLock)
				{
					RetireActionableNotification(registration, hideNotification: true);
				}
				throw;
			}
			catch (Exception ex)
			{
				lock (_updateNotificationLock)
				{
					RetireActionableNotification(registration, hideNotification: true);
				}
				_logger.LogWarning(ex, "Unable to display an actionable notification");
				return false;
			}
			finally
			{
				registration.DisplayFinished.TrySetResult();
			}
		}

		internal void HandleActionableNotificationActivation(Notification notification, string? actionId)
		{
			if (String.IsNullOrEmpty(actionId))
			{
				return;
			}
			lock (_updateNotificationLock)
			{
				if (!_actionableNotifications.TryGetValue(notification, out ActionableNotificationRegistration? registration))
				{
					return;
				}
				if (_disposing || registration.CancellationSource.IsCancellationRequested || registration.ExpiresAtUtc <= registration.TimeProvider.GetUtcNow())
				{
					RetireActionableNotification(registration, hideNotification: true);
					return;
				}
				Func<CancellationToken, Task>? callback = null;
				if (String.Equals(actionId, ActionableOpenActionId, StringComparison.Ordinal))
				{
					callback = registration.OpenAsync;
				}
				else if (!registration.Actions.TryGetValue(actionId, out callback))
				{
					return;
				}
				_actionableNotifications.Remove(notification);
				registration.CallbackTask = Task.Run(() => ExecuteActionableNotificationCallbackAsync(registration, callback));
				TrackActionableNotificationOperation(registration.CallbackTask);
			}
		}

		internal void HandleActionableNotificationDismissal(Notification notification)
		{
			lock (_updateNotificationLock)
			{
				if (_actionableNotifications.TryGetValue(notification, out ActionableNotificationRegistration? registration))
				{
					RetireActionableNotification(registration, hideNotification: false);
				}
			}
		}

		async Task ExecuteActionableNotificationCallbackAsync(ActionableNotificationRegistration registration, Func<CancellationToken, Task> callback)
		{
			try
			{
				CancellationToken callbackCancellationToken;
				lock (_updateNotificationLock)
				{
					if (registration.Retired || _disposing || registration.CancellationSource.IsCancellationRequested || registration.ExpiresAtUtc <= registration.TimeProvider.GetUtcNow())
					{
						return;
					}
					callbackCancellationToken = registration.CancellationSource.Token;
				}
				callbackCancellationToken.ThrowIfCancellationRequested();
				await callback(callbackCancellationToken);
			}
			catch (OperationCanceledException) when (registration.CancellationSource.IsCancellationRequested)
			{
				// Invalidation and normal shutdown cancel outstanding callbacks.
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to complete an actionable notification callback");
			}
			finally
			{
				lock (_updateNotificationLock)
				{
					RetireActionableNotification(registration, hideNotification: true);
				}
			}
		}

		// The caller holds _updateNotificationLock. Removal precedes cancellation or OS work.
		void RetireActionableNotification(ActionableNotificationRegistration registration, bool hideNotification)
		{
			if (registration.Retired)
			{
				return;
			}
			registration.Retired = true;
			_actionableNotifications.Remove(registration.Notification);
			_actionableNotificationsByKey.Remove(registration.Key);
			Task cancellationTask = registration.CancellationSource.CancelAsync();
			Task retirementTask = Task.Run(async () =>
			{
				try
				{
					await registration.DisplayFinished.Task;
					try
					{
						if (hideNotification && registration.HideNotificationAsync != null)
						{
							await registration.HideNotificationAsync(registration.Notification);
						}
					}
					catch (OperationCanceledException)
					{
						_logger.LogDebug("Closing an actionable notification was canceled");
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Unable to close an actionable notification");
					}
					await Task.WhenAll(cancellationTask, registration.CallbackTask);
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to cancel an actionable notification callback");
				}
				finally
				{
					await registration.CancellationRegistration.DisposeAsync();
					registration.CancellationSource.Dispose();
				}
			});
			TrackActionableNotificationOperation(retirementTask);
		}

		void TrackActionableNotificationOperation(Task operation)
		{
			_actionableNotificationOperations.RemoveAll(task => task.IsCompleted);
			_actionableNotificationOperations.Add(operation);
		}
	}
}
