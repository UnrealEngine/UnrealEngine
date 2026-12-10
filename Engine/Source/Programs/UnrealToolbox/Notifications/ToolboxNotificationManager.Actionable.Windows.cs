// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Notification = DesktopNotifications.Notification;
using Microsoft.Extensions.Logging;
// The TPS dependency audit omits the Windows SDK API contract required by this native leaf.
#if WINDOWS10_0_17763_0_OR_GREATER
using Microsoft.Toolkit.Uwp.Notifications;
using Windows.UI.Notifications;
#endif

namespace UnrealToolbox
{
	sealed record ActionableToast(Notification Notification, string Tag, string Group, string BodyArgument,
		IReadOnlyList<(string Label, string Argument)> Actions, DateTimeOffset? ExpiresAtUtc);

	enum ActionableToastDismissalReason
	{
		UserCanceled,
		TimedOut,
		ApplicationHidden,
	}

	interface IActionableToastPlatform : IDisposable
	{
		event Action<string>? Activated;
		event Action<ActionableToast, ActionableToastDismissalReason>? Dismissed;
		event Action<ActionableToast, Exception>? Failed;
		void Show(ActionableToast toast);
		// Stops admission and consumes captured failures without doing native removal work.
		bool StopFailureNotifications(ActionableToast toast);
		void Remove(ActionableToast toast);
	}

	/// <summary>Keeps actionable routing alive in Action Center and scopes removal to one native toast.</summary>
	sealed class ActionableNotificationBackend : IDisposable
	{
		readonly object _lockObject = new object();
		readonly IActionableToastPlatform _platform;
		readonly Action<Notification, string> _activated;
		readonly Action<Notification> _dismissed;
		readonly ILogger _logger;
		readonly Dictionary<Notification, ActionableToast> _toasts = new Dictionary<Notification, ActionableToast>(ReferenceEqualityComparer.Instance);
		readonly Dictionary<string, (Notification Notification, string ActionId)> _routes = new Dictionary<string, (Notification Notification, string ActionId)>(StringComparer.Ordinal);
		readonly HashSet<Notification> _pendingFailures = new HashSet<Notification>(ReferenceEqualityComparer.Instance);
		bool _disposed;

		public ActionableNotificationBackend(IActionableToastPlatform platform, Action<Notification, string> activated, Action<Notification> dismissed, ILogger logger)
		{
			_platform = platform;
			_activated = activated;
			_dismissed = dismissed;
			_logger = logger;
			_platform.Activated += OnActivated;
			// Native dismissal describes a banner disappearing, not authoritative request state.
			// Retain routing until the owner retires the notice or an activation consumes it.
			_platform.Failed += OnFailed;
		}

		public static ActionableNotificationBackend? CreateWindows(Action<Notification, string> activated, Action<Notification> dismissed, ILogger logger)
		{
			if (!OperatingSystem.IsWindows())
			{
				return null;
			}
#if WINDOWS10_0_17763_0_OR_GREATER
			return new ActionableNotificationBackend(new WindowsActionableToastPlatform(), activated, dismissed, logger);
#else
			return null;
#endif
		}

		public Task ShowNotification(Notification notification, DateTimeOffset? expiresAtUtc)
		{
			ActionableToast toast;
			lock (_lockObject)
			{
				ObjectDisposedException.ThrowIf(_disposed, this);
				List<(string Label, string Argument)> actions = new List<(string Label, string Argument)>();
				foreach ((string label, string actionId) in notification.Buttons)
				{
					string argument = Guid.NewGuid().ToString("N");
					actions.Add((label, argument));
					_routes.Add(argument, (notification, actionId));
				}
				string bodyArgument = Guid.NewGuid().ToString("N");
				_routes.Add(bodyArgument, (notification, ToolboxNotificationManager.ActionableOpenActionId));
				// Both identifiers fit the Windows 16-character limit and contain no caller keys.
				toast = new ActionableToast(notification, Guid.NewGuid().ToString("N")[..16], "toolbox-actions", bodyArgument, actions, expiresAtUtc);
				_toasts.Add(notification, toast);
			}
			try
			{
				_platform.Show(toast);
				return Task.CompletedTask;
			}
			catch
			{
				RemoveRegistration(toast);
				TryConsumeFailure(notification);
				RemoveNativeToast(toast);
				throw;
			}
		}

