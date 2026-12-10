// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Reflection;

namespace EpicGames.OIDC
{
	/// <summary>Host identity for direct OIDC requests, optionally registered with dependency injection.</summary>
	public sealed class OidcInvocationContext
	{
		string _userAgent = String.Empty;

		/// <summary>Optional caller label appended to the default application identity.</summary>
		public string? CallerName { get; }

		/// <summary>Complete User-Agent; may be overridden during initialization with a valid HTTP header.</summary>
		public string UserAgent
		{
			get => _userAgent;
			init
			{
				ArgumentException.ThrowIfNullOrWhiteSpace(value);
				using HttpRequestMessage request = new();
				request.Headers.UserAgent.ParseAdd(value);
				_userAgent = request.Headers.UserAgent.ToString();
			}
		}

		/// <summary>Creates an identity from the entry assembly and an optional HTTP product-name caller label.</summary>
		/// <param name="callerName">Application or operation label, independent of provider configuration and stored tokens.</param>
		public OidcInvocationContext(string? callerName = null)
		{
			CallerName = callerName;
			string userAgent = CreateDefaultUserAgent();
			if (callerName != null)
			{
				try
				{
					userAgent += $" {new ProductHeaderValue(callerName)}";
				}
				catch (Exception ex) when (ex is FormatException or ArgumentException)
				{
					throw new ArgumentException("Caller name must be a nonempty HTTP product name, such as UnrealEditor or UnrealEditor-Cook, without whitespace or separators.", nameof(callerName), ex);
				}
			}
			UserAgent = userAgent;
		}

		private static string CreateDefaultUserAgent()
		{
			Assembly sharedAssembly = typeof(OidcInvocationContext).Assembly;
			string engineVersion = sharedAssembly.GetName().Version!.ToString(3);
			string platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "Mac" : "Linux";
			Assembly entryAssembly = Assembly.GetEntryAssembly() ?? sharedAssembly;
			AssemblyName entryName = entryAssembly.GetName();
			if (!ProductHeaderValue.TryParse(entryName.Name, out ProductHeaderValue? product) || product.Version != null)
			{
				entryAssembly = sharedAssembly;
				entryName = sharedAssembly.GetName();
				product = new ProductHeaderValue("EpicGames.OIDC");
			}
			string? version = entryAssembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion;
			if (!ProductHeaderValue.TryParse($"{product.Name}/{version}", out ProductHeaderValue? versionedProduct))
			{
				versionedProduct = new ProductHeaderValue(product.Name, entryName.Version?.ToString() ?? "0.0.0");
			}
			return $"{new ProductInfoHeaderValue("UnrealEngine", engineVersion)} {new ProductInfoHeaderValue($"({platform})")} {versionedProduct}";
		}
	}
}
