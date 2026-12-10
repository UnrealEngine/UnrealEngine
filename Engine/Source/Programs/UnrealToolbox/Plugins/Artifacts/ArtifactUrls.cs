// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Horde;

namespace UnrealToolbox.Plugins.Artifacts
{
	/// <summary>
	/// Checks the URLs that the artifact download dialog gets from artifact files, horde-artifact:// links and the user.
	/// Requests to them carry the user's Horde credentials, and job URLs are handed to the shell.
	/// </summary>
	static class ArtifactUrls
	{
		/// <summary>
		/// Rewrites a horde-artifact:// protocol link to use the scheme of the configured server, keeping host, port and path.
		/// The protocol scheme carries no http/https information, so it must not be compared against the server's scheme.
		/// Host and port still have to match the configured server; links with any other scheme are returned unchanged.
		/// </summary>
		internal static Uri NormalizeArtifactUrl(Uri artifactUrl, Uri serverUrl)
		{
			if (!IsArtifactProtocolLink(artifactUrl))
			{
				return artifactUrl;
			}

			UriBuilder builder = new UriBuilder(artifactUrl) { Scheme = serverUrl.Scheme };
			if (artifactUrl.IsDefaultPort)
			{
				builder.Port = -1;
			}
			return builder.Uri;
		}

		internal static bool IsArtifactProtocolLink(Uri url)
			=> url.IsAbsoluteUri && url.Scheme.Equals(ArtifactsPlugin.UrlScheme, StringComparison.OrdinalIgnoreCase);

		/// <summary>
		/// Checks that a (normalized) protocol link points at a single artifact, as linked by the dashboard: /api/v2/artifacts/{id}
		/// with no query. Protocol links can be opened by any web page, so they must not reach other endpoints on the server.
		/// </summary>
		internal static bool IsArtifactLinkPath(Uri url)
			=> url.IsAbsoluteUri && String.IsNullOrEmpty(url.Query) && Regex.IsMatch(url.AbsolutePath, "^/api/v2/artifacts/[0-9a-fA-F]+$");

		/// <summary>
		/// Resolves the path of a URL against the configured server, returning null unless the result is still on that server.
		/// A path starting with // (for example https://server//other.host/x) is a network-path reference: it passes a host
		/// comparison, but requests built from the path go to the other host along with the user's bearer token.
		/// </summary>
		internal static Uri? ResolveOnServer(Uri url, Uri serverUrl)
		{
			if (!url.IsAbsoluteUri || url.AbsolutePath.StartsWith("//", StringComparison.Ordinal))
			{
				return null;
			}

			Uri resolved = new Uri(serverUrl, url.PathAndQuery);
			return HordeOptions.IsSameServer(resolved, serverUrl) ? resolved : null;
		}

		/// <summary>
		/// Validates a job URL read from an artifact descriptor. The URL is later handed to the shell, so anything other
		/// than an absolute http/https URL (local paths, UNC shares, file: URLs, custom schemes) is rejected.
		/// </summary>
		/// <returns>The URL if it is safe to open, otherwise null</returns>
		internal static Uri? SanitizeJobUrl(Uri? url)
		{
			if (url == null || !url.IsAbsoluteUri)
			{
				return null;
			}
			if (url.Scheme != Uri.UriSchemeHttp && url.Scheme != Uri.UriSchemeHttps)
			{
				return null;
			}
			if (String.IsNullOrEmpty(url.Host))
			{
				return null;
			}
			return url;
		}

		/// <summary>
		/// Checks the base URL of an artifact descriptor read from a file. Storage requests are built from its path, so it
		/// must stay on the configured server.
		/// </summary>
		/// <param name="baseUrl">Base URL from the descriptor</param>
		/// <param name="serverUrl">Configured Horde server</param>
		/// <returns>Null if the base URL is safe to use, otherwise the reason it was rejected</returns>
		internal static string? GetDescriptorBaseUrlError(Uri baseUrl, Uri serverUrl)
		{
			if (!HordeOptions.IsSameServer(baseUrl, serverUrl))
			{
				string descriptorAuthority = baseUrl.GetLeftPart(UriPartial.Authority);
				string configuredAuthority = serverUrl.GetLeftPart(UriPartial.Authority);
				return $"This artifact file refers to {descriptorAuthority} rather than the configured server {configuredAuthority}. Refusing to open.";
			}

			// The base path is later used for storage requests, which would follow a //host path to another server
			if (ResolveOnServer(baseUrl, serverUrl) == null)
			{
				return "This artifact file has a server path that leaves the configured server. Refusing to open.";
			}

			return null;
		}

		/// <summary>
		/// Checks a URL given for an artifact on the server, typed by the user or opened from a horde-artifact:// link, and
		/// returns the URL to request it from. The request carries the user's credentials, so it must stay on the configured server.
		/// </summary>
		/// <param name="artifactUrl">URL of the artifact</param>
		/// <param name="serverUrl">Base address of the configured Horde server</param>
		/// <param name="errorMessage">Receives the reason the URL was rejected, or an empty string</param>
		/// <returns>The URL to request, or null if the URL was rejected</returns>
		internal static Uri? GetArtifactRequestUrl(Uri artifactUrl, Uri serverUrl, out string errorMessage)
		{
			// horde-artifact:// links only identify the host; the transport is always the configured server's
			Uri url = NormalizeArtifactUrl(artifactUrl, serverUrl);

			if (!HordeOptions.IsSameServer(url, serverUrl))
			{
				string artifactAuthority = artifactUrl.GetLeftPart(UriPartial.Authority);
				string clientAuthority = serverUrl.GetLeftPart(UriPartial.Authority);
				errorMessage = $"Given url targets server {artifactAuthority} rather than configured server {clientAuthority}";
				return null;
			}

			// Any web page can open a protocol link, so only accept the artifact endpoint that the dashboard links to
			if (IsArtifactProtocolLink(artifactUrl) && !IsArtifactLinkPath(url))
			{
				errorMessage = $"Given url {artifactUrl} is not a Horde artifact link";
				return null;
			}

			// The path is resolved against the server address; a //host path would leave the server
			Uri? requestUrl = ResolveOnServer(url, serverUrl);
			errorMessage = (requestUrl == null) ? $"Given url {artifactUrl} has a path that leaves the configured server" : String.Empty;
			return requestUrl;
		}
	}
}
