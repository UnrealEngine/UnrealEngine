// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using CommunityToolkit.Mvvm.Input;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.Tools
{
	partial class ToolsPlugin : ToolboxPluginBase
	{
		static readonly FAIconSource s_icon = CreateIcon();

		readonly IToolboxPluginHost _host;
		readonly IToolCatalog _toolCatalog;
		readonly ILogger<ToolsPlugin> _logger;
		readonly Action<ToolCommand, string> _launchCommand;

		public override string Name => "Tools";

		public override FAIconSource Icon => s_icon;

		static FAIconSource CreateIcon()
		{
			FAIconSource icon = new FASymbolIconSource { Symbol = FASymbol.Repair };
			ConfigureIcon(ref icon);
			return icon;
		}

		static partial void ConfigureIcon(ref FAIconSource icon);

		public IToolCatalog ToolCatalog => _toolCatalog;

		public ToolsPlugin(IToolboxPluginHost host, IToolCatalog toolCatalog, IProcessRunner processRunner, ILogger<ToolsPlugin> logger)
			: this(host, toolCatalog, logger, (command, workingDirectory) => LaunchCommand(processRunner, command, workingDirectory))
		{
		}

		public ToolsPlugin(IToolboxPluginHost host, IToolCatalog toolCatalog, ILogger<ToolsPlugin> logger)
			: this(host, toolCatalog, logger, static (command, workingDirectory) => command.Launch(workingDirectory))
		{
		}

		internal ToolsPlugin(IToolboxPluginHost host, IToolCatalog toolCatalog, ILogger<ToolsPlugin> logger, Action<ToolCommand, string> launchCommand)
		{
			_host = host;
			_toolCatalog = toolCatalog;
			_logger = logger;
			_launchCommand = launchCommand;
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
				if (current?.Dir != null && popupMenu != null)
				{
					AddMenuItem(contextMenu, popupMenu, item);
				}
			}
		}

		void AddMenuItem(NativeMenu menu, ToolMenuItem menuItem, IToolCatalogItem tool)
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
					AddMenuItem(childMenu, child, tool);
				}
				nativeItem.Menu = childMenu;
			}
			else if (menuItem.Command != null)
			{
				ToolCommand command = menuItem.Command;
				nativeItem.Command = new AsyncRelayCommand(() => LaunchMenuCommandAsync(tool, menuItem.Label!, command));
			}

			menu.Items.Add(nativeItem);
		}

		async Task LaunchMenuCommandAsync(IToolCatalogItem tool, string label, ToolCommand command)
		{
			try
			{
				CurrentToolDeploymentInfo? deployment = await Task.Run(() =>
				{
					return tool.TryGetOperationDeployment(out CurrentToolDeploymentInfo? current) ? current : null;
				});
				if (deployment?.Dir == null)
				{
					return;
				}

				_launchCommand(command, deployment.Dir.FullName);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to launch popup menu item {Label} for tool {ToolId}: {Message}", label, tool.Id, ex.Message);
			}
		}

		static void LaunchCommand(IProcessRunner processRunner, ToolCommand command, string deploymentDirectory)
		{
			string workingDirectory = ToolCommand.ResolveWorkingDirectory(deploymentDirectory, command.WorkingDirectory);
			string fileName = ToolCommand.ResolveExecutablePath(deploymentDirectory, workingDirectory, command.FileName);
			processRunner.Start(new DetachedLaunch(fileName, command.Arguments ?? new List<string>(), new EpicGames.Core.DirectoryReference(workingDirectory)));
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
