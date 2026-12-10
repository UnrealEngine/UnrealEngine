// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO.Enumeration;
using System.Linq;
using Jupiter.Common;

namespace Jupiter;

/// <summary>Resolves a restart-scoped, star-only namespace selection before CID pools are derived.</summary>
internal sealed class DataStoreNamespaceSelection
{
	private readonly string _replicatorName;
	private readonly string[] _selectors;

	internal DataStoreNamespaceSelection(string replicatorName, IEnumerable<string> selectors)
	{
		_replicatorName = replicatorName;
		_selectors = selectors.Select(Parse).Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
		if (!_selectors.Any(selector => selector[0] != '!'))
		{
			throw new ArgumentException($"Replicator {replicatorName}: at least one positive namespace selector is required; use [\"*\", \"!…\"] to select all except exclusions.");
		}
	}

	internal bool RequiresExpansion => _selectors.Any(selector => selector[0] != '!' && selector.Contains('*', StringComparison.Ordinal));

	private string Parse(string selector)
	{
		if (String.IsNullOrWhiteSpace(selector))
		{
			throw new ArgumentException($"Replicator {_replicatorName}: a nonempty namespace selector is required.");
		}
		string pattern = selector[0] == '!' ? selector[1..] : selector;
		if (pattern.Length == 0 || pattern.Any(character => character != '*' && character is not (>= 'A' and <= 'Z') && !StringId.IsValidCharacter(character)))
		{
			throw new ArgumentException($"Replicator {_replicatorName}: invalid namespace selector '{selector}'; only namespace characters, '*' and one leading '!' are supported.");
		}
		if (!pattern.Contains('*', StringComparison.Ordinal))
		{
			_ = new NamespaceId(pattern);
		}
		// StringId normalizes ASCII capitals to lowercase; selectors use the same identity.
		return String.Concat(selector.Select(character => character is >= 'A' and <= 'Z' ? (char)(character + ('a' - 'A')) : character));
	}

	internal NamespaceId[] Resolve(IEnumerable<string> policyNames, out string[] unmatchedSelectors)
	{
		NamespaceId[] candidates = RequiresExpansion
			? policyNames.Where(name => name != "*").Select(name =>
			{
				if (String.IsNullOrWhiteSpace(name))
				{
					throw new ArgumentException($"Replicator {_replicatorName}: a concrete namespace policy name is required.");
				}
				NamespaceId ns = new(name);
				// Policy lookup is case-sensitive; normalizing a key could silently select the fallback pool.
				if (!String.Equals(name, ns.ToString(), StringComparison.Ordinal))
				{
					throw new ArgumentException($"Replicator {_replicatorName}: namespace policy key '{name}' must be lowercase ('{ns}') for wildcard expansion.");
				}
				return ns;
			}).Where(ns => ns != INamespacePolicyResolver.JupiterInternalNamespace).Distinct().ToArray()
			: Array.Empty<NamespaceId>();
		HashSet<NamespaceId> included = new();
		List<string> unmatched = new();
		foreach (string selector in _selectors.Where(selector => selector[0] != '!'))
		{
			if (!selector.Contains('*', StringComparison.Ordinal))
			{
				included.Add(new NamespaceId(selector));
				continue;
			}
			NamespaceId[] matches = candidates.Where(ns => Matches(selector, ns)).ToArray();
			if (matches.Length == 0)
			{
				unmatched.Add(selector);
			}
			included.UnionWith(matches);
		}
		// Match every exclusion against the same positive union so order cannot affect warnings or membership.
		HashSet<NamespaceId> excluded = new();
		foreach (string selector in _selectors.Where(selector => selector[0] == '!'))
		{
			NamespaceId[] matches = included.Where(ns => Matches(selector[1..], ns)).ToArray();
			if (matches.Length == 0)
			{
				unmatched.Add(selector);
			}
			excluded.UnionWith(matches);
		}
		included.ExceptWith(excluded);
		if (included.Count == 0)
		{
			throw new ArgumentException($"Replicator {_replicatorName}: namespace selectors resolved to an empty selection.");
		}
		unmatchedSelectors = unmatched.Order(StringComparer.Ordinal).ToArray();
		return included.OrderBy(ns => ns.ToString(), StringComparer.Ordinal).ToArray();
	}

	// Syntax validation excludes '?' and escaping, leaving only the platform matcher's anchored '*' behavior.
	private static bool Matches(string pattern, NamespaceId ns) => FileSystemName.MatchesSimpleExpression(pattern, ns.ToString(), ignoreCase: false);
}