		public Task HideNotification(Notification notification)
		{
			return HideNotification(notification, Task.CompletedTask, out _);
		}

		internal Task HideNotification(Notification notification, Task displayFinished, out bool displayFailed)
		{
			ActionableToast? toast;
			bool remove;
			lock (_lockObject)
			{
				_toasts.TryGetValue(notification, out toast);
				remove = toast != null && RemoveRegistration(toast);
				displayFailed = _pendingFailures.Remove(notification);
			}
			if (toast != null && remove)
			{
				return Task.Run(async () =>
				{
					await displayFinished;
					RemoveNativeToast(toast);
				});
			}
			return Task.CompletedTask;
		}

		void OnActivated(string argument)
		{
			(Notification Notification, string ActionId) route;
			lock (_lockObject)
			{
				if (_disposed || !_routes.TryGetValue(argument, out route))
				{
					return;
				}
			}
			_activated(route.Notification, route.ActionId);
		}

		void OnFailed(ActionableToast toast, Exception exception)
		{
			_logger.LogWarning(exception, "Windows rejected an actionable notification");
			if (RemoveRegistration(toast, recordFailure: true))
			{
				RemoveNativeToast(toast);
				try
				{
					_dismissed(toast.Notification);
				}
				finally
				{
					TryConsumeFailure(toast.Notification);
				}
			}
		}

		internal bool TryConsumeFailure(Notification notification)
		{
			lock (_lockObject)
			{
				return _pendingFailures.Remove(notification);
			}
		}

		bool RemoveRegistration(ActionableToast toast, bool recordFailure = false)
		{
			lock (_lockObject)
			{
				if (!_toasts.Remove(toast.Notification))
				{
					return false;
				}
				bool nativeFailure = _platform.StopFailureNotifications(toast);
				if (recordFailure || nativeFailure)
				{
					_pendingFailures.Add(toast.Notification);
				}
				_routes.Remove(toast.BodyArgument);
				foreach ((string _, string argument) in toast.Actions)
				{
					_routes.Remove(argument);
				}
				return true;
			}
		}

		void RemoveNativeToast(ActionableToast toast)
		{
			try
			{
				_platform.Remove(toast);
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to remove an actionable notification from Windows");
			}
		}

		public void Dispose()
		{
			ActionableToast[] toasts;
			lock (_lockObject)
			{
				if (_disposed)
				{
					return;
				}
				_disposed = true;
				toasts = _toasts.Values.ToArray();
				_toasts.Clear();
				_routes.Clear();
				_pendingFailures.Clear();
			}
			_platform.Activated -= OnActivated;
			_platform.Failed -= OnFailed;
			foreach (ActionableToast toast in toasts)
			{
				RemoveNativeToast(toast);
			}
			try
			{
				_platform.Dispose();
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to release the actionable notification platform");
			}
		}
	}

#if WINDOWS10_0_17763_0_OR_GREATER
	/// <summary>The Windows-only leaf uses the existing Toolkit identity without changing generic notifications.</summary>
	sealed class WindowsActionableToastPlatform : IActionableToastPlatform
	{
		readonly object _lockObject = new object();
		readonly ToastNotifierCompat _notifier = ToastNotificationManagerCompat.CreateToastNotifier();
		readonly Dictionary<ActionableToast, ToastNotification> _toasts = new Dictionary<ActionableToast, ToastNotification>();
		readonly Dictionary<ToastNotification, ActionableToast> _contents = new Dictionary<ToastNotification, ActionableToast>();
		readonly HashSet<ActionableToast> _pendingFailures = new HashSet<ActionableToast>();

