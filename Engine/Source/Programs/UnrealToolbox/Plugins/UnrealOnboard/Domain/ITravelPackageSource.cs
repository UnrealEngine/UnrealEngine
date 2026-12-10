// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A source of travel packages. Exposes a lightweight catalog for browsing and
/// resolves individual packages by identifier on demand.
/// </summary>
interface ITravelPackageSource
{
	IAsyncEnumerable<CatalogEntry> ListAsync(CancellationToken ct);

	/// <summary>
	/// Drops any cached listing so the next <see cref="ListAsync"/> re-reads the underlying transport, letting the
	/// UI force a refresh (D-A-20).
	/// </summary>
	void Refresh();

	/// <summary>
	/// The type-specific card detail for a listed entry, fetched and parsed on demand (D-PCM-7). Returns null if this
	/// source does not hold the identifier (the aggregator tries the next source) or cannot currently produce it
	/// (e.g. the transport is unavailable) — in which case the card stays in its generic form (D-A-1b). Unlike
	/// <see cref="ResolveAsync"/> it never throws for a fetch failure: hydration is best-effort enrichment.
	/// </summary>
	Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct);

	/// <summary>
	/// The raw image bytes for a card's hero art, fetched on demand from the source that owns the locator. Returns null
	/// if this source does not own/serve the reference (the aggregator tries the next source) or cannot currently
	/// produce it. Best-effort like <see cref="HydrateAsync"/>: never throws for a fetch failure — the card falls back
	/// to its placeholder.
	/// </summary>
	Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct);

	/// <exception cref="PackageNotFoundException">
	/// The identifier is not held by this source.
	/// </exception>
	/// <exception cref="PackageResolutionException">
	/// The identifier is held by this source but its package could not be produced (ticket unfetchable or
	/// unrecognized) — surfaced at the point of use (D-A-18) rather than routed to the next source.
	/// </exception>
	Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct);
}

/// <summary>
/// A travel-package source that also accepts packages added at runtime (e.g. a dropped file). The read-only
/// manifest source does not implement this — the coordinator selects writable sources by capability rather
/// than by concrete type.
/// </summary>
interface IMutableTravelPackageSource : ITravelPackageSource
{
	/// <summary>The packages added at runtime, so the UI can list and remove them.</summary>
	IReadOnlyList<CatalogEntry> AddedPasses { get; }

	/// <summary>Adds a package from a file and returns the created catalog entry, or null if it is invalid or cannot be stored.</summary>
	CatalogEntry? AddDroppedPass(string filePath);

	/// <summary>Removes a previously-added package by identifier.</summary>
	void RemoveAdded(string identifier);

	/// <summary>
	/// Removes the previously-added package stored under the name of a file if <paramref name="accept"/> accepts its text,
	/// and returns whether it was removed.
	/// </summary>
	Task<bool> RemoveAddedIfAsync(string fileName, Func<string, CancellationToken, Task<bool>> accept, CancellationToken ct);
}

/// <summary>No travel package with the given identifier exists in this source.</summary>
sealed class PackageNotFoundException : Exception
{
	public string Identifier { get; }

	public PackageNotFoundException(string identifier)
		: base($"Package '{identifier}' was not found.") => Identifier = identifier;
}

/// <summary>
/// A package was located but could not be resolved to a runnable form — its ticket could not be fetched, or the
/// fetched payload was not recognized by any parser. Distinct from <see cref="PackageNotFoundException"/> (which the
/// aggregator swallows to route to the next source): this propagates so an active flow fails visibly at the point of
/// use rather than silently (D-A-18).
/// </summary>
sealed class PackageResolutionException : Exception
{
	public string Identifier { get; }

	public PackageResolutionException(string identifier, string message)
		: base(message) => Identifier = identifier;
}
