// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

#pragma warning disable CS1591 // Missing XML documentation on public types

namespace EpicGames.OIDC
{
	[JsonSerializable(typeof(WindowsTokenStoreState))]
	internal partial class WindowsTokenStoreStateContext : JsonSerializerContext
	{
	}

	internal class WindowsTokenStoreState
	{
		/// <summary>
		/// Legacy format - encrypted refresh tokens only (kept for backwards compatibility when reading)
		/// </summary>
		public Dictionary<string, string> Providers { get; set; } = new Dictionary<string, string>();

		/// <summary>
		/// New format - encrypted JSON containing both refresh and access tokens
		/// </summary>
		public Dictionary<string, string> ProvidersV2 { get; set; } = new Dictionary<string, string>();

		[JsonConstructor]
		public WindowsTokenStoreState(Dictionary<string, string>? providers = null, Dictionary<string, string>? providersV2 = null)
		{
			Providers = providers ?? new Dictionary<string, string>();
			ProvidersV2 = providersV2 ?? new Dictionary<string, string>();
		}
	}

	public class WindowsTokenStore : ITokenStore, IDisposable
	{
		private readonly ILogger<WindowsTokenStore>? _logger = null;
		private readonly FileInfo? _storePath = null;

		private readonly Dictionary<string, byte[]> _providerData = new Dictionary<string, byte[]>();
		private readonly List<string> _dirtyProviders = new List<string>();

		public WindowsTokenStore() : this(null, null)
		{
		}

		[ActivatorUtilitiesConstructor]
		public WindowsTokenStore(ILogger<WindowsTokenStore>? logger) : this(logger, null)
		{
		}

		internal WindowsTokenStore(ILogger<WindowsTokenStore>? logger, FileInfo? storePath)
		{
			_logger = logger;
			_storePath = storePath;

			// Load V2 provider data from disk
			WindowsTokenStoreState? state = ReadStateFromDisk();
			if (state != null)
			{
				foreach ((string key, string value) in state.ProvidersV2)
				{
					_providerData[key] = Convert.FromBase64String(value);
				}
			}
		}

