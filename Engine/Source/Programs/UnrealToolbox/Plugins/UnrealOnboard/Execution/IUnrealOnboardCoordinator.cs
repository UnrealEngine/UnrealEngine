// Copyright Epic Games, Inc. All Rights Reserved.

using System.Runtime.CompilerServices;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The plugin sub-service facade the view-models consume. Extracted so view-models depend on a <b>non-nullable</b>
/// seam — production uses <see cref="UnrealOnboardCoordinator"/>, the design-time previewer uses
/// <see cref="NullUnrealOnboardCoordinator"/> — removing the per-call null guards and making the view-models
/// unit-testable without the real coordinator.
/// </summary>
interface IUnrealOnboardCoordinator
{
	IReadOnlyList<Journey> Active { get; }
	event Action<Journey>? StateChanged;
	event Action? CatalogChanged;
	event Action<Journey>? JourneyAdded;

	/// <summary>The on-disk journey history (one summary per id, deduped), the change signal, and the rescan trigger.</summary>
	IReadOnlyList<JourneySummary> History { get; }
	event Action? HistoryChanged;
	Task RefreshHistoryAsync(CancellationToken ct);

	/// <summary>
	/// Loads a past journey for on-open detail: reads <c>journey.json</c> (times/status/package identifier) and
	/// re-parses <c>travel-package.json</c> with the catalog's own parser into a genuine <see cref="TravelPackage"/>,
	/// returning the same <see cref="Journey"/> type a live journey is, with no <see cref="Journey.Execution"/> attached.
	/// Null when the record or package data is missing/corrupt, so the caller surfaces a clear error rather than
	/// crashing. Its <c>output.log</c> seeds the journey's <see cref="Journey.Output"/>, so a reader subscribes to it as
	/// it would a live journey's; the boarding-pass ticket is never read.
	/// </summary>
	Journey? LoadPastJourney(string journeyId);

	/// <summary>Reveals the journey's on-disk data folder (ticket + output.log) in the OS file manager.</summary>
	void OpenJourneyLogLocation(string journeyId);

	/// <summary>Reveals the root folder holding every journey's data folder in the OS file manager, creating it when
	/// absent so the reveal always lands somewhere.</summary>
	void OpenJourneysRootLocation();

	IReadOnlyCollection<string> Favorites { get; }
	void SaveFavorites(IEnumerable<string> identifiers);
	bool DiscoverFeaturedExpanded { get; set; }
	bool DiscoverFavoritesExpanded { get; set; }

	/// <summary>The deploy tool identity setting (D-STM-2) and the sub-tool cache management surface (Tools tab).</summary>
	string DeployToolId { get; set; }
	string? DeployToolPinnedDeploymentId { get; set; }
	Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct);
	Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct);

	IAsyncEnumerable<CatalogEntry> GetCatalogAsync(CancellationToken ct);
	Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct);
	Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct);
	Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct);
	CatalogEntry? IngestFile(string filePath);
	IReadOnlyList<CatalogEntry> AddedFilePasses { get; }
	void RemoveFile(string identifier);

	/// <summary>Forces every source to re-read and raises <see cref="CatalogChanged"/> so the catalog view reloads.</summary>
	void RefreshCatalog();

	void Enqueue(Journey journey);
	void Cancel(string journeyId);
}

/// <summary>No-op coordinator for the design-time previewer — empty data, no events ever raised.</summary>
sealed class NullUnrealOnboardCoordinator : IUnrealOnboardCoordinator
{
	public IReadOnlyList<Journey> Active => Array.Empty<Journey>();
	public event Action<Journey>? StateChanged { add { } remove { } }
	public event Action? CatalogChanged { add { } remove { } }
	public event Action<Journey>? JourneyAdded { add { } remove { } }
	public void OpenJourneyLogLocation(string journeyId) { }
	public void OpenJourneysRootLocation() { }

	public IReadOnlyList<JourneySummary> History => Array.Empty<JourneySummary>();
	public event Action? HistoryChanged { add { } remove { } }
	public Task RefreshHistoryAsync(CancellationToken ct) => Task.CompletedTask;
	public Journey? LoadPastJourney(string journeyId) => null;

	public IReadOnlyCollection<string> Favorites => Array.Empty<string>();
	public void SaveFavorites(IEnumerable<string> identifiers) { }
	public bool DiscoverFeaturedExpanded { get; set; } = true;
	public bool DiscoverFavoritesExpanded { get; set; } = true;

	public string DeployToolId { get; set; } = "deploy-tool-windows";
	public string? DeployToolPinnedDeploymentId { get; set; }
	public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => Task.FromResult<IReadOnlyList<CachedTool>>(Array.Empty<CachedTool>());
	public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => Task.CompletedTask;

	public async IAsyncEnumerable<CatalogEntry> GetCatalogAsync([EnumeratorCancellation] CancellationToken ct)
	{
		await Task.CompletedTask;
		yield break;
	}

	public Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct) => Task.FromResult<HydratedCard?>(null);
	public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => Task.FromResult<byte[]?>(null);
	public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => throw new PackageNotFoundException(identifier);
	public CatalogEntry? IngestFile(string filePath) => null;
	public IReadOnlyList<CatalogEntry> AddedFilePasses => Array.Empty<CatalogEntry>();
	public void RemoveFile(string identifier) { }
	public void RefreshCatalog() { }

	public void Enqueue(Journey journey) { }
	public void Cancel(string journeyId) { }
}
