// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.CompilerServices;
using EpicGames.Core;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The plugin sub-service facade the view-models consume. Extracted so view-models depend on a <b>non-nullable</b>
/// seam — production uses <see cref="UnrealOnboardCoordinator"/>, the design-time previewer uses
/// <see cref="NullUnrealOnboardCoordinator"/> — removing the per-call null guards and making the view-models
/// unit-testable without the real coordinator.
/// </summary>
partial interface IUnrealOnboardCoordinator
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

	DirectoryReference GetJourneyDirectory(string journeyId);
	DirectoryReference GetJourneysRootDirectory();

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
	Task<JourneyResult> WaitForCompletionAsync(string journeyId, CancellationToken ct);
	Task<JourneyResult> CancelAsync(string journeyId, CancellationToken ct);
	Task StopAsync();
}

/// <summary>Design-time coordinator with empty data and no events. Runtime operations are unsupported.</summary>
sealed partial class NullUnrealOnboardCoordinator : IUnrealOnboardCoordinator
{
	public IReadOnlyList<Journey> Active => Array.Empty<Journey>();
	public event Action<Journey>? StateChanged { add { } remove { } }
	public event Action? CatalogChanged { add { } remove { } }
	public event Action<Journey>? JourneyAdded { add { } remove { } }
	public DirectoryReference GetJourneyDirectory(string journeyId) => throw new NotSupportedException();
	public DirectoryReference GetJourneysRootDirectory() => throw new NotSupportedException();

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
	public Task<JourneyResult> WaitForCompletionAsync(string journeyId, CancellationToken ct) => Task.FromException<JourneyResult>(new KeyNotFoundException());
	public Task<JourneyResult> CancelAsync(string journeyId, CancellationToken ct) => WaitForCompletionAsync(journeyId, ct);
	public Task StopAsync() => Task.CompletedTask;
	public Task<OnboardInputDescription> DescribeInputsAsync(string identifier, CancellationToken ct) => Task.FromException<OnboardInputDescription>(new PackageNotFoundException(identifier));
	public Task<OnboardInputDescription> DescribeInputsAsync(OnboardInputDraft draft, CancellationToken ct) => Task.FromResult(new OnboardInputDescription(draft,
		Array.Empty<OnboardInputField>(), Array.Empty<P4Workspace>(), Array.Empty<OnboardRequirement>()));
	public Task<OnboardPreparationResult> PrepareAsync(OnboardInputDraft draft, CancellationToken ct) => Task.FromException<OnboardPreparationResult>(new NotSupportedException());
	public Journey Accept(PreparedOnboardOperation prepared, CancellationToken ct) => throw new NotSupportedException();
	public OnboardInputDraft CreateRetryDraft(Journey journey) => new OnboardInputDraft(journey.Pass) { IsRetry = true };

}
