// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Perforce;

namespace UnrealGameSync;

/// <summary>
/// Options for <see cref="LimitMapBuilder"/>
/// </summary>
public class LimitMapOptions
{
	/// <summary>
	/// Maximum number of map entries to produce, including the leading include-all entry. Rules beyond this are left to the
	/// local filter.
	/// </summary>
	public int MaxEntries { get; set; } = 100;

	/// <summary>
	/// Maximum total length of the map entries, in characters. Rules beyond this are left to the local filter.
	/// </summary>
	public int MaxTotalLength { get; set; } = Int32.MaxValue;

	/// <summary>
	/// Whether to translate rules with a wildcard directory before the end (such as <c>.../Platform/...</c> or <c>/Plugins/.../Content/L10N/...</c>).
	/// The server checks every file under the part before the wildcard, which was measured at about 5 seconds per rule when that part holds
	/// millions of files, far more than the files they remove save. They are left to the local filter by default.
	/// </summary>
	public bool AllowWildcardDirectories { get; set; }

	/// <summary>
	/// The project's folder within the workspace (empty, or starting with a slash, as in ProjectInfo.BranchPath). The sync filter's rooted
	/// rules are relative to this folder, not to the workspace root.
	/// </summary>
	public string BranchPath { get; set; } = String.Empty;
}

/// <summary>
/// The result of translating sync filter rules into a Perforce limit map
/// </summary>
public class LimitMapResult
{
	/// <summary>
	/// The map, in order. The first entry is the include-all line; the rest are exclusions. Empty if no useful map could be
	/// built safely, in which case the sync should run exactly as it does without a limit map.
	/// </summary>
	public List<string> Entries { get; } = [];

	/// <summary>
	/// Rules that were not translated, with the reason. They are still applied by the local filter.
	/// </summary>
	public List<(string Rule, string Reason)> Skipped { get; } = [];

	/// <summary>
	/// Why the whole map was abandoned, or null if it was not
	/// </summary>
	public string? DisabledReason { get; set; }

	/// <summary>
	/// Depot prefixes that the workspace maps at the same relative layout (a client path P corresponds to depot path Base + P)
	/// </summary>
	public List<string> Bases { get; } = [];
}

/// <summary>
/// Translates the sync filter rules UGS applies locally into a Perforce "limit map": an ordered list of depot-syntax map lines
/// that the server applies to a command before returning results, so that files UGS will discard anyway are never sent.
///
/// This is an optimization only, and every decision here errs towards <b>leaving a file in</b>: any rule that cannot be translated
/// exactly is skipped (the local filter still removes it), and the whole map is abandoned if it cannot be trusted. A map must
/// never exclude a file that the local filter would keep. Because the local filter always runs on whatever comes back, a map that
/// is too permissive costs time but never correctness.
///
/// Entries must be in depot syntax; the server silently ignores limit map entries written with a workspace name.
/// </summary>
public static class LimitMapBuilder
{
	/// <summary>
	/// Characters that have a special meaning in Perforce paths or maps. A rule containing one is not translated.
	/// </summary>
	static readonly char[] s_unsupportedCharacters = ['@', '#', '%', '?', '[', ']', '{', '}', '"', ' ', '+', ';'];