		public event Action<string>? Activated;
		public event Action<ActionableToast, ActionableToastDismissalReason>? Dismissed;
		public event Action<ActionableToast, Exception>? Failed;

		public WindowsActionableToastPlatform()
		{
			ToastNotificationManagerCompat.OnActivated += OnActivated;
		}

		public void Show(ActionableToast content)
		{
			ToastContentBuilder builder = new ToastContentBuilder().AddText(content.Notification.Title ?? String.Empty).AddText(content.Notification.Body ?? String.Empty)
				.AddToastActivationInfo(content.BodyArgument, ToastActivationType.Foreground);
			foreach ((string label, string argument) in content.Actions)
			{
				builder.AddButton(label, ToastActivationType.Foreground, argument);
			}
			ToastNotification toast = new ToastNotification(builder.GetXml())
			{
				Tag = content.Tag,
				Group = content.Group,
				ExpirationTime = content.ExpiresAtUtc,
			};
			toast.Dismissed += OnDismissed;
			toast.Failed += OnFailed;
			lock (_lockObject)
			{
				_toasts.Add(content, toast);
				_contents.Add(toast, content);
			}
			_notifier.Show(toast);
		}

		public bool StopFailureNotifications(ActionableToast content)
		{
			lock (_lockObject)
			{
				if (_toasts.TryGetValue(content, out ToastNotification? toast))
				{
					_contents.Remove(toast);
				}
				return _pendingFailures.Remove(content);
			}
		}

		public void Remove(ActionableToast content)
		{
			ToastNotification? toast;
			lock (_lockObject)
			{
				if (_toasts.Remove(content, out toast))
				{
					_contents.Remove(toast);
				}
				_pendingFailures.Remove(content);
			}
			try
			{
				if (toast != null)
				{
					toast.Dismissed -= OnDismissed;
					toast.Failed -= OnFailed;
					_notifier.Hide(toast);
				}
			}
			finally
			{
				// Hide alone leaves the toast in Action Center. Remove only this explicit pair.
				ToastNotificationManagerCompat.History.Remove(content.Tag, content.Group);
			}
		}

		void OnActivated(ToastNotificationActivatedEventArgsCompat args) => Activated?.Invoke(args.Argument);

		void OnDismissed(ToastNotification toast, ToastDismissedEventArgs args)
		{
			ActionableToast? content;
			lock (_lockObject)
			{
				_contents.TryGetValue(toast, out content);
			}
			if (content != null)
			{
				ActionableToastDismissalReason reason = args.Reason switch
				{
					ToastDismissalReason.UserCanceled => ActionableToastDismissalReason.UserCanceled,
					ToastDismissalReason.TimedOut => ActionableToastDismissalReason.TimedOut,
					_ => ActionableToastDismissalReason.ApplicationHidden,
				};
				Dismissed?.Invoke(content, reason);
			}
		}

		void OnFailed(ToastNotification toast, ToastFailedEventArgs args)
		{
			ActionableToast? content;
			lock (_lockObject)
			{
				_contents.TryGetValue(toast, out content);
				if (content != null)
				{
					// Retirement can consume this evidence before the backend callback runs.
					_pendingFailures.Add(content);
				}
			}
			if (content != null)
			{
				Failed?.Invoke(content, args.ErrorCode);
			}
		}

		public void Dispose()
		{
			ToastNotificationManagerCompat.OnActivated -= OnActivated;
			lock (_lockObject)
			{
				foreach (ToastNotification toast in _toasts.Values)
				{
					toast.Dismissed -= OnDismissed;
					toast.Failed -= OnFailed;
				}
				_toasts.Clear();
				_contents.Clear();
				_pendingFailures.Clear();
			}
		}
	}
#endif
}
