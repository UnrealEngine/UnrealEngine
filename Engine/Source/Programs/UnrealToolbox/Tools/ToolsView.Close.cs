// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolsView
	{
		Task<bool> CloseToolAsync(IToolCatalogItem item)
			=> TopLevel.GetTopLevel(this) is Window owner ? CloseToolAsync(owner, item, _logger) : Task.FromResult(false);

		async void OnCloseToolClickAsync(object? sender, RoutedEventArgs e)
		{
			if (TryGetToolItem(sender, out ToolsWindowItemViewModel item) && item.AreActionsEnabled && item.ShowClose
				&& TopLevel.GetTopLevel(this) is Window owner)
			{
				await CloseToolAsync(owner, item.Item, _logger);
			}
		}

		internal static async Task<bool> CloseToolAsync(Window owner, IToolCatalogItem item, ILogger? logger, CancellationToken cancellationToken = default)
		{
			Dispatcher.UIThread.VerifyAccess();
			using CancellationTokenSource request = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			void OnOwnerClosed(object? sender, EventArgs args) => request.Cancel();
			owner.Closed += OnOwnerClosed;
			try
			{
				ToolCloseResult result = await item.CloseAsync(async (reason, token) =>
					await ShowCloseDialogAsync(owner, () => new FAContentDialog
					{
						Title = "Force Close " + item.Name + "?",
						Content = (reason switch
						{
							ToolCloseReason.WindowUnavailable => "Toolbox could not find an open window to close.",
							ToolCloseReason.RequestFailed => "Toolbox could not complete the close request.",
							_ => "The app is still running after the close request.",
						}) + "\n\nForce Close stops the app and its child processes. Unsaved work can be lost.",
						PrimaryButtonText = "Force Close",
						CloseButtonText = "Keep running",
						DefaultButton = FAContentDialogButton.Close,
					}, token) == FAContentDialogResult.Primary, request.Token);
				if (result.Error != null)
				{
					await ShowCloseDialogAsync(owner, () => new FAContentDialog
					{
						Title = "Unable to close " + item.Name,
						Content = result.Error,
						CloseButtonText = "OK",
					}, request.Token);
				}
				return result.Closed;
			}
			catch (OperationCanceledException) when (request.IsCancellationRequested)
			{
				logger?.LogInformation("Application close cancelled for {ToolId}", item.Id);
				return false;
			}
			catch (Exception exception)
			{
				logger?.LogWarning(exception, "Unable to complete application close for {ToolId}", item.Id);
				return false;
			}
			finally
			{
				owner.Closed -= OnOwnerClosed;
			}
		}

		static async Task<FAContentDialogResult> ShowCloseDialogAsync(Window owner, Func<FAContentDialog> createDialog, CancellationToken cancellationToken)
			=> await Dispatcher.UIThread.InvokeAsync(async () =>
			{
				cancellationToken.ThrowIfCancellationRequested();
				FAContentDialog dialog = createDialog();
				using CancellationTokenRegistration registration = cancellationToken.Register(() => Dispatcher.UIThread.Post(() => dialog.Hide()));
				FAContentDialogResult result = await dialog.ShowAsync(owner);
				cancellationToken.ThrowIfCancellationRequested();
				return result;
			});
	}
}
