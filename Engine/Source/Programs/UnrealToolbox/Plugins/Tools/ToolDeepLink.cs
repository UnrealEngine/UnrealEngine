// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde;
using EpicGames.Horde.Tools;

namespace UnrealToolbox.Plugins.Tools
{
	// unreal-toolbox://tools/<toolId>?source=<Horde|GitHub|External>&detail=<percent-encoded source detail>
	// The expected source is part of the link, so a tool with the same ID from another source is never opened instead.
	sealed record class ToolDeepLink(ToolId ToolId, ToolSourceKind SourceKind, string? SourceDetail)
	{
		public const string UrlScheme = "unreal-toolbox";

		public string SourceLabel => SourceKind switch
		{
			ToolSourceKind.Horde => "Horde",
			ToolSourceKind.GitHub => "GitHub",
			_ => SourceDetail ?? "External marketplace",
		};

		public bool Matches(IToolCatalogItem item)
			=> item.Id == ToolId && item.Source != null && item.Source.Kind == SourceKind
				&& (SourceDetail == null || String.Equals(item.Source.Detail, SourceDetail, StringComparison.Ordinal));

		public static bool IsToolboxLink(Uri url)
			=> url.IsAbsoluteUri && url.Scheme.Equals(UrlScheme, StringComparison.OrdinalIgnoreCase);

		// Anything outside the grammar is invalid rather than best-effort, since the link arrives from a browser.
		public static ToolDeepLink? TryParse(Uri url)
		{
			if (!IsToolboxLink(url) || !url.Host.Equals("tools", StringComparison.OrdinalIgnoreCase) || url.UserInfo.Length > 0 || url.Port != -1 || url.Fragment.Length > 0)
			{
				return null;
			}

			string path = url.GetComponents(UriComponents.Path, UriFormat.UriEscaped);
			if (path.Length == 0 || !StringId.TryParse(path, out StringId toolId))
			{
				return null;
			}

			string? source = null;
			string? detail = null;
			foreach (string parameter in url.GetComponents(UriComponents.Query, UriFormat.UriEscaped).Split('&'))
			{
				string[] pair = parameter.Split('=', 2);
				if (pair.Length != 2)
				{
					return null;
				}
				string value = Uri.UnescapeDataString(pair[1]);
				if (pair[0] == "source" && source == null)
				{
					source = value;
				}
				else if (pair[0] == "detail" && detail == null)
				{
					detail = value;
				}
				else
				{
					return null;
				}
			}

			ToolSourceKind? kind = source?.ToUpperInvariant() switch
			{
				"HORDE" => ToolSourceKind.Horde,
				"GITHUB" => ToolSourceKind.GitHub,
				"EXTERNAL" => ToolSourceKind.External,
				_ => null,
			};
			if (kind == null || (detail == null ? kind != ToolSourceKind.Horde : String.IsNullOrWhiteSpace(detail) || detail.Any(Char.IsControl)))
			{
				return null;
			}
			return new ToolDeepLink(new ToolId(toolId), kind.Value, detail);
		}
	}
}
