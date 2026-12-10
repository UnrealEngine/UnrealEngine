// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Media;
using FluentAvalonia.UI.Controls;

namespace UnrealToolbox
{
	static class ToolNoticeDialog
	{
		public static async Task ShowAsync(Window owner, string toolName, ToolNotice notice)
		{
			FAContentDialog dialog = new FAContentDialog
			{
				Title = $"{toolName}: {notice.Title}",
				CloseButtonText = "Close",
				Content = new ScrollViewer
				{
					MaxHeight = 400,
					HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
					Content = CreateBody(notice.Body)
				}
			};
			await dialog.ShowAsync(owner);
		}

		// Preserve the complete notice and its URLs while Markdown rendering is deferred.
		internal static SelectableTextBlock CreateBody(string body)
		{
			return new SelectableTextBlock
			{
				Text = body,
				TextWrapping = TextWrapping.Wrap,
				MaxWidth = 500
			};
		}
	}
}
