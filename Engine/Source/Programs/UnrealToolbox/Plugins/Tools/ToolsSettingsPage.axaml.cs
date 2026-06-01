// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Microsoft.Extensions.DependencyInjection;

namespace UnrealToolbox.Plugins.Tools
{
	partial class ToolsSettingsPage : UserControl, IDisposable
	{
		readonly ToolsView? _toolsView;

		public ToolsSettingsPage()
			: this(SettingsContext.Default, null)
		{
		}

		public ToolsSettingsPage(SettingsContext context, ToolsPlugin? plugin)
		{
			InitializeComponent();

			// Only embed the tools view when the real service provider (with IToolCatalog) is available;
			// the design-time SettingsContext.Default provides an empty container.
			if (context.ServiceProvider.GetService<IToolCatalog>() != null)
			{
				_toolsView = new ToolsView(context.ServiceProvider);
				_toolsHost.Content = _toolsView;
			}
		}

		public void Dispose()
		{
			_toolsView?.Dispose();
		}
	}
}