	/// <summary>
	/// Builds a limit map from a combined sync filter and the workspace view
	/// </summary>
	/// <param name="syncFilter">The combined sync filter lines, as produced for the local filter (exclusions start with '-')</param>
	/// <param name="clientView">The view lines of the workspace spec</param>
	/// <param name="options">Options</param>
	/// <returns>The result. If <see cref="LimitMapResult.Entries"/> is empty, do not send a limit map.</returns>
	public static LimitMapResult Build(IEnumerable<string> syncFilter, IEnumerable<string> clientView, LimitMapOptions? options = null)
	{
		options ??= new LimitMapOptions();
		LimitMapResult result = new();

		List<string> rules = syncFilter.Select(x => x.Trim()).Where(x => x.Length > 0 && !x.StartsWith(';') && !x.StartsWith('#')).ToList();

		// Work out which depot prefixes appear at the same relative layout in the workspace
		if (!TryFindBases(clientView, options.BranchPath, result, out bool hasRemappedMapping, out bool hasRenamedFile))
		{
			return result;
		}
		if (result.Bases.Count == 0)
		{
			result.DisabledReason = "the workspace view has no mapping with the same layout in the depot";
			return result;
		}

		// Like the local filter, the map is ordered and the last matching entry wins, so rules are translated in order. An exclusion
		// that cannot be translated is simply left to the local filter. An include rule that cannot be translated is not safe to
		// leave out, because it could bring back files that an earlier exclusion in the map has already removed.
		List<string> entries = [];
		bool hasInclude = false;
		foreach (string rule in rules)
		{
			bool include = !rule.StartsWith('-');
			if (!TryTranslate(rule, result.Bases, hasRemappedMapping, hasRenamedFile, options, out List<string> translated, out string reason))
			{
				if (include)
				{
					result.Skipped.Clear();
					result.DisabledReason = $"the include rule {rule} cannot be translated ({reason}), and it could bring back files that an exclusion removed";
					return result;
				}
				result.Skipped.Add((rule, reason));
				continue;
			}
			hasInclude |= include;
			entries.AddRange(translated);
		}

		// Remove duplicates (ignoring case), keeping the last occurrence of each since it is the one that wins
		HashSet<string> seen = new(StringComparer.OrdinalIgnoreCase);
		List<string> unique = [];
		for (int idx = entries.Count - 1; idx >= 0; idx--)
		{
			if (seen.Add(entries[idx]))
			{
				unique.Add(entries[idx]);
			}
		}
		unique.Reverse();

		if (!unique.Any(x => x.StartsWith('-')))
		{
			result.DisabledReason = "no exclusion rule could be translated";
			return result;
		}

		// The limits on entries and length leave the remaining rules to the local filter. Leaving out an exclusion only lets more files
		// through, which the local filter then removes, but leaving out an include could lose files. So every include is kept, and the
		// earliest exclusions fill the rest (broad rules usually come first).
		const string IncludeAll = "//...";
		int maxEntries = Math.Max(options.MaxEntries - 1, 0);
		int maxLength = options.MaxTotalLength - IncludeAll.Length;
		if (unique.Count > maxEntries || unique.Sum(x => x.Length) > maxLength)
		{
			List<string> includes = unique.Where(x => !x.StartsWith('-')).ToList();
			int remainingEntries = maxEntries - includes.Count;
			int remainingLength = maxLength - includes.Sum(x => x.Length);

			HashSet<string> keptExclusions = new(StringComparer.OrdinalIgnoreCase);
			foreach (string exclusion in unique.Where(x => x.StartsWith('-')))
			{
				if (remainingEntries <= 0 || exclusion.Length > remainingLength)
				{
					break;
				}
				keptExclusions.Add(exclusion);
				remainingEntries--;
				remainingLength -= exclusion.Length;
			}

			if (remainingEntries < 0 || remainingLength < 0 || keptExclusions.Count == 0)
			{
				result.Skipped.Clear();
				result.DisabledReason = "the include rules leave no room for exclusions within the size limit";
				return result;
			}

			result.Skipped.Add(($"{unique.Count - includes.Count - keptExclusions.Count} translated exclusions", "over the size limit"));
			unique = unique.Where(x => !x.StartsWith('-') || keptExclusions.Contains(x)).ToList();
		}

		// Map entries are sent to the server on the p4 command line, which only carries printable ASCII safely
		if (unique.Any(x => x.Any(c => c < 0x21 || c > 0x7e || c == '"')))
		{
			result.Skipped.Clear();
			result.DisabledReason = "a mapped depot path contains a character that cannot be sent to the server";
			return result;
		}

		result.Entries.Add(IncludeAll);
		result.Entries.AddRange(unique);
		return result;
	}

