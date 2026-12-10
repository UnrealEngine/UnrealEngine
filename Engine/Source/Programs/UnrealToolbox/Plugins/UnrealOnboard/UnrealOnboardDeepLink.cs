// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A deep link the plugin claims, parsed from its verb-first grammar
/// <c>unreal-onboard://&lt;verb&gt;/&lt;resource&gt;/&lt;source&gt;/&lt;locator-kind&gt;/&lt;locator&gt;</c>: the action to take, on
/// which kind of thing, out of which source, addressed by which kind of locator. Each supported combination is one
/// derived record carrying just its locator, so <see cref="UnrealOnboardPlugin.HandleUrl"/> switches on the parse
/// result and makes one call per link. A url matching no combination is not one of this plugin's links
/// (<see cref="TryParse"/> returns null) and is left for the next plugin (first-match routing).
/// </summary>
abstract record UnrealOnboardDeepLink
{
	/// <summary>
	/// The link an incoming url expresses, or null when the url is not one this plugin claims (a foreign scheme, an
	/// unknown grammar word, an unsupported combination, or no locator). The grammar's words are matched
	/// case-insensitively; the locator is carried verbatim.
	/// </summary>
	public static UnrealOnboardDeepLink? TryParse(Uri url)
	{
		if (!url.IsAbsoluteUri || !url.Scheme.Equals(UnrealOnboardPlugin.UrlScheme, StringComparison.OrdinalIgnoreCase))
		{
			return null;
		}

		// The path is read escaped so a locator carrying its own '/' (a depot path escaped as %2F) is not split apart;
		// only the locator is decoded. Splitting into at most four parts makes the locator the whole remainder of the
		// path, so a depot path written with literal slashes arrives intact too.
		string[] parts = url.GetComponents(UriComponents.Path, UriFormat.UriEscaped).Split('/', 4);
		if (parts.Length < 4)
		{
			return null;
		}

		string locator = Uri.UnescapeDataString(parts[3]).Trim();
		if (locator.Length == 0)
		{
			return null;
		}

		// The verb is the authority (a path segment carries a locator verbatim, an authority does not — it is lowercased
		// and rejects characters an identifier can contain, so the locator stays in the path).
		return (Word(url.Host), Word(parts[0]), Word(parts[1]), Word(parts[2])) switch
		{
			("launch", "travel-package", "catalog", "byid") => new LaunchCatalogPackageLink(locator),
			("launch", "travel-package", "p4", "bydepotpath") => new LaunchP4PackageLink(locator),
			("add", "catalog-source", "p4", "bydepotpath") => new AddP4CatalogSourceLink(locator),
			_ => null,
		};
	}

#pragma warning disable CA1308 // Deep-link grammar words are canonical lowercase.
	static string Word(string segment) => segment.ToLowerInvariant();
#pragma warning restore CA1308
}

/// <summary>
/// <c>launch/travel-package/catalog/byId/&lt;identifier&gt;</c> — launch a journey for the travel package the aggregated
/// catalog holds under this identifier.
/// </summary>
sealed record LaunchCatalogPackageLink(string Identifier) : UnrealOnboardDeepLink;

/// <summary>
/// <c>launch/travel-package/p4/byDepotPath/&lt;depot-path&gt;</c> — launch a journey for the travel package at this
/// Perforce depot path, addressed directly rather than looked up in the catalog.
/// </summary>
sealed record LaunchP4PackageLink(string DepotPath) : UnrealOnboardDeepLink;

/// <summary>
/// <c>add/catalog-source/p4/byDepotPath/&lt;depot-path&gt;</c> — configure the Perforce manifest at this depot path as a
/// catalog source.
/// </summary>
sealed record AddP4CatalogSourceLink(string DepotPath) : UnrealOnboardDeepLink;
