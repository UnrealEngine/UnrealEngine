// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.VisualTree;
using FluentAvalonia.Styling;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public sealed class ToolCloseUiTests
	{
		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ForceRequiresTheSeparateDialogDecisionAndDefaultsToKeepingTheApplicationRunning(bool approve)
		{
			ToolsWindowItemViewModelTests.FakeCatalogItem item = ToolsWindowItemViewModelTests.CreateTerminalItem(helper: null);
			bool forced = false;
			item.CloseHandler = (confirm, token) => Task.Run(async () =>
			{
				forced = await confirm(ToolCloseReason.StillRunning, token);
				return new ToolCloseResult(forced);
			}, token);
			Window owner = new Window { Content = new Panel(), Width = 600, Height = 400 };
			owner.Styles.Add(new FluentAvaloniaTheme());
			try
			{
				owner.Show();
				Task<bool> close = ToolsView.CloseToolAsync(owner, item, NullLogger.Instance);
				FAContentDialog dialog = await WaitForDialogAsync(owner);
				Assert.False(forced);
				Assert.Equal("Force Close", dialog.PrimaryButtonText);
				Assert.Equal("Keep running", dialog.CloseButtonText);
				Assert.Equal(FAContentDialogButton.Close, dialog.DefaultButton);
				dialog.Hide(approve ? FAContentDialogResult.Primary : FAContentDialogResult.None);
				Assert.Equal(approve, await close.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(approve, forced);
			}
			finally
			{
				owner.Close();
			}
		}

		[AvaloniaFact]
		public async Task ClosingTheToolboxWindowCancelsPendingForceApproval()
		{
			ToolsWindowItemViewModelTests.FakeCatalogItem item = ToolsWindowItemViewModelTests.CreateTerminalItem(helper: null);
			bool forced = false;
			item.CloseHandler = (confirm, token) => Task.Run(async () =>
			{
				forced = await confirm(ToolCloseReason.StillRunning, token);
				return new ToolCloseResult(forced);
			}, token);
			Window owner = new Window { Content = new Panel(), Width = 600, Height = 400 };
			owner.Styles.Add(new FluentAvaloniaTheme());
			try
			{
				owner.Show();
				Task<bool> close = ToolsView.CloseToolAsync(owner, item, NullLogger.Instance);
				await WaitForDialogAsync(owner);
				owner.Close();
				Assert.False(await close.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.False(forced);
			}
			finally
			{
				owner.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData(0, "Toolbox could not find an open window to close.")]
		[InlineData(1, "Toolbox could not complete the close request.")]
		[InlineData(2, "The app is still running after the close request.")]
		public async Task ForceExplainsWhyTheApplicationRemainsRunning(int requestMode, string expectedReason)
		{
			Assert.SkipUnless(requestMode != 0 || OperatingSystem.IsWindows(), "Native Windows window-unavailable feedback.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			Func<CancellationToken, Task>? requestClose = requestMode switch
			{
				0 => null,
				1 => _ => Task.FromException(new InvalidOperationException("The shutdown helper refused the request.")),
				_ => _ => Task.CompletedTask,
			};
			ToolsWindowItemViewModelTests.FakeCatalogItem item = ToolsWindowItemViewModelTests.CreateTerminalItem(helper: null);
			item.CloseHandler = (confirm, token) => Task.Run(() => processes.CloseAsync(requestClose, confirm,
				_ => Task.FromResult(true), NullLogger.Instance, gracePeriod: TimeSpan.FromMilliseconds(25), cancellationToken: token), token);
			Window owner = new Window { Content = new Panel(), Width = 600, Height = 400 };
			owner.Styles.Add(new FluentAvaloniaTheme());
			Task<bool>? close = null;
			try
			{
				owner.Show();
				close = ToolsView.CloseToolAsync(owner, item, NullLogger.Instance);
				FAContentDialog dialog = await WaitForDialogAsync(owner);
				Assert.StartsWith(expectedReason, Assert.IsType<string>(dialog.Content));
				Assert.Contains("Unsaved work can be lost.", Assert.IsType<string>(dialog.Content));
				Assert.Equal(FAContentDialogButton.Close, dialog.DefaultButton);
				dialog.Hide(FAContentDialogResult.None);
				Assert.False(await close.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.False(child.Process.HasExited);
			}
			finally
			{
				owner.Close();
				if (close != null)
				{
					await close.WaitAsync(TimeSpan.FromSeconds(5));
				}
			}
		}

		static async Task<FAContentDialog> WaitForDialogAsync(Window owner)
		{
			Stopwatch elapsed = Stopwatch.StartNew();
			while (elapsed.Elapsed < TimeSpan.FromSeconds(5))
			{
				FAContentDialog? dialog = owner.GetVisualDescendants().OfType<FAContentDialog>().SingleOrDefault();
				if (dialog != null)
				{
					return dialog;
				}
				await Task.Delay(10);
			}
			throw new TimeoutException("The Force Close confirmation did not appear.");
		}
	}
}
