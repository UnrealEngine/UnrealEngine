// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Text;
using System.Text.Json;

#pragma warning disable CS1591 // Missing XML documentation on public types

namespace EpicGames.OIDC
{
	public sealed class MacOSTokenStore : ITokenStore
	{
		// Cache provider data in memory
		private readonly Dictionary<string, ProviderTokenData> _providerData = new Dictionary<string, ProviderTokenData>();

		public MacOSTokenStore()
		{
		}

		private ProviderTokenData? TryGetProviderData(string oidcProvider)
		{
			// Check in-memory cache first
			if (_providerData.TryGetValue(oidcProvider, out ProviderTokenData? cached))
			{
				return cached;
			}

			// Try to load from Keychain (V2 format first, then legacy)
			string? json = KeychainHelper.GetKeychainItem($"{oidcProvider}-v2");
			if (json != null)
			{
				try
				{
					ProviderTokenData? data = JsonSerializer.Deserialize(json, ProviderTokenDataContext.Default.ProviderTokenData);
					if (data != null)
					{
						_providerData[oidcProvider] = data;
						return data;
					}
				}
				catch (JsonException)
				{
					// Fall through to legacy
				}
			}

			// Try legacy format (just refresh token)
			string? legacyToken = KeychainHelper.GetKeychainItem(oidcProvider);
			if (legacyToken != null)
			{
				ProviderTokenData data = new ProviderTokenData { RefreshToken = legacyToken };
				_providerData[oidcProvider] = data;
				return data;
			}

			return null;
		}

		private void SetProviderData(string providerIdentifier, ProviderTokenData tokenData)
		{
			_providerData[providerIdentifier] = tokenData;

			// Write V2 format only (JSON with all token data)
			// Note: We don't update the legacy keychain entry - older code will continue using existing entries
			string json = JsonSerializer.Serialize(tokenData, ProviderTokenDataContext.Default.ProviderTokenData);
			KeychainHelper.AddKeychainItem(json, $"{providerIdentifier}-v2");
		}

		public bool TryGetRefreshToken(string oidcProvider, out string refreshToken)
		{
			ProviderTokenData? data = TryGetProviderData(oidcProvider);
			if (data == null || string.IsNullOrEmpty(data.RefreshToken))
			{
				refreshToken = "";
				return false;
			}

			refreshToken = data.RefreshToken;
			return true;
		}

		public void AddRefreshToken(string providerIdentifier, string refreshToken)
		{
			ProviderTokenData? existing = TryGetProviderData(providerIdentifier);
			ProviderTokenData tokenData = existing ?? new ProviderTokenData();
			tokenData.RefreshToken = refreshToken;
			SetProviderData(providerIdentifier, tokenData);
		}

		public bool TryGetAccessToken(string oidcProvider, out string accessToken, out DateTimeOffset expiry)
		{
			accessToken = "";
			expiry = DateTimeOffset.MinValue;

			ProviderTokenData? data = TryGetProviderData(oidcProvider);
			if (data == null || string.IsNullOrEmpty(data.AccessToken) || data.AccessTokenExpireTime == null)
			{
				return false;
			}

			accessToken = data.AccessToken;
			expiry = DateTimeOffset.FromUnixTimeSeconds(data.AccessTokenExpireTime.Value);
			return true;
		}

		public void AddAccessToken(string providerIdentifier, string accessToken, DateTimeOffset expiry)
		{
			ProviderTokenData? existing = TryGetProviderData(providerIdentifier);
			ProviderTokenData tokenData = existing ?? new ProviderTokenData();
			tokenData.AccessToken = accessToken;
			tokenData.AccessTokenExpireTime = expiry.ToUnixTimeSeconds();
			SetProviderData(providerIdentifier, tokenData);
		}

		public void Save()
		{
			// Keychain writes are immediate, nothing to do here
		}

		public void Dispose()
		{
		}
	}

	static class KeychainHelper
	{
		private const string OidcTokenIdentifier = "EpicGames OidcToken";

		private static string? RunKeychainHandler(string verb, List<string> args)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo()
			{
				FileName = "security",
				RedirectStandardOutput = true,
				RedirectStandardError = true
			};
			startInfo.ArgumentList.Add(verb);
			foreach (string s in args)
			{
				startInfo.ArgumentList.Add(s);
			}

			using Process p = Process.Start(startInfo) ?? throw new Exception("Failed to run \"security\" to interact with keychain");

			StringBuilder sb = new StringBuilder();
			p.OutputDataReceived += (o, e) => { sb.Append(e.Data); };
			p.BeginOutputReadLine();
			p.WaitForExit();

			if (p.ExitCode == 44)
			{
				return null; // not found
			}

			if (p.ExitCode == 36)
			{
				return null; // not found
			}

			if (p.ExitCode != 0)
			{
				throw new Exception($"Unhandled exitcode {p.ExitCode} when interacting with keychain");
			}

			return sb.ToString();
		}

		public static void AddKeychainItem(string dataToEncrypt, string itemIdentifier)
		{
			RunKeychainHandler("add-generic-password", new List<string> {
				"-a",
				itemIdentifier,
				"-s",
				OidcTokenIdentifier,
				"-U",
				"-w",
				dataToEncrypt
			});
		}

		public static string? GetKeychainItem(string itemIdentifier)
		{
			string? output = RunKeychainHandler("find-generic-password", new List<string> {
				"-a",
				itemIdentifier,
				"-s",
				OidcTokenIdentifier,
				"-w"
			});

			return output;
		}
	}
}