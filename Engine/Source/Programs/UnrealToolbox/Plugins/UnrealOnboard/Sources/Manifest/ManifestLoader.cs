// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using System.Text.Json.Serialization;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Outcome of loading a manifest. <see cref="Loaded"/> distinguishes a manifest that parsed (possibly with skipped
/// entries) from one that failed entirely, so callers map the two to source-degraded vs empty-catalog (REQ-PCM-10).
/// </summary>
sealed record ManifestLoadResult(CatalogManifest? Manifest, int SkippedEntryCount)
{
	public bool Loaded => Manifest is not null;
	public static ManifestLoadResult Failed { get; } = new ManifestLoadResult(null, 0);
}

/// <summary>
/// Parses manifest text into a <see cref="CatalogManifest"/> with fault isolation: a malformed individual entry is
/// skipped with a per-entry warning while the rest load; a syntactically unparseable or structurally invalid document
/// yields <see cref="ManifestLoadResult.Failed"/> plus one logged error. It never throws to the caller.
/// Transport-agnostic (takes text, not a depot path), so it is testable without Perforce.
/// </summary>
sealed class ManifestLoader
{
	// camelCase matches the plugin's JsonConfig convention (D-PCM-6); unmapped keys are skipped for forward-compat (REQ-PCM-NF-4).
	static readonly JsonSerializerOptions s_options = new JsonSerializerOptions
	{
		PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
		PropertyNameCaseInsensitive = true,
		UnmappedMemberHandling = JsonUnmappedMemberHandling.Skip,
	};

	const string SupportedManifestVersion = "1.0";

	readonly ILogger<ManifestLoader> _logger;

	public ManifestLoader(ILogger<ManifestLoader> logger) => _logger = logger;

	public ManifestLoadResult Load(string manifestText)
	{
		JsonDocument doc;
		try
		{
			doc = JsonDocument.Parse(manifestText);
		}
		catch (JsonException ex)
		{
			_logger.LogError(ex, "Manifest is not valid JSON; the catalog is empty.");
			return ManifestLoadResult.Failed;
		}

		using (doc)
		{
			JsonElement root = doc.RootElement;
			if (root.ValueKind != JsonValueKind.Object)
			{
				_logger.LogError("Manifest root is {Kind}, expected an object; the catalog is empty.", root.ValueKind);
				return ManifestLoadResult.Failed;
			}

			string manifestVersion = root.TryGetProperty("manifestVersion", out JsonElement version) && version.ValueKind == JsonValueKind.String ? version.GetString() ?? "" : "";
			if (!string.IsNullOrEmpty(manifestVersion) && manifestVersion != SupportedManifestVersion)
			{
				_logger.LogWarning("Manifest version '{Version}' differs from supported '{Supported}'; parsing best-effort.", manifestVersion, SupportedManifestVersion);
			}

			string? label = root.TryGetProperty("label", out JsonElement labelElement) && labelElement.ValueKind == JsonValueKind.String ? labelElement.GetString() : null;

			List<PackageEntry> packages = new List<PackageEntry>();
			int skipped = 0;
			if (root.TryGetProperty("packages", out JsonElement array))
			{
				if (array.ValueKind != JsonValueKind.Array)
				{
					_logger.LogError("Manifest 'packages' is {Kind}, expected an array; the manifest is ignored.", array.ValueKind);
					return ManifestLoadResult.Failed;
				}
				(packages, skipped) = ReadPackages(array);
			}
			return new ManifestLoadResult(new CatalogManifest(manifestVersion, label, packages), skipped);
		}
	}

	(List<PackageEntry>, int) ReadPackages(JsonElement array)
	{
		List<PackageEntry> packages = new List<PackageEntry>();
		HashSet<string> seenIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
		int skipped = 0;

		foreach (JsonElement element in array.EnumerateArray())
		{
			PackageEntry? entry;
			try
			{
				entry = element.Deserialize<PackageEntry>(s_options);
			}
			// A missing or mis-cased source.type throws NotSupportedException (not JsonException) from the polymorphic
			// reader; both mean a malformed entry -> skip it, keep the rest (REQ-PCM-4).
			catch (Exception ex) when (ex is JsonException or NotSupportedException)
			{
				_logger.LogWarning(ex, "Skipping a malformed manifest entry.");
				skipped++;
				continue;
			}

			if (entry is null || string.IsNullOrWhiteSpace(entry.Id) || string.IsNullOrWhiteSpace(entry.Label) || entry.Source is null)
			{
				_logger.LogWarning("Skipping a manifest entry missing a required field (id, label, or source).");
				skipped++;
				continue;
			}
			if (entry.Source is PerforcePackageSource perforce && string.IsNullOrWhiteSpace(perforce.Path))
			{
				_logger.LogWarning("Skipping manifest entry '{Id}' with no Perforce source path.", entry.Id);
				skipped++;
				continue;
			}
			if (!seenIds.Add(entry.Id))
			{
				_logger.LogWarning("Skipping a manifest entry with duplicate id '{Id}'.", entry.Id);
				skipped++;
				continue;
			}
			packages.Add(entry);
		}
		return (packages, skipped);
	}
}