		private static FileInfo GetDefaultStorePath()
		{
			return new FileInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "UnrealEngine", "Common", "OidcToken", "oidcTokenStore.dat"));
		}

		private FileInfo GetStorePath() => _storePath ?? GetDefaultStorePath();

		private WindowsTokenStoreState? ReadStateFromDisk()
		{
			FileInfo fi = GetStorePath();
			fi.Refresh(); // Refresh cached metadata in case file was created after FileInfo was instantiated
			if (!fi.Exists)
			{
				_logger?.LogDebug("No existing token store found at {Path}. Assuming empty store.", fi.FullName);
				return null;
			}

			using FileStream fs = fi.Open(FileMode.Open, FileAccess.Read, FileShare.Read);
			using TextReader tr = new StreamReader(fs);

			try
			{
				return JsonSerializer.Deserialize(tr.ReadToEnd(), WindowsTokenStoreStateContext.Default.WindowsTokenStoreState);
			}
			catch (JsonException je)
			{
				_logger?.LogDebug("Failed to deserialize state. Reason: {Message}", je.Message);
				return null;
			}
		}

		private void SaveStoreToDisk()
		{
			FileInfo fi = GetStorePath();

			if (!fi.Directory?.Exists ?? false)
			{
				Directory.CreateDirectory(fi.Directory!.FullName);
			}

			lock (_dirtyProviders)
			{
				// No providers have changed, do not touch the state file
				if (_dirtyProviders.Count == 0)
				{
					return;
				}

				using Mutex mutex = new Mutex(false, "oidcTokenStoreDat");

				try
				{
					mutex.WaitOne();
				}
				catch (AbandonedMutexException)
				{
				}

				// Read back the existing state from disk
				WindowsTokenStoreState? existingState = ReadStateFromDisk();

				// Build new state, preserving legacy Providers (we don't modify them)
				WindowsTokenStoreState newState = new ();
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
					JsonSerializer.Serialize(writer, newState, WindowsTokenStoreStateContext.Default.WindowsTokenStoreState);
				}

				File.Move(tempFile, fi.FullName, true);

				mutex.ReleaseMutex();

				_dirtyProviders.Clear();
			}
		}

		private string? TryDecryptData(byte[] encryptedData, string description, string oidcProvider)
		{
			try
			{
				byte[] decrypted = CryptProtectDataHelper.DoCryptUnprotectData(encryptedData, description, GetEntropy(oidcProvider));
				return Encoding.Unicode.GetString(decrypted);
			}
			catch (Win32Exception e)
			{
				if (e.NativeErrorCode != 13 && e.NativeErrorCode != unchecked((int)0x8009000B))
				{
					throw;
				}
				_logger?.LogDebug("Unable to decrypt token data for provider {Provider}. Ignoring.", oidcProvider);
				return null;
			}
		}

		private ProviderTokenData? TryGetProviderData(string oidcProvider)
		{
			// Try V2 format first (in-memory)
			if (_providerData.TryGetValue(oidcProvider, out byte[]? encryptedData))
			{
				string? json = TryDecryptData(encryptedData, $"OidcTokenV2-{oidcProvider}", oidcProvider);
				if (json != null)
				{
					try
					{
						return JsonSerializer.Deserialize(json, ProviderTokenDataContext.Default.ProviderTokenData);
					}
					catch (JsonException)
					{
						_logger?.LogDebug("Unable to deserialize V2 token data for provider {Provider}. Ignoring.", oidcProvider);
					}
				}
			}

			// Fall back to legacy format from disk (refresh token only)
			WindowsTokenStoreState? state = ReadStateFromDisk();
			if (state != null && state.Providers.TryGetValue(oidcProvider, out string? legacyBase64))
			{
				byte[] legacyEncrypted = Convert.FromBase64String(legacyBase64);
				string? refreshToken = TryDecryptData(legacyEncrypted, $"OidcToken-{oidcProvider}", oidcProvider);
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
			byte[] encrypted = CryptProtectDataHelper.DoCryptProtectData(Encoding.Unicode.GetBytes(json), $"OidcTokenV2-{providerIdentifier}", GetEntropy(providerIdentifier));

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

		internal static byte[] GetEntropy(string oidcProvider)
		{
			return Encoding.UTF8.GetBytes(oidcProvider);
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

		/// <summary>
		/// Reads the raw state from disk for test verification.
		/// </summary>
		internal WindowsTokenStoreState? ReadRawState() => ReadStateFromDisk();

		protected virtual void Dispose(bool disposing)
		{
			if (disposing)
			{
				SaveStoreToDisk();
			}
		}

		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}
	}

#pragma warning disable IDE1006 // Pinvoke code doesnt use the same naming conventions as C#
	static class CryptProtectDataHelper
	{

		[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
		private struct DataBlob
		{
			public int cbData;
			public IntPtr pbData;
		}

		[Flags]
		private enum CryptProtectFlags
		{
			// for remote-access situations where ui is not an option
			// if UI was specified on protect or unprotect operation, the call
			// will fail and GetLastError() will indicate ERROR_PASSWORD_RESTRICTION
			CryptprotectUiForbidden = 0x1,

			// per machine protected data -- any user on machine where CryptProtectData
			// took place may CryptUnprotectData
			CryptprotectLocalMachine = 0x4,

			// force credential synchronize during CryptProtectData()
			// Synchronize is only operation that occurs during this operation
			CryptprotectCredSync = 0x8,

			// Generate an Audit on protect and unprotect operations
			CryptprotectAudit = 0x10,

			// Protect data with a non-recoverable key
			CryptprotectNoRecovery = 0x20,

			// Verify the protection of a protected blob
			CryptprotectVerifyProtection = 0x40
		}

		[Flags]
		private enum CryptProtectPromptFlags
		{
			// prompt on unprotect
			CryptprotectPromptOnUnprotect = 0x1,

			// prompt on protect
			CryptprotectPromptOnProtect = 0x2
		}

		[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
		private struct CryptprotectPromptstruct
		{
			public int cbSize;
			public CryptProtectPromptFlags dwPromptFlags;
			public IntPtr hwndApp;
			public string szPrompt;
		}

		[
			DllImport("Crypt32.dll",
				SetLastError = true,
				CharSet = CharSet.Auto)
		]
		[return: MarshalAs(UnmanagedType.Bool)]
		private static extern bool CryptProtectData(
			ref DataBlob pDataIn,
			string szDataDescr,
			ref DataBlob pOptionalEntropy,
			IntPtr pvReserved,
			IntPtr pPromptStruct,
			CryptProtectFlags dwFlags,
			ref DataBlob pDataOut
		);

		[
			DllImport("Crypt32.dll",
				SetLastError = true,
				CharSet = CharSet.Auto)
		]
		[return: MarshalAs(UnmanagedType.Bool)]
		private static extern bool CryptUnprotectData(
			ref DataBlob pDataIn,
			string szDataDescr,
			ref DataBlob pOptionalEntropy,
			IntPtr pvReserved,
			IntPtr pPromptStruct,
			CryptProtectFlags dwFlags,
			ref DataBlob pDataOut
		);

		public static byte[] DoCryptProtectData(byte[] dataToProtect, string description, byte[] entropy)
		{
			DataBlob dataOut = new DataBlob();

			GCHandle dataHandle = GCHandle.Alloc(dataToProtect, GCHandleType.Pinned);
			GCHandle entropyHandle = GCHandle.Alloc(entropy, GCHandleType.Pinned);
			try
			{
				Marshal.Copy(dataToProtect, 0, dataHandle.AddrOfPinnedObject(), dataToProtect.Length);
				Marshal.Copy(entropy, 0, entropyHandle.AddrOfPinnedObject(), entropy.Length);

				DataBlob data = new DataBlob()
				{
					cbData = dataToProtect.Length,
					pbData = dataHandle.AddrOfPinnedObject()
				};

				DataBlob entropyBlob = new DataBlob()
				{
					cbData = entropy.Length,
					pbData = entropyHandle.AddrOfPinnedObject()
				};

				CryptProtectFlags flags = 0;

				if (!CryptProtectData(ref data, description, ref entropyBlob, IntPtr.Zero, IntPtr.Zero, flags, ref dataOut))
				{
					throw new Win32Exception();
				}
			}
			finally
			{
				dataHandle.Free();
				entropyHandle.Free();
			}

			byte[] buf = new byte[dataOut.cbData];
			Marshal.Copy(dataOut.pbData, buf, 0, dataOut.cbData);
			return buf;
		}

		public static byte[] DoCryptUnprotectData(byte[] dataToDecrypt, string description, byte[] entropy)
		{
			DataBlob dataOut = new DataBlob();

			GCHandle dataHandle = GCHandle.Alloc(dataToDecrypt, GCHandleType.Pinned);
			GCHandle entropyHandle = GCHandle.Alloc(entropy, GCHandleType.Pinned);
			try
			{
				Marshal.Copy(dataToDecrypt, 0, dataHandle.AddrOfPinnedObject(), dataToDecrypt.Length);
				Marshal.Copy(entropy, 0, entropyHandle.AddrOfPinnedObject(), entropy.Length);

				DataBlob data = new DataBlob()
				{
					cbData = dataToDecrypt.Length,
					pbData = dataHandle.AddrOfPinnedObject()
				};

				DataBlob entropyBlob = new DataBlob()
				{
					cbData = entropy.Length,
					pbData = entropyHandle.AddrOfPinnedObject()
				};

				CryptProtectFlags flags = 0;

				if (!CryptUnprotectData(ref data, description, ref entropyBlob, IntPtr.Zero, IntPtr.Zero, flags, ref dataOut))
				{
					throw new Win32Exception();
				}
			}
			finally
			{
				dataHandle.Free();
				entropyHandle.Free();
			}

			byte[] buf = new byte[dataOut.cbData];
			Marshal.Copy(dataOut.pbData, buf, 0, dataOut.cbData);
			return buf;
		}
	}
#pragma warning restore IDE1006 // Naming Styles
}
