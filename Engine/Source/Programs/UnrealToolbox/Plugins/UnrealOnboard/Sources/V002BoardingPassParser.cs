// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Parses <c>v0.02</c> Perforce boarding-pass JSON. Owns the schema in one place: the version check, the
/// description/stream/builtbytes fields, the generic Stream facet (label = the stream's leaf), and the typed
/// <see cref="BoardingPass"/>. Each <c>TryParse*</c> parses the payload once via the shared <see cref="TryRead"/>.
/// </summary>
sealed class V002BoardingPassParser : IPackageParser
{
	const string SchemaVersion = "v0.02";

	public CatalogEntry? TryParseEntry(string identifier, PackageRef reference, string rawJson)
	{
		if (!TryRead(rawJson, out string description, out string stream, out long? builtBytes))
		{
			return null;
		}

		string label = string.IsNullOrWhiteSpace(description) ? identifier : description;
		List<Facet> facets = new List<Facet>();
		if (!string.IsNullOrWhiteSpace(stream))
		{
			facets.Add(BoardingPass.StreamFacet(stream));
		}
		return new CatalogEntry(identifier, label, reference, facets, description, false,
			new BoardingPassPresentation(stream), new BoardingPassDetail(builtBytes));
	}

	public TravelPackage? TryParsePackage(string identifier, string rawJson)
		=> TryRead(rawJson, out string description, out string stream, out _)
			// The user-facing label is the pass's own description field (never derived from the identifier); null when absent.
			? new BoardingPass(identifier, rawJson, stream) { Label = string.IsNullOrWhiteSpace(description) ? null : description }
			: null;

	// Parses the payload once; false if it is not a v0.02 boarding pass (so the caller tries the next parser).
	static bool TryRead(string rawJson, out string description, out string stream, out long? builtBytes)
	{
		description = "";
		stream = "";
		builtBytes = null;
		try
		{
			using JsonDocument doc = JsonDocument.Parse(rawJson);
			JsonElement root = doc.RootElement;
			if (root.ValueKind != JsonValueKind.Object
				|| !root.TryGetProperty("version", out JsonElement version)
				|| version.ValueKind != JsonValueKind.String
				|| !string.Equals(version.GetString(), SchemaVersion, StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}
			bool hasDescription = root.TryGetProperty("description", out JsonElement d);
			bool hasStream = root.TryGetProperty("stream", out JsonElement s);
			if ((hasDescription && d.ValueKind is not JsonValueKind.String and not JsonValueKind.Null)
				|| (hasStream && s.ValueKind is not JsonValueKind.String and not JsonValueKind.Null))
			{
				return false;
			}
			description = hasDescription && d.ValueKind == JsonValueKind.String ? d.GetString() ?? "" : "";
			stream = hasStream && s.ValueKind == JsonValueKind.String ? s.GetString() ?? "" : "";
			builtBytes = root.TryGetProperty("builtbytes", out JsonElement b) && b.ValueKind == JsonValueKind.Number && b.TryGetInt64(out long bytes) ? bytes : null;
			return true;
		}
		catch (JsonException)
		{
			return false;
		}
	}
}
