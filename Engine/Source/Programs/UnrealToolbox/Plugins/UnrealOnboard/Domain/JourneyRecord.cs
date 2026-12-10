// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json.Nodes;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The transformed, persisted form of a journey (<c>journey.json</c>, D-A-17) — the canonical static record the
/// history scan reads. Holds journey metadata (id, display name, lifecycle times, status), the package identifier
/// (the key to re-parse the folder's <c>travel-package.json</c>), and the journey's flight-plan context.
/// The package's presentation (label, facets) is not stored here: it comes from parsing the resolved package's catalog
/// data, copied to the folder's <c>travel-package.json</c> (<see cref="JourneyPaths.TravelPackage"/>) on open with the
/// catalog's own parser — one source of package presentation.
/// <para>
/// The raw boarding pass (deploy.exe's ticket) is not stored, and neither are the journey's legs: a package declares its
/// own leg set (<see cref="DeclaredLeg"/>), so the folder's <c>travel-package.json</c> already carries it (D-LC-9).
/// </para>
/// </summary>
record JourneyRecord
{
	// Structural fields are required: a truncated/corrupt file missing one fails loud with a descriptive
	// JsonException on deserialize (which the history scan skips and logs) rather than deserializing a half-null
	// record that NREs far from the cause.
	public required string Id { get; init; }
	public required string DisplayName { get; init; }

	/// <summary>The resolved package's identifier — the key that re-parses <c>travel-package.json</c> back into its
	/// <see cref="TravelPackage"/> on open. The package's presentation (label, facets) comes from that parse, not here.</summary>
	public required string PackageIdentifier { get; init; }

	public required DateTimeOffset CreatedAt { get; init; }

	/// <summary>Terminal completion time; null while the journey runs, set at the terminal transition so the detail
	/// can show the run's duration (<see cref="CreatedAt"/> -> <see cref="EndedAt"/>).</summary>
	public DateTimeOffset? EndedAt { get; init; }

	public required JourneyState Status { get; init; }

	/// <summary>
	/// The journey's flight-plan context (<see cref="IReadOnlyFlightPlanContext.Snapshot"/>): the flat key/value store each leg
	/// type seeded its confirmed form input into at confirm, plus whatever a leg wrote as the journey ran. Written at
	/// every record write, so the run's last durable context is what a reconstruction reads back (D-LC-9). Shared code
	/// never interprets a key — the leg type that owns it does.
	/// </summary>
	public required IReadOnlyDictionary<string, JsonNode> FlightPlan { get; init; }
}
