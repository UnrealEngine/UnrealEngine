// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using System.Runtime.InteropServices;
using DesktopNotifications;
using DesktopNotifications.Windows;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// A tool notification
	/// </summary>
	class ToolboxNotification
	{
		/// <summary>
		/// The title to display
		/// </summary>
		public string Title { get; }

		/// <summary>
		/// The body of the notification
		/// </summary>
		public string Body { get; }

		/// <summary>
		/// Whether to force the notification regardless of delta time
		/// </summary>
		public bool Force { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="title"></param>
		/// <param name="body"></param>
		/// <param name="force"></param>
		public ToolboxNotification(string title, string body, bool force = false)
		{
			Title = title;
			Body = body;
			Force = force;
		}		
	}

	/// <summary>
	/// Toolbox notification manager implementation
	/// </summary>
	partial class ToolboxNotificationManager : IAsyncDisposable
	{
		// WPN_E_PLATFORM_UNAVAILABLE from the Windows SDK winerror.h.
		const int WindowsNotificationPlatformUnavailableHResult = unchecked((int)0x803E0105);

		internal const string UpdateRestartActionId = "toolbox-update-restart";
		internal const string UpdateLaterActionId = "toolbox-update-later";

		private INotificationManager? _platformManager;
		readonly object _updateNotificationLock = new object();
		readonly Dictionary<Notification, Action> _updateRestartRequests = new Dictionary<Notification, Action>(ReferenceEqualityComparer.Instance);
		readonly Dictionary<Notification, (string Key, string ToolName, ToolNotice Notice, Task<bool> DisplayFinished)> _toolNoticeOpenRequests = new Dictionary<Notification, (string Key, string ToolName, ToolNotice Notice, Task<bool> DisplayFinished)>(ReferenceEqualityComparer.Instance);
		readonly Dictionary<Notification, Action> _toolNoticeDisplayFailures = new Dictionary<Notification, Action>(ReferenceEqualityComparer.Instance);
		readonly List<Task<bool>> _updateNotificationOperations = new List<Task<bool>>();
		bool _disposing;

		public event Action<string, ToolNotice>? OnToolNoticeActivated;

		readonly ILogger<ToolboxNotificationManager> _logger;
		private static readonly object s_lock = new object();

		private static List<ToolboxNotification> s_notifications = new List<ToolboxNotification>();
		readonly BackgroundTask _backgroundTask;

		// spam prevention
		DateTime? _lastNotificationTime;
		string? _lastTitle;
		string? _lastBody;

		[DllImport("shell32.dll", SetLastError = true)]
		private static extern void SetCurrentProcessExplicitAppUserModelID([MarshalAs(UnmanagedType.LPWStr)] string appId);

		public ToolboxNotificationManager(ILogger<ToolboxNotificationManager> logger)
		{
			_logger = logger;
			_backgroundTask = new BackgroundTask(PostNotificationsAsync);
		}

		async Task PostNotificationsAsync(CancellationToken cancellationToken)
		{
			for (; ; )
			{
				try
				{
					List<ToolboxNotification>? notifications = null;
					lock (s_lock)
					{
						if (s_notifications.Count > 0)
						{
							notifications = s_notifications;
							s_notifications = new List<ToolboxNotification>();
						}	
					}

					if (notifications != null && notifications.Count > 0)
					{
						notifications.Reverse();
						ShowNotification(notifications[0].Title, notifications[0].Body, notifications[0].Force);
					}
				}
				catch (OperationCanceledException)
				{
					throw;
				}
				catch (Exception)
				{
					
				}

				await Task.Delay(TimeSpan.FromSeconds(1.0), cancellationToken);
			}
		}

		public void Start()
		{
			Start(OperatingSystem.IsWindows());
		}

		internal bool Start(bool isWindows)
		{
			return Start(isWindows, CreateWindowsNotificationManager,
				() => ActionableNotificationBackend.CreateWindows(HandleActionableNotificationActivation, HandleNativeToolNoticeFailure, _logger));
		}

		internal bool Start(bool isWindows, Func<INotificationManager> createPlatformManager, Func<ActionableNotificationBackend?> createActionablePlatformManager)
		{
			if (!isWindows)
			{
				_logger.LogInformation("Desktop notifications are disabled because this host is not Windows.");
				return false;
			}

			INotificationManager? platformManager = null;
			ActionableNotificationBackend? actionablePlatformManager;
			bool initialized = false;
			try
			{
				platformManager = createPlatformManager();
				platformManager.Initialize().GetAwaiter().GetResult();
				actionablePlatformManager = createActionablePlatformManager();
				initialized = true;
			}
			catch (COMException exception) when (exception.HResult == WindowsNotificationPlatformUnavailableHResult)
			{
				_logger.LogWarning(exception, "Unable to start desktop notifications because the Windows notification platform is unavailable");
				return false;
			}
			finally
			{
				if (!initialized)
				{
					platformManager?.Dispose();
				}
			}

			platformManager.NotificationActivated += OnNotificationActivated;
			platformManager.NotificationDismissed += OnNotificationDismissed;
			lock (_updateNotificationLock)
			{
				_platformManager = platformManager;
				_actionablePlatformManager = actionablePlatformManager;
			}

			_backgroundTask.Start();
			return true;
		}

		static INotificationManager CreateWindowsNotificationManager()
		{
			// WindowsApplicationContext.FromCurrentProcess() has side effects of creating start menu items, and changing the app user model id to the executing assembly, which can be dotnet.exe
			// WindowsApplicationContext context = WindowsApplicationContext.FromCurrentProcess();
			WindowsApplicationContext? context = Activator.CreateInstance(type: typeof(WindowsApplicationContext), bindingAttr: BindingFlags.Instance | BindingFlags.NonPublic, binder: null, args: new object[] { "Unreal Toolbox", "Unreal Toolbox" }, culture: null) as WindowsApplicationContext;
			SetCurrentProcessExplicitAppUserModelID("Unreal Toolbox");
			return new WindowsNotificationManager(context);
		}

		internal Task WaitForActionableNotificationOperationsAsync()
		{
			Task[] operations;
			lock (_updateNotificationLock)
			{
				operations = _actionableNotificationOperations.ToArray();
			}
			return Task.WhenAll(operations);
		}

		public async ValueTask DisposeAsync()
		{
			Task<bool>[] updateNotificationOperations;
			Task[] actionableNotificationOperations;
			lock (_updateNotificationLock)
			{
				_disposing = true;
				foreach (string key in _toolNoticeOpenRequests.Values.Select(request => request.Key).Distinct(StringComparer.Ordinal).ToArray())
				{
					InvalidateToolNotice(key);
				}
				foreach (ActionableNotificationRegistration registration in _actionableNotificationsByKey.Values.ToArray())
				{
					RetireActionableNotification(registration, hideNotification: true);
				}
				updateNotificationOperations = _updateNotificationOperations.ToArray();
				actionableNotificationOperations = _actionableNotificationOperations.ToArray();
			}

			try
			{
				await Task.WhenAll(_backgroundTask.DisposeAsync().AsTask(), Task.WhenAll(updateNotificationOperations), Task.WhenAll(actionableNotificationOperations));
			}
			catch (OperationCanceledException)
			{
				// Display callers still observe cancellation, but it must not abort shutdown.
				_logger.LogDebug("Notification display was canceled during shutdown");
			}
			finally
			{
				INotificationManager? platformManager;
				ActionableNotificationBackend? actionablePlatformManager;
				lock (_updateNotificationLock)
				{
					_updateRestartRequests.Clear();
					_toolNoticeOpenRequests.Clear();
					_toolNoticeDisplayFailures.Clear();
					OnToolNoticeActivated = null;
					platformManager = _platformManager;
					_platformManager = null;
					actionablePlatformManager = _actionablePlatformManager;
					_actionablePlatformManager = null;
				}
				actionablePlatformManager?.Dispose();
				if (platformManager != null)
				{
					platformManager.NotificationActivated -= OnNotificationActivated;
					platformManager.NotificationDismissed -= OnNotificationDismissed;
					platformManager.Dispose();
				}
			}
		}

		public Task<bool> ShowUpdateReadyNotificationAsync(string updateVersion, Action restartRequested)
		{
			lock (_updateNotificationLock)
			{
				INotificationManager? platformManager = _platformManager;
				if (platformManager == null || _disposing)
				{
					return Task.FromResult(false);
				}

				return ShowUpdateReadyNotificationAsync(updateVersion, restartRequested, platformManager.ShowNotification);
			}
		}

		internal Task<bool> ShowUpdateReadyNotificationAsync(string updateVersion, Action restartRequested, Func<Notification, DateTimeOffset?, Task> showNotification)
		{
			lock (_updateNotificationLock)
			{
				if (_disposing)
				{
					return Task.FromResult(false);
				}

				Task<bool> notificationOperation = ShowUpdateReadyNotificationCoreAsync(updateVersion, restartRequested, showNotification);
				_updateNotificationOperations.Add(notificationOperation);
				return notificationOperation;
			}
		}

		public Task<bool> ShowToolNoticeAsync(string toolName, ToolNotice notice)
		{
			return ShowToolNoticeAsync(toolName, toolName, notice, null);
		}

		internal Task<bool> ShowToolNoticeAsync(string key, string toolName, ToolNotice notice, Action? displayFailed)
		{
			lock (_updateNotificationLock)
			{
				if (_actionablePlatformManager is ActionableNotificationBackend actionablePlatformManager && !_disposing)
				{
					Task<bool> operation = ShowNativeToolNoticeCoreAsync(key, toolName, notice, displayFailed, actionablePlatformManager);
					_updateNotificationOperations.RemoveAll(task => task.IsCompleted);
					_updateNotificationOperations.Add(operation);
					return operation;
				}
				// shortcut: legacy toasts lose Action Center routing after dismissal, remove this fallback when the TPS build supports the native backend.
				INotificationManager? platformManager = _platformManager;
				return platformManager == null || _disposing
					? Task.FromResult(false)
					: ShowLegacyToolNoticeAsync(key, toolName, notice, platformManager.ShowNotification);
			}
		}

		internal void InvalidateToolNotice(string key)
		{
			lock (_updateNotificationLock)
			{
				string actionableKey = "tool-notice:" + key;
				if (_actionableNotificationsByKey.TryGetValue(actionableKey, out ActionableNotificationRegistration? registration)
					&& _actionablePlatformManager is ActionableNotificationBackend nativeBackend)
				{
					// Stop admission and collect captured failures before retiring the route.
					_actionableNotificationOperations.Add(nativeBackend.HideNotification(registration.Notification, registration.DisplayFinished.Task, out bool displayFailed));
					if (displayFailed)
					{
						HandleNativeToolNoticeFailure(registration.Notification);
					}
				}
				foreach (Notification notification in _toolNoticeOpenRequests.Where(pair => String.Equals(pair.Value.Key, key, StringComparison.Ordinal)).Select(pair => pair.Key).ToArray())
				{
					Task<bool> displayFinished = _toolNoticeOpenRequests[notification].DisplayFinished;
					_toolNoticeOpenRequests.Remove(notification);
					if (_platformManager is INotificationManager legacyBackend)
					{
						_actionableNotificationOperations.Add(HideLegacyToolNoticeAsync(notification, displayFinished, legacyBackend));
					}
				}
				InvalidateActionableNotification(actionableKey);
			}
		}

		async Task HideLegacyToolNoticeAsync(Notification notification, Task<bool> displayFinished, INotificationManager platformManager)
		{
			try
			{
				if (await displayFinished)
				{
					await platformManager.HideNotification(notification);
				}
			}
			catch (OperationCanceledException)
			{
				_logger.LogDebug("Closing a legacy tool notice was canceled");
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to hide a retired tool notice");
			}
		}

		async Task<bool> ShowNativeToolNoticeCoreAsync(string key, string toolName, ToolNotice notice, Action? displayFailed, ActionableNotificationBackend platformManager)
		{
			Notification? shownNotification = null;
			int failed = 0;
			bool displayed = false;
			try
			{
				displayed = await ShowActionableNotificationAsync("tool-notice:" + key, $"{toolName}: {notice.Title}",
					"Open Unreal Toolbox to read this tool's notice.", Array.Empty<ToolboxNotificationAction>(), _ =>
					{
						OnToolNoticeActivated?.Invoke(toolName, notice);
						return Task.CompletedTask;
					}, (notification, expires) =>
					{
						shownNotification = notification;
						lock (_updateNotificationLock)
						{
							_toolNoticeDisplayFailures[notification] = () =>
							{
								Interlocked.Exchange(ref failed, 1);
								displayFailed?.Invoke();
							};
						}
						return platformManager.ShowNotification(notification, expires);
					}, notification =>
					{
						lock (_updateNotificationLock)
						{
							_toolNoticeDisplayFailures.Remove(notification);
						}
						return platformManager.HideNotification(notification);
					});
				return displayed && Volatile.Read(ref failed) == 0;
			}
			catch (OperationCanceledException) when (Volatile.Read(ref failed) != 0)
			{
				return false;
			}
			finally
			{
				if (!displayed && shownNotification != null)
				{
					lock (_updateNotificationLock)
					{
						_toolNoticeDisplayFailures.Remove(shownNotification);
					}
				}
			}
		}

		internal void HandleNativeToolNoticeFailure(Notification notification)
		{
			lock (_updateNotificationLock)
			{
				_actionablePlatformManager?.TryConsumeFailure(notification);
				_toolNoticeDisplayFailures.Remove(notification, out Action? displayFailed);
				if (!_actionableNotifications.ContainsKey(notification))
				{
					displayFailed = null;
				}
				// Failure recording finishes before route invalidation can return to its lifetime owner.
				try
				{
					displayFailed?.Invoke();
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to retry a failed tool notice");
				}
				HandleActionableNotificationDismissal(notification);
			}
		}

		internal Task<bool> ShowToolNoticeAsync(string toolName, ToolNotice notice, Func<Notification, DateTimeOffset?, Task> showNotification)
		{
			return ShowLegacyToolNoticeAsync(toolName, toolName, notice, showNotification);
		}

		Task<bool> ShowLegacyToolNoticeAsync(string key, string toolName, ToolNotice notice, Func<Notification, DateTimeOffset?, Task> showNotification)
		{
			lock (_updateNotificationLock)
			{
				if (_disposing)
				{
					return Task.FromResult(false);
				}

				InvalidateToolNotice(key);
				Task<bool> operation = ShowToolNoticeCoreAsync(key, toolName, notice, showNotification);
				_updateNotificationOperations.RemoveAll(task => task.IsCompleted);
				_updateNotificationOperations.Add(operation);
				return operation;
			}
		}

		async Task<bool> ShowToolNoticeCoreAsync(string key, string toolName, ToolNotice notice, Func<Notification, DateTimeOffset?, Task> showNotification)
		{
			Notification notification = new Notification
			{
				Title = $"{toolName}: {notice.Title}",
				Body = "Open Unreal Toolbox to read this tool's notice."
			};
			TaskCompletionSource<bool> displayFinished = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			lock (_updateNotificationLock)
			{
				_toolNoticeOpenRequests[notification] = (key, toolName, notice, displayFinished.Task);
			}
			bool displayed = false;
			try
			{
				// Do not use the generic notification queue, which coalesces simultaneous messages.
				await showNotification(notification, DateTimeOffset.Now + TimeSpan.FromSeconds(30));
				displayed = true;
				return true;
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to display a notice for tool {ToolName}", toolName);
				return false;
			}
			finally
			{
				if (!displayed)
				{
					lock (_updateNotificationLock)
					{
						_toolNoticeOpenRequests.Remove(notification);
					}
				}
				displayFinished.TrySetResult(displayed);
			}
		}

		async Task<bool> ShowUpdateReadyNotificationCoreAsync(string updateVersion, Action restartRequested, Func<Notification, DateTimeOffset?, Task> showNotification)
		{
			Notification notification = new Notification
			{
				Title = "Unreal Toolbox update available",
				Body = $"Version {updateVersion} is ready to install."
			};
			notification.Buttons.Add(("Update and Restart", UpdateRestartActionId));
			notification.Buttons.Add(("Later", UpdateLaterActionId));
			lock (_updateNotificationLock)
			{
				_updateRestartRequests[notification] = restartRequested;
			}

			try
			{
				await showNotification(notification, DateTimeOffset.Now + TimeSpan.FromSeconds(30));
				return true;
			}
			catch (Exception ex)
			{
				lock (_updateNotificationLock)
				{
					_updateRestartRequests.Remove(notification);
				}
				_logger.LogWarning(ex, "Unable to display the self-update notification for {UpdateVersion}", updateVersion);
				return false;
			}
		}

		void OnNotificationActivated(object? sender, NotificationActivatedEventArgs args)
		{
			HandleToolNoticeNotificationActivation(args.Notification, args.ActionId);
			HandleUpdateNotificationActivation(args.Notification, args.ActionId);
		}

		void OnNotificationDismissed(object? sender, NotificationDismissedEventArgs args)
		{
			lock (_updateNotificationLock)
			{
				_toolNoticeOpenRequests.Remove(args.Notification);
			}
			HandleUpdateNotificationDismissal(args.Notification);
		}

		internal void HandleToolNoticeNotificationActivation(Notification notification, string actionId)
		{
			if (!String.Equals(actionId, ActionableOpenActionId, StringComparison.Ordinal))
			{
				return;
			}
			(string Key, string ToolName, ToolNotice Notice, Task<bool> DisplayFinished) request;
			lock (_updateNotificationLock)
			{
				if (_disposing || !_toolNoticeOpenRequests.Remove(notification, out request))
				{
					return;
				}
			}
			OnToolNoticeActivated?.Invoke(request.ToolName, request.Notice);
		}

		internal void HandleUpdateNotificationActivation(Notification notification, string actionId)
		{
			if (!String.Equals(actionId, UpdateRestartActionId, StringComparison.Ordinal))
			{
				if (String.Equals(actionId, UpdateLaterActionId, StringComparison.Ordinal))
				{
					HandleUpdateNotificationDismissal(notification);
				}
				return;
			}

			Action? restartRequested;
			lock (_updateNotificationLock)
			{
				_updateRestartRequests.Remove(notification, out restartRequested);
			}
			restartRequested?.Invoke();
		}

		internal void HandleUpdateNotificationDismissal(Notification notification)
		{
			lock (_updateNotificationLock)
			{
				_updateRestartRequests.Remove(notification);
			}
		}

		/// <summary>
		/// Threead safe notification posting
		/// </summary>
		/// <param name="title"></param>
		/// <param name="body"></param>
		/// <param name="force"></param>
		public static void PostNotification(string title, string body, bool force = false)
		{
			lock (s_lock)
			{
				s_notifications.Add(new ToolboxNotification(title, body, force));
			}
		}

		/// <summary>
		/// Show a notification, 
		/// </summary>
		/// <param name="title"></param>
		/// <param name="body"></param>
		/// <param name="force"></param>
		private void ShowNotification(string title, string body, bool force = false)
		{
			if (_platformManager == null)
			{
				return;
			}

			// spawn 
			if (!force && _lastNotificationTime != null && !String.IsNullOrEmpty(_lastBody) && !String.IsNullOrEmpty(_lastTitle))
			{
				TimeSpan deltaTime = DateTime.Now - _lastNotificationTime.Value;

				// don't show a new notification if already displayed one in last 2 minutes
				if (deltaTime.TotalSeconds < 120)
				{
					return;
				}

				// if the title and body are the same, wait 10 minutes
				if ((deltaTime.TotalSeconds < 600) && title == _lastTitle && body == _lastBody)
				{
					return;
				}
			}

			_lastTitle = title;
			_lastBody = body;
			_lastNotificationTime = DateTime.Now;

			Notification notification = new Notification
			{
				Title = title,
				Body = body
			};

			_platformManager.ShowNotification(notification, DateTimeOffset.Now + TimeSpan.FromSeconds(30));
		}
	}
}
