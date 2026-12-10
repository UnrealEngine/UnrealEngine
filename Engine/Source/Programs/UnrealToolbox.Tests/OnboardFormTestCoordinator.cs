// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using UnrealToolbox.Plugins.UnrealOnboard;

namespace UnrealToolbox.Tests
{
	/// <summary>Form tests use production preparation and retain acceptance without starting external work.</summary>
	class OnboardFormTestCoordinator : IUnrealOnboardCoordinator
	{
		readonly OnboardInputPreparation _inputs;
		public OnboardFormTestCoordinator(OnboardInputPreparation inputs) => _inputs = inputs;
		public List<Journey> Enqueued { get; } = new List<Journey>();
		public Action<Journey>? Accepted { get; set; }
		public IReadOnlyList<Journey> Active => Enqueued;
		public event Action<Journey>? StateChanged { add { } remove { } }
		public event Action? CatalogChanged { add { } remove { } }
		public event Action<Journey>? JourneyAdded { add { } remove { } }
		public IReadOnlyList<JourneySummary> History => Array.Empty<JourneySummary>();
		public event Action? HistoryChanged { add { } remove { } }
		public Task RefreshHistoryAsync(CancellationToken ct) => Task.CompletedTask;
		public Journey? LoadPastJourney(string journeyId) => null;
		public DirectoryReference GetJourneyDirectory(string journeyId) => new DirectoryReference(Path.Combine(Path.GetTempPath(), journeyId));
		public DirectoryReference GetJourneysRootDirectory() => new DirectoryReference(Path.GetTempPath());
		public IReadOnlyCollection<string> Favorites => Array.Empty<string>();
		public void SaveFavorites(IEnumerable<string> identifiers) { }
		public bool DiscoverFeaturedExpanded { get; set; }
		public bool DiscoverFavoritesExpanded { get; set; }
		public string DeployToolId { get; set; } = "fixture";
		public string? DeployToolPinnedDeploymentId { get; set; }
		public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => throw new NotSupportedException();
		public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		public async IAsyncEnumerable<CatalogEntry> GetCatalogAsync([EnumeratorCancellation] CancellationToken ct) { await Task.CompletedTask; yield break; }
		public Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
		public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => throw new NotSupportedException();
		public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
		public CatalogEntry? IngestFile(string filePath) => null;
		public IReadOnlyList<CatalogEntry> AddedFilePasses => Array.Empty<CatalogEntry>();
		public void RemoveFile(string identifier) { }
		public void RefreshCatalog() { }
		public void Enqueue(Journey journey) => Enqueued.Add(journey);
		public void Cancel(string journeyId) { }
		public Task<JourneyResult> WaitForCompletionAsync(string journeyId, CancellationToken ct) => throw new NotSupportedException();
		public Task<JourneyResult> CancelAsync(string journeyId, CancellationToken ct) => throw new NotSupportedException();
		public Task StopAsync() => Task.CompletedTask;
		public Task<OnboardInputDescription> DescribeInputsAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
		public Task<OnboardInputDescription> DescribeInputsAsync(OnboardInputDraft draft, CancellationToken ct) => _inputs.DescribeAsync(draft, ct);
		public Task<OnboardPreparationResult> PrepareAsync(OnboardInputDraft draft, CancellationToken ct) => _inputs.PrepareAsync(this, draft, ct);
		public OnboardInputDraft CreateRetryDraft(Journey journey) => OnboardInputPreparation.CreateRetryDraft(journey);
		public Journey Accept(PreparedOnboardOperation prepared, CancellationToken ct)
		{
			ct.ThrowIfCancellationRequested();
			if (!ReferenceEquals(prepared.Owner, this) || prepared.Consumed)
			{
				throw new InvalidOperationException("Invalid test acceptance.");
			}
			Journey journey = new Journey(Guid.NewGuid().ToString("N"), prepared.Draft.Package.Identifier,
				prepared.Draft.Package, prepared.Context, prepared.Legs);
			prepared.Consumed = true;
			Enqueue(journey);
			Accepted?.Invoke(journey);
			return journey;
		}
	}
}
