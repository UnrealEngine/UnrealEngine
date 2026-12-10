// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	// A mapped UGS tool is moved to Toolbox only from its card, and each tool shows a single card.
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class ToolsMigrationCardTests : IDisposable
	{
		readonly string _directory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolsMigrationCardTests), Guid.NewGuid().ToString("N"));
		readonly List<IDisposable> _disposables = new List<IDisposable>();
		IReadOnlyList<ToolMigrationEntry>? _mappings;
		IReadOnlySet<ToolId>? _installed;

		static readonly ToolMigrationEntry s_entry = new ToolMigrationEntry { UgsToolId = new ToolId("exampletool"), TargetToolId = new ToolId("example-tool"), TargetSourceKind = ToolSourceKind.Horde, DisplayName = "ExampleTool" };

		static CurrentToolDeploymentInfo Current() => new CurrentToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")), "1.0", null, new ToolConfig());
		static ToolDeploymentInfo Latest() => new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0");

		ToolMigrationCoordinator CreateCoordinator(IToolCatalog catalog)
		{
			ToolMigrationCoordinator coordinator = new ToolMigrationCoordinator(catalog, () => _mappings, () => _installed,
				new FileReference(Path.Combine(_directory, "ToolMigrationState.json")), NullLogger<ToolMigrationCoordinator>.Instance);
			_disposables.Add(coordinator);
			return coordinator;
		}

		[AvaloniaFact]
		public async Task MappedUgsToolCardOffersOnlyMigrate()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem horde = new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_mappings = new[] { s_entry };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(ugs, catalog, migrations: coordinator);

			Assert.Equal("Migrate", card.StatusText);
			Assert.True(card.IsStatusBadgeClickable);
			Assert.False(card.ShowRemove);
			Assert.False(card.ShowUpdate);
			Assert.False(card.ShowAdd);
			Assert.False(card.ShowRepair);
			Assert.False(card.ShowRun);
			Assert.False(card.ShowOpenFolder);

			await card.StatusBadgeCommandAsync();
			card.RefreshMigration();

			Assert.Equal(1, ugs.UninstallCalls);
			Assert.Equal(0, horde.InstallCalls);
			Assert.True(card.IsBusy);
			Assert.False(card.IsStatusBadgeClickable);
			Assert.Equal("Removing UGS version...", card.StatusText);
		}

		[AvaloniaFact]
		public void UnmappedUgsToolCardKeepsItsNormalActions()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs);
			_mappings = Array.Empty<ToolMigrationEntry>();
			_installed = new HashSet<ToolId> { s_entry.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(ugs, catalog, migrations: coordinator);

			Assert.True(card.ShowRemove);
			Assert.True(card.ShowUpdate);
			Assert.NotEqual("Migrate", card.StatusText);
		}

		[AvaloniaFact]
		public void ReplacementCardIsHiddenOnlyWhileUgsHasTheToolInstalled()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem horde = new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_mappings = new[] { s_entry };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, NullToolExtensionManager.Instance, null, migrations: coordinator);

			Assert.Equal(new[] { ugs.Id }, viewModel.FilteredItems.Select(item => item.Item.Id));

			// A verified removal clears the UGS card before the next discovery, so the replacement must appear straight away.
			catalog.SetItems(horde);
			Assert.Equal(new[] { horde.Id }, viewModel.FilteredItems.Select(item => item.Item.Id));

			// After UGS removal the UGS card disappears and the replacement must appear, with or without a finished install.
			_installed = new HashSet<ToolId>();
			catalog.SetItems(horde);
			Assert.Equal(new[] { horde.Id }, viewModel.FilteredItems.Select(item => item.Item.Id));

			// Unknown UGS state shows both rather than hiding a tool on a guess.
			_installed = null;
			catalog.SetItems(ugs, horde);
			Assert.Equal(2, viewModel.FilteredItems.Count);
		}

		// Someone who already installed the replacement beside the UGS copy must still reach it. Its card has no Install that could add a copy.
		[AvaloniaFact]
		public void InstalledReplacementKeepsItsCard()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem horde = new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_mappings = new[] { s_entry };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, NullToolExtensionManager.Instance, null, migrations: coordinator);

			Assert.Equal(new HashSet<ToolId> { ugs.Id, horde.Id }, viewModel.FilteredItems.Select(item => item.Item.Id).ToHashSet());
		}

		// Like the list, search suggestions show a hidden replacement through its UGS card rather than offer it as not installed.
		[AvaloniaFact]
		public void SearchSuggestionsLeaveOutAHiddenReplacement()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem horde = new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_mappings = new[] { s_entry };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, NullToolExtensionManager.Instance, null, migrations: coordinator);

			viewModel.SearchText = "Example";

			Assert.Equal(new[] { ugs.Id }, viewModel.SearchSuggestions.Select(suggestion => suggestion.ToolItem!.Item.Id));
		}

		// Filtering to the replacement's source or status must not hide the tool altogether, so its UGS card stands in for it.
		[AvaloniaFact]
		public void FiltersMatchingAHiddenReplacementShowItsUgsCard()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem horde = new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() };
			FakeItem otherUgs = new FakeItem(new ToolId("othertool"), ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, horde, otherUgs);
			_mappings = new[] { s_entry };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId, otherUgs.Id };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, NullToolExtensionManager.Instance, null, migrations: coordinator);

			viewModel.SelectedSourceIndex = viewModel.SourceOptions.ToList().FindIndex(option => option.Label == "Horde");
			Assert.Equal(new[] { ugs.Id }, viewModel.FilteredItems.Select(item => item.Item.Id));

			viewModel.SelectedSourceIndex = 0;
			viewModel.SelectedStatusIndex = 2;
			Assert.Equal(new[] { ugs.Id }, viewModel.FilteredItems.Select(item => item.Item.Id));
		}

		// A link to the replacement must land on a visible card. While UGS has its copy, that is the UGS card with Migrate.
		[AvaloniaFact]
		public void LinkToAHiddenReplacementShowsTheUgsCard()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem horde = new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_mappings = new[] { s_entry };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog, NullToolExtensionManager.Instance, null, migrations: coordinator);

			viewModel.ShowTool(horde);
			Assert.Equal("Migrate", Assert.Single(viewModel.FilteredItems).StatusText);

			// Before the next discovery confirms the removal, the UGS card is already gone and the link must not land on nothing
			catalog.SetItems(horde);
			viewModel.ShowTool(horde);
			Assert.Equal(horde.Id, Assert.Single(viewModel.FilteredItems).Item.Id);

			_installed = new HashSet<ToolId>();
			catalog.SetItems(horde);
			viewModel.ShowTool(horde);
			Assert.Equal(horde.Id, Assert.Single(viewModel.FilteredItems).Item.Id);
		}

		// Without the Migration window, the card is the only place left to say why a ready tool cannot migrate.
		[AvaloniaFact]
		public void ReadyCardExplainsWhyItCannotMigrate()
		{
			ToolMigrationEntry second = new ToolMigrationEntry { UgsToolId = new ToolId("extratool"), TargetToolId = new ToolId("extra-tool"), TargetSourceKind = ToolSourceKind.Horde, DisplayName = "ExtraTool" };
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem otherUgs = new FakeItem(second.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, otherUgs, new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() }, new FakeItem(second.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() });
			_mappings = new[] { s_entry, second };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId, second.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(ugs, catalog, migrations: coordinator);
			using ToolsWindowItemViewModel otherCard = new ToolsWindowItemViewModel(otherUgs, catalog, migrations: coordinator);

			coordinator.GetItem(second.UgsToolId)!.Migrate();
			card.RefreshMigration();

			Assert.False(card.IsStatusBadgeClickable);
			Assert.Equal("Unavailable", card.StatusText);
			Assert.Contains("Another tool is migrating", card.InstallActionTooltip, StringComparison.Ordinal);

			Directory.CreateDirectory(_directory);
			File.WriteAllText(Path.Combine(_directory, "ToolMigrationState.json"), "[]");
			ToolMigrationCoordinator unreadable = CreateCoordinator(catalog);
			using ToolsWindowItemViewModel blockedCard = new ToolsWindowItemViewModel(ugs, catalog, migrations: unreadable);

			Assert.False(blockedCard.IsStatusBadgeClickable);
			Assert.Equal("Unavailable", blockedCard.StatusText);
			Assert.Contains("recovery state could not be loaded", blockedCard.InstallActionTooltip, StringComparison.Ordinal);
		}

		// A lasting reason, such as another tool depending on this one, outlives the other migration, so the temporary block must not replace it.
		[AvaloniaFact]
		public void OwnBlockingReasonIsNotHiddenByAnotherMigration()
		{
			ToolMigrationEntry second = new ToolMigrationEntry { UgsToolId = new ToolId("secondtool"), TargetToolId = new ToolId("second-tool"), TargetSourceKind = ToolSourceKind.Horde, DisplayName = "SecondTool" };
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest(), RequiredByNames = new[] { "Dependent tool" } };
			FakeItem otherUgs = new FakeItem(second.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, otherUgs, new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() }, new FakeItem(second.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() });
			_mappings = new[] { s_entry, second };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId, second.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(ugs, catalog, migrations: coordinator);

			coordinator.GetItem(second.UgsToolId)!.Migrate();
			Assert.True(coordinator.GetItem(second.UgsToolId)!.IsBusy);
			card.RefreshMigration();

			Assert.Equal("Removal blocked", card.StatusText);
			// A card that cannot start must not wear the green of a healthy installed tool
			Assert.NotEqual(Color.Parse("#107C10"), Assert.IsType<SolidColorBrush>(card.StatusBrush).Color);
		}

		// A card whose own migration failed can be blocked by another migration too, and must say so rather than offer a dead Retry.
		[AvaloniaFact]
		public async Task FailedCardExplainsWhenAnotherMigrationBlocksIt()
		{
			ToolMigrationEntry second = new ToolMigrationEntry { UgsToolId = new ToolId("secondtool"), TargetToolId = new ToolId("second-tool"), TargetSourceKind = ToolSourceKind.Horde, DisplayName = "SecondTool" };
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem otherUgs = new FakeItem(second.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, otherUgs, new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() }, new FakeItem(second.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() });
			_mappings = new[] { s_entry, second };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId, second.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(ugs, catalog, migrations: coordinator);

			await card.StatusBadgeCommandAsync();
			ugs.Pending = new PendingToolDeploymentInfo(true, "UGS reported an uninstall failure", null);
			ugs.RaiseChanged();
			coordinator.GetItem(second.UgsToolId)!.Migrate();
			Assert.True(coordinator.GetItem(second.UgsToolId)!.IsBusy);
			card.RefreshMigration();

			Assert.False(card.IsStatusBadgeClickable);
			Assert.Equal("Unavailable", card.StatusText);
			Assert.Contains("Another tool is migrating", card.InstallActionTooltip, StringComparison.Ordinal);
		}

		// A card whose mapping is gone stays blocked after the other migration finishes, so it must keep saying why rather than show the
		// temporary block.
		[AvaloniaFact]
		public void UnmappedCardKeepsItsOwnReasonWhileAnotherMigrates()
		{
			ToolMigrationEntry second = new ToolMigrationEntry { UgsToolId = new ToolId("secondtool"), TargetToolId = new ToolId("second-tool"), TargetSourceKind = ToolSourceKind.Horde, DisplayName = "SecondTool" };
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeItem otherUgs = new FakeItem(second.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, otherUgs, new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() }, new FakeItem(second.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() });
			_mappings = new[] { s_entry, second };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId, second.UgsToolId };
			ToolMigrationCoordinator original = CreateCoordinator(catalog);
			original.GetItem(s_entry.UgsToolId)!.Migrate();
			original.Dispose();

			// The mapping is gone, and discovery disagrees with the card about the UGS copy on purpose: an attempt whose UGS copy is still
			// installed is discarded, so this disagreement is the only way to keep an unmapped attempt with a card to show it on
			_mappings = new[] { second };
			_installed = new HashSet<ToolId> { second.UgsToolId };
			ToolMigrationCoordinator restarted = CreateCoordinator(catalog);
			restarted.GetItem(second.UgsToolId)!.Migrate();
			Assert.True(restarted.GetItem(second.UgsToolId)!.IsBusy);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(ugs, catalog, migrations: restarted);

			Assert.Equal("Mapping unavailable", card.StatusText);
		}

		// Retry alone gives no reason, and without the Migration window the card is the only place that can say what failed.
		[AvaloniaFact]
		public async Task RetryableFailureSaysWhyTheMigrationStopped()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() });
			_mappings = new[] { s_entry };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId };
			ToolMigrationCoordinator coordinator = CreateCoordinator(catalog);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(ugs, catalog, migrations: coordinator);

			await card.StatusBadgeCommandAsync();
			Assert.False(card.ShowStatusLink);
			ugs.Pending = new PendingToolDeploymentInfo(true, "UGS reported an uninstall failure: Unable to create process", null, ShowLogLink: true);
			ugs.RaiseChanged();
			card.RefreshMigration();

			Assert.Equal("Retry", card.StatusText);
			Assert.True(card.IsStatusBadgeClickable);
			Assert.True(card.ShowStatusText);
			Assert.Contains("Unable to create process", card.Status, StringComparison.Ordinal);
			Assert.Contains("Unable to create process", card.InstallActionTooltip, StringComparison.Ordinal);
			// The failure text points at the log, so the card must offer it
			Assert.True(card.ShowStatusLink);
		}

		// An unfinished migration found after a restart must say so, not just offer Retry.
		[AvaloniaFact]
		public void RetryableRecoverySaysWhyTheMigrationStopped()
		{
			FakeItem ugs = new FakeItem(s_entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current(), Latest = Latest() };
			FakeCatalog catalog = new FakeCatalog(ugs, new FakeItem(s_entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() });
			_mappings = new[] { s_entry };
			_installed = new HashSet<ToolId> { s_entry.UgsToolId };
			ToolMigrationCoordinator original = CreateCoordinator(catalog);
			original.GetItem(s_entry.UgsToolId)!.Migrate();
			original.Dispose();

			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(ugs, catalog, migrations: CreateCoordinator(catalog));

			Assert.Equal("Retry", card.StatusText);
			Assert.True(card.ShowStatusText);
			Assert.Contains("Unfinished migration", card.InstallActionTooltip, StringComparison.Ordinal);
		}

		public void Dispose()
		{
			foreach (IDisposable disposable in _disposables)
			{
				disposable.Dispose();
			}
			if (Directory.Exists(_directory))
			{
				Directory.Delete(_directory, recursive: true);
			}
		}

		sealed class FakeCatalog(params IToolCatalogItem[] items) : IToolCatalog
		{
			public IReadOnlyList<IToolCatalogItem> Items { get; private set; } = items;
			public bool AutoUpdate { get; set; }
			public Task InitialRefreshCompletedTask => Task.CompletedTask;
			public event Action? OnItemsChanged;
			public void RequestUpdate() { }
			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken) => Task.FromResult(ToolCatalogRefreshResult.Success);
			public void SetPinned(ToolId id, bool pinned) { }
			public void SetItems(params IToolCatalogItem[] value) { Items = value; OnItemsChanged?.Invoke(); }
		}

		sealed class FakeItem(ToolId id, ToolSourceKind source) : IToolCatalogItem
		{
			public ToolId Id => id;
			public string Name => id.ToString();
			public string Description => String.Empty;
			public ToolSourceInfo? Source { get; set; } = new ToolSourceInfo(source, source.ToString());
			public CurrentToolDeploymentInfo? Current { get; set; }
			public ToolDeploymentInfo? Latest { get; set; }
			public bool IsInstallReady => true;
			public PendingToolDeploymentInfo? Pending { get; set; }
			public IReadOnlyList<string> DependencyNames => Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; set; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions => Array.Empty<ToolExtensionInfo>();
			public bool IsPinned => false;
			public int PinOrder => 0;
			public int InstallCalls { get; private set; }
			public int UninstallCalls { get; private set; }
			public event Action? OnItemChanged;
			public void Install() => InstallCalls++;
			public void Uninstall() => UninstallCalls++;
			public void Cancel() { }
			public void Run() { }
			public void OpenDirectory() { }
			public void RaiseChanged() => OnItemChanged?.Invoke();
		}
	}
}