	/// <summary>
	/// Finds the depot prefixes the workspace maps at identical layout. Depot path Base + P appears in the project folder at relative path P.
	/// Also reports whether any mapping moves files to a different relative path, and whether any gives a file a different name.
	/// </summary>
	static bool TryFindBases(IEnumerable<string> clientView, string branchPath, LimitMapResult result, out bool hasRemappedMapping, out bool hasRenamedFile)
	{
		hasRemappedMapping = false;
		hasRenamedFile = false;

		// The project folder within the workspace, as a client-relative prefix ("" or "Folder/")
		string branchPrefix = branchPath.Trim('/');
		if (branchPrefix.Length > 0)
		{
			branchPrefix += "/";
		}

		PerforceViewMap view;
		try
		{
			view = PerforceViewMap.Parse(clientView);
		}
		catch (Exception ex) when (ex is PerforceException || ex is ArgumentException)
		{
			// The parser throws ArgumentOutOfRangeException for some valid views, such as reordered positional wildcards (%%2/%%1)
			result.DisabledReason = "the workspace view could not be parsed: " + ex.Message;
			return false;
		}

		HashSet<string> bases = new(StringComparer.OrdinalIgnoreCase);
		List<(string Source, string Base)> fileMappings = [];
		foreach (PerforceViewMapEntry entry in view.Entries)
		{
			if (!entry.Include)
			{
				// Hiding files from the workspace can only mean fewer files arrive, which is what excluding them would do too
				continue;
			}

			// Strip the workspace name from the client side: //client/rel/path
			string target = entry.TargetPrefix;
			string source = entry.SourcePrefix;
			if (!target.StartsWith("//", StringComparison.Ordinal) || !source.StartsWith("//", StringComparison.Ordinal))
			{
				hasRemappedMapping = hasRenamedFile = true;
				continue;
			}
			int slash = target.IndexOf('/', 2);
			string clientRelative = (slash == -1) ? String.Empty : target.Substring(slash + 1);

			// Make the client side relative to the project folder. A mapping outside it holds no files the sync looks at; one that
			// contains it is narrowed to it.
			if (clientRelative.StartsWith(branchPrefix, StringComparison.OrdinalIgnoreCase))
			{
				clientRelative = clientRelative.Substring(branchPrefix.Length);
			}
			else if (entry.Wildcard.Length > 0 && entry.SourceSuffix.Length == 0 && entry.TargetSuffix.Length == 0 && source.EndsWith('/')
				&& branchPrefix.StartsWith(clientRelative, StringComparison.OrdinalIgnoreCase))
			{
				source += branchPrefix.Substring(clientRelative.Length);
				clientRelative = String.Empty;
			}
			else
			{
				if (branchPrefix.StartsWith(clientRelative, StringComparison.OrdinalIgnoreCase))
				{
					// Overlaps the project folder but can't be narrowed to it
					hasRemappedMapping = true;
					hasRenamedFile |= entry.SourceSuffix.Length > 0 || entry.TargetSuffix.Length > 0;
				}
				continue;
			}

			// A directory mapping, or a mapping of the files in a directory, in the same layout
			bool pathLike = entry.Wildcard.Length > 0 && entry.SourceSuffix.Length == 0 && entry.TargetSuffix.Length == 0;
			bool fileMapping = entry.Wildcard.Length == 0;
			if (fileMapping)
			{
				// A single file: same layout if the depot path is a base followed by the client-relative path. Which base it implies is
				// checked once all the bases are known, since a file that lies under another base would be moved to another folder.
				if (clientRelative.Length > 0 && source.EndsWith("/" + clientRelative, StringComparison.OrdinalIgnoreCase))
				{
					fileMappings.Add((source, source.Substring(0, source.Length - clientRelative.Length)));
				}
				else
				{
					hasRemappedMapping = true;
					if (!String.Equals(source.Substring(source.LastIndexOf('/') + 1), clientRelative.Substring(clientRelative.LastIndexOf('/') + 1), StringComparison.OrdinalIgnoreCase))
					{
						hasRenamedFile = true;
					}
				}
				continue;
			}
			if (!pathLike)
			{
				// A wildcard with text after it (such as '....uasset') can change file names as well as folders
				hasRemappedMapping = hasRenamedFile = true;
				continue;
			}
			// Text before the wildcard after the last slash is part of the names it matches (such as '//depot/Old* //ws/New*' or
			// '//depot/* //ws/New*'), so the mapping renames files unless that text is the same on both sides
			if (!String.Equals(source.Substring(source.LastIndexOf('/') + 1), clientRelative.Substring(clientRelative.LastIndexOf('/') + 1), StringComparison.OrdinalIgnoreCase))
			{
				hasRemappedMapping = hasRenamedFile = true;
				continue;
			}
			if (!source.EndsWith('/'))
			{
				hasRemappedMapping = true;
				continue;
			}

			if (clientRelative.Length == 0)
			{
				bases.Add(source);
			}
			else if (source.EndsWith(clientRelative, StringComparison.OrdinalIgnoreCase))
			{
				bases.Add(source.Substring(0, source.Length - clientRelative.Length));
			}
			else
			{
				hasRemappedMapping = true;
			}
		}

		// One base inside another means the same depot file is mapped twice at different relative paths, and the later mapping wins,
		// so a depot path can't be tied to a relative path
		if (bases.Any(x => bases.Any(y => y.Length > x.Length && y.StartsWith(x, StringComparison.OrdinalIgnoreCase))))
		{
			hasRemappedMapping = true;
		}

		// Likewise for a single file that lies under a base but is mapped as if it belonged to another
		if (fileMappings.Any(x => bases.Any(b => x.Source.StartsWith(b, StringComparison.OrdinalIgnoreCase) && !String.Equals(b, x.Base, StringComparison.OrdinalIgnoreCase))))
		{
			hasRemappedMapping = true;
		}

		result.Bases.AddRange(bases.OrderBy(x => x, StringComparer.OrdinalIgnoreCase));
		return true;
	}

