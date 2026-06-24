// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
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
			public CurrentToolDeploymentInfo? Current { get; init; }
			public PendingToolDeploymentInfo? Pending { get; init; }
			public ToolSourceInfo? Source { get; init; }
			public IReadOnlyList<string> DependencyNames { get; init; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; init; } = Array.Empty<string>();
			public bool IsPinned { get; init; }
			public int PinOrder { get; init; }

#pragma warning disable CS0067 // Test items are immutable after construction.
			public event Action? OnItemChanged;
#pragma warning restore CS0067

			public void Cancel() { }
			public void Install() { }
			public void Uninstall() { }
			public void Run() { }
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
		public async Task InitialRefreshSuppressesPersistedInstalledToolsInDefaultView()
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
			FakeCatalog catalog = new FakeCatalog(initialRefresh.Task, installed);

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog);

			Assert.Empty(viewModel.FilteredItems);

			catalog.SetItems(installed, available);

			Assert.Collection(viewModel.FilteredItems, x => Assert.Equal("Available Tool", x.Name));

			initialRefresh.SetResult();
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Available Tool", x.Name),
				x => Assert.Equal("Installed Tool", x.Name));
		}

		static ToolDeploymentInfo MakeDeployment(string id)
			=> new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse(id)), "1.0");

		static CurrentToolDeploymentInfo MakeCurrent(string id)
			=> new CurrentToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse(id)), "1.0", new DirectoryReference(Path.GetTempPath()), new ToolConfig());
	}
}
