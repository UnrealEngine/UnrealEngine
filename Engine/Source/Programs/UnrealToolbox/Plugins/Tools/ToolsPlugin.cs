// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Avalonia.Threading;
using FluentAvalonia.UI.Controls;

namespace UnrealToolbox.Plugins.Tools
{
	class ToolsPlugin : ToolboxPluginBase
	{
		readonly IServiceProvider _serviceProvider;
		readonly IToolCatalog _toolCatalog;

		ToolsWindow? _toolsWindow;

		public override string Name => "Tools";

		public override IconSource Icon => new SymbolIconSource() { Symbol = Symbol.Library };

		public IToolCatalog ToolCatalog => _toolCatalog;

		public ToolsPlugin(IServiceProvider serviceProvider, IToolCatalog toolCatalog)
		{
			_serviceProvider = serviceProvider;
			_toolCatalog = toolCatalog;
		}

		public void OpenTools()
		{
			if (_toolsWindow == null || !_toolsWindow.IsVisible)
			{
				_toolsWindow = new ToolsWindow(_serviceProvider);
				_toolsWindow.Closed += (s, e) => _toolsWindow = null;
			}

			Program.BringWindowToFront(_toolsWindow);
		}

		public void OpenToolsForUgs()
		{
			OpenTools();
			_toolsWindow?.SelectSourceFilter(ToolSourceKind.UnrealGameSync);
		}

		public override bool HasSettingsPage()
			=> true;

		public override Control CreateSettingsPage(SettingsContext context)
			=> new ToolsSettingsPage(context, this);

		public override void PopulateContextMenu(NativeMenu contextMenu)
		{
			NativeMenuItem toolsMenuItem = new NativeMenuItem("Tools...");
			toolsMenuItem.Click += (s, e) => OpenTools();
			contextMenu.Items.Add(toolsMenuItem);
		}

		public override async ValueTask DisposeAsync()
		{
			await base.DisposeAsync();

			if (_toolsWindow != null)
			{
				await Dispatcher.UIThread.InvokeAsync(() =>
				{
					_toolsWindow.Close();
					_toolsWindow.Dispose();
					_toolsWindow = null;
				});
			}
		}
	}
}
