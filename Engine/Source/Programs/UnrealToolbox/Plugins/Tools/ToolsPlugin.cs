// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using FluentAvalonia.UI.Controls;

namespace UnrealToolbox.Plugins.Tools
{
	class ToolsPlugin : ToolboxPluginBase
	{
		readonly IToolboxPluginHost _host;
		readonly IToolCatalog _toolCatalog;

		public override string Name => "Tools";

		public override FAIconSource Icon => new FASymbolIconSource() { Symbol = FASymbol.Library };

		public IToolCatalog ToolCatalog => _toolCatalog;

		public ToolsPlugin(IToolboxPluginHost host, IToolCatalog toolCatalog)
		{
			_host = host;
			_toolCatalog = toolCatalog;
		}

		public override bool HasSettingsPage()
			=> true;

		public override Control CreateSettingsPage(SettingsContext context)
			=> new ToolsSettingsPage(context);

		public override void PopulateContextMenu(NativeMenu contextMenu)
		{
			NativeMenuItem toolsMenuItem = new NativeMenuItem("Tools...");
			toolsMenuItem.Click += (s, e) => _host.OpenToolboxPage(ToolboxPage.Tools);
			contextMenu.Items.Add(toolsMenuItem);
		}
	}
}
