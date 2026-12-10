// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;

namespace UnrealGameSync
{
	/// <summary>
	/// Decides whether a link that came from outside the application (badge metadata served by the metadata API) may be opened
	/// with the shell. Only absolute http/https URLs are allowed, and only for a trusted server (the Horde server in Deployment.json (HordeUrl),
	/// plus any servers the caller passes in, such as the connected Horde server and the metadata API) or a host listed in Deployment.json
	/// (AllowedLinkHosts). UNC paths, file: URLs and custom protocol handlers are always refused.
	/// </summary>
	public static class LinkValidator
	{
		/// <summary>
		/// Checks whether a link may be opened, using the deployment settings for the Horde server and allowlist.
		/// </summary>
		/// <param name="url">The link to check</param>
		/// <param name="settings">Deployment settings. The HordeUrl host and the AllowedLinkHosts are allowed.</param>
		/// <param name="serverUrls">Urls of other servers whose hosts are always allowed, eg. the connected Horde server and the metadata API</param>
		/// <param name="uri">Receives the parsed link. Open this (uri.AbsoluteUri) rather than the original string, so the launched link is the one that was checked.</param>
		/// <param name="reason">Receives the reason a link was refused</param>
		public static bool IsAllowed(string? url, DeploymentSettings settings, IEnumerable<string?>? serverUrls, [NotNullWhen(true)] out Uri? uri, out string reason)
		{
			return IsAllowed(url, (serverUrls ?? Enumerable.Empty<string?>()).Prepend(settings.HordeUrl), settings.AllowedLinkHosts, out uri, out reason);
		}

		/// <summary>
		/// Checks whether a link may be opened.
		/// </summary>
		/// <param name="url">The link to check</param>
		/// <param name="serverUrls">Urls of trusted servers (eg. Horde), whose hosts are always allowed</param>
		/// <param name="allowedHosts">Additional allowed host names. Entries are exact host names, or "*.example.com" to also match any subdomain.</param>
		/// <param name="uri">Receives the parsed link. Open this (uri.AbsoluteUri) rather than the original string, so the launched link is the one that was checked.</param>
		/// <param name="reason">Receives the reason a link was refused</param>
		public static bool IsAllowed(string? url, IEnumerable<string?>? serverUrls, IEnumerable<string>? allowedHosts, [NotNullWhen(true)] out Uri? uri, out string reason)
		{
			uri = null;
			if (String.IsNullOrWhiteSpace(url))
			{
				reason = "empty link";
				return false;
			}

			// Anything that is not a well-formed absolute URL is refused. This includes UNC paths (\host\share, //host/share), which parse as file URLs and are rejected by the scheme check below.
			if (!Uri.TryCreate(url.Trim(), UriKind.Absolute, out Uri? parsedUri))
			{
				reason = "not an absolute URL";
				return false;
			}
			if (parsedUri.Scheme != Uri.UriSchemeHttp && parsedUri.Scheme != Uri.UriSchemeHttps)
			{
				reason = String.Format("scheme '{0}' is not allowed", parsedUri.Scheme);
				return false;
			}
			if (String.IsNullOrEmpty(parsedUri.Host) || !String.IsNullOrEmpty(parsedUri.UserInfo))
			{
				reason = "missing host or embedded credentials";
				return false;
			}

			if (serverUrls != null && serverUrls.Any(x => IsServerHost(parsedUri.Host, x)))
			{
				uri = parsedUri;
				reason = String.Empty;
				return true;
			}

			if (allowedHosts != null)
			{
				foreach (string allowedHost in allowedHosts)
				{
					if (HostMatches(parsedUri.Host, allowedHost))
					{
						uri = parsedUri;
						reason = String.Empty;
						return true;
					}
				}
			}

			reason = String.Format("host '{0}' is not the Horde server or in AllowedLinkHosts", parsedUri.Host);
			return false;
		}

		static bool IsServerHost(string host, string? serverUrl)
		{
			return !String.IsNullOrWhiteSpace(serverUrl) && Uri.TryCreate(serverUrl.Trim(), UriKind.Absolute, out Uri? serverUri) && String.Equals(serverUri.Host, host, StringComparison.OrdinalIgnoreCase);
		}

		static bool HostMatches(string host, string? pattern)
		{
			if (String.IsNullOrWhiteSpace(pattern))
			{
				return false;
			}
			pattern = pattern.Trim();
			if (pattern.StartsWith("*.", StringComparison.Ordinal))
			{
				// "*.example.com" matches example.com and any subdomain of it
				string suffix = pattern.Substring(1);
				return host.EndsWith(suffix, StringComparison.OrdinalIgnoreCase) || String.Equals(host, pattern.Substring(2), StringComparison.OrdinalIgnoreCase);
			}
			return String.Equals(host, pattern, StringComparison.OrdinalIgnoreCase);
		}
	}
}
