// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
//  SelectorFile.cs — authored selector document (model + strict loader)
// =============================================================================
//  Declarative description of "which packages/payloads a rule selects, and what
//  to do with them". A selector file is a list of policies; each policy names a
//  selection source (classes / folders / path patterns / exact assets, all
//  unioned), platform gates, and per-policy actions (tag, on-demand, filters).
//
// =============================================================================

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
#nullable enable

	/// <summary></summary>
	public sealed class SelectorFile
	{
		private static readonly JsonSerializerOptions SerializerOptions = new()
		{
			ReadCommentHandling = JsonCommentHandling.Skip,
			AllowTrailingCommas = true,
			UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
			PropertyNameCaseInsensitive = true,
		};

		/// <summary>Document schema version.</summary>
		public int Version { get; init; }

		/// <summary>
		/// Global switch (document level, same as <see cref="Version"/>). When false — the default when the key
		/// is omitted — every mount point under /Engine and every engine plugin is excluded from scanning, so
		/// no engine paths are selected. When true there is no such restriction.
		/// </summary>
		public bool AllowEnginePaths { get; init; }

		/// <summary>Policies, evaluated in authored order. Empty when the document omits "policies".</summary>
		public IReadOnlyList<SelectorPolicy> Policies { get; init; } = Array.Empty<SelectorPolicy>();

		/// <summary>
		/// A blank selector file (version 1, no policies) that selects and does nothing. Used as a non-null
		/// default so consumers never have to null-check an absent selector.
		/// </summary>
		public static readonly SelectorFile Empty = new SelectorFile { Version = 1 };

		/// <summary>Prefix marking a <see cref="SelectorPolicy.Paths"/> entry as a regex (case-insensitive).</summary>
		internal const string RegexPathPrefix = "regex:";

		/// <summary>
		/// Parses and validates a selector file. Sparse documents are legal — every field is optional
		/// with a sensible default. Any parse or validation failure throws an
		/// <see cref="InvalidOperationException"/> whose message names <paramref name="path"/>.
		/// </summary>
		public static SelectorFile Load(FileReference path, ILogger logger)
		{
			string json;
			try
			{
				json = FileReference.ReadAllText(path);
			}
			catch (Exception ex) when (ex is IOException or NotSupportedException)
			{
				throw new InvalidOperationException($"Failed to read selector file '{path}': {ex.Message}", ex);
			}
			return Parse(json, path.FullName, logger);
		}

		/// <summary>
		/// Parses and validates a selector file from its raw JSON <paramref name="json"/> text rather than a
		/// file on disk (e.g. the "SelectorFile.GFP" oplog op payload). <paramref name="source"/> names the
		/// origin for error and log messages. Same rules as <see cref="Load"/>: any parse or validation failure
		/// throws an <see cref="InvalidOperationException"/> naming <paramref name="source"/>.
		/// </summary>
		public static SelectorFile Parse(string json, string source, ILogger logger)
		{
			SelectorFile file;
			try
			{
				file = JsonSerializer.Deserialize<SelectorFile>(json, SerializerOptions)
					?? throw new JsonException("document is empty or literal 'null'.");
			}
			catch (Exception ex) when (ex is JsonException or NotSupportedException)
			{
				throw new InvalidOperationException($"Failed to parse selector file '{source}': {ex.Message}", ex);
			}

			file.Validate(source, logger);
			logger.LogInformation("Loaded selector file '{Source}' ({Count} policies).", source, file.Policies.Count);
			return file;
		}

		private void Validate(string path, ILogger logger)
		{
			if (Version != 1)
			{
				throw Error(path, $"missing or unsupported 'version' {Version}; only version 1 is supported.");
			}

			// JSON nulls deserialize as null here (nullable annotations are not enforced), so an explicit null
			// list or list entry is rejected up front rather than surfacing later as a NullReferenceException.
			if (Policies == null)
			{
				throw Error(path, "'policies' must be an array, not null.");
			}

			var seenNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			for (int p = 0; p < Policies.Count; p++)
			{
				SelectorPolicy? policy = Policies[p];
				if (policy == null)
				{
					throw Error(path, $"policy {p} is null.");
				}
				if (string.IsNullOrWhiteSpace(policy.Name))
				{
					throw Error(path, $"policy {p} is missing a required 'name'.");
				}
				if (!seenNames.Add(policy.Name))
				{
					throw Error(path, $"policy {p} has duplicate name '{policy.Name}'; policy names must be unique within a file.");
				}
				RejectNullEntries(path, $"policy {p}", "searchClasses", policy.SearchClasses);
				RejectNullEntries(path, $"policy {p}", "folder", policy.Folder);
				RejectNullEntries(path, $"policy {p}", "paths", policy.Paths);
				RejectNullEntries(path, $"policy {p}", "assets", policy.Assets);
				RejectInvalidRegexPaths(path, p, policy);

				// moveOnDemand and moveToPak are mutually exclusive actions — a policy must not specify both.
				SelectorActions? actions = policy.Actions;
				if (actions?.MoveOnDemand is not null && actions.MoveToPak is not null)
				{
					throw Error(path, $"policy {p} ('{policy.Name}') specifies both 'moveOnDemand' and 'moveToPak'; they are mutually exclusive.");
				}
				if (actions?.MoveToPak is { } moveToPak && string.IsNullOrWhiteSpace(moveToPak.Name))
				{
					throw Error(path, $"policy {p} ('{policy.Name}') has a 'moveToPak' with no 'name'.");
				}

				IReadOnlyList<SelectorFilter>? filters = policy.Filters;
				if (filters == null)
				{
					continue;
				}
				for (int f = 0; f < filters.Count; f++)
				{
					SelectorFilter? filter = filters[f];
					if (filter == null)
					{
						throw Error(path, $"policy {p} filter {f} is null.");
					}
					RejectNullEntries(path, $"policy {p} filter {f}", "classes", filter.Classes);

					// A filter with no selection action does nothing; warn and ignore it rather than failing
					// the build (a bare class gate, or everything defaulted to false, is a no-op).
					if (!filter.HasSelectionAction)
					{
						logger.LogWarning(
							"Selector file '{Path}': policy '{Policy}' filter {Index} has no selection action "
							+ "(needs one of bulkData:true, bulkData:{{minIndex/maxIndex}}, bulkOptional, textureDimensions, "
							+ "textureQuality, textureLodGroup, nanite, meshLod, assetData); the filter is ignored.",
							path, policy.Name, f);
						continue;
					}
					if (filter.BulkData is { MinIndex: int lo, MaxIndex: int hi } && lo > hi)
					{
						throw Error(path, $"policy {p} filter {f} bulkData minIndex {lo} > maxIndex {hi}.");
					}
					if (filter.TextureDimensions is { MinWidth: int minW, MaxWidth: int maxW } && minW > maxW)
					{
						throw Error(path, $"policy {p} filter {f} textureDimensions minWidth {minW} > maxWidth {maxW}.");
					}
					if (filter.TextureQuality is { MinQuality: int minQ, MaxQuality: int maxQ } && minQ > maxQ)
					{
						throw Error(path, $"policy {p} filter {f} textureQuality minQuality {minQ} > maxQuality {maxQ}.");
					}
					if (filter.MeshLod is { MinLod: int minL, MaxLod: int maxL } && minL > maxL)
					{
						throw Error(path, $"policy {p} filter {f} meshLod minLod {minL} > maxLod {maxL}.");
					}
				}
			}
		}

		// Throws if a string list contains a JSON null entry. A null list itself is legal (the field is absent).
		private static void RejectNullEntries(string path, string owner, string field, IReadOnlyList<string>? values)
		{
			if (values == null)
			{
				return;
			}
			for (int i = 0; i < values.Count; i++)
			{
				if (values[i] == null)
				{
					throw Error(path, $"{owner} '{field}' entry {i} is null.");
				}
			}
		}

		// Parses each "regex:" path with PackageGraph.QueryNodesByRegex's options (Compiled doesn't affect syntax),
		// so a bad pattern fails here rather than mid-resolve.
		private static void RejectInvalidRegexPaths(string path, int index, SelectorPolicy policy)
		{
			if (policy.Paths == null)
			{
				return;
			}
			foreach (string entry in policy.Paths)
			{
				if (!entry.StartsWith(RegexPathPrefix, StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}
				string pattern = entry.Substring(RegexPathPrefix.Length);
				try
				{
					_ = new Regex(pattern, RegexOptions.IgnoreCase);
				}
				catch (ArgumentException ex)
				{
					throw Error(path, $"policy {index} ('{policy.Name}') has an invalid 'paths' regex '{pattern}': {ex.Message}");
				}
			}
		}

		private static InvalidOperationException Error(string path, string message) =>
			new InvalidOperationException($"Invalid selector file '{path}': {message}");
	}

	/// <summary>
	/// </summary>
	public sealed class SelectorPolicy
	{
		/// <summary>Required, unique-within-file policy name. Used for debug attribution and logging.</summary>
		public string? Name { get; init; }

		// --- Selection sources (unioned) ---

		/// <summary>Seed classes whose instances are selected. See <see cref="RecursiveClasses"/>.</summary>
		public IReadOnlyList<string>? SearchClasses { get; init; }

		/// <summary>When true, <see cref="SearchClasses"/> also matches subclasses.</summary>
		public bool RecursiveClasses { get; init; }

		/// <summary>Directory paths, always searched as (non-recursive) folder searches.</summary>
		public IReadOnlyList<string>? Folder { get; init; }

		/// <summary>
		/// Path patterns — glob ("*" and "...") or, with a "regex:" prefix, a full regex. Stored raw;
		/// interpretation is deferred to the resolution engine.
		/// </summary>
		public IReadOnlyList<string>? Paths { get; init; }

		/// <summary>Exact package names to select.</summary>
		public IReadOnlyList<string>? Assets { get; init; }

		// --- Gates ---

		/// <summary>
		/// When false the policy is skipped at apply time. Evaluated in C# resolution only — the cook-time
		/// class harvest ignores it, so toggling enabled never requires a re-cook. Defaults to true.
		/// </summary>
		public bool Enabled { get; init; } = true;

		/// <summary>
		/// Platforms this policy applies to. Null = all. Empty = none, which is what an authored list resolves
		/// to when none of its platforms are available on this host.
		/// </summary>
		[JsonConverter(typeof(PlatformsConverter))]
		public IReadOnlyList<UnrealTargetPlatform>? Platforms { get; init; }

		/// <summary>Platforms this policy is excluded on.</summary>
		[JsonConverter(typeof(PlatformsConverter))]
		public IReadOnlyList<UnrealTargetPlatform>? ExcludePlatforms { get; init; }

		/// <summary>When true, the selection is expanded by its dependency closure before filters apply.</summary>
		public bool IncludeDependencies { get; init; }

		// --- Actions ---

		/// <summary>
		/// What to DO with the selection (move on-demand and/or tag) — sibling to <see cref="Filters"/>,
		/// which choose WHAT is selected. See <see cref="SelectorActions"/>.
		/// </summary>
		public SelectorActions? Actions { get; init; }

		/// <summary>Narrowing filters applied to the selection (and its closure).</summary>
		public IReadOnlyList<SelectorFilter>? Filters { get; init; }
	}

	/// <summary>
	/// What a policy does with its selection. Both are optional — a policy may move payloads on-demand,
	/// tag them, or both.
	/// </summary>
	public sealed class SelectorActions
	{
		/// <summary>
		/// Move the selection's payloads to on-demand streaming (true) or force them installed (false).
		/// Null = no on-demand opinion (the consumer falls back to its default).
		/// </summary>
		public bool? MoveOnDemand { get; init; }

		/// <summary>
		/// Route the selection's bulk payloads to a postfixed pak chunk. Mutually exclusive with
		/// <see cref="MoveOnDemand"/> — when set, the resolver yields a MoveToPak action carrying the pak
		/// postfix and its on-demand flag, and <see cref="MoveOnDemand"/> is ignored. Null = no pak override.
		/// Authored as an object: <c>"moveToPak": { "name": "MyCustomPak", "onDemand": true }</c> — the name is a
		/// postfix appended to each payload's assigned chunk (pakchunk50 → pakchunk50MyCustomPak).
		/// </summary>
		public MoveToPakAction? MoveToPak { get; init; }

		/// <summary>
		/// Extra tag applied to the selection, in addition to the policy's own name (which every captured
		/// package is always tagged with). Unioned across policies by the resolution engine.
		/// </summary>
		public string? TagWith { get; init; }
	}

	/// <summary>Target for <see cref="SelectorActions.MoveToPak"/>: a pak-name postfix and its on-demand flag.</summary>
	public sealed class MoveToPakAction
	{
		/// <summary>Postfix appended to the assigned chunk's pak name (e.g. "MyCustomPak" → pakchunk50MyCustomPak). Required.</summary>
		public string? Name { get; init; }

		/// <summary>Whether the target pak is marked on-demand. Defaults to false (installed).</summary>
		public bool OnDemand { get; init; }
	}

	/// <summary>
	/// Narrows a policy's selection to specific payloads; criteria within a filter are ANDed. A filter must
	/// carry a selection action (bulkData / bulkOptional / textureDimensions / textureQuality / textureLodGroup / assetData) to do anything —
	/// a filter with only a class gate, or with everything defaulted to false, is a no-op that validation
	/// warns about and ignores.
	/// </summary>
	public sealed class SelectorFilter
	{
		/// <summary>Viable-class gate. See <see cref="Recursive"/>.</summary>
		public IReadOnlyList<string>? Classes { get; init; }

		/// <summary>When true, <see cref="Classes"/> also matches subclasses.</summary>
		public bool Recursive { get; init; }

		/// <summary>Bulk-data selector: "bulkData": true, or { "minIndex":, "maxIndex": }.</summary>
		[JsonConverter(typeof(BulkDataSelectorConverter))]
		public BulkDataSelector? BulkData { get; init; }

		/// <summary>
		/// Selects only the optional bulk payloads — the <c>.uptnl</c> optional-mip / optional-LOD data —
		/// and leaves the resident <c>.ubulk</c> payloads untouched. Per-payload, like <see cref="BulkData"/>'s
		/// index range, so it ANDs with any other criteria in the same filter. Defaults to false.
		/// </summary>
		public bool BulkOptional { get; init; }

		/// <summary>Inclusive texture width range; implies the Texture class.</summary>
		public TextureDimensions? TextureDimensions { get; init; }

		/// <summary>Inclusive texture quality level range; implies the Texture class.</summary>
		public TextureQuality? TextureQuality { get; init; }

		/// <summary>
		/// Selects only the bulk payloads tagged as Nanite streaming data (metadata tag <c>Nanite</c> == "true").
		/// Per-payload, like <see cref="BulkOptional"/>, so it ANDs with any other criteria in the same filter.
		/// Implies the StaticMesh class. Defaults to false.
		/// </summary>
		public bool Nanite { get; init; }

		/// <summary>Inclusive static-mesh LOD-index band; implies the StaticMesh class.</summary>
		public MeshLod? MeshLod { get; init; }

		/// <summary>Texture LOD groups; authored as a single string or an array.</summary>
		[JsonPropertyName("textureLodGroup")]
		[JsonConverter(typeof(TextureLodGroupsConverter))]
		public IReadOnlyList<string>? TextureLodGroups { get; init; }

		/// <summary>Selects the asset-data payload. Defaults to false.</summary>
		public bool AssetData { get; init; }

		/// <summary>
		/// Whether the filter actually selects any payload/data. <see cref="Classes"/>/<see cref="Recursive"/>
		/// are only a gate, not a selection; a literal <c>bulkData:false</c> and an absent bulkData/assetData
		/// select nothing. A filter with no selection action is a no-op (validation warns and ignores it).
		/// </summary>
		internal bool HasSelectionAction =>
			(BulkData is { All: true })
			|| (BulkData != null && BulkData.IsRange)
			|| TextureDimensions != null
			|| TextureQuality != null
			|| (TextureLodGroups is { Count: > 0 })
			|| BulkOptional
			|| Nanite
			|| MeshLod != null
			|| AssetData;
	}

	/// <summary>Bulk-data selector. <see cref="All"/> is set when authored as the literal <c>true</c>.</summary>
	public sealed class BulkDataSelector
	{
		/// <summary>Selects every bulk payload of the asset. Set when authored as the literal <c>true</c>.</summary>
		public bool All { get; init; }

		/// <summary>
		/// Inclusive lower bound on a payload's index (slot) within the bulk chunk — selects payloads whose
		/// index &gt;= MinIndex. Positional: it counts payloads by their slot and does not reason about pixel
		/// size (use <see cref="TextureDimensions.MinWidth"/> to select by size). Null = unbounded below.
		/// <code>
		///   payload slots:  [0] → [1] → [2] → [3] → [4]
		///                               ^
		///                         MinIndex = 2
		///                 ──────────────┤├──────────────
		///                  not matched      selected (slots 2, 3, 4)
		/// </code>
		/// </summary>
		public int? MinIndex { get; init; }

		/// <summary>
		/// Inclusive upper bound on a payload's index (slot) within the bulk chunk — selects payloads whose
		/// index &lt;= MaxIndex (see <see cref="MinIndex"/> for the positional-vs-size distinction).
		/// Null = unbounded above.
		/// <code>
		///   payload slots:  [0] → [1] → [2] → [3] → [4]
		///                               ^
		///                         MaxIndex = 2
		///                 ──────────────┤├──────────────
		///        selected (slots 0, 1, 2)     not matched (3, 4)
		/// </code>
		/// </summary>
		public int? MaxIndex { get; init; }

		/// <summary>
		/// True only when authored as an index range (<c>{ "minIndex"/"maxIndex" }</c>) with at least one bound.
		/// The literal <c>true</c> (whole bulk) and the literal <c>false</c>/empty object (no-op) are not ranges.
		/// </summary>
		internal bool IsRange => !All && (MinIndex.HasValue || MaxIndex.HasValue);
	}

	/// <summary>Inclusive texture width range; either bound may be omitted.</summary>
	public sealed class TextureDimensions
	{
		/// <summary>
		/// Inclusive lower bound on a texture mip's pixel width — selects the mips whose width &gt;= MinWidth
		/// (the higher-resolution end of the chain). Null = unbounded below.
		/// <code>
		///   mip ladder:   128 → 256 → 512 → 1024 → 2048
		///                              ^
		///                        MinWidth = 512
		///                 ────────────┤├────────────────
		///        installed (on disk)      selected: 512, 1024, 2048
		///        128, 256 unmatched        (a policy OnDemand:true streams these via IAS)
		/// </code>
		/// The unmatched mips are simply left with no opinion
		/// </summary>
		public int? MinWidth { get; init; }

		/// <summary>
		/// Inclusive upper bound on a texture mip's pixel width — selects the mips whose width &lt;= MaxWidth
		/// (the lower-resolution end of the chain). Null = unbounded above.
		/// <code>
		///   mip ladder:   128 → 256 → 512 → 1024 → 2048
		///                              ^
		///                        MaxWidth = 512
		///                 ────────────┤├────────────────
		///        selected: 128, 256, 512      1024, 2048 unmatched
		///        (a policy action applies)     (untouched default or other policy applied)
		/// </code>
		/// Combine with <see cref="MinWidth"/> for a band (e.g. MinWidth 512 + MaxWidth 1024 = only 512 and 1024).
		/// </summary>
		public int? MaxWidth { get; init; }
	}

	/// <summary>
	/// An inclusive texture quality level range matching against the <c>Quality</c> payload tag assigned at
	/// cook time.
	/// Only one bound is required, but both may be set if needed. Set both min and max to the same value to
	/// select only a single quality level.
	/// Should only be applied to payloads representing texture mips.
	/// </summary>
	public sealed class TextureQuality
	{
		/// <summary>
		/// The texture mip must be at least this level of quality. Null = no minimum quality
		/// </summary>
		public int? MinQuality { get; init; }

		/// <summary>
		/// The texture mip can be of this quality but no higher. Null = no maximum quality.
		/// </summary>
		public int? MaxQuality { get; init; }
	}

	/// <summary>Inclusive static-mesh LOD-index band; either bound may be omitted (unbounded).</summary>
	public sealed class MeshLod
	{
		/// <summary>
		/// Inclusive lower bound on a static-mesh LOD-resource payload's LOD index (metadata tag <c>LodIdx</c>) —
		/// selects the payloads whose LOD index &gt;= MinLod. Null = unbounded below.
		/// </summary>
		public int? MinLod { get; init; }

		/// <summary>
		/// Inclusive upper bound on a static-mesh LOD-resource payload's LOD index (metadata tag <c>LodIdx</c>) —
		/// selects the payloads whose LOD index &lt;= MaxLod. Null = unbounded above.
		/// </summary>
		public int? MaxLod { get; init; }
	}

	/// <summary>
	/// Reads <c>"bulkData"</c>: a boolean <c>true</c>/<c>false</c> maps to <see cref="BulkDataSelector.All"/>;
	/// an object maps its <c>minIndex</c>/<c>maxIndex</c> to the range. Any other shape throws.
	/// </summary>
	internal sealed class BulkDataSelectorConverter : JsonConverter<BulkDataSelector>
	{
		public override BulkDataSelector Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			switch (reader.TokenType)
			{
				case JsonTokenType.True:
					return new BulkDataSelector { All = true };
				case JsonTokenType.False:
					return new BulkDataSelector { All = false };
				case JsonTokenType.StartObject:
					int? min = null;
					int? max = null;
					while (reader.Read())
					{
						if (reader.TokenType == JsonTokenType.EndObject)
						{
							return new BulkDataSelector { MinIndex = min, MaxIndex = max };
						}
						if (reader.TokenType != JsonTokenType.PropertyName)
						{
							throw new JsonException("malformed 'bulkData' object.");
						}
						string name = reader.GetString()!;
						reader.Read();
						if (name.Equals("minIndex", StringComparison.OrdinalIgnoreCase))
						{
							min = ReadIndex(ref reader);
						}
						else if (name.Equals("maxIndex", StringComparison.OrdinalIgnoreCase))
						{
							max = ReadIndex(ref reader);
						}
						else
						{
							throw new JsonException($"unexpected property '{name}' in 'bulkData'.");
						}
					}
					throw new JsonException("unterminated 'bulkData' object.");
				default:
					throw new JsonException(
						$"'bulkData' must be a boolean or an object with minIndex/maxIndex; got {reader.TokenType}.");
			}
		}

		private static int? ReadIndex(ref Utf8JsonReader reader) => reader.TokenType switch
		{
			JsonTokenType.Null => null,
			JsonTokenType.Number => reader.GetInt32(),
			_ => throw new JsonException("bulkData minIndex/maxIndex must be integers."),
		};

		public override void Write(Utf8JsonWriter writer, BulkDataSelector value, JsonSerializerOptions options)
		{
			if (value.All)
			{
				writer.WriteBooleanValue(true);
				return;
			}
			writer.WriteStartObject();
			if (value.MinIndex.HasValue)
			{
				writer.WriteNumber("minIndex", value.MinIndex.Value);
			}
			if (value.MaxIndex.HasValue)
			{
				writer.WriteNumber("maxIndex", value.MaxIndex.Value);
			}
			writer.WriteEndObject();
		}
	}

	/// <summary>
	/// Reads <c>"textureLodGroup"</c> as either a single string (→ one-element list) or an array of strings.
	/// Any other shape throws.
	/// </summary>
	internal sealed class TextureLodGroupsConverter : JsonConverter<IReadOnlyList<string>>
	{
		public override IReadOnlyList<string> Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			if (reader.TokenType == JsonTokenType.String)
			{
				return new List<string> { reader.GetString()! };
			}
			if (reader.TokenType == JsonTokenType.StartArray)
			{
				var list = new List<string>();
				while (reader.Read())
				{
					if (reader.TokenType == JsonTokenType.EndArray)
					{
						return list;
					}
					if (reader.TokenType != JsonTokenType.String)
					{
						throw new JsonException("'textureLodGroup' array entries must be strings.");
					}
					list.Add(reader.GetString()!);
				}
				throw new JsonException("unterminated 'textureLodGroup' array.");
			}
			throw new JsonException(
				$"'textureLodGroup' must be a string or an array of strings; got {reader.TokenType}.");
		}

		public override void Write(Utf8JsonWriter writer, IReadOnlyList<string> value, JsonSerializerOptions options)
		{
			writer.WriteStartArray();
			foreach (string s in value)
			{
				writer.WriteStringValue(s);
			}
			writer.WriteEndArray();
		}
	}

	/// <summary>
	/// Reads a platform list — a single string or an array of strings — resolving each name through
	/// <see cref="UnrealTargetPlatform.TryParse"/>. A platform whose SDK/module is not installed on the local
	/// host is skipped with a warning instead of failing the parse, so the chunk assigner can be run locally
	/// against only the platforms actually present (paking for those, ignoring the rest). An authored empty
	/// list reads as null (all platforms). Any non-string entry throws.
	/// </summary>
	internal sealed class PlatformsConverter : JsonConverter<IReadOnlyList<UnrealTargetPlatform>>
	{
		public override IReadOnlyList<UnrealTargetPlatform> Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			var platforms = new List<UnrealTargetPlatform>();
			if (reader.TokenType == JsonTokenType.String)
			{
				AddIfAvailable(reader.GetString()!, platforms);
				return platforms;
			}
			if (reader.TokenType == JsonTokenType.StartArray)
			{
				bool anyAuthored = false;
				while (reader.Read())
				{
					if (reader.TokenType == JsonTokenType.EndArray)
					{
						return anyAuthored ? platforms : null!;
					}
					if (reader.TokenType != JsonTokenType.String)
					{
						throw new JsonException("platform list entries must be strings.");
					}
					anyAuthored = true;
					AddIfAvailable(reader.GetString()!, platforms);
				}
				throw new JsonException("unterminated platform list.");
			}
			throw new JsonException(
				$"platform list must be a string or an array of strings; got {reader.TokenType}.");
		}

		private static void AddIfAvailable(string name, List<UnrealTargetPlatform> platforms)
		{
			if (UnrealTargetPlatform.TryParse(name, out UnrealTargetPlatform platform))
			{
				platforms.Add(platform);
			}
			else
			{
				Log.Logger.LogWarning("Platform '{Platform}' isn't available on this host; skipping it in the selector policy.", name);
			}
		}

		public override void Write(Utf8JsonWriter writer, IReadOnlyList<UnrealTargetPlatform> value, JsonSerializerOptions options)
		{
			writer.WriteStartArray();
			foreach (UnrealTargetPlatform platform in value)
			{
				writer.WriteStringValue(platform.ToString());
			}
			writer.WriteEndArray();
		}
	}
}
