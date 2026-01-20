// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

#pragma warning disable CS1591 // Missing XML documentation on public types

namespace EpicGames.OIDC
{
	[JsonSerializable(typeof(TokenStoreState))]
	internal partial class TokenStoreStateContext : JsonSerializerContext
	{
	}

	internal class TokenStoreState
	{
		/// <summary>
		/// Legacy format - encrypted refresh tokens only (kept for backwards compatibility when reading)
		/// </summary>
		public Dictionary<string, string> Providers { get; set; } = new Dictionary<string, string>();

		/// <summary>
		/// New format - encrypted JSON containing both refresh and access tokens
		/// </summary>
		public Dictionary<string, string> ProvidersV2 { get; set; } = new Dictionary<string, string>();

		public string Key { get; set; } = string.Empty;

		[JsonConstructor]
		public TokenStoreState(string? key = null, Dictionary<string, string>? providers = null, Dictionary<string, string>? providersV2 = null)
		{
			Key = key ?? string.Empty;
			Providers = providers ?? new Dictionary<string, string>();
			ProvidersV2 = providersV2 ?? new Dictionary<string, string>();
		}
	}

	/// <summary>
	/// A generic token store that saves the offline token in a file on disk, this works on any platform
	/// </summary>
	public class FilesystemTokenStore : ITokenStore, IDisposable
	{
		private readonly Dictionary<string, byte[]> _providerData = new Dictionary<string, byte[]>();
		private readonly List<string> _dirtyProviders = new List<string>();
		private readonly SymmetricAlgorithm _crypt = Aes.Create();
		private readonly FileInfo? _storePath;

		public FilesystemTokenStore() : this(null)
		{
		}

		internal FilesystemTokenStore(FileInfo? storePath)
		{
			_storePath = storePath;

			// Load V2 provider data from disk
			TokenStoreState? state = ReadStateFromDisk();
			if (state != null)
			{
				if (!string.IsNullOrEmpty(state.Key))
				{
					_crypt.IV = Convert.FromBase64String(state.Key);
				}

				foreach ((string key, string value) in state.ProvidersV2)
				{
					_providerData[key] = Convert.FromBase64String(value);
				}
			}
		}

		private static FileInfo GetDefaultStorePath()
		{
			return new FileInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Epic", "UnrealEngine", "Common", "OidcToken", "tokenStore.dat"));
		}

		private FileInfo GetStorePath() => _storePath ?? GetDefaultStorePath();

		private TokenStoreState? ReadStateFromDisk()
		{
			FileInfo fi = GetStorePath();
			fi.Refresh(); // Refresh cached metadata in case file was created after FileInfo was instantiated
			if (!fi.Exists)
			{
				return null;
			}

			using FileStream fs = fi.OpenRead();
			try
			{
				return JsonSerializer.Deserialize(fs, TokenStoreStateContext.Default.TokenStoreState);
			}
			catch (JsonException)
			{
				return null;
			}
		}

		/// <summary>
		/// Reads the raw state from disk for test verification.
		/// </summary>
		internal TokenStoreState? ReadRawState() => ReadStateFromDisk();

		private void SaveStoreToDisk()
		{
			FileInfo fi = GetStorePath();

			if (!fi.Directory?.Exists ?? false)
			{
				Directory.CreateDirectory(fi.Directory!.FullName);
			}

			lock (_dirtyProviders)
			{
				if (_dirtyProviders.Count == 0)
				{
					return;
				}

				// Read back the existing state from disk
				TokenStoreState? existingState = ReadStateFromDisk();

				// Build new state, preserving legacy Providers (we don't modify them)
				TokenStoreState newState = new TokenStoreState(Convert.ToBase64String(_crypt.IV));
				if (existingState != null)
				{
					// Preserve legacy Providers as-is
					newState.Providers = existingState.Providers;
					// Start with existing ProvidersV2
					foreach ((string key, string value) in existingState.ProvidersV2)
					{
						newState.ProvidersV2[key] = value;
					}
				}

				// Merge in our dirty changes to ProvidersV2
				foreach (string providerId in _dirtyProviders)
				{
					newState.ProvidersV2[providerId] = Convert.ToBase64String(_providerData[providerId]);
				}

				string tempFile = Path.GetTempFileName();
				{
					using FileStream fs = new FileStream(tempFile, FileMode.Create, FileAccess.Write);
					using Utf8JsonWriter writer = new Utf8JsonWriter(fs);
					JsonSerializer.Serialize<TokenStoreState>(writer, newState, TokenStoreStateContext.Default.TokenStoreState);
				}

				File.Move(tempFile, fi.FullName, true);
				_dirtyProviders.Clear();
			}
		}

		private string? TryDecryptData(byte[] encryptedData)
		{
			try
			{
				ICryptoTransform decryptor = _crypt.CreateDecryptor(GetSeed(), _crypt.IV);
				byte[] decrypted = decryptor.TransformFinalBlock(encryptedData, 0, encryptedData.Length);
				return Encoding.Unicode.GetString(decrypted);
			}
			catch (CryptographicException)
			{
				return null;
			}
		}

		private ProviderTokenData? TryGetProviderData(string oidcProvider)
		{
			// Try V2 format first (in-memory)
			if (_providerData.TryGetValue(oidcProvider, out byte[]? encryptedData))
			{
				string? json = TryDecryptData(encryptedData);
				if (json != null)
				{
					try
					{
						return JsonSerializer.Deserialize(json, ProviderTokenDataContext.Default.ProviderTokenData);
					}
					catch (JsonException)
					{
						// Fall through to legacy
					}
				}
			}

			// Fall back to legacy format from disk (refresh token only)
			TokenStoreState? state = ReadStateFromDisk();
			if (state != null && state.Providers.TryGetValue(oidcProvider, out string? legacyBase64))
			{
				byte[] legacyEncrypted = Convert.FromBase64String(legacyBase64);
				string? refreshToken = TryDecryptData(legacyEncrypted);
				if (refreshToken != null)
				{
					return new ProviderTokenData { RefreshToken = refreshToken };
				}
			}

			return null;
		}

		private void SetProviderData(string providerIdentifier, ProviderTokenData tokenData)
		{
			string json = JsonSerializer.Serialize(tokenData, ProviderTokenDataContext.Default.ProviderTokenData);
			byte[] bytes = Encoding.Unicode.GetBytes(json);
#pragma warning disable CA5401
			ICryptoTransform encryptor = _crypt.CreateEncryptor(GetSeed(), _crypt.IV);
#pragma warning restore CA5401
			byte[] encrypted = encryptor.TransformFinalBlock(bytes, 0, bytes.Length);

			_providerData[providerIdentifier] = encrypted;

			lock (_dirtyProviders)
			{
				if (!_dirtyProviders.Contains(providerIdentifier))
				{
					_dirtyProviders.Add(providerIdentifier);
				}
			}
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
			SaveStoreToDisk();
		}

		internal static byte[] GetSeed()
		{
			return new byte[]
			{
				0x1e, 0x72, 0x5e, 0xe7, 0x08, 0x9e, 0x29, 0x5e, 0xcb, 0xbe, 0x1b, 0xdf, 0x0e, 0xf9, 0x4a, 0x30, 0xd1,
				0xa9, 0x9b, 0xa2, 0xee, 0x58, 0xc4, 0x8e
			};
		}

		protected virtual void Dispose(bool disposing)
		{
			if (disposing)
			{
				SaveStoreToDisk();
				_crypt.Dispose();
			}
		}

		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}
	}
}
