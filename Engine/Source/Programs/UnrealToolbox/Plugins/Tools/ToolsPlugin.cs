// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using Avalonia.Controls;
using Avalonia.Media;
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
			: this(host, toolCatalog, logger, (command, workingDirectory) => LaunchCommand(processRunner, command, workingDirectory, logger))
		{
		}

		public ToolsPlugin(IToolboxPluginHost host, IToolCatalog toolCatalog, ILogger<ToolsPlugin> logger)
			: this(host, toolCatalog, logger, (command, workingDirectory) => LaunchCommandDirectly(command, workingDirectory, logger))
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

		public override IReadOnlyList<string> UrlProtocols
			=> new[] { ToolDeepLink.UrlScheme };

		// A link only brings up the tool's card. Installing still takes a click in Toolbox.
		public override bool HandleUrl(Uri url)
		{
			if (!ToolDeepLink.IsToolboxLink(url))
			{
				return false;
			}
			_ = OpenToolLinkAsync(url);
			return true;
		}

		internal async Task OpenToolLinkAsync(Uri url)
		{
			string error;
			try
			{
				ToolDeepLink? link = ToolDeepLink.TryParse(url);
				if (link == null)
				{
					_logger.LogWarning("Ignoring invalid Toolbox link {Url}", url);
					error = "This Toolbox link is not valid.";
				}
				else
				{
					// Refresh first. UGS may have just removed its own copy, which is what lets the replacement card show.
					// The refresh can take seconds, so show Tools now to answer the click.
					_host.OpenToolboxPage(ToolboxPage.Tools);
					ToolCatalogRefreshResult refresh = await _toolCatalog.RequestUpdateAsync(CancellationToken.None);
					IToolCatalogItem? item = _toolCatalog.Items.FirstOrDefault(link.Matches);
					if (item != null)
					{
						_host.OpenTool(item);
						return;
					}
					_logger.LogWarning("Toolbox link target {ToolId} is not available from {Source} (refresh {Refresh})", link.ToolId, link.SourceLabel, refresh);
					// A source that could not be refreshed may still offer the tool, so do not say it is missing
					// The source detail comes from the link, so keep a long one from filling the window
					string source = link.SourceLabel.Length <= 120 ? link.SourceLabel : $"{link.SourceLabel[..117]}...";
					string recovery = "Try the link again in a moment.";
					ConfigureLinkRecovery(link, ref recovery);
					error = refresh is ToolCatalogRefreshResult.Failed or ToolCatalogRefreshResult.AuthenticationRequired
						? $"Toolbox could not refresh all of its tool sources, so it cannot tell whether '{link.ToolId}' is available from {source}. {recovery}"
						: $"The tool '{link.ToolId}' is not available from {source}.";
				}
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Unable to open Toolbox link {Url}", url);
				error = "Toolbox could not open this link. Check the Toolbox log for details.";
			}

			try
			{
				_host.ShowWindow(new TextBlock { Text = error, TextWrapping = TextWrapping.Wrap, MaxWidth = 480 }, "Unable to open tool");
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Unable to show why Toolbox link {Url} could not open", url);
			}
		}

		static partial void ConfigureLinkRecovery(ToolDeepLink link, ref string recovery);

		public override void PopulateContextMenu(NativeMenu contextMenu)
		{
			NativeMenuItem toolsMenuItem = new NativeMenuItem("Tools...");
			toolsMenuItem.Click += (s, e) => _host.OpenToolboxPage(ToolboxPage.Tools);
			contextMenu.Items.Add(toolsMenuItem);

			foreach (IToolCatalogItem item in _toolCatalog.Items)
			{
				ToolLaunchContext? context = item is IToolProfileCatalogItem contextItem ? contextItem.GetLaunchContext()
					: item.Current is { Dir: not null } current ? ToolLaunchContext.FromDeployment(item.Id, current) : null;
				if (context == null)
				{
					continue;
				}
				ToolMenuItem? popupMenu = context.Config.PopupMenu;
				if (popupMenu != null)
				{
					AddMenuItem(contextMenu, popupMenu, item, context);
				}
				if (item is IToolProfileCatalogItem profileItem && item.Source?.Kind != ToolSourceKind.UnrealGameSync)
				{
					AddProfileMenu(contextMenu, profileItem);
				}
			}
		}

		void AddProfileMenu(NativeMenu menu, IToolProfileCatalogItem tool)
		{
			IReadOnlyList<ToolLaunchProfile> profiles = tool.GetProfiles();
			if (profiles.Count == 0)
			{
				return;
			}

			if (profiles.Count == 1 && tool.CanRun)
			{
				menu.Items.Add(CreateProfileMenuItem(tool, profiles[0].Id, tool.Name));
				return;
			}

			ProjectContextSnapshot? workspaceSnapshot = (_toolCatalog as IWorkspaceProfileLoading)?.WorkspaceSnapshot;
			List<(ToolLaunchProfile Profile, string Label, string? ProjectName)> menuProfiles = new List<(ToolLaunchProfile, string, string?)>(profiles.Count);
			Dictionary<string, int> labelCounts = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			foreach (ToolLaunchProfile profile in profiles)
			{
				string label = profile.Name;
				string? projectName = null;
				if (profile.Id.ProjectContextId is ProjectContextId contextId)
				{
					ProjectContext? context = workspaceSnapshot?.Contexts.FirstOrDefault(candidate => candidate.Id == contextId);
					if (context != null && !String.IsNullOrWhiteSpace(context.Workspace.DisplayName))
					{
						label = context.Workspace.DisplayName;
						projectName = Path.GetFileNameWithoutExtension(context.ProjectFile);
					}
				}
				labelCounts.TryGetValue(label, out int count);
				labelCounts[label] = count + 1;
				menuProfiles.Add((profile, label, projectName));
			}

			NativeMenu profileMenu = new NativeMenu();
			foreach ((ToolLaunchProfile profile, string label, string? projectName) in menuProfiles)
			{
				string displayLabel = labelCounts[label] > 1 && !String.IsNullOrWhiteSpace(projectName)
					? $"{label} ({projectName})"
					: label;
				profileMenu.Items.Add(CreateProfileMenuItem(tool, profile.Id, displayLabel));
			}
			menu.Items.Add(new NativeMenuItem(EscapeMenuLabel(tool.Name)) { Menu = profileMenu });
		}

		// Tray menus treat '_' as an access key marker, so workspace names such as user_host lose their first underscore.
		// On macOS, Avalonia removes the marker from native menu titles the same way, so labels are escaped on every platform.
		internal static string EscapeMenuLabel(string label)
			=> label.Replace("_", "__", StringComparison.Ordinal);

		NativeMenuItem CreateProfileMenuItem(IToolProfileCatalogItem tool, ToolLaunchProfileId profileId, string label)
		{
			return new NativeMenuItem(EscapeMenuLabel(label))
			{
				Command = new RelayCommand(() => LaunchProfile(tool, profileId)),
				IsEnabled = tool.Pending is not { Failed: false } && tool.ToolOwned is not { CanLaunch: false },
			};
		}

		void LaunchProfile(IToolProfileCatalogItem tool, ToolLaunchProfileId profileId)
		{
			string? error;
			try
			{
				if (tool.RunProfile(profileId, out error))
				{
					return;
				}
				_logger.LogWarning("Unable to launch tray profile {ProfileId} for tool {ToolId}", profileId, tool.Id);
			}
			catch (OperationCanceledException ex)
			{
				_logger.LogInformation(ex, "Tray launch canceled for tool {ToolId}", tool.Id);
				error = "The launch was canceled.";
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to launch tray profile {ProfileId} for tool {ToolId}", profileId, tool.Id);
				error = null;
			}

			try
			{
				_host.ShowWindow(new TextBlock
				{
					Text = error ?? "The tool could not be launched. Open Tools to check its installation and launch profile.",
					TextWrapping = TextWrapping.Wrap,
					MaxWidth = 480,
				}, $"Unable to launch {tool.Name}");
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Unable to show the tray launch error for tool {ToolId}", tool.Id);
			}
		}

		void AddMenuItem(NativeMenu menu, ToolMenuItem menuItem, IToolCatalogItem tool, ToolLaunchContext context)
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
					AddMenuItem(childMenu, child, tool, context);
				}
				nativeItem.Menu = childMenu;
			}
			else if (menuItem.Command != null)
			{
				ToolCommand command = menuItem.Command;
				nativeItem.Command = new AsyncRelayCommand(() => LaunchMenuCommandAsync(tool, menuItem.Label!, command, context));
				nativeItem.IsEnabled = tool.ToolOwned is not { CanLaunch: false };
			}

			menu.Items.Add(nativeItem);
		}

		async Task LaunchMenuCommandAsync(IToolCatalogItem tool, string label, ToolCommand command, ToolLaunchContext expectedContext)
		{
			try
			{
				if (expectedContext.ExternalExecutablePath != null && tool is IToolProfileCatalogItem profileItem)
				{
					(bool accepted, string? error) = await Task.Run(() =>
					{
						bool started = profileItem.RunPopupCommand(expectedContext, command, out string? reason);
						return (started, reason);
					});
					if (!accepted)
					{
						_logger.LogWarning("Rejected popup action for tool {ToolId} because its launch context changed or is unavailable", tool.Id);
						_host.ShowWindow(new TextBlock { Text = error ?? "This action is unavailable. Reopen the tray menu or open Tools for guidance.", TextWrapping = TextWrapping.Wrap, MaxWidth = 480 }, $"Unable to launch {tool.Name}");
					}
					return;
				}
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
				_logger.LogWarning(ex, "Failed to launch popup menu item {Label} for tool {ToolId}", label, tool.Id);
				if (UnrealToolbox.ToolCatalog.IsExpectedRefusal(ex))
				{
					_host.ShowWindow(new TextBlock { Text = ex.Message, TextWrapping = TextWrapping.Wrap, MaxWidth = 480 }, $"Unable to launch {tool.Name}");
				}
			}
		}

		static void LaunchCommandDirectly(ToolCommand command, string deploymentDirectory, ILogger? logger)
		{
			ProcessStartInfo startInfo = command.CreateStartInfo(deploymentDirectory, null);
			UnrealToolbox.ToolCatalog.ThrowIfCommandRunsMsiexec(command.FileName, startInfo.FileName, startInfo.ArgumentList, requestedByMcp: false, logger: logger);
			Process.Start(startInfo)?.Dispose();
		}

		static void LaunchCommand(IProcessRunner processRunner, ToolCommand command, string deploymentDirectory, ILogger? logger)
		{
			string workingDirectory = ToolCommand.ResolveWorkingDirectory(deploymentDirectory, command.WorkingDirectory);
			string fileName = ToolCommand.ResolveExecutablePath(deploymentDirectory, workingDirectory, command.FileName);
			// Tray actions come from the user, so only msiexec forms that run a package are refused.
			UnrealToolbox.ToolCatalog.ThrowIfCommandRunsMsiexec(command.FileName, fileName, command.Arguments, requestedByMcp: false, logger: logger);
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
