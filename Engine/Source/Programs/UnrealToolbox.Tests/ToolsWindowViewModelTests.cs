// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolsWindowViewModelTests
	{
		sealed class FakeCatalogItem : IToolCatalogItem
		{
			public ToolId Id { get; init; } = new ToolId(Guid.NewGuid().ToString());
			public string Name { get; init; } = "Test Tool";
			public string Description { get; init; } = "Test description";
			public ToolDeploymentInfo? Latest { get; init; }
			public bool IsInstallReady { get; init; } = true;
			public CurrentToolDeploymentInfo? Current { get; init; }
			public PendingToolDeploymentInfo? Pending { get; init; }
			public ToolSourceInfo? Source { get; init; }
			public IReadOnlyList<string> DependencyNames { get; init; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; init; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; init; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned { get; init; }
			public int PinOrder { get; init; }

#pragma warning disable CS0067 // Test items are immutable after construction.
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
				: this(Task.CompletedTask, items)
			{ }

			public FakeCatalog(Task initialRefreshCompletedTask, params IToolCatalogItem[] items)
			{
				InitialRefreshCompletedTask = initialRefreshCompletedTask;
				Items = items;
			}

			public IReadOnlyList<IToolCatalogItem> Items { get; private set; }
			public Task InitialRefreshCompletedTask { get; }
			public bool AutoUpdate { get; set; } = true;

			public event Action? OnItemsChanged;

			public void RequestUpdate() { }
			public void SetPinned(ToolId id, bool pinned) { }

			public void SetItems(params IToolCatalogItem[] items)
			{
				Items = items;
				OnItemsChanged?.Invoke();
			}
		}

		sealed class FakeToolExtensionCatalog : IToolExtensionCatalog
		{
			public IReadOnlyList<ToolExtensionInfo> Items { get; private set; } = Array.Empty<ToolExtensionInfo>();
			public Task InitialRefreshCompletedTask { get; init; } = Task.CompletedTask;
			public int RequestUpdateCount { get; private set; }

			public event Action? OnItemsChanged;

			public void Start() { }
			public void RequestUpdate()
			{
				RequestUpdateCount++;
			}

			public void SetItems(params ToolExtensionInfo[] items)
			{
				Items = items;
				OnItemsChanged?.Invoke();
			}
		}

		sealed class CountingToolExtensionManager : IToolExtensionManager
		{
			readonly ToolExtensionHostInfo[] _hostInfos =
			{
				new ToolExtensionHostInfo
				{
					Host = "hostA",
					DisplayName = "Host A",
				},
				new ToolExtensionHostInfo
				{
					Host = "hostB",
					DisplayName = "Host B",
				},
			};

			public Dictionary<string, ToolExtensionState> States { get; } = new Dictionary<string, ToolExtensionState>(StringComparer.OrdinalIgnoreCase);
			public Dictionary<string, int> StateCallCounts { get; } = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			public int GetStateCallCount { get; private set; }
			public int InvalidateStateCacheCallCount { get; private set; }
			public int InstallCallCount { get; private set; }
			public TaskCompletionSource<ToolExtensionInstallResult>? InstallCompletion { get; set; }

			public bool CanInstall(ToolExtensionInfo extension)
				=> String.Equals(extension.Management, "install", StringComparison.OrdinalIgnoreCase);

			public bool CanUninstall(ToolExtensionInfo extension)
				=> String.Equals(extension.Management, "install", StringComparison.OrdinalIgnoreCase);

			public bool CanInstallHost(ToolExtensionInfo extension)
				=> false;

			public ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension)
			{
				foreach (ToolExtensionHostInfo hostInfo in _hostInfos)
				{
					if (hostInfo.Matches(extension.Host))
					{
						return hostInfo;
					}
				}
				return null;
			}

			public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			{
				GetStateCallCount++;
				StateCallCounts.TryGetValue(extension.Id, out int callCount);
				StateCallCounts[extension.Id] = callCount + 1;
				return Task.FromResult(States.TryGetValue(extension.Id, out ToolExtensionState? state) ? state : ToolExtensionState.NotInstalled);
			}

			public void InvalidateStateCache()
				=> InvalidateStateCacheCallCount++;

			public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			{
				InstallCallCount++;
				return InstallCompletion?.Task ?? Task.FromResult(new ToolExtensionInstallResult(true, "Installed."));
			}

			public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
				=> Task.FromResult(new ToolExtensionInstallResult(true, "Uninstalled."));

			public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
				=> Task.FromResult(new ToolExtensionInstallResult(false, "No host."));
		}

		[AvaloniaFact]
		public void InstalledFilterSwitchesFromAvailableFirstToInstalledOnly()
		{
			FakeCatalogItem installed = new FakeCatalogItem
			{
				Name = "Installed Tool",
				Current = MakeCurrent("000000000000000000000001")
			};
			FakeCatalogItem updateAvailable = new FakeCatalogItem
			{
				Name = "Update Tool",
				Current = MakeCurrent("000000000000000000000002"),
				Latest = MakeDeployment("000000000000000000000003")
			};
			FakeCatalogItem available = new FakeCatalogItem
			{
				Name = "Beta Available Tool",
				Latest = MakeDeployment("000000000000000000000004")
			};
			FakeCatalogItem earlierAvailable = new FakeCatalogItem
			{
				Name = "Alpha Available Tool",
				Latest = MakeDeployment("000000000000000000000005")
			};

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(installed, updateAvailable, available, earlierAvailable));

			Assert.False(viewModel.ShowInstalledOnly);
			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Alpha Available Tool", x.Name),
				x => Assert.Equal("Beta Available Tool", x.Name),
				x => Assert.Equal("Installed Tool", x.Name),
				x => Assert.Equal("Update Tool", x.Name));

			viewModel.ShowInstalledOnly = true;

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Installed Tool", x.Name),
				x => Assert.Equal("Update Tool", x.Name));
		}

		[AvaloniaFact]
		public async Task InitialRefreshShowsPersistedInstalledToolsInDefaultView()
		{
			TaskCompletionSource initialRefresh = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeCatalogItem installed = new FakeCatalogItem
			{
				Name = "Installed Tool",
				Current = MakeCurrent("000000000000000000000001")
			};
			FakeCatalogItem available = new FakeCatalogItem
			{
				Name = "Available Tool",
				Latest = MakeDeployment("000000000000000000000002")
			};
			FakeCatalogItem pending = new FakeCatalogItem
			{
				Name = "Pending Tool",
				Pending = new PendingToolDeploymentInfo(false, "Installing", MakeDeployment("000000000000000000000003"))
			};
			FakeCatalog catalog = new FakeCatalog(initialRefresh.Task, installed);

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog);

			Assert.Collection(viewModel.FilteredItems, x => Assert.Equal("Installed Tool", x.Name));

			catalog.SetItems(installed, available, pending);

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Available Tool", x.Name),
				x => Assert.Equal("Installed Tool", x.Name));

			initialRefresh.SetResult();
			for (int idx = 0; idx < 10 && viewModel.FilteredItems.Count != 3; idx++)
			{
				await Task.Delay(10);
				await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
			}

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Available Tool", x.Name),
				x => Assert.Equal("Installed Tool", x.Name),
				x => Assert.Equal("Pending Tool", x.Name));
		}

		[AvaloniaFact]
		public async Task RemoteToolExtensionsDoNotQueryStateUntilExtensionViewIsShown()
		{
			FakeCatalog catalog = new FakeCatalog();
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, manager, extensionCatalog);

			extensionCatalog.SetItems(MakeRemoteExtension("sample-plugin"));
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Equal(1, viewModel.ToolExtensionCount);
			Assert.Empty(viewModel.FilteredToolExtensions);
			Assert.Equal(0, manager.GetStateCallCount);

			viewModel.ShowToolExtensions = true;

			ToolExtensionItemViewModel row = Assert.Single(viewModel.FilteredToolExtensions);
			Assert.Equal("sample-plugin", row.ExtensionName);
			Assert.Equal("Host A", row.HostLabel);
			Assert.Equal(0, manager.GetStateCallCount);

			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Equal(1, manager.GetStateCallCount);
		}

		[AvaloniaFact]
		public async Task InstalledFilterAppliesToRemoteToolExtensionsAfterStateRefresh()
		{
			FakeCatalog catalog = new FakeCatalog();
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();
			manager.States["installed-plugin"] = ToolExtensionState.Installed;
			manager.States["update-plugin"] = ToolExtensionState.UpdateAvailable("Installed version 1.0.0, expected 2.0.0.");
			manager.States["available-plugin"] = ToolExtensionState.NotInstalled;

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, manager, extensionCatalog);

			extensionCatalog.SetItems(
				MakeRemoteExtension("installed-plugin"),
				MakeRemoteExtension("update-plugin"),
				MakeRemoteExtension("available-plugin"));

			viewModel.ShowToolExtensions = true;
			viewModel.ShowInstalledOnly = true;

			Assert.Empty(viewModel.FilteredToolExtensions);

			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("installed-plugin", x.ExtensionName),
				x => Assert.Equal("update-plugin", x.ExtensionName));
			Assert.Equal(3, manager.GetStateCallCount);
		}

		[AvaloniaFact]
		public async Task ExtensionManageActionsReflectStateRefresh()
		{
			FakeCatalog catalog = new FakeCatalog();
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();
			manager.States["available-plugin"] = ToolExtensionState.NotInstalled;
			manager.States["installed-plugin"] = ToolExtensionState.Installed;
			manager.States["update-plugin"] = ToolExtensionState.UpdateAvailable("Installed version 1.0.0, expected 2.0.0.");

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, manager, extensionCatalog);

			extensionCatalog.SetItems(
				MakeRemoteExtension("available-plugin"),
				MakeRemoteExtension("installed-plugin"),
				MakeRemoteExtension("update-plugin", version: "2.0.0"));

			viewModel.ShowToolExtensions = true;
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			ToolExtensionItemViewModel available = Assert.Single(viewModel.FilteredToolExtensions, x => x.ExtensionName == "available-plugin");
			ToolExtensionItemViewModel installed = Assert.Single(viewModel.FilteredToolExtensions, x => x.ExtensionName == "installed-plugin");
			ToolExtensionItemViewModel update = Assert.Single(viewModel.FilteredToolExtensions, x => x.ExtensionName == "update-plugin");

			Assert.True(available.ShowManageInstall);
			Assert.False(available.ShowManageUninstall);
			Assert.True(available.ShowInstallActionIcon);
			Assert.False(available.ShowActionText);
			Assert.True(installed.ShowManageUninstall);
			Assert.False(installed.ShowManageInstall);
			Assert.True(update.ShowManageUpdate);
			Assert.True(update.ShowManageUninstall);
			Assert.False(update.ShowInstallActionIcon);
			Assert.True(update.ShowUpdateActionIcon);
			Assert.False(update.ShowActionText);
			Assert.Equal("Version 2.0.0", update.VersionText);
			Assert.True(update.ShowVersionText);
		}

		[AvaloniaFact]
		public void HostFilterButtonsSwitchToExtensionViewAndFilterBySelectedHosts()
		{
			FakeCatalog catalog = new FakeCatalog();
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, manager, extensionCatalog);

			extensionCatalog.SetItems(
				MakeRemoteExtension("plugin-a", "hostA"),
				MakeRemoteExtension("plugin-b", "hostB"));

			Assert.False(viewModel.ShowToolExtensions);
			Assert.True(viewModel.ShowToolExtensionHostButtons);
			Assert.Equal(2, viewModel.ToolExtensionHostFilters.Count);

			ToolExtensionHostFilterItem hostAFilter = Assert.Single(viewModel.ToolExtensionHostFilters, x => x.Host == "hostA");
			ToolExtensionHostFilterItem hostBFilter = Assert.Single(viewModel.ToolExtensionHostFilters, x => x.Host == "hostB");

			hostAFilter.IsSelected = true;

			Assert.True(viewModel.ShowToolExtensions);
			Assert.Collection(viewModel.FilteredToolExtensions, x => Assert.Equal("plugin-a", x.ExtensionName));

			hostBFilter.IsSelected = true;

			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("plugin-a", x.ExtensionName),
				x => Assert.Equal("plugin-b", x.ExtensionName));

			hostAFilter.IsSelected = false;

			Assert.Collection(viewModel.FilteredToolExtensions, x => Assert.Equal("plugin-b", x.ExtensionName));

			hostBFilter.IsSelected = false;

			Assert.False(viewModel.ShowToolExtensions);
			Assert.Empty(viewModel.FilteredToolExtensions);
		}

		[AvaloniaFact]
		public void ManualToolExtensionRefreshRequestsCatalogAndRefreshesEveryStatus()
		{
			FakeCatalog catalog = new FakeCatalog();
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, manager, extensionCatalog);

			extensionCatalog.SetItems(MakeRemoteExtension("visible-plugin"), MakeRemoteExtension("hidden-plugin"));
			manager.States["visible-plugin"] = ToolExtensionState.Installed;
			manager.States["hidden-plugin"] = ToolExtensionState.NotInstalled;
			viewModel.ShowToolExtensions = true;
			viewModel.ShowInstalledOnly = true;

			manager.StateCallCounts.TryGetValue("visible-plugin", out int visibleQueriesBeforeRefresh);
			manager.StateCallCounts.TryGetValue("hidden-plugin", out int hiddenQueriesBeforeRefresh);
			viewModel.RefreshToolExtensions();

			Assert.Equal(1, extensionCatalog.RequestUpdateCount);
			Assert.Equal(1, manager.InvalidateStateCacheCallCount);
			Assert.True(manager.StateCallCounts["visible-plugin"] > visibleQueriesBeforeRefresh);
			Assert.True(manager.StateCallCounts["hidden-plugin"] > hiddenQueriesBeforeRefresh);
		}

		[AvaloniaFact]
		public void RemoteCatalogRefreshReplacesChangedExtensionMetadata()
		{
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), new CountingToolExtensionManager(), extensionCatalog);
			ToolExtensionHostFilterItem? hostFilter;

			extensionCatalog.SetItems(MakeRemoteExtension("sample-plugin", version: "1.0.0"));
			hostFilter = Assert.Single(viewModel.ToolExtensionHostFilters);
			hostFilter.IsSelected = true;
			ToolExtensionItemViewModel firstRow = Assert.Single(viewModel.FilteredToolExtensions);

			extensionCatalog.SetItems(MakeRemoteExtension("sample-plugin", version: "2.0.0"));

			ToolExtensionItemViewModel secondRow = Assert.Single(viewModel.FilteredToolExtensions);
			Assert.NotSame(firstRow, secondRow);
			Assert.Equal("Version 2.0.0", secondRow.VersionText);
		}

		[AvaloniaFact]
		public async Task ManageActionsIgnoreSecondInvocationWhileActionIsRunning()
		{
			CountingToolExtensionManager manager = new CountingToolExtensionManager
			{
				InstallCompletion = new TaskCompletionSource<ToolExtensionInstallResult>(TaskCreationOptions.RunContinuationsAsynchronously),
			};
			using ToolExtensionItemViewModel row = new ToolExtensionItemViewModel(MakeRemoteExtension("sample-plugin"), manager);

			row.UpdateAsync();
			row.UpdateAsync();

			Assert.Equal(1, manager.InstallCallCount);
			Assert.False(row.ShowManageUpdate);
			manager.InstallCompletion.SetResult(new ToolExtensionInstallResult(true, "Installed."));
			await Task.Yield();
		}

		static ToolDeploymentInfo MakeDeployment(string id)
			=> new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse(id)), "1.0");

		static CurrentToolDeploymentInfo MakeCurrent(string id)
			=> new CurrentToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse(id)), "1.0", new DirectoryReference(Path.GetTempPath()), new ToolConfig());

		static ToolExtensionInfo MakeRemoteExtension(string id, string host = "hostA", string? version = null)
			=> new ToolExtensionInfo
			{
				ToolId = new ToolId($"remote-test-{id}"),
				ToolName = "Sample Plugins",
				SourceName = "sample-source",
				Host = host,
				Kind = "pluginPackage",
				Id = id,
				DisplayName = id,
				Version = version,
				Management = "install",
				Parameters = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
				{
					["marketplaceName"] = "sample-marketplace",
				},
			};
	}
}
