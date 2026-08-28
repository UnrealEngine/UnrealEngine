// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Threading;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using CommunityToolkit.Mvvm.Input;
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
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), new ProcessRunner(), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal(2, menu.Items.Count);
			NativeMenuItem root = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal("Tool Actions", root.Header);
			Assert.Null(root.Command);
			Assert.NotNull(root.Menu);
			Assert.Equal(3, root.Menu.Items.Count);
			Assert.IsType<NativeMenuItem>(root.Menu.Items[0]);
			Assert.IsType<NativeMenuItemSeparator>(root.Menu.Items[1]);
			NativeMenuItem nestedItem = Assert.IsType<NativeMenuItem>(root.Menu.Items[2]);
			Assert.NotNull(nestedItem.Menu);
			Assert.Single(nestedItem.Menu.Items);
			Assert.Equal(0, item.OperationValidationCalls);
		}

		[AvaloniaFact]
		public void PopulateContextMenuSkipsCurrentDeploymentWithoutDirectory()
		{
			ToolMenuItem popupMenu = new ToolMenuItem
			{
				Label = "Unavailable tool actions",
				Command = new ToolCommand { FileName = "tool.exe" },
			};
			FakeCatalogItem item = new FakeCatalogItem(popupMenu, includeDirectory: false);
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Single(menu.Items);
		}

		[AvaloniaFact]
		public async Task PopupCommandUsesProcessRunnerWithResolvedLaunch()
		{
			DirectoryInfo deployment = Directory.CreateTempSubdirectory("UnrealToolbox-ToolsPlugin-");
			try
			{
				string workingDirectory = Directory.CreateDirectory(Path.Combine(deployment.FullName, "work")).FullName;
				string executable = Path.Combine(workingDirectory, "popup-command.exe");
				File.WriteAllText(executable, String.Empty);
				ToolMenuItem popupMenu = new ToolMenuItem
				{
					Label = "Run command",
					Command = new ToolCommand
					{
						FileName = "popup-command.exe",
						WorkingDirectory = "work",
						Arguments = new List<string> { "--mode", "two words" },
					},
				};
				FakeCatalogItem item = new FakeCatalogItem(popupMenu, new DirectoryReference(deployment.FullName));
				RecordingProcessRunner runner = new RecordingProcessRunner();
				ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), runner, NullLogger<ToolsPlugin>.Instance);
				NativeMenu menu = new NativeMenu();

				plugin.PopulateContextMenu(menu);
				Assert.Equal(2, menu.Items.Count);
				NativeMenuItem commandItem = Assert.IsType<NativeMenuItem>(menu.Items[1]);
				IAsyncRelayCommand command = Assert.IsAssignableFrom<IAsyncRelayCommand>(commandItem.Command);
				command.Execute(null);
				await Assert.IsAssignableFrom<Task>(command.ExecutionTask);

				DetachedLaunch launch = Assert.IsType<DetachedLaunch>(runner.Launch);
				Assert.Equal(executable, launch.Executable);
				Assert.Equal(new[] { "--mode", "two words" }, launch.Arguments);
				Assert.Equal(workingDirectory, launch.WorkingDirectory?.FullName);
				Assert.Equal(1, item.OperationValidationCalls);
			}
			finally
			{
				deployment.Delete(recursive: true);
			}
		}

		[AvaloniaFact]
		public async Task PopupCommandRevalidatesDeploymentBeforeExecution()
		{
			ToolMenuItem popupMenu = new ToolMenuItem
			{
				Label = "Unsafe command",
				Command = new ToolCommand { FileName = "popup.exe" },
			};
			FakeCatalogItem item = new FakeCatalogItem(popupMenu);
			int launchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance, (_, _) => launchCalls++);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);
			Assert.Equal(2, menu.Items.Count);
			NativeMenuItem commandItem = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal(0, item.OperationValidationCalls);
			item.OperationAllowed = false;
			IAsyncRelayCommand command = Assert.IsAssignableFrom<IAsyncRelayCommand>(commandItem.Command);
			command.Execute(null);
			await Assert.IsAssignableFrom<Task>(command.ExecutionTask);

			Assert.Equal(0, launchCalls);
			Assert.Equal(1, item.OperationValidationCalls);
		}

		[AvaloniaFact]
		public async Task PopupCommandRevalidationFailureDoesNotEscapeAsyncCommand()
		{
			ToolMenuItem popupMenu = new ToolMenuItem
			{
				Label = "Unsafe command",
				Command = new ToolCommand { FileName = "popup.exe" },
			};
			FakeCatalogItem item = new FakeCatalogItem(popupMenu)
			{
				OperationValidationException = new InvalidOperationException("validation failed"),
			};
			int launchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance, (_, _) => launchCalls++);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);
			Assert.Equal(2, menu.Items.Count);
			NativeMenuItem commandItem = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			IAsyncRelayCommand command = Assert.IsAssignableFrom<IAsyncRelayCommand>(commandItem.Command);
			command.Execute(null);
			await Assert.IsAssignableFrom<Task>(command.ExecutionTask);

			Assert.Equal(0, launchCalls);
			Assert.Equal(1, item.OperationValidationCalls);
		}

		sealed class FakeCatalogItem : IToolCatalogItem
		{
			public FakeCatalogItem(ToolMenuItem popupMenu, bool includeDirectory = true)
				: this(popupMenu, includeDirectory ? new DirectoryReference(Path.GetTempPath()) : null)
			{
			}

			public FakeCatalogItem(ToolMenuItem popupMenu, DirectoryReference? directory)
			{
				Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
					"1.0",
					directory,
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
			public bool OperationAllowed { get; set; } = true;
			public Exception? OperationValidationException { get; set; }
			public int OperationValidationCalls { get; private set; }

#pragma warning disable CS0067
			public event Action? OnItemChanged;
#pragma warning restore CS0067

			public void Cancel() { }
			public void Install() { }
			public void Uninstall() { }
			public void Run() { }
			public void OpenDirectory() { }
			public bool TryGetOperationDeployment(out CurrentToolDeploymentInfo? deployment)
			{
				OperationValidationCalls++;
				if (OperationValidationException != null)
				{
					throw OperationValidationException;
				}
				deployment = OperationAllowed && Current?.Dir != null ? Current : null;
				return deployment != null;
			}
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

			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				RequestUpdate();
				return Task.FromResult(ToolCatalogRefreshResult.Success);
			}

			public void RequestUpdate() { }
			public void SetPinned(ToolId id, bool pinned) { }
		}

		sealed class RecordingProcessRunner : IProcessRunner
		{
			public ILaunchBlock? Launch { get; private set; }

			public void Start(ILaunchBlock launch) => Launch = launch;

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}

		sealed class NullToolboxPluginHost : IToolboxPluginHost
		{
			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) { }
			public void OpenToolsForUgs() { }
			public void OpenPluginSettings(Type pluginType) { }
			public IToolboxWindow ShowWindow(Control content, string title) => new NullToolboxWindow();
			public void RevealInFileBrowser(string path) { }
			public void ExitApplication() { }
		}

		sealed class NullToolboxWindow : IToolboxWindow
		{
			public void Activate() { }
			public void Close() { }
#pragma warning disable CS0067
			public event Action? Closed;
#pragma warning restore CS0067
		}
	}
}
