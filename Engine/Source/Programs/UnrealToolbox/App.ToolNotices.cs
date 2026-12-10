// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Threading;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	public sealed partial class App
	{
		partial void SelectRestrictedToolNoticeWindow(ref Window? owner);
		static partial void TryShowRestrictedToolNotice(Window owner, string toolName, ToolNotice notice, ILogger? logger, ref Task? showTask);

		internal static Task ShowToolNoticeDialogAsync(Window owner, string toolName, ToolNotice notice, ILogger? logger = null)
		{
			while (owner.OwnedWindows.LastOrDefault(window => window.IsVisible && window.IsDialog) is Window child)
			{
				owner = child;
			}
			if (owner.WindowState == WindowState.Minimized)
			{
				owner.WindowState = WindowState.Normal;
				owner.Activate();
			}
			Task? showTask = null;
			TryShowRestrictedToolNotice(owner, toolName, notice, logger, ref showTask);
			return showTask ?? ToolNoticeDialog.ShowAsync(owner, toolName, notice);
		}

		void OnToolNoticeActivated(string toolName, ToolNotice notice)
		{
			Dispatcher.UIThread.Post(async () =>
			{
				try
				{
					if (Volatile.Read(ref _desktopLifetimeCompleted) != 0)
					{
						return;
					}
					OpenToolboxPageMainThread(ToolboxPage.Tools);
					Window? owner = _settingsWindow;
					SelectRestrictedToolNoticeWindow(ref owner);
					if (owner != null)
					{
						await ShowToolNoticeDialogAsync(owner, toolName, notice, _logger);
					}
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to open the notice for tool {ToolName}", toolName);
				}
			});
		}
	}
}