	/// <summary>
	/// Translates one exclusion rule into depot-syntax map lines, or explains why it is left to the local filter
	/// </summary>
	static bool TryTranslate(string rule, IReadOnlyList<string> bases, bool hasRemappedMapping, bool hasRenamedFile, LimitMapOptions options, out List<string> entries, out string reason)
	{
		entries = [];
		reason = String.Empty;

		// Like the local filter, only the first '-' marks an exclusion; anything after it is part of the pattern
		bool include = !rule.StartsWith('-');
		string pattern = (include ? rule : rule.Substring(1).TrimStart()).Replace('\\', '/');
		if (pattern.Length == 0)
		{
			reason = "empty rule";
			return false;
		}
		if (pattern.IndexOfAny(s_unsupportedCharacters) != -1 || pattern.Any(x => x < 0x21 || x > 0x7e))
		{
			// A malformed entry does not produce an error: the server quietly matches nothing, and a map that matches nothing
			// would make the sync look as if there were no files at all.
			reason = "contains a character that is special in Perforce paths, whitespace, or a character that is not ASCII";
			return false;
		}

		// Mirror how the local filter (UnrealGameSync.FileFilter) normalizes a pattern: anything not starting with '/' matches at any depth,
		// even when it contains a slash
		bool rooted = pattern.StartsWith('/');
		if (rooted)
		{
			pattern = pattern.Substring(1);
		}
		else if (!pattern.StartsWith("...", StringComparison.Ordinal))
		{
			pattern = ".../" + pattern;
		}
		if (pattern.EndsWith('/'))
		{
			pattern += "...";
		}

		// "..." must be a whole path segment on its own
		string[] segments = pattern.Split('/');
		foreach (string segment in segments)
		{
			if (segment.Length == 0)
			{
				reason = "empty path segment";
				return false;
			}
			if (segment.Contains("...", StringComparison.Ordinal) && segment != "...")
			{
				reason = "wildcard inside a path segment";
				return false;
			}
			if (segment != "..." && segment.EndsWith('.'))
			{
				// The local filter reads a trailing '.' as "has no extension", which a Perforce path can't express
				reason = "ends a name with '.', which the local filter treats as matching names without an extension";
				return false;
			}
		}

		bool leadingWildcard = segments[0] == "...";
		if (leadingWildcard)
		{
			bool fileMaskOnly = segments.Length == 2 && segments[1] != "...";
			if (fileMaskOnly ? hasRenamedFile : hasRemappedMapping)
			{
				// A mask on the depot name only matches the workspace name when the mapping keeps it (and, for folder rules, the folders)
				reason = "the workspace has a mapping that renames files or moves folders, so a depot path cannot be tied to a workspace path";
				return false;
			}
			if (!fileMaskOnly && !options.AllowWildcardDirectories)
			{
				reason = "begins with a wildcard directory, which costs the server more time than it saves";
				return false;
			}
			if (!fileMaskOnly && segments.Skip(1).Take(segments.Length - 2).Any(x => x == "..."))
			{
				reason = "more than one wildcard directory";
				return false;
			}
		}
		else if (hasRemappedMapping)
		{
			reason = "the workspace has a mapping with a different layout, so a depot path cannot be tied to a workspace path";
			return false;
		}
		else if (!options.AllowWildcardDirectories && segments.Skip(1).Take(segments.Length - 2).Any(x => x == "..."))
		{
			reason = "has a wildcard directory in the middle, which costs the server more time than it saves when many files sit above it";
			return false;
		}

		// A "..." in the middle matches at least one directory in Perforce but zero or more locally, so the zero-directory forms
		// are added as well. Only a few are allowed, to keep the number of entries down.
		List<int> middle = [];
		for (int idx = 1; idx < segments.Length - 1; idx++)
		{
			if (segments[idx] == "...")
			{
				middle.Add(idx);
			}
		}
		if (middle.Count > 2)
		{
			reason = "too many wildcard directories";
			return false;
		}

		List<string> forms = [];
		for (int mask = 0; mask < (1 << middle.Count); mask++)
		{
			List<string> parts = [];
			for (int idx = 0; idx < segments.Length; idx++)
			{
				int which = middle.IndexOf(idx);
				if (which != -1 && (mask & (1 << which)) != 0)
				{
					continue; // zero directories here
				}
				parts.Add(segments[idx]);
			}
			forms.Add(String.Join('/', parts));
		}

		// A leading wildcard directory also matches directly in the root
		if (leadingWildcard)
		{
			List<string> rootForms = forms.Where(x => x.StartsWith(".../", StringComparison.Ordinal)).Select(x => x.Substring(4)).Where(x => x.Length > 0).ToList();
			forms.AddRange(rootForms);
		}

		foreach (string baseDepotPath in bases)
		{
			foreach (string form in forms)
			{
				entries.Add((include ? String.Empty : "-") + baseDepotPath + form);
			}
		}
		return true;
	}
}
