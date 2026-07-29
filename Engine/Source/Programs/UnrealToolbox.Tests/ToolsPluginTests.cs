// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolsPluginTests
	{
		[AvaloniaFact]
		public void PopulateContextMenuProjectsRecursiveToolMenusAndSeparators()
		{
			ToolMenuItem popupMenu = new ToolMenuItem
			{
				Label = "Tool Actions",
				Command = new ToolCommand { FileName = "ignored-because-children-exist.exe" },
				Children = new List<ToolMenuItem>
				{
					new ToolMenuItem
					{
						Label = "Missing Command",
						Command = new ToolCommand { FileName = "definitely-missing-toolbox-popup-command.exe" },
					},
					new ToolMenuItem { Label = "---" },
					new ToolMenuItem
					{
						Label = "More",
						Children = new List<ToolMenuItem>
						{
							new ToolMenuItem { Label = "Nested", Command = new ToolCommand { FileName = "nested-command.exe" } },
						},
					},
				},
			};
			FakeCatalogItem item = new FakeCatalogItem(popupMenu);
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal(2, menu.Items.Count);
			NativeMenuItem root = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal("Tool Actions", root.Header);
			Assert.Null(root.Command);
			Assert.NotNull(root.Menu);
			Assert.Equal(3, root.Menu.Items.Count);
			NativeMenuItem commandItem = Assert.IsType<NativeMenuItem>(root.Menu.Items[0]);
			Assert.IsType<NativeMenuItemSeparator>(root.Menu.Items[1]);
			NativeMenuItem nestedItem = Assert.IsType<NativeMenuItem>(root.Menu.Items[2]);
			Assert.NotNull(nestedItem.Menu);
			Assert.Single(nestedItem.Menu.Items);

			Assert.NotNull(commandItem.Command);
			commandItem.Command.Execute(null);
		}

		sealed class FakeCatalogItem : IToolCatalogItem
		{
			public FakeCatalogItem(ToolMenuItem popupMenu)
			{
				Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
					"1.0",
					new DirectoryReference(Path.GetTempPath()),
					new ToolConfig { PopupMenu = popupMenu });
			}

			public ToolId Id { get; } = new ToolId("popup-tool");
			public string Name { get; } = "Popup Tool";
			public string Description { get; } = "Popup test tool";
			public ToolDeploymentInfo? Latest => null;
			public bool IsInstallReady => false;
			public CurrentToolDeploymentInfo? Current { get; }
			public PendingToolDeploymentInfo? Pending => null;
			public ToolSourceInfo? Source => null;
			public IReadOnlyList<string> DependencyNames { get; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned => false;
			public int PinOrder => 0;

#pragma warning disable CS0067
			public event Action? OnItemChanged;
#pragma warning restore CS0067

			public void Cancel() { }
			public void Install() { }
			public void Uninstall() { }
			public void Run() { }
			public void OpenDirectory() { }
		}

		sealed class FakeCatalog : IToolCatalog
		{
			public FakeCatalog(params IToolCatalogItem[] items)
			{
				Items = items;
			}

			public IReadOnlyList<IToolCatalogItem> Items { get; }
			public Task InitialRefreshCompletedTask { get; } = Task.CompletedTask;
			public bool AutoUpdate { get; set; }

#pragma warning disable CS0067
			public event Action? OnItemsChanged;
#pragma warning restore CS0067

			public void RequestUpdate() { }
			public void SetPinned(ToolId id, bool pinned) { }
		}

		sealed class NullToolboxPluginHost : IToolboxPluginHost
		{
			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) { }
			public void OpenToolsForUgs() { }
			public void ExitApplication() { }
		}
	}
}
