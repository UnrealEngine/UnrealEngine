// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Specialized;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using Avalonia.Threading;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class ToolsWindowViewModelTests
	{
		sealed class FakeCatalogItem : IToolCatalogItem
		{
			public ToolId Id { get; init; } = new ToolId(Guid.NewGuid().ToString());
			public string Name { get; init; } = "Test Tool";
			public string Description { get; init; } = "Test description";
			public ToolDeploymentInfo? Latest { get; init; }
			public bool IsInstallReady { get; set; } = true;
			public CurrentToolDeploymentInfo? Current { get; set; }
			public ToolRuntimeStatus? RuntimeStatus { get; set; }
			public PendingToolDeploymentInfo? Pending { get; init; }
			public ToolSourceInfo? Source { get; init; }
			public IReadOnlyList<string> DependencyNames { get; init; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; init; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; init; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned { get; init; }
			public int PinOrder { get; init; }

			public event Action? OnItemChanged;
			public void RaiseChanged() => OnItemChanged?.Invoke();

			public void Cancel() { }
			public int InstallCalls { get; private set; }
			public int UninstallCalls { get; private set; }
			public Action? InstallAction { get; init; }
			public bool SupportsManagedRootSelection { get; init; }
			public ToolOwnedToolInfo? ToolOwned { get; init; }

			public void Install()
			{
				InstallCalls++;
				InstallAction?.Invoke();
			}

			public Task InstallAsync(ManagedToolInstallRequest request)
			{
				Install();
				return Task.CompletedTask;
			}

			public void Uninstall() => UninstallCalls++;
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
			public int RequestUpdateCount { get; private set; }

			public event Action? OnItemsChanged;

			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				RequestUpdate();
				return Task.FromResult(ToolCatalogRefreshResult.Success);
			}

			public void RequestUpdate()
			{
				RequestUpdateCount++;
			}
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
			public TaskCompletionSource<ToolExtensionInstallResult>? UninstallCompletion { get; set; }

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
				=> UninstallCompletion?.Task ?? Task.FromResult(new ToolExtensionInstallResult(true, "Uninstalled."));

			public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
				=> Task.FromResult(new ToolExtensionInstallResult(false, "No host."));
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void ApplicationRuntimeStatusUsesOneLabelAndPreservesInstallationState(bool external)
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = external ? null : MakeCurrent("000000000000000000000001"),
				ToolOwned = external ? new ToolOwnedToolInfo("Owner", "1", new ExternalToolObservation(ExternalToolPresence.Present), true, "https://example.invalid/setup", CanLaunch: true) : null,
				RuntimeStatus = ToolRuntimeStatus.Running,
			};
			using ToolsWindowItemViewModel model = new ToolsWindowItemViewModel(item, new FakeCatalog(item));
			foreach ((ToolRuntimeStatus? status, string text) in new (ToolRuntimeStatus?, string)[]
			{
				(ToolRuntimeStatus.Running, "Running"),
				(ToolRuntimeStatus.NotRunning, "Installed"),
				(ToolRuntimeStatus.Unknown, "Installed"),
				(null, "Installed"),
			})
			{
				item.RuntimeStatus = status;
				item.RaiseChanged();
				Assert.Equal(text, model.StatusText);
				Assert.Equal(ToolItemCategory.Installed, model.Category);
				Assert.False(model.IsBusy);
				Assert.Equal(status, item.RuntimeStatus);
				Assert.Equal(Color.Parse(status == ToolRuntimeStatus.Running ? "#107C10" : "#33BFFF"), Assert.IsAssignableFrom<ISolidColorBrush>(model.StatusBrush).Color);
				Assert.Contains(text, model.StatusTooltip, StringComparison.Ordinal);
				if (status == ToolRuntimeStatus.Unknown)
				{
					Assert.Contains("could not determine", model.StatusTooltip, StringComparison.Ordinal);
				}
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void ApplicationRuntimeStatusDoesNotHideUpdatesOrFailures(bool failed)
		{
			CurrentToolDeploymentInfo latest = MakeCurrent("000000000000000000000002");
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent("000000000000000000000001"),
				Latest = latest,
				Pending = failed ? new PendingToolDeploymentInfo(true, "Fixture update failed.", latest) : null,
				RuntimeStatus = ToolRuntimeStatus.Running,
			};
			using ToolsWindowItemViewModel model = new ToolsWindowItemViewModel(item, new FakeCatalog(item));
			if (failed)
			{
				Assert.Contains(model.StatusText, new[] { "Retry", "Failed" });
				Assert.Equal(Color.Parse("#D13438"), Assert.IsAssignableFrom<ISolidColorBrush>(model.StatusBrush).Color);
			}
			else
			{
				Assert.Equal("Update", model.StatusText);
				Assert.True(model.ShowUpdate);
			}
			Assert.True(model.IsStatusBadgeClickable);
			Assert.Contains("process is running", model.StatusTooltip, StringComparison.Ordinal);
		}

		[AvaloniaFact]
		public void LocalSearchSuggestionsCoverToolsExtensionsAndExtensionKeywords()
		{
			FakeCatalogItem buildTool = new FakeCatalogItem
			{
				Name = "Build Monitor",
				Current = MakeCurrent("000000000000000000000001"),
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
			};
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(buildTool), new CountingToolExtensionManager(), extensionCatalog);
			extensionCatalog.SetItems(MakeRemoteExtension("automation-extension") with
			{
				DisplayName = "Rider Automation",
				Keywords = new[] { "build" },
			});

			viewModel.SearchText = "b";
			Assert.Empty(viewModel.SearchSuggestions);
			Assert.False(viewModel.ShowSearchSuggestions);

			viewModel.SearchText = "build";

			Assert.Collection(
				viewModel.SearchSuggestions,
				x =>
				{
					Assert.Equal("Build Monitor", x.Label);
					Assert.Equal("Installed", x.Detail);
					Assert.False(x.IsToolExtension);
					Assert.True(x.ShowDetailText);
					Assert.False(x.ShowHostIcon);
					Assert.False(x.ShowFallbackHostIcon);
				},
				x =>
				{
					Assert.Equal("Rider Automation", x.Label);
					Assert.Equal("Host A", x.Detail);
					Assert.True(x.IsToolExtension);
					Assert.False(x.ShowDetailText);
					Assert.True(x.ShowFallbackHostIcon);
				});
			Assert.True(viewModel.ShowSearchSuggestions);

			ToolSearchSuggestion extensionSuggestion = viewModel.SearchSuggestions[1];
			viewModel.ApplySearchSuggestion(extensionSuggestion);

			Assert.Equal("build", viewModel.SearchText);
			Assert.True(viewModel.ShowToolExtensions);
			Assert.False(viewModel.ShowSourceFilter);
			Assert.True(Assert.Single(viewModel.ToolExtensionHostFilters).IsSelected);
			Assert.Collection(viewModel.ActiveFilters, x => Assert.Equal("Host A", x.Label));
			Assert.False(viewModel.ShowSearchSuggestions);
			Assert.Collection(viewModel.FilteredToolExtensions, x => Assert.Equal("Rider Automation", x.ExtensionName));

			viewModel.RemoveFilter(Assert.Single(viewModel.ActiveFilters));

			Assert.False(viewModel.ShowToolExtensions);
			Assert.True(viewModel.ShowSourceFilter);
			Assert.Empty(viewModel.ActiveFilters);
			Assert.Collection(viewModel.FilteredItems, x => Assert.Equal("Build Monitor", x.Name));

			viewModel.ApplySearchSuggestion(extensionSuggestion);
			Assert.True(viewModel.ShowToolExtensions);

			viewModel.ClearFilters();

			Assert.False(viewModel.ShowToolExtensions);
			Assert.True(viewModel.ShowSourceFilter);
			Assert.Equal("build", viewModel.SearchText);
		}

		[AvaloniaFact]
		public void ExtensionCatalogRefreshReplacesDisposedSearchSuggestionsAndClosesWhenEmpty()
		{
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), new CountingToolExtensionManager(), extensionCatalog);
			extensionCatalog.SetItems(MakeRemoteExtension("build-original") with { DisplayName = "Build Original" });
			viewModel.SearchText = "build";
			ToolSearchSuggestion originalSuggestion = Assert.Single(viewModel.SearchSuggestions);

			extensionCatalog.SetItems(MakeRemoteExtension("build-replacement") with { DisplayName = "Build Replacement" });

			ToolSearchSuggestion replacementSuggestion = Assert.Single(viewModel.SearchSuggestions);
			Assert.Equal("Build Replacement", replacementSuggestion.Label);
			Assert.NotSame(originalSuggestion.ExtensionItem, replacementSuggestion.ExtensionItem);
			Assert.True(viewModel.ShowSearchSuggestions);

			viewModel.ShowSearchSuggestions = false;
			extensionCatalog.SetItems(MakeRemoteExtension("build-background") with { DisplayName = "Build Background" });

			Assert.Equal("Build Background", Assert.Single(viewModel.SearchSuggestions).Label);
			Assert.False(viewModel.ShowSearchSuggestions);

			viewModel.SearchText = "build b";
			Assert.True(viewModel.ShowSearchSuggestions);

			extensionCatalog.SetItems();

			Assert.Empty(viewModel.SearchSuggestions);
			Assert.False(viewModel.ShowSearchSuggestions);
		}

		[AvaloniaFact]
		public void ToolItemStateChangeRefreshesSearchSuggestionInstallationStatus()
		{
			FakeCatalogItem item = new FakeCatalogItem { Name = "Build Monitor" };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(item));
			viewModel.SearchText = "build";
			Assert.Equal("Not installed", Assert.Single(viewModel.SearchSuggestions).Detail);

			item.Current = MakeCurrent("000000000000000000000001");
			item.RaiseChanged();
			Dispatcher.UIThread.RunJobs();

			Assert.Equal("Installed", Assert.Single(viewModel.SearchSuggestions).Detail);
		}

		[AvaloniaFact]
		public void ItemChangesFromOneCatalogUpdateRebuildTheViewOnce()
		{
			// The catalog notifies each changed item in turn. One full rebuild per item blocked the UI thread
			// for the whole refresh when many tools changed together.
			FakeCatalogItem first = new FakeCatalogItem { Name = "LaunchIt" };
			FakeCatalogItem second = new FakeCatalogItem { Name = "Coordinator" };
			FakeCatalogItem third = new FakeCatalogItem { Name = "PackRat" };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(first, second, third));
			viewModel.SearchText = "launch";
			Dispatcher.UIThread.RunJobs();
			int rebuilds = 0;
			viewModel.SearchSuggestions.CollectionChanged += (_, args) =>
			{
				if (args.Action == NotifyCollectionChangedAction.Reset)
				{
					rebuilds++;
				}
			};

			first.Current = MakeCurrent("000000000000000000000001");
			first.RaiseChanged();
			second.RaiseChanged();
			third.RaiseChanged();
			Dispatcher.UIThread.RunJobs();

			Assert.Equal(1, rebuilds);
			Assert.Equal("Installed", Assert.Single(viewModel.SearchSuggestions).Detail);
		}

		[AvaloniaFact]
		public void SelectingToolSuggestionChangesOnlyConflictingFiltersAndPreservesOtherMatches()
		{
			FakeCatalogItem selected = new FakeCatalogItem
			{
				Name = "VK Secure Sidecar",
				Current = MakeCurrent("000000000000000000000001"),
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
			};
			FakeCatalogItem related = new FakeCatalogItem
			{
				Name = "VK Build Monitor",
				Current = MakeCurrent("000000000000000000000002"),
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
			};
			FakeCatalogItem otherSource = new FakeCatalogItem
			{
				Name = "VK Other Source",
				Current = MakeCurrent("000000000000000000000003"),
				Source = new ToolSourceInfo(ToolSourceKind.External, "Internal Catalog"),
			};
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(selected, related, otherSource));
			viewModel.SearchText = "vk";
			viewModel.SelectedStatusIndex = 2;
			viewModel.SelectSourceFilter(ToolSourceKind.External);
			viewModel.SelectedSortIndex = 1;

			ToolSearchSuggestion suggestion = Assert.Single(viewModel.SearchSuggestions, x => x.Label == "VK Secure Sidecar");
			viewModel.ApplySearchSuggestion(suggestion);

			Assert.Equal("vk", viewModel.SearchText);
			Assert.Equal(1, viewModel.SelectedStatusIndex);
			Assert.Equal("Horde", viewModel.SourceOptions[viewModel.SelectedSourceIndex].Label);
			Assert.True(Assert.Single(viewModel.SourceOptions, option => option.Label == "Horde").IsSelected);
			Assert.True(Assert.Single(viewModel.SourceOptions, option => option.Label == "Internal Catalog").IsSelected);
			Assert.Equal(1, viewModel.SelectedSortIndex);
			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("VK Secure Sidecar", x.Name),
				x => Assert.Equal("VK Other Source", x.Name),
				x => Assert.Equal("VK Build Monitor", x.Name));
			Assert.False(viewModel.ShowSearchSuggestions);
		}

		[AvaloniaFact]
		public void SelectingExtensionSuggestionAddsOnlyItsMissingHostAndPreservesExistingHostMatches()
		{
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), new CountingToolExtensionManager(), extensionCatalog);
			extensionCatalog.SetItems(
				MakeRemoteExtension("build-host-a", "hostA") with { DisplayName = "Build Host A" },
				MakeRemoteExtension("build-host-b", "hostB") with { DisplayName = "Build Host B" });
			ToolExtensionHostFilterItem hostA = Assert.Single(viewModel.ToolExtensionHostFilters, x => x.Host == "hostA");
			ToolExtensionHostFilterItem hostB = Assert.Single(viewModel.ToolExtensionHostFilters, x => x.Host == "hostB");
			hostA.IsSelected = true;
			viewModel.SearchText = "build";

			ToolSearchSuggestion suggestion = Assert.Single(viewModel.SearchSuggestions, x => x.Label == "Build Host B");
			viewModel.ApplySearchSuggestion(suggestion);

			Assert.Equal("build", viewModel.SearchText);
			Assert.True(hostA.IsSelected);
			Assert.True(hostB.IsSelected);
			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("Build Host A", x.ExtensionName),
				x => Assert.Equal("Build Host B", x.ExtensionName));
			Assert.False(viewModel.ShowSearchSuggestions);
		}

		[AvaloniaFact]
		public void ActiveFilterChipsCanBeRemovedAndClearAllPreservesSearchAndSorting()
		{
			FakeCatalogItem installed = new FakeCatalogItem
			{
				Name = "Build Monitor",
				Current = MakeCurrent("000000000000000000000001"),
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
			};
			FakeCatalogItem available = new FakeCatalogItem
			{
				Name = "Build Insights",
				Latest = MakeDeployment("000000000000000000000002"),
				Source = new ToolSourceInfo(ToolSourceKind.External, "Internal Catalog"),
			};
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(installed, available));
			viewModel.SearchText = "build";
			viewModel.SelectedSortIndex = 1;
			viewModel.GroupInstalledFirst = false;
			viewModel.SelectedStatusIndex = 1;
			viewModel.SelectSourceFilter(ToolSourceKind.Horde);

			Assert.Collection(
				viewModel.ActiveFilters,
				x => Assert.Equal("Installed", x.Label),
				x => Assert.Equal("Horde", x.Label));
			Assert.True(viewModel.HasActiveFilters);

			viewModel.RemoveFilter(viewModel.ActiveFilters[0]);

			Assert.Equal(0, viewModel.SelectedStatusIndex);
			Assert.Collection(viewModel.ActiveFilters, x => Assert.Equal("Horde", x.Label));

			viewModel.ClearFilters();

			Assert.Empty(viewModel.ActiveFilters);
			Assert.False(viewModel.HasActiveFilters);
			Assert.Equal(0, viewModel.SelectedSourceIndex);
			Assert.Equal("build", viewModel.SearchText);
			Assert.Equal(1, viewModel.SelectedSortIndex);
			Assert.False(viewModel.GroupInstalledFirst);
			Assert.Equal(2, viewModel.FilteredItems.Count);
		}

		[AvaloniaFact]
		public void ExternalSourceFilterUsesStableSourceDetail()
		{
			FakeCatalogItem external = new FakeCatalogItem
			{
				Name = "External Tool",
				Source = new ToolSourceInfo(ToolSourceKind.External, "Internal Catalog"),
			};
			FakeCatalogItem github = new FakeCatalogItem
			{
				Name = "GitHub Tool",
				Source = new ToolSourceInfo(ToolSourceKind.GitHub, "GitHub Catalog"),
			};

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(external, github));
			int externalIndex = viewModel.SourceOptions
				.Select((option, index) => (option, index))
				.Single(entry => entry.option.Label == "Internal Catalog")
				.index;

			viewModel.SelectedSourceIndex = externalIndex;

			ToolsWindowItemViewModel item = Assert.Single(viewModel.FilteredItems);
			Assert.Equal("External Tool", item.Name);
		}

		[AvaloniaFact]
		public void SourceFilterGroupsToolOwnedDistributionsUnderExternal()
		{
			ToolSourceInfo listing = new ToolSourceInfo(ToolSourceKind.External, "Listing Catalog");
			ExternalToolObservation absent = new ExternalToolObservation(ExternalToolPresence.Absent);
			FakeCatalogItem distributed = new FakeCatalogItem { Name = "Distributed", Source = listing, ToolOwned = new ToolOwnedToolInfo("Acme Shell", "rev-1", absent, true, null, SourceName: "Acme Store") };
			FakeCatalogItem npm = new FakeCatalogItem { Name = "Npm Tool", Source = listing, ToolOwned = new ToolOwnedToolInfo("Npm Tool", "rev-1", absent, true, null, SourceName: "npm") };
			FakeCatalogItem winget = new FakeCatalogItem { Name = "Winget Tool", Source = listing, ToolOwned = new ToolOwnedToolInfo("Winget Tool", "rev-1", absent, true, null, SourceName: "winget") };
			FakeCatalogItem undeclared = new FakeCatalogItem { Name = "Undeclared", Source = listing, ToolOwned = new ToolOwnedToolInfo("LaunchIt", "rev-1", absent, true, null) };
			FakeCatalogItem horde = new FakeCatalogItem { Name = "Horde Tool", Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde") };

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(distributed, npm, winget, undeclared, horde));

			// The filter must match the card chips, so the listing catalog never appears as a source.
			Assert.DoesNotContain(viewModel.SourceOptions, option => option.Label == "Listing Catalog");
			Assert.Single(viewModel.SourceOptions, option => option.Label == "External").IsSelected = true;
			Assert.Equal(3, viewModel.FilteredItems.Count);
			Assert.All(viewModel.FilteredItems, item => Assert.Equal("External", item.SourceLabel));
		}

		[AvaloniaFact]
		public void SourceSelectionsCanBeCombinedRemovedIndividuallyAndReset()
		{
			FakeCatalogItem horde = new FakeCatalogItem
			{
				Name = "Horde Tool",
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
			};
			FakeCatalogItem external = new FakeCatalogItem
			{
				Name = "External Tool",
				Source = new ToolSourceInfo(ToolSourceKind.External, "Internal Catalog"),
			};
			FakeCatalogItem github = new FakeCatalogItem
			{
				Name = "GitHub Tool",
				Source = new ToolSourceInfo(ToolSourceKind.GitHub, "GitHub Catalog"),
			};
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(horde, external, github));
			SourceOptionItem allSources = viewModel.SourceOptions[0];
			SourceOptionItem hordeSource = Assert.Single(viewModel.SourceOptions, option => option.Label == "Horde");
			SourceOptionItem externalSource = Assert.Single(viewModel.SourceOptions, option => option.Label == "Internal Catalog");

			Assert.True(allSources.IsSelected);
			Assert.Equal(0, viewModel.SelectedSourceCount);
			Assert.False(viewModel.HasSelectedSources);
			hordeSource.IsSelected = true;
			Assert.Equal(1, viewModel.SelectedSourceCount);
			Assert.True(viewModel.HasSelectedSources);
			externalSource.IsSelected = true;

			Assert.False(allSources.IsSelected);
			Assert.Equal(2, viewModel.SelectedSourceCount);
			Assert.Collection(
				viewModel.FilteredItems,
				item => Assert.Equal("External Tool", item.Name),
				item => Assert.Equal("Horde Tool", item.Name));
			Assert.Collection(
				viewModel.ActiveFilters,
				filter => Assert.Equal("Horde", filter.Label),
				filter => Assert.Equal("Internal Catalog", filter.Label));

			viewModel.RemoveFilter(viewModel.ActiveFilters[0]);

			Assert.False(hordeSource.IsSelected);
			Assert.True(externalSource.IsSelected);
			Assert.Equal(1, viewModel.SelectedSourceCount);
			Assert.Equal("External Tool", Assert.Single(viewModel.FilteredItems).Name);
			Assert.Equal("Internal Catalog", Assert.Single(viewModel.ActiveFilters).Label);

			allSources.IsSelected = true;

			Assert.False(externalSource.IsSelected);
			Assert.Equal(0, viewModel.SelectedSourceCount);
			Assert.False(viewModel.HasSelectedSources);
			Assert.Empty(viewModel.ActiveFilters);
			Assert.Equal(3, viewModel.FilteredItems.Count);
		}

		[AvaloniaFact]
		public void SelectedSourcesSurviveCatalogRefresh()
		{
			FakeCatalogItem horde = new FakeCatalogItem
			{
				Name = "Horde Tool",
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
			};
			FakeCatalogItem external = new FakeCatalogItem
			{
				Name = "External Tool",
				Source = new ToolSourceInfo(ToolSourceKind.External, "Internal Catalog"),
			};
			FakeCatalog catalog = new FakeCatalog(horde, external);
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog);
			Assert.Single(viewModel.SourceOptions, option => option.Label == "Horde").IsSelected = true;
			Assert.Single(viewModel.SourceOptions, option => option.Label == "Internal Catalog").IsSelected = true;

			catalog.SetItems(horde, external, new FakeCatalogItem
			{
				Name = "GitHub Tool",
				Source = new ToolSourceInfo(ToolSourceKind.GitHub, "GitHub Catalog"),
			});

			Assert.True(Assert.Single(viewModel.SourceOptions, option => option.Label == "Horde").IsSelected);
			Assert.True(Assert.Single(viewModel.SourceOptions, option => option.Label == "Internal Catalog").IsSelected);
			Assert.Equal(2, viewModel.SelectedSourceCount);
			Assert.False(Assert.Single(viewModel.SourceOptions, option => option.Label == "GitHub Catalog").IsSelected);
			Assert.Equal(2, viewModel.FilteredItems.Count);
		}

		[AvaloniaFact]
		public void SourceSelectionDoesNotExpandToAnotherSourceKindWithTheSameLabelAfterRefresh()
		{
			FakeCatalogItem github = new FakeCatalogItem
			{
				Name = "GitHub Tool",
				Source = new ToolSourceInfo(ToolSourceKind.GitHub, "Internal Catalog"),
			};
			FakeCatalogItem external = new FakeCatalogItem
			{
				Name = "External Tool",
				Source = new ToolSourceInfo(ToolSourceKind.External, "Internal Catalog"),
			};
			FakeCatalog catalog = new FakeCatalog(github, external);
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog);
			viewModel.SourceOptions.Last(option => option.Label == "Internal Catalog").IsSelected = true;

			catalog.SetItems(github, external);

			SourceOptionItem[] matchingSources = viewModel.SourceOptions.Where(option => option.Label == "Internal Catalog").ToArray();
			Assert.Collection(matchingSources, option => Assert.False(option.IsSelected), option => Assert.True(option.IsSelected));
			Assert.Equal(1, viewModel.SelectedSourceCount);
			Assert.Equal("External Tool", Assert.Single(viewModel.FilteredItems).Name);
		}

		[AvaloniaFact]
		public void InstalledFilterPreservesInstalledFirstAlphabeticalOrdering()
		{
			FakeCatalogItem installed = new FakeCatalogItem
			{
				Name = "Alpha Installed Tool",
				Current = MakeCurrent("000000000000000000000001")
			};
			FakeCatalogItem updateAvailable = new FakeCatalogItem
			{
				Name = "Beta Installed Tool",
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
				x => Assert.Equal("Alpha Installed Tool", x.Name),
				x => Assert.Equal("Beta Installed Tool", x.Name),
				x => Assert.Equal("Alpha Available Tool", x.Name),
				x => Assert.Equal("Beta Available Tool", x.Name));

			viewModel.ShowInstalledOnly = true;

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Alpha Installed Tool", x.Name),
				x => Assert.Equal("Beta Installed Tool", x.Name));
		}

		[AvaloniaFact]
		public void ToolStatusAndSortOptionsApplyIndependentlyAcrossInstalledAndAvailableItems()
		{
			FakeCatalogItem installedZulu = new FakeCatalogItem
			{
				Name = "Zulu Tool",
				Current = MakeCurrent("000000000000000000000001"),
			};
			FakeCatalogItem installedBeta = new FakeCatalogItem
			{
				Name = "Beta Tool",
				Current = MakeCurrent("000000000000000000000002"),
			};
			FakeCatalogItem availableAlpha = new FakeCatalogItem
			{
				Name = "Alpha Tool",
				Latest = MakeDeployment("000000000000000000000003"),
			};
			FakeCatalogItem availableGamma = new FakeCatalogItem
			{
				Name = "Gamma Tool",
				Latest = MakeDeployment("000000000000000000000004"),
			};

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(installedZulu, availableGamma, installedBeta, availableAlpha));

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Beta Tool", x.Name),
				x => Assert.Equal("Zulu Tool", x.Name),
				x => Assert.Equal("Alpha Tool", x.Name),
				x => Assert.Equal("Gamma Tool", x.Name));

			viewModel.SelectedSortIndex = 1;

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Zulu Tool", x.Name),
				x => Assert.Equal("Beta Tool", x.Name),
				x => Assert.Equal("Gamma Tool", x.Name),
				x => Assert.Equal("Alpha Tool", x.Name));

			viewModel.GroupInstalledFirst = false;

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Zulu Tool", x.Name),
				x => Assert.Equal("Gamma Tool", x.Name),
				x => Assert.Equal("Beta Tool", x.Name),
				x => Assert.Equal("Alpha Tool", x.Name));

			viewModel.SelectedStatusIndex = 2;

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Gamma Tool", x.Name),
				x => Assert.Equal("Alpha Tool", x.Name));

			viewModel.SelectedStatusIndex = 1;

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Zulu Tool", x.Name),
				x => Assert.Equal("Beta Tool", x.Name));
		}

		[AvaloniaFact]
		public void DuplicateToolNamesUseStableIdentifiersRatherThanLegacyPinOrder()
		{
			FakeCatalogItem pinned = new FakeCatalogItem
			{
				Id = new ToolId("tool-zulu"),
				Name = "Shared Tool",
				Current = MakeCurrent("000000000000000000000001"),
				IsPinned = true,
				PinOrder = 0,
			};
			FakeCatalogItem unpinned = new FakeCatalogItem
			{
				Id = new ToolId("tool-alpha"),
				Name = "Shared Tool",
				Current = MakeCurrent("000000000000000000000002"),
			};

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(pinned, unpinned));

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("tool-alpha", x.Item.Id.ToString()),
				x => Assert.Equal("tool-zulu", x.Item.Id.ToString()));
		}

		[AvaloniaFact]
		public void DisplayPreferencesSurviveViewModelRestartWithoutOverwritingEachOther()
		{
			DirectoryReference tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "InstalledFilter", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(tempDir);
			FileReference settingsFile = FileReference.Combine(tempDir, "ToolsSettings.json");

			try
			{
				JsonConfig<ToolsSettings> firstConfig = new JsonConfig<ToolsSettings>(settingsFile);
				using (ToolsWindowViewModel firstViewModel = new ToolsWindowViewModel(new FakeCatalog(), NullToolExtensionManager.Instance, null, settings: firstConfig))
				{
					firstViewModel.ShowInstalledOnly = true;
					firstViewModel.SelectedSortIndex = 1;
					firstViewModel.GroupInstalledFirst = false;
					firstViewModel.IsGridView = true;
				}

				JsonConfig<ToolsSettings> enabledConfig = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.True(enabledConfig.LoadSettings());
				using (ToolsWindowViewModel enabledViewModel = new ToolsWindowViewModel(new FakeCatalog(), NullToolExtensionManager.Instance, null, settings: enabledConfig))
				{
					Assert.True(enabledViewModel.ShowInstalledOnly);
					Assert.Equal(1, enabledViewModel.SelectedStatusIndex);
					Assert.Equal(1, enabledViewModel.SelectedSortIndex);
					Assert.False(enabledViewModel.GroupInstalledFirst);
					Assert.True(enabledViewModel.IsGridView);
					Assert.False(enabledViewModel.IsListView);
					enabledViewModel.SelectedStatusIndex = 2;
					enabledViewModel.SelectedSortIndex = 0;
				}

				JsonConfig<ToolsSettings> disabledConfig = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.True(disabledConfig.LoadSettings());
				using (ToolsWindowViewModel disabledViewModel = new ToolsWindowViewModel(new FakeCatalog(), NullToolExtensionManager.Instance, null, settings: disabledConfig))
				{
					Assert.False(disabledViewModel.ShowInstalledOnly);
					Assert.Equal(2, disabledViewModel.SelectedStatusIndex);
					Assert.Equal(0, disabledViewModel.SelectedSortIndex);
					Assert.False(disabledViewModel.GroupInstalledFirst);
					Assert.True(disabledViewModel.IsGridView);
					disabledViewModel.IsGridView = false;
				}

				JsonConfig<ToolsSettings> listConfig = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.True(listConfig.LoadSettings());
				using ToolsWindowViewModel listViewModel = new ToolsWindowViewModel(new FakeCatalog(), NullToolExtensionManager.Instance, null, settings: listConfig);
				Assert.False(listViewModel.ShowInstalledOnly);
				Assert.Equal(2, listViewModel.SelectedStatusIndex);
				Assert.Equal(0, listViewModel.SelectedSortIndex);
				Assert.False(listViewModel.GroupInstalledFirst);
				Assert.False(listViewModel.IsGridView);
				Assert.True(listViewModel.IsListView);
			}
			finally
			{
				Directory.Delete(tempDir.FullName, recursive: true);
			}
		}

		[AvaloniaFact]
		public void LegacyToolsSettingsUseDefaultSortAndListView()
		{
			DirectoryReference tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "LegacyToolsSettings", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(tempDir);
			FileReference settingsFile = FileReference.Combine(tempDir, "ToolsSettings.json");

			try
			{
				File.WriteAllText(settingsFile.FullName, "{\"showInstalledOnly\":true}");
				JsonConfig<ToolsSettings> settings = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.True(settings.LoadSettings());

				using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), NullToolExtensionManager.Instance, null, settings: settings);

				Assert.True(viewModel.ShowInstalledOnly);
				Assert.Equal(1, viewModel.SelectedStatusIndex);
				Assert.Equal(0, viewModel.SelectedSortIndex);
				Assert.True(viewModel.GroupInstalledFirst);
				Assert.False(viewModel.IsGridView);
				Assert.True(viewModel.IsListView);
			}
			finally
			{
				Directory.Delete(tempDir.FullName, recursive: true);
			}
		}

		[AvaloniaFact]
		public void InvalidSavedDisplayOptionsFallBackWithoutResettingOtherPreferences()
		{
			DirectoryReference tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "InvalidToolSort", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(tempDir);
			FileReference settingsFile = FileReference.Combine(tempDir, "ToolsSettings.json");

			try
			{
				JsonConfig<ToolsSettings> writer = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.True(writer.UpdateSettings(new ToolsSettings
				{
					ShowInstalledOnly = false,
					SelectedStatusIndex = 42,
					SelectedSortIndex = 42,
					GroupInstalledFirst = false,
					IsGridView = true,
				}));
				JsonConfig<ToolsSettings> settings = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.True(settings.LoadSettings());

				using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), NullToolExtensionManager.Instance, null, settings: settings);

				Assert.False(viewModel.ShowInstalledOnly);
				Assert.Equal(0, viewModel.SelectedStatusIndex);
				Assert.Equal(0, viewModel.SelectedSortIndex);
				Assert.False(viewModel.GroupInstalledFirst);
				Assert.True(viewModel.IsGridView);

				viewModel.SelectedSortIndex = 1;

				Assert.False(settings.Current.ShowInstalledOnly);
				Assert.Equal(0, settings.Current.SelectedStatusIndex);
				Assert.Equal(1, settings.Current.SelectedSortIndex);
				Assert.False(settings.Current.GroupInstalledFirst);
				Assert.True(settings.Current.IsGridView);
			}
			finally
			{
				Directory.Delete(tempDir.FullName, recursive: true);
			}
		}

		[AvaloniaFact]
		public async Task PersistedInstalledFilterAppliesToToolsAndExtensionsAfterRestart()
		{
			DirectoryReference tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "InstalledFilter", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(tempDir);
			FileReference settingsFile = FileReference.Combine(tempDir, "ToolsSettings.json");

			try
			{
				JsonConfig<ToolsSettings> writer = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.True(writer.UpdateSettings(new ToolsSettings { ShowInstalledOnly = true }));

				FakeCatalogItem installedTool = new FakeCatalogItem
				{
					Name = "Installed Tool",
					Current = MakeCurrent("000000000000000000000001")
				};
				FakeCatalogItem availableTool = new FakeCatalogItem
				{
					Name = "Available Tool",
					Latest = MakeDeployment("000000000000000000000002")
				};
				FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
				extensionCatalog.SetItems(MakeRemoteExtension("installed-plugin"), MakeRemoteExtension("available-plugin"));
				CountingToolExtensionManager extensionManager = new CountingToolExtensionManager();
				extensionManager.States["installed-plugin"] = ToolExtensionState.Installed;
				extensionManager.States["available-plugin"] = ToolExtensionState.NotInstalled;

				JsonConfig<ToolsSettings> restartedConfig = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.True(restartedConfig.LoadSettings());
				using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(
					new FakeCatalog(installedTool, availableTool),
					extensionManager,
					extensionCatalog,
					settings: restartedConfig);

				Assert.True(viewModel.ShowInstalledOnly);
				Assert.Collection(viewModel.FilteredItems, x => Assert.Equal("Installed Tool", x.Name));

				viewModel.ShowToolExtensions = true;
				await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
				await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

				Assert.Collection(viewModel.FilteredToolExtensions, x => Assert.Equal("installed-plugin", x.ExtensionName));
			}
			finally
			{
				Directory.Delete(tempDir.FullName, recursive: true);
			}
		}

		[AvaloniaFact]
		public void CorruptToolsSettingsCannotBeOverwrittenByDisplayPreferenceChanges()
		{
			DirectoryReference tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "InstalledFilter", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(tempDir);
			FileReference settingsFile = FileReference.Combine(tempDir, "ToolsSettings.json");
			const string malformedJson = "{ malformed json";

			try
			{
				File.WriteAllText(settingsFile.FullName, malformedJson);
				JsonConfig<ToolsSettings> config = new JsonConfig<ToolsSettings>(settingsFile);
				Assert.False(config.LoadSettings());
				using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(
					new FakeCatalog(),
					NullToolExtensionManager.Instance,
					null,
					settings: config,
					logger: NullLogger<ToolsWindowViewModel>.Instance);

				Exception? exception = Record.Exception(() =>
				{
					viewModel.ShowInstalledOnly = true;
					viewModel.SelectedStatusIndex = 2;
					viewModel.SelectedSortIndex = 1;
					viewModel.GroupInstalledFirst = false;
					viewModel.IsGridView = true;
				});

				Assert.Null(exception);
				Assert.False(viewModel.ShowInstalledOnly);
				Assert.Equal(0, viewModel.SelectedStatusIndex);
				Assert.Equal(0, viewModel.SelectedSortIndex);
				Assert.True(viewModel.GroupInstalledFirst);
				Assert.False(viewModel.IsGridView);
				Assert.True(viewModel.IsListView);
				Assert.Equal(malformedJson, File.ReadAllText(settingsFile.FullName));
			}
			finally
			{
				Directory.Delete(tempDir.FullName, recursive: true);
			}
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
				x => Assert.Equal("Installed Tool", x.Name),
				x => Assert.Equal("Available Tool", x.Name));

			initialRefresh.SetResult();
			for (int idx = 0; idx < 10 && viewModel.FilteredItems.Count != 3; idx++)
			{
				await Task.Delay(10);
				await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
			}

			Assert.Collection(
				viewModel.FilteredItems,
				x => Assert.Equal("Installed Tool", x.Name),
				x => Assert.Equal("Pending Tool", x.Name),
				x => Assert.Equal("Available Tool", x.Name));
		}

		[AvaloniaFact]
		public async Task RemoteToolExtensionsPrepareInBackgroundWithoutChangingVisibleTab()
		{
			FakeCatalog catalog = new FakeCatalog();
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, manager, extensionCatalog);

			extensionCatalog.SetItems(MakeRemoteExtension("sample-plugin"));

			Assert.Equal(1, viewModel.ToolExtensionCount);
			Assert.Empty(viewModel.FilteredToolExtensions);
			Assert.Equal(0, manager.GetStateCallCount);

			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			ToolExtensionItemViewModel row = Assert.Single(viewModel.FilteredToolExtensions);
			Assert.Equal("sample-plugin", row.ExtensionName);
			Assert.Equal("Host A", row.HostLabel);
			Assert.Equal(1, manager.GetStateCallCount);
			Assert.False(viewModel.ShowToolExtensions);
			Assert.True(viewModel.ShowToolList);
			Assert.False(viewModel.ShowToolExtensionResults);

			int collectionChanges = 0;
			viewModel.FilteredToolExtensions.CollectionChanged += (_, _) => collectionChanges++;
			for (int visit = 0; visit < 3; visit++)
			{
				viewModel.ShowToolExtensions = true;
				Assert.Same(row, Assert.Single(viewModel.FilteredToolExtensions));
				Assert.True(viewModel.ShowToolExtensionResults);
				viewModel.ShowToolExtensions = false;
				Assert.Same(row, Assert.Single(viewModel.FilteredToolExtensions));
			}

			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Equal(0, collectionChanges);
			Assert.Equal(1, manager.GetStateCallCount);
		}

		[AvaloniaFact]
		public async Task BackgroundToolExtensionPreparationUsesLatestCatalog()
		{
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), manager, extensionCatalog);

			extensionCatalog.SetItems(MakeRemoteExtension("removed-plugin"));
			extensionCatalog.SetItems(MakeRemoteExtension("current-plugin"));
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Equal("current-plugin", Assert.Single(viewModel.FilteredToolExtensions).ExtensionIdText);
			Assert.False(manager.StateCallCounts.ContainsKey("removed-plugin"));
			Assert.Equal(1, manager.StateCallCounts["current-plugin"]);
		}

		[AvaloniaFact]
		public async Task DisposedToolWindowSkipsQueuedExtensionPreparation()
		{
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), manager, extensionCatalog);
			extensionCatalog.SetItems(MakeRemoteExtension("sample-plugin"));

			viewModel.Dispose();
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Equal(0, manager.GetStateCallCount);
			Assert.Empty(viewModel.FilteredToolExtensions);
		}

		[AvaloniaFact]
		public async Task BackgroundInstalledStatusUpdatesAreCoalescedAndPreserveToolRows()
		{
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();
			FakeCatalogItem tool = new FakeCatalogItem { Name = "Available tool" };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(tool), manager, extensionCatalog);
			ToolExtensionInfo[] extensions = Enumerable.Range(0, 40).Select(index => MakeRemoteExtension($"plugin-{index:00}")).ToArray();
			foreach (ToolExtensionInfo extension in extensions.Skip(20))
			{
				manager.States[extension.Id] = ToolExtensionState.Installed;
			}
			int extensionResets = 0;
			int toolChanges = 0;
			viewModel.FilteredToolExtensions.CollectionChanged += (_, args) =>
			{
				if (args.Action == System.Collections.Specialized.NotifyCollectionChangedAction.Reset)
				{
					extensionResets++;
				}
			};
			viewModel.FilteredItems.CollectionChanged += (_, _) => toolChanges++;

			extensionCatalog.SetItems(extensions);
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Equal(40, manager.GetStateCallCount);
			Assert.Equal(40, viewModel.FilteredToolExtensions.Count);
			Assert.All(viewModel.FilteredToolExtensions.Take(20), row => Assert.True(row.MatchesInstalledFilter));
			Assert.All(viewModel.FilteredToolExtensions.Skip(20), row => Assert.False(row.MatchesInstalledFilter));
			Assert.InRange(extensionResets, 1, 2);
			Assert.Equal(0, toolChanges);
		}

		[AvaloniaFact]
		public void RemoteToolExtensionSearchIncludesKeywords()
		{
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), new CountingToolExtensionManager(), extensionCatalog);

			extensionCatalog.SetItems(
				MakeRemoteExtension("build-plugin") with { Keywords = new[] { "automation" } },
				MakeRemoteExtension("editor-plugin") with { Keywords = new[] { "editor" } });
			viewModel.ShowToolExtensions = true;
			viewModel.SearchText = "automation";

			ToolExtensionItemViewModel extension = Assert.Single(viewModel.FilteredToolExtensions);
			Assert.Equal("build-plugin", extension.ExtensionName);
		}

		[AvaloniaFact]
		public async Task RemoteToolExtensionsSortInstalledFirstByDisplayNameAfterStateRefresh()
		{
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();
			manager.States["installed-zulu"] = ToolExtensionState.Installed;
			manager.States["installed-alpha"] = ToolExtensionState.Installed;
			manager.States["update-beta"] = ToolExtensionState.UpdateAvailable("Installed version 1.0.0, expected 2.0.0.");
			manager.States["available-alpha"] = ToolExtensionState.NotInstalled;
			manager.States["available-beta"] = ToolExtensionState.NotInstalled;

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(), manager, extensionCatalog);

			extensionCatalog.SetItems(
				MakeRemoteExtension("installed-zulu", "hostA") with { DisplayName = "Zulu Installed" },
				MakeRemoteExtension("available-beta", "hostB") with { DisplayName = "Beta Available" },
				MakeRemoteExtension("update-beta", "hostB") with { DisplayName = "Beta Installed" },
				MakeRemoteExtension("available-alpha", "hostA") with { DisplayName = "Alpha Available" },
				MakeRemoteExtension("installed-alpha", "hostB") with { DisplayName = "Alpha Installed" });

			viewModel.ShowToolExtensions = true;

			Assert.False(viewModel.ShowInstalledOnly);
			Assert.Equal(0, manager.GetStateCallCount);

			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
			await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);

			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("Alpha Installed", x.ExtensionName),
				x => Assert.Equal("Beta Installed", x.ExtensionName),
				x => Assert.Equal("Zulu Installed", x.ExtensionName),
				x => Assert.Equal("Alpha Available", x.ExtensionName),
				x => Assert.Equal("Beta Available", x.ExtensionName));
			Assert.Equal(5, manager.GetStateCallCount);

			viewModel.SelectedSortIndex = 1;

			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("Zulu Installed", x.ExtensionName),
				x => Assert.Equal("Beta Installed", x.ExtensionName),
				x => Assert.Equal("Alpha Installed", x.ExtensionName),
				x => Assert.Equal("Beta Available", x.ExtensionName),
				x => Assert.Equal("Alpha Available", x.ExtensionName));

			viewModel.GroupInstalledFirst = false;

			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("Zulu Installed", x.ExtensionName),
				x => Assert.Equal("Beta Installed", x.ExtensionName),
				x => Assert.Equal("Beta Available", x.ExtensionName),
				x => Assert.Equal("Alpha Installed", x.ExtensionName),
				x => Assert.Equal("Alpha Available", x.ExtensionName));

			viewModel.SelectedStatusIndex = 2;

			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("Beta Available", x.ExtensionName),
				x => Assert.Equal("Alpha Available", x.ExtensionName));

			viewModel.SelectedStatusIndex = 1;

			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("Zulu Installed", x.ExtensionName),
				x => Assert.Equal("Beta Installed", x.ExtensionName),
				x => Assert.Equal("Alpha Installed", x.ExtensionName));
			Assert.Equal(5, manager.GetStateCallCount);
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
		public async Task AccessibleActionNameTracksReinstallAndRetryActions()
		{
			CountingToolExtensionManager reinstallManager = new CountingToolExtensionManager();
			reinstallManager.States["reinstall-plugin"] = ToolExtensionState.ReinstallAvailable("Local extension package changed.");
			using ToolExtensionItemViewModel reinstall = new ToolExtensionItemViewModel(MakeRemoteExtension("reinstall-plugin"), reinstallManager);
			List<string?> reinstallPropertyNames = new List<string?>();
			TaskCompletionSource<bool> reinstallStateApplied = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			reinstall.PropertyChanged += (_, eventArgs) =>
			{
				reinstallPropertyNames.Add(eventArgs.PropertyName);
				if (eventArgs.PropertyName == nameof(ToolExtensionItemViewModel.ShowManageReinstall) && reinstall.ShowManageReinstall)
				{
					reinstallStateApplied.TrySetResult(true);
				}
			};
			reinstall.EnsureStateRefreshStarted();
			await reinstallStateApplied.Task.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Equal("Reinstall extension", reinstall.AccessibleActionName);
			Assert.Contains(nameof(ToolExtensionItemViewModel.AccessibleActionName), reinstallPropertyNames);

			TaskCompletionSource<ToolExtensionInstallResult> retryCompletion = new TaskCompletionSource<ToolExtensionInstallResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			retryCompletion.SetResult(new ToolExtensionInstallResult(false, "Install failed."));
			CountingToolExtensionManager retryManager = new CountingToolExtensionManager
			{
				InstallCompletion = retryCompletion,
			};
			using ToolExtensionItemViewModel retry = new ToolExtensionItemViewModel(MakeRemoteExtension("retry-plugin"), retryManager);
			List<string?> retryPropertyNames = new List<string?>();
			TaskCompletionSource<bool> retryActionApplied = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			retry.PropertyChanged += (_, eventArgs) =>
			{
				retryPropertyNames.Add(eventArgs.PropertyName);
				if (eventArgs.PropertyName == nameof(ToolExtensionItemViewModel.ActionText) && retry.ActionText == "Retry")
				{
					retryActionApplied.TrySetResult(true);
				}
			};
			retry.InstallAsync();
			await retryActionApplied.Task.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Equal("Retry", retry.AccessibleActionName);
			Assert.Contains(nameof(ToolExtensionItemViewModel.AccessibleActionName), retryPropertyNames);
		}

		[AvaloniaFact]
		public async Task FailedUninstallShowsRetryAction()
		{
			TaskCompletionSource<ToolExtensionInstallResult> uninstallCompletion = new TaskCompletionSource<ToolExtensionInstallResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			CountingToolExtensionManager manager = new CountingToolExtensionManager
			{
				UninstallCompletion = uninstallCompletion,
			};
			manager.States["uninstall-retry-plugin"] = ToolExtensionState.Installed;
			using ToolExtensionItemViewModel row = new ToolExtensionItemViewModel(MakeRemoteExtension("uninstall-retry-plugin"), manager);
			TaskCompletionSource<bool> installedStateApplied = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<bool> retryActionApplied = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			row.PropertyChanged += (_, eventArgs) =>
			{
				if (eventArgs.PropertyName == nameof(ToolExtensionItemViewModel.ShowManageUninstall) && row.ShowManageUninstall && !row.ShowAction)
				{
					installedStateApplied.TrySetResult(true);
				}
				if (eventArgs.PropertyName == nameof(ToolExtensionItemViewModel.ActionText) && row.ActionText == "Retry")
				{
					retryActionApplied.TrySetResult(true);
				}
			};

			row.EnsureStateRefreshStarted();
			await installedStateApplied.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.False(row.ShowAction);
			Assert.True(row.ShowManageUninstall);

			row.UninstallAsync();
			Assert.True(row.ShowActionProgress);
			uninstallCompletion.SetResult(new ToolExtensionInstallResult(false, "Uninstall failed."));
			await retryActionApplied.Task.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Equal("Retry", row.ActionText);
			Assert.True(row.ShowAction);
			Assert.True(row.ShowActionText);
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
			Assert.Collection(viewModel.ActiveFilters, x => Assert.Equal("Host A", x.Label));

			hostBFilter.IsSelected = true;

			Assert.Collection(
				viewModel.FilteredToolExtensions,
				x => Assert.Equal("plugin-a", x.ExtensionName),
				x => Assert.Equal("plugin-b", x.ExtensionName));
			Assert.Equal(2, viewModel.ActiveFilters.Count);

			hostAFilter.IsSelected = false;

			Assert.Collection(viewModel.FilteredToolExtensions, x => Assert.Equal("plugin-b", x.ExtensionName));

			hostBFilter.IsSelected = false;

			Assert.False(viewModel.ShowToolExtensions);
			Assert.False(viewModel.ShowToolExtensionResults);
		}

		[AvaloniaFact]
		public void ManualRefreshRequestsToolCatalogWhenToolsAreVisible()
		{
			FakeCatalog catalog = new FakeCatalog();
			FakeToolExtensionCatalog extensionCatalog = new FakeToolExtensionCatalog();
			CountingToolExtensionManager manager = new CountingToolExtensionManager();

			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, manager, extensionCatalog);
			viewModel.Refresh();

			Assert.Equal(1, catalog.RequestUpdateCount);
			Assert.Equal(0, extensionCatalog.RequestUpdateCount);
			Assert.Equal(0, manager.InvalidateStateCacheCallCount);
			Assert.True(viewModel.IsRefreshing);

			catalog.SetItems();
			Assert.False(viewModel.IsRefreshing);
		}

		[AvaloniaFact]
		public void ManualRefreshResetsExpiredHordeSessionBeforeUpdatingToolCatalog()
		{
			FakeCatalog catalog = new FakeCatalog();
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(
				new HordeToolMarketplaceTests.FakeHordeClient(false),
				new HordeToolMarketplaceTests.FakeHordeClient(true));
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(
				catalog,
				new CountingToolExtensionManager(),
				null,
				hordeClientProvider: provider);

			viewModel.Refresh();

			Assert.Equal(1, provider.ResetCount);
			Assert.Equal(1, catalog.RequestUpdateCount);
		}

		[AvaloniaFact]
		public void ManualRefreshPreservesAuthenticatedHordeSession()
		{
			FakeCatalog catalog = new FakeCatalog();
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(
				new HordeToolMarketplaceTests.FakeHordeClient(true));
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(
				catalog,
				new CountingToolExtensionManager(),
				null,
				hordeClientProvider: provider);

			viewModel.Refresh();

			Assert.Equal(0, provider.ResetCount);
			Assert.Equal(1, catalog.RequestUpdateCount);
		}

		[AvaloniaFact]
		public void ManualToolExtensionRefreshWithoutExtensionCatalogDoesNotLeaveProgressActive()
		{
			FakeCatalog catalog = new FakeCatalog(new FakeCatalogItem
			{
				ToolExtensions = new[] { MakeRemoteExtension("embedded-plugin") },
			});
			CountingToolExtensionManager manager = new CountingToolExtensionManager();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, manager);
			viewModel.ShowToolExtensions = true;
			manager.StateCallCounts.TryGetValue("embedded-plugin", out int queriesBeforeRefresh);

			viewModel.Refresh();

			Assert.False(viewModel.IsRefreshing);
			Assert.Equal(1, manager.InvalidateStateCacheCallCount);
			Assert.True(manager.StateCallCounts["embedded-plugin"] > queriesBeforeRefresh);
			Assert.Equal(0, catalog.RequestUpdateCount);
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
			viewModel.Refresh();

			Assert.Equal(0, catalog.RequestUpdateCount);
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
		public void ExtensionTooltipFormatsMetadataAndDetectsDefinitionChanges()
		{
			ToolExtensionInfo richExtension = MakeRemoteExtension("rich-plugin") with
			{
				Description = "  Full extension\r\ndescription.  ",
				AuthorName = "  Ada\nLovelace  ",
				AuthorEmail = "  ada@example.com  ",
				PackageSourceUrl = "  https://example.com/package  ",
				PackageSourceRef = "  refs/tags/\rv1.0.0  ",
				Keywords = new[] { "  build\r\npipeline  ", "", "  ", "automation  " },
				RepositoryUrl = "  https://example.com/repository  ",
				HomepageUrl = "  https://example.com/home  ",
				License = "  MIT  ",
				Category = "  Developer Tools  ",
			};
			using ToolExtensionItemViewModel richRow = new ToolExtensionItemViewModel(richExtension, new CountingToolExtensionManager());

			Assert.Equal("Full extension description.", richRow.TooltipDescription);
			string expectedMetadata = String.Join(Environment.NewLine, new[]
			{
				"Author: Ada Lovelace",
				"Email: ada@example.com",
				"Package URL: https://example.com/package",
				"Package ref: refs/tags/ v1.0.0",
				"Keywords: build pipeline, automation",
				"Repository: https://example.com/repository",
				"Homepage: https://example.com/home",
				"License: MIT",
				"Category: Developer Tools",
			});
			Assert.Equal(expectedMetadata.ReplaceLineEndings(), richRow.TooltipMetadataText.ReplaceLineEndings());
			Assert.True(richRow.ShowTooltipMetadata);
			Assert.True(richRow.MatchesDefinition(richExtension));
			Assert.False(richRow.MatchesDefinition(richExtension with { PackageSourceRef = "refs/tags/v2.0.0" }));
			Assert.False(richRow.MatchesDefinition(richExtension with { Keywords = new[] { "build", "release" } }));

			using ToolExtensionItemViewModel sparseRow = new ToolExtensionItemViewModel(MakeRemoteExtension("sparse-plugin"), new CountingToolExtensionManager());

			Assert.Equal(String.Empty, sparseRow.TooltipDescription);
			Assert.Equal(String.Empty, sparseRow.TooltipMetadataText);
			Assert.False(sparseRow.ShowTooltipMetadata);
		}

		[AvaloniaFact]
		public async Task ManageActionsIgnoreSecondInvocationWhileActionIsRunning()
		{
			CountingToolExtensionManager manager = new CountingToolExtensionManager
			{
				InstallCompletion = new TaskCompletionSource<ToolExtensionInstallResult>(TaskCreationOptions.RunContinuationsAsynchronously),
				UninstallCompletion = new TaskCompletionSource<ToolExtensionInstallResult>(TaskCreationOptions.RunContinuationsAsynchronously),
			};
			using ToolExtensionItemViewModel row = new ToolExtensionItemViewModel(MakeRemoteExtension("sample-plugin"), manager);
			TaskCompletionSource<bool> updateCompleted = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<bool> uninstallCompleted = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			bool isUninstallAction = false;
			bool sawActionProgressIconOverlap = false;
			row.PropertyChanged += (_, eventArgs) =>
			{
				if (row.ShowActionProgress && row.ShowInstallActionIcon)
				{
					sawActionProgressIconOverlap = true;
				}

				if (eventArgs.PropertyName == nameof(ToolExtensionItemViewModel.ShowActionProgress) && !row.ShowActionProgress)
				{
					if (isUninstallAction)
					{
						uninstallCompleted.TrySetResult(true);
					}
					else
					{
						updateCompleted.TrySetResult(true);
					}
				}
			};

			row.UpdateAsync();
			row.UpdateAsync();

			Assert.Equal(1, manager.InstallCallCount);
			Assert.False(row.ShowManageUpdate);
			Assert.True(row.ShowActionProgress);
			Assert.False(row.ShowActionText);
			manager.InstallCompletion.SetResult(new ToolExtensionInstallResult(true, "Installed."));
			await updateCompleted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.False(row.ShowActionProgress);

			isUninstallAction = true;
			row.UninstallAsync();

			Assert.True(row.ShowActionProgress);
			manager.UninstallCompletion.SetResult(new ToolExtensionInstallResult(true, "Uninstalled."));
			await uninstallCompleted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.False(sawActionProgressIconOverlap);
			Assert.False(row.ShowActionProgress);
		}

		[AvaloniaFact]
		public async Task BulkActionsOnlyRequestSelectedEligibleTools()
		{
			ToolDeploymentInfo latest = MakeDeployment("000000000000000000000002");
			CurrentToolDeploymentInfo current = MakeCurrent("000000000000000000000001");
			FakeCatalogItem available = new FakeCatalogItem { Name = "Available", Latest = latest };
			FakeCatalogItem unselected = new FakeCatalogItem { Name = "Unselected", Latest = latest };
			FakeCatalogItem offline = new FakeCatalogItem { Name = "Offline", Latest = latest, IsInstallReady = false };
			FakeCatalogItem update = new FakeCatalogItem { Name = "Update", Latest = latest, Current = current };
			FakeCatalogItem installed = new FakeCatalogItem { Name = "Installed", Current = current };
			FakeCatalogItem dependency = new FakeCatalogItem { Name = "Dependency", Current = current, RequiredByNames = new[] { "Another tool" } };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(available, unselected, offline, update, installed, dependency));
			foreach (ToolsWindowItemViewModel row in viewModel.FilteredItems)
			{
				row.IsSelected = row.Item != unselected;
			}

			Assert.Equal(5, viewModel.SelectedToolCount);
			Assert.Equal(1, viewModel.BulkInstallCount);
			Assert.Equal(1, viewModel.BulkUpdateCount);
			Assert.Equal(2, viewModel.BulkRemoveCount);
			await viewModel.InstallSelectedAsync();
			Assert.Equal(1, available.InstallCalls);
			Assert.Equal(0, update.InstallCalls);
			await viewModel.UpdateSelectedAsync();
			Assert.Equal(1, update.InstallCalls);
			await viewModel.RemoveSelectedAsync();
			Assert.Equal(1, installed.UninstallCalls);
			Assert.Equal(0, dependency.UninstallCalls);
			Assert.Equal(0, offline.InstallCalls);
			Assert.Equal(0, unselected.InstallCalls);
			Assert.Equal(2, viewModel.SelectedToolCount);
			Assert.False(viewModel.CanInstallSelected);
			Assert.False(viewModel.CanUpdateSelected);
			Assert.False(viewModel.CanRemoveSelected);
			Assert.Contains("requested", viewModel.BulkActionStatus);
		}

		[AvaloniaFact]
		public async Task BulkActionsNeverStartOwnerInstallersOrRemoveToolOwnedApplications()
		{
			ToolDeploymentInfo latest = MakeDeployment("000000000000000000000002");
			FakeCatalogItem managed = new FakeCatalogItem { Name = "Managed", Latest = latest };
			ExternalToolObservation absent = new ExternalToolObservation(ExternalToolPresence.Absent, LastConfirmedPresence: ExternalToolPresence.Absent);
			ExternalToolObservation present = new ExternalToolObservation(ExternalToolPresence.Present, @"C:\Apps\LaunchIt\LaunchIt.exe", LastConfirmedPresence: ExternalToolPresence.Present);
			FakeCatalogItem ownedAbsent = new FakeCatalogItem { Name = "Owned Absent", Latest = latest, ToolOwned = new ToolOwnedToolInfo("Acme Shell", "rev-1", absent, true, null, CanInstall: true) };
			FakeCatalogItem ownedPresent = new FakeCatalogItem { Name = "Owned Present", Latest = latest, ToolOwned = new ToolOwnedToolInfo("Acme Shell", "rev-1", present, true, null, CanRemove: true, CanLaunch: true) };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(managed, ownedAbsent, ownedPresent));
			foreach (ToolsWindowItemViewModel row in viewModel.FilteredItems)
			{
				row.IsSelected = true;
			}

			Assert.Equal(3, viewModel.SelectedToolCount);
			// Owner installers are interactive and may elevate, so a multi-select must not start several at once.
			Assert.Equal(1, viewModel.BulkInstallCount);
			// The owner's uninstaller decides what is deleted, so it needs the per-tool confirmation.
			Assert.Equal(0, viewModel.BulkRemoveCount);
			await viewModel.InstallSelectedAsync();
			Assert.Equal(1, managed.InstallCalls);
			Assert.Equal(0, ownedAbsent.InstallCalls);
			await viewModel.RemoveSelectedAsync();
			Assert.Equal(0, ownedPresent.UninstallCalls);
		}

		[AvaloniaFact]
		public void SelectionSurvivesViewSortAndRefreshButDoesNotLeaveHiddenTargets()
		{
			FakeCatalogItem alpha = new FakeCatalogItem { Name = "Alpha" };
			FakeCatalogItem beta = new FakeCatalogItem { Name = "Beta" };
			FakeCatalog catalog = new FakeCatalog(alpha, beta);
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog);
			ToolsWindowItemViewModel alphaRow = viewModel.FilteredItems.Single(row => row.Item == alpha);
			ToolsWindowItemViewModel betaRow = viewModel.FilteredItems.Single(row => row.Item == beta);
			alphaRow.IsSelected = true;
			betaRow.IsSelected = true;

			viewModel.IsGridView = true;
			viewModel.SelectedSortIndex = 1;
			catalog.SetItems(alpha, beta);
			Assert.Equal(2, viewModel.SelectedToolCount);

			viewModel.SearchText = "Alpha";
			Assert.True(alphaRow.IsSelected);
			Assert.False(betaRow.IsSelected);
			viewModel.SearchText = String.Empty;
			Assert.Equal(1, viewModel.SelectedToolCount);
			catalog.SetItems(beta);
			Assert.False(viewModel.HasSelectedTools);
			catalog.SetItems(alpha, beta);
			Assert.False(viewModel.HasSelectedTools);

			viewModel.FilteredItems[0].IsSelected = true;
			viewModel.ShowToolExtensions = true;
			Assert.False(viewModel.HasSelectedTools);
		}

		[AvaloniaFact]
		public async Task BulkInstallCancellationRetainsSelectionAndRejectsRepeatedRequests()
		{
			ToolDeploymentInfo latest = MakeDeployment("000000000000000000000002");
			FakeCatalogItem first = new FakeCatalogItem { Name = "First", Latest = latest, SupportsManagedRootSelection = true };
			FakeCatalogItem second = new FakeCatalogItem { Name = "Second", Latest = latest, SupportsManagedRootSelection = true };
			TaskCompletionSource<ManagedToolInstallRequest?> dialog = new TaskCompletionSource<ManagedToolInstallRequest?>();
			int dialogCalls = 0;
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(first, second), NullToolExtensionManager.Instance, null,
				showInstallDialog: _ =>
				{
					dialogCalls++;
					return dialog.Task;
				});
			foreach (ToolsWindowItemViewModel row in viewModel.FilteredItems)
			{
				row.IsSelected = true;
			}

			Task batch = viewModel.InstallSelectedAsync();
			Assert.True(viewModel.IsApplyingBulkAction);
			Assert.False(viewModel.CanInstallSelected);
			await viewModel.InstallSelectedAsync();
			Assert.Equal(1, dialogCalls);
			dialog.SetResult(null);
			await batch;

			Assert.False(viewModel.IsApplyingBulkAction);
			Assert.True(viewModel.CanInstallSelected);
			Assert.Equal(0, first.InstallCalls);
			Assert.Equal(0, second.InstallCalls);
			Assert.Equal(2, viewModel.SelectedToolCount);
			Assert.Contains("cancelled", viewModel.BulkActionStatus);
		}

		[AvaloniaFact]
		public async Task BulkFailureStopsAtTheFailedToolAndRetainsRemainingSelection()
		{
			ToolDeploymentInfo latest = MakeDeployment("000000000000000000000002");
			FakeCatalogItem first = new FakeCatalogItem { Name = "A", Latest = latest };
			FakeCatalogItem failure = new FakeCatalogItem { Name = "B", Latest = latest, InstallAction = () => throw new InvalidOperationException("Expected failure") };
			FakeCatalogItem remaining = new FakeCatalogItem { Name = "C", Latest = latest };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(first, failure, remaining));
			foreach (ToolsWindowItemViewModel row in viewModel.FilteredItems)
			{
				row.IsSelected = true;
			}

			await viewModel.InstallSelectedAsync();

			Assert.Equal(1, first.InstallCalls);
			Assert.Equal(1, failure.InstallCalls);
			Assert.Equal(0, remaining.InstallCalls);
			Assert.False(viewModel.FilteredItems.Single(row => row.Item == first).IsSelected);
			Assert.Equal(2, viewModel.SelectedToolCount);
			Assert.False(viewModel.IsApplyingBulkAction);
			Assert.Contains("stopped at B", viewModel.BulkActionStatus);
		}

		[AvaloniaFact]
		public async Task BulkInstallRechecksEligibilityAfterAwaitingThePreviousTool()
		{
			ToolDeploymentInfo latest = MakeDeployment("000000000000000000000002");
			FakeCatalogItem first = new FakeCatalogItem { Name = "A", Latest = latest, SupportsManagedRootSelection = true };
			FakeCatalogItem second = new FakeCatalogItem { Name = "B", Latest = latest };
			TaskCompletionSource<ManagedToolInstallRequest?> dialog = new TaskCompletionSource<ManagedToolInstallRequest?>();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new FakeCatalog(first, second), NullToolExtensionManager.Instance, null,
				showInstallDialog: _ => dialog.Task);
			foreach (ToolsWindowItemViewModel row in viewModel.FilteredItems)
			{
				row.IsSelected = true;
			}

			Task batch = viewModel.InstallSelectedAsync();
			second.IsInstallReady = false;
			second.RaiseChanged();
			dialog.SetResult(new ManagedToolInstallRequest(Path.GetTempPath()));
			await batch;

			Assert.Equal(1, first.InstallCalls);
			Assert.Equal(0, second.InstallCalls);
			Assert.Equal(1, viewModel.SelectedToolCount);
			Assert.False(viewModel.CanInstallSelected);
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
