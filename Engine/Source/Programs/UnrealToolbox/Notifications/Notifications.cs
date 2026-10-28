// Copyright Epic Games, Inc. All Rights Reserved.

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
		readonly List<Task<bool>> _updateNotificationOperations = new List<Task<bool>>();
		bool _disposing;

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
				() => ActionableNotificationBackend.CreateWindows(HandleActionableNotificationActivation, HandleActionableNotificationDismissal, _logger));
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

		public async ValueTask DisposeAsync()
		{
			Task<bool>[] updateNotificationOperations;
			Task[] actionableNotificationOperations;
			lock (_updateNotificationLock)
			{
				_disposing = true;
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
			lock (_updateNotificationLock)
			{
				INotificationManager? platformManager = _platformManager;
				return platformManager == null || _disposing
					? Task.FromResult(false)
					: ShowToolNoticeAsync(toolName, notice, platformManager.ShowNotification);
			}
		}

		internal Task<bool> ShowToolNoticeAsync(string toolName, ToolNotice notice, Func<Notification, DateTimeOffset?, Task> showNotification)
		{
			lock (_updateNotificationLock)
			{
				if (_disposing)
				{
					return Task.FromResult(false);
				}

				Task<bool> operation = ShowToolNoticeCoreAsync(toolName, notice, showNotification);
				_updateNotificationOperations.RemoveAll(task => task.IsCompleted);
				_updateNotificationOperations.Add(operation);
				return operation;
			}
		}

		async Task<bool> ShowToolNoticeCoreAsync(string toolName, ToolNotice notice, Func<Notification, DateTimeOffset?, Task> showNotification)
		{
			try
			{
				// Do not use the generic notification queue, which coalesces simultaneous messages.
				await showNotification(new Notification
				{
					Title = $"{toolName}: {notice.Title}",
					Body = "Open Unreal Toolbox to read this tool's notice."
				}, DateTimeOffset.Now + TimeSpan.FromSeconds(30));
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
			HandleUpdateNotificationActivation(args.Notification, args.ActionId);
		}

		void OnNotificationDismissed(object? sender, NotificationDismissedEventArgs args)
		{
			HandleUpdateNotificationDismissal(args.Notification);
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
