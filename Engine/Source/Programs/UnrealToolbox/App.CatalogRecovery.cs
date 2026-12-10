// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Media;
using Avalonia.Threading;
using EpicGames.Core;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal sealed class CatalogRecoveryWindow : Window
	{
		readonly HashSet<EventWaitHandle> _pendingEvents = new HashSet<EventWaitHandle>();

		protected override Type StyleKeyOverride => typeof(Window);

		public bool IsRecovering { get; set; }
		public bool CloseRequested { get; private set; }

		public void HandleEvent(bool closeRequested, EventWaitHandle? eventToReplay = null)
		{
			if (closeRequested)
			{
				Close();
			}
			else
			{
				if (eventToReplay != null)
				{
					_pendingEvents.Add(eventToReplay);
				}
				if (WindowState == WindowState.Minimized)
				{
					WindowState = WindowState.Normal;
				}
				Activate();
			}
		}

		public void ReplayPendingEvents()
		{
			foreach (EventWaitHandle pendingEvent in _pendingEvents)
			{
				pendingEvent.Set();
			}
			_pendingEvents.Clear();
		}

		public void EndRecovery()
		{
			IsRecovering = false;
			if (CloseRequested)
			{
				Close();
			}
		}

		protected override void OnClosing(WindowClosingEventArgs e)
		{
			base.OnClosing(e);
			CloseRequested = true;
			e.Cancel |= IsRecovering;
		}
	}

	partial class App
	{
		FileReference? _catalogRecoveryFile;
		CatalogRecoveryWindow? _catalogRecoveryWindow;

		/// <inheritdoc/>
		public override void OnFrameworkInitializationCompleted()
		{
			base.OnFrameworkInitializationCompleted();
			if (_catalogRecoveryFile != null && ApplicationLifetime is IClassicDesktopStyleApplicationLifetime)
			{
				_ = ShowCatalogRecoveryAsync(_catalogRecoveryFile).ContinueWith(task =>
				{
					_logger.LogError(task.Exception, "Catalog recovery stopped unexpectedly");
					Dispatcher.UIThread.Post(CloseMainThread);
				}, CancellationToken.None, TaskContinuationOptions.OnlyOnFaulted | TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
			}
		}

		async Task ShowCatalogRecoveryAsync(FileReference file)
		{
			CatalogRecoveryWindow? window = null;
			bool recovered = false;
			bool started = false;
			bool shutdownRequested = false;
			try
			{
				TextBlock status = new TextBlock { Text = "Checking the saved tool catalog...", TextWrapping = TextWrapping.Wrap, Margin = new Thickness(24) };
				window = new CatalogRecoveryWindow
				{
					Title = "Recover Unreal Toolbox",
					Icon = _normalIcon,
					Width = 620,
					Height = 360,
					CanResize = false,
					WindowStartupLocation = WindowStartupLocation.CenterScreen,
					Content = status,
				};
				_catalogRecoveryWindow = window;
				window.Closed += (_, _) =>
				{
					if (!started && !shutdownRequested)
					{
						shutdownRequested = true;
						CloseMainThread();
					}
				};
				window.Show();
				bool hasBackup = await Task.Run(() => ToolCatalog.HasValidStateBackup(file));
				if (!window.IsVisible)
				{
					return;
				}
				FAContentDialogResult result = await CreateCatalogRecoveryDialog(hasBackup).ShowAsync(window);
				if (result != FAContentDialogResult.Primary || window.CloseRequested)
				{
					return;
				}
				CatalogRecoveryAction action = hasBackup ? CatalogRecoveryAction.RestoreBackup : CatalogRecoveryAction.Reset;
				string? configuredRoot = _generalConfig.Current.ManagedToolsRoot;
				window.IsRecovering = true;
				try
				{
					status.Text = "Recovering the tool catalog...";
					recovered = await Task.Run(() => ToolCatalog.RecoverStateAsync(file, ToolCatalog.GetToolsDir(),
						configuredRoot, action, _logger, CancellationToken.None));
				}
				finally
				{
					window.EndRecovery();
				}
				if (window.CloseRequested)
				{
					return;
				}
				if (recovered)
				{
					StartCatalogServices();
					_catalogRecoveryFile = null;
					TrayIcon.GetIcons(this)![0].IsVisible = true;
					started = true;
				}
			}
			catch (Exception exception)
			{
				_logger.LogError(exception, "Unable to start Toolbox. Catalog recovered: {CatalogRecovered}", recovered);
				// A partial service start must reach normal shutdown without waiting for a dialog.
				if (!recovered && window?.IsVisible == true && !window.CloseRequested)
				{
					await new FAContentDialog
					{
						Title = "Catalog recovery could not finish",
						Content = "Your catalog copies and tool files have been kept. Close Toolbox and try again.\n\n" + exception.Message,
						CloseButtonText = "Close Toolbox",
					}.ShowAsync(window);
				}
			}
			finally
			{
				_catalogRecoveryWindow = null;
				if (started)
				{
					window?.Close();
				}
				else if (!shutdownRequested)
				{
					shutdownRequested = true;
					CloseMainThread();
				}
			}
			if (started)
			{
				window?.ReplayPendingEvents();
				ExecuteCommands();
			}
		}

		internal static FAContentDialog CreateCatalogRecoveryDialog(bool hasBackup)
		{
			return new FAContentDialog
			{
				Title = "The saved tool catalog is damaged",
				Content = hasBackup
					? "Toolbox can restore its latest backup. Changes made after that backup may be lost. Existing tool files will be preserved."
					: "A usable backup is not available. Resetting removes saved tool records, install locations, and pins. Automatic tool updates will be turned off. Existing tool files will be preserved. Some tools may need to be installed again.",
				PrimaryButtonText = hasBackup ? "Restore backup" : "Reset catalog",
				CloseButtonText = "Close Toolbox",
				DefaultButton = FAContentDialogButton.Close,
			};
		}
	}
}
