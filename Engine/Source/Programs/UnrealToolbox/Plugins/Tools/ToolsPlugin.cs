// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using CommunityToolkit.Mvvm.Input;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.Tools
{
	class ToolsPlugin : ToolboxPluginBase
	{
		readonly IToolboxPluginHost _host;
		readonly IToolCatalog _toolCatalog;
		readonly ILogger<ToolsPlugin> _logger;

		public override string Name => "Tools";

		public override FAIconSource Icon => new FASymbolIconSource() { Symbol = FASymbol.Library };

		public IToolCatalog ToolCatalog => _toolCatalog;

		public ToolsPlugin(IToolboxPluginHost host, IToolCatalog toolCatalog, ILogger<ToolsPlugin> logger)
		{
			_host = host;
			_toolCatalog = toolCatalog;
			_logger = logger;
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

			foreach (IToolCatalogItem item in _toolCatalog.Items)
			{
				CurrentToolDeploymentInfo? current = item.Current;
				ToolMenuItem? popupMenu = current?.Config.PopupMenu;
				if (current != null && popupMenu != null)
				{
					AddMenuItem(contextMenu, popupMenu, item, current.Dir);
				}
			}
		}

		void AddMenuItem(NativeMenu menu, ToolMenuItem menuItem, IToolCatalogItem tool, EpicGames.Core.DirectoryReference toolDir)
		{
			if (IsSeparator(menuItem.Label))
			{
				menu.Items.Add(new NativeMenuItemSeparator());
				return;
			}

			NativeMenuItem nativeItem = new NativeMenuItem(menuItem.Label!);
			if (menuItem.Children?.Count > 0)
			{
				if (menuItem.Command != null)
				{
					_logger.LogWarning("Popup menu item {Label} for tool {ToolId} declares both a command and child items. The child items will be used.", menuItem.Label, tool.Id);
				}

				NativeMenu childMenu = new NativeMenu();
				foreach (ToolMenuItem child in menuItem.Children)
				{
					AddMenuItem(childMenu, child, tool, toolDir);
				}
				nativeItem.Menu = childMenu;
			}
			else if (menuItem.Command != null)
			{
				ToolCommand command = menuItem.Command;
				nativeItem.Command = new RelayCommand(() => LaunchMenuCommand(tool, menuItem.Label!, command, toolDir));
			}

			menu.Items.Add(nativeItem);
		}

		void LaunchMenuCommand(IToolCatalogItem tool, string label, ToolCommand command, EpicGames.Core.DirectoryReference toolDir)
		{
			try
			{
				command.Launch(toolDir.FullName);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to launch popup menu item {Label} for tool {ToolId}: {Message}", label, tool.Id, ex.Message);
			}
		}

		static bool IsSeparator(string? label)
		{
			if (String.IsNullOrWhiteSpace(label))
			{
				return true;
			}

			string trimmedLabel = label.Trim();
			for (int idx = 0; idx < trimmedLabel.Length; idx++)
			{
				if (trimmedLabel[idx] != '-')
				{
					return false;
				}
			}
			return true;
		}
	}
}
