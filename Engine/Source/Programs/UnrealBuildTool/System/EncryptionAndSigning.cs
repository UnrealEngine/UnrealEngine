// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Helper functions for dealing with encryption and pak signing
	/// </summary>
	public static class EncryptionAndSigning
	{
#pragma warning disable CA1034 // Nested types should not be visible - preserve API of APIs exposed to UAT
		/// <summary>
		/// Wrapper class for a single RSA key
		/// </summary>
		public class SigningKey
		{
			/// <summary>
			/// Exponent
			/// </summary>
			public byte[]? Exponent { get; set; }

			/// <summary>
			/// Modulus
			/// </summary>
			public byte[]? Modulus { get; set; }

			/// <summary>
			/// Determine if this key is valid
			/// </summary>
			public bool IsValid()
			{
				return Exponent != null && Modulus != null && Exponent.Length > 0 && Modulus.Length > 0;
			}
		}

		/// <summary>
		/// Wrapper class for an RSA public/private key pair
		/// </summary>
		public class SigningKeyPair
		{
			/// <summary>
			/// Public key
			/// </summary>
			public SigningKey PublicKey { get; set; } = new SigningKey();

			/// <summary>
			/// Private key
			/// </summary>
			public SigningKey PrivateKey { get; set; } = new SigningKey();

			/// <summary>
			/// Determine if this key is valid
			/// </summary>
			public bool IsValid()
			{
				return PublicKey != null && PrivateKey != null && PublicKey.IsValid() && PrivateKey.IsValid();
			}

			/// <summary>
			/// Returns TRUE if this is a short key from the old 256-bit system
			/// </summary>
			public bool IsUnsecureLegacyKey()
			{
				int longestKey = PublicKey.Exponent!.Length;
				longestKey = Math.Max(longestKey, PublicKey.Modulus!.Length);
				longestKey = Math.Max(longestKey, PrivateKey.Exponent!.Length);
				longestKey = Math.Max(longestKey, PrivateKey.Modulus!.Length);
				return longestKey <= 64;
			}
		}

		/// <summary>
		/// Wrapper class for an AES encryption key
		/// </summary>
		public class EncryptionKey
		{
			/// <summary>
			/// Optional name for this encryption key
			/// </summary>
			public string? Name { get; set; }
			/// <summary>
			/// Optional guid for this encryption key
			/// </summary>
			public string? Guid { get; set; }
			/// <summary>
			/// Encryption key
			/// </summary>
			public byte[]? Key { get; set; }
			/// <summary>
			/// Encryption method (defaults to AES i.e. ECB)
			/// </summary>
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public string? Mode { get; set; }
			/// <summary>
			/// Determine if this key is valid
			/// </summary>
			public bool IsValid()
			{
				return Key != null && Key.Length > 0 && Guid != null;
			}
		}

		/// <summary>
		/// Wrapper class for all crypto settings
		/// </summary>
		public class CryptoSettings
		{
			/// <summary>
			/// AES encyption key
			/// </summary>
			public EncryptionKey? EncryptionKey { get; set; } = null;

			/// <summary>
			/// RSA public/private key
			/// </summary>
			public SigningKeyPair? SigningKey { get; set; } = null;

			/// <summary>
			/// Enable pak signature checking
			/// </summary>
			[JsonPropertyName("bEnablePakSigning")]
			public bool EnablePakSigning { get; set; } = false;

			/// <summary>
			/// Encrypt the index of the pak file. Stops the pak file being easily accessible by unrealpak
			/// </summary>
			[JsonPropertyName("bEnablePakIndexEncryption")]
			public bool EnablePakIndexEncryption { get; set; } = false;

			/// <summary>
			/// Encrypt all ini files in the pak. Good for game data obsfucation
			/// </summary>
			[JsonPropertyName("bEnablePakIniEncryption")]
			public bool EnablePakIniEncryption { get; set; } = false;

			/// <summary>
			/// Encrypt the uasset files in the pak file. After cooking, uasset files only contain package metadata / nametables / export and import tables. Provides good string data obsfucation without
			/// the downsides of full package encryption, with the security drawbacks of still having some data stored unencrypted 
			/// </summary>
			[JsonPropertyName("bEnablePakUAssetEncryption")]
			public bool EnablePakUAssetEncryption { get; set; } = false;

			/// <summary>
			/// Encrypt all assets data files (including exp and ubulk) in the pak file. Likely to be slow, and to cause high data entropy (bad for delta patching)
			/// </summary>
			[JsonPropertyName("bEnablePakFullAssetEncryption")]
			public bool EnablePakFullAssetEncryption { get; set; } = false;

			/// <summary>
			/// Some platforms have their own data crypto systems, so allow the config settings to totally disable our own crypto
			/// </summary>
			[JsonPropertyName("bDataCryptoRequired")]
			public bool DataCryptoRequired { get; set; } = false;

			/// <summary>
			/// Config setting to enable pak encryption
			/// </summary>
			public bool PakEncryptionRequired { get; set; } = true;

			/// <summary>
			/// Config setting to enable pak signing
			/// </summary>
			public bool PakSigningRequired { get; set; } = true;

			/// <summary>
			/// A set of named encryption keys that can be used to encrypt different sets of data with a different key that is delivered dynamically (i.e. not embedded within the game executable)
			/// </summary>
			public EncryptionKey[]? SecondaryEncryptionKeys { get; set; }

			/// <summary>
			/// 
			/// </summary>
			public bool IsAnyEncryptionEnabled()
			{
				return (EncryptionKey != null && EncryptionKey.IsValid()) && (EnablePakFullAssetEncryption || EnablePakUAssetEncryption || EnablePakIndexEncryption || EnablePakIniEncryption);
			}

			/// <summary>
			/// 
			/// </summary>
			public bool IsPakSigningEnabled()
			{
				return (SigningKey != null && SigningKey.IsValid()) && EnablePakSigning;
			}

			/// <summary>
			/// 
			/// </summary>
			public void Save(FileReference inFile)
			{
				DirectoryReference.CreateDirectory(inFile.Directory);
				FileReference.WriteAllTextIfDifferent(inFile, JsonSerializer.Serialize(this));
			}

			/// <summary>
			/// Returns whether the specified encryption key exist.
			/// </summary>
			public bool ContainsEncryptionKey(string keyGuid)
			{
				if (String.IsNullOrEmpty(keyGuid))
				{
					return false;
				}

				if (EncryptionKey != null && EncryptionKey.Guid == keyGuid)
				{
					return true;
				}

				if (SecondaryEncryptionKeys != null)
				{
					return SecondaryEncryptionKeys.Any(key => key.Guid == keyGuid);
				}

				return false;
			}
		}
#pragma warning restore CA1034

		/// <summary>
		/// Helper class for formatting incoming hex signing key strings
		/// </summary>
		private static string ProcessSigningKeyInputStrings(string inString)
		{
			if (inString.StartsWith("0x", StringComparison.Ordinal))
			{
				inString = inString.Substring(2);
			}
			return inString.TrimStart('0');
		}

		/// <summary>
		/// Helper function for comparing two AES keys
		/// </summary>
		private static bool CompareKey(byte[] keyA, byte[] keyB)
		{
			if (keyA.Length != keyB.Length)
			{
				return false;
			}

			for (int index = 0; index < keyA.Length; ++index)
			{
				if (keyA[index] != keyB[index])
				{
					return false;
				}
			}

			return true;
		}

		static readonly ConcurrentDictionary<FileReference, Lazy<List<EncryptionKey>?>> s_encryptionKeyCache = [];

		/// <summary>
		/// Parse crypto settings from INI file
		/// </summary>
		public static CryptoSettings ParseCryptoSettings(DirectoryReference? inProjectDirectory, UnrealTargetPlatform inTargetPlatform, ILogger logger)
		{
			CryptoSettings settings = new();

			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, inProjectDirectory, inTargetPlatform);
			ini.GetBool("PlatformCrypto", "PlatformRequiresDataCrypto", out bool dataCryptoRequired);
			settings.DataCryptoRequired = dataCryptoRequired;

			ini.GetBool("PlatformCrypto", "PakSigningRequired", out bool pakSigningRequired);
			settings.PakSigningRequired = pakSigningRequired;

			ini.GetBool("PlatformCrypto", "PakEncryptionRequired", out bool pakEncryptionRequired);
			settings.PakEncryptionRequired = pakEncryptionRequired;

			{
				// Start by parsing the legacy encryption.ini settings
				ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Encryption, inProjectDirectory, inTargetPlatform);

				ini.GetBool("Core.Encryption", "SignPak", out bool enablePakSigning);
				settings.EnablePakSigning = enablePakSigning;

				ini.GetString("Core.Encryption", "rsa.privateexp", out string privateExponent);
				ini.GetString("Core.Encryption", "rsa.modulus", out string modulus);
				ini.GetString("Core.Encryption", "rsa.publicexp", out string publicExponent);

				if (privateExponent.Length > 0 && modulus.Length > 0 && publicExponent.Length > 0)
				{
					settings.SigningKey = new SigningKeyPair();
					settings.SigningKey.PrivateKey.Exponent = ParseHexStringToByteArray(ProcessSigningKeyInputStrings(privateExponent), 64);
					settings.SigningKey.PrivateKey.Modulus = ParseHexStringToByteArray(ProcessSigningKeyInputStrings(modulus), 64);
					settings.SigningKey.PublicKey.Exponent = ParseHexStringToByteArray(ProcessSigningKeyInputStrings(publicExponent), 64);
					settings.SigningKey.PublicKey.Modulus = settings.SigningKey.PrivateKey.Modulus;

					if ((settings.SigningKey.PrivateKey.Exponent.Length > 64) ||
						(settings.SigningKey.PrivateKey.Modulus.Length > 64) ||
						(settings.SigningKey.PublicKey.Exponent.Length > 64) ||
						(settings.SigningKey.PublicKey.Modulus.Length > 64))
					{
						throw new Exception(String.Format("[{0}] Signing keys parsed from encryption.ini are too long. They must be a maximum of 64 bytes long!", inProjectDirectory));
					}
				}

				ini.GetBool("Core.Encryption", "EncryptPak", out bool enablePakIndexEncryption);
				settings.EnablePakIndexEncryption = enablePakIndexEncryption;

				settings.EnablePakFullAssetEncryption = false;
				settings.EnablePakUAssetEncryption = false;
				settings.EnablePakIniEncryption = settings.EnablePakIndexEncryption;

				string encryptionKeyString;
				ini.GetString("Core.Encryption", "aes.key", out encryptionKeyString);
				settings.EncryptionKey = new EncryptionKey();

				if (encryptionKeyString.Length > 0)
				{
					if (encryptionKeyString.Length < 32)
					{
						logger.LogWarning("AES key parsed from encryption.ini is too short. It must be 32 bytes, so will be padded with 0s, giving sub-optimal security!");
					}
					else if (encryptionKeyString.Length > 32)
					{
						logger.LogWarning("AES key parsed from encryption.ini is too long. It must be 32 bytes, so will be truncated!");
					}

					settings.EncryptionKey.Key = ParseAnsiStringToByteArray(encryptionKeyString, 32);
				}
			}

			ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Crypto, inProjectDirectory, inTargetPlatform);
			string sectionName = "/Script/CryptoKeys.CryptoKeysSettings";
			ConfigHierarchySection cryptoSection = ini.FindSection(sectionName);

			// If we have new format crypto keys, read them in over the top of the legacy settings
			if (cryptoSection != null && cryptoSection.KeyNames.Any())
			{
				ini.GetBool(sectionName, "bEnablePakSigning", out bool enablePakSigning);
				settings.EnablePakSigning = enablePakSigning;

				ini.GetBool(sectionName, "bEncryptPakIniFiles", out bool enablePakIniEncryption);
				settings.EnablePakIniEncryption = enablePakIniEncryption;

				ini.GetBool(sectionName, "bEncryptPakIndex", out bool enablePakIndexEncryption);
				settings.EnablePakIndexEncryption = enablePakIndexEncryption;

				ini.GetBool(sectionName, "bEncryptUAssetFiles", out bool enablePakUAssetEncryption);
				settings.EnablePakUAssetEncryption = enablePakUAssetEncryption;

				ini.GetBool(sectionName, "bEncryptAllAssetFiles", out bool enablePakFullAssetEncryption);
				settings.EnablePakFullAssetEncryption = enablePakFullAssetEncryption;

				// Parse encryption key
				string encryptionKeyString;
				ini.GetString(sectionName, "EncryptionKey", out encryptionKeyString);
				if (!String.IsNullOrEmpty(encryptionKeyString))
				{
					settings.EncryptionKey = new EncryptionKey();
					settings.EncryptionKey.Key = System.Convert.FromBase64String(encryptionKeyString);
					settings.EncryptionKey.Guid = Guid.Empty.ToString();
					settings.EncryptionKey.Name = "Embedded";
				}

				// Parse secondary encryption keys
				List<EncryptionKey> secondaryEncryptionKeys = [];
				List<string>? secondaryEncryptionKeyStrings;

				if (ini.GetArray(sectionName, "SecondaryEncryptionKeys", out secondaryEncryptionKeyStrings))
				{
					foreach (string keySource in secondaryEncryptionKeyStrings)
					{
						Regex search = new("\\(Guid=(?\'Guid\'.*),Name=\\\"(?\'Name\'.*)\\\",Key=\\\"(?\'Key\'.*)\\\"\\)");
						Match match = search.Match(keySource);

						if (!match.Success)
						{
							logger.LogWarning("Failed to parse SecondaryEncryptionKeys entry, it will be ignored: {KeySource}", keySource);
							continue;
						}

						EncryptionKey newKey = new();
						secondaryEncryptionKeys.Add(newKey);

						foreach (string groupName in search.GetGroupNames())
						{
							string value = match.Groups[groupName].Value;
							if (groupName == "Guid")
							{
								newKey.Guid = value;
							}
							else if (groupName == "Name")
							{
								newKey.Name = value;
							}
							else if (groupName == "Key")
							{
								newKey.Key = System.Convert.FromBase64String(value);
							}
						}
					}
				}

				settings.SecondaryEncryptionKeys = [.. secondaryEncryptionKeys];

				// Parse signing key
				string privateExponent, publicExponent, modulus;
				ini.GetString(sectionName, "SigningPrivateExponent", out privateExponent);
				ini.GetString(sectionName, "SigningModulus", out modulus);
				ini.GetString(sectionName, "SigningPublicExponent", out publicExponent);

				if (!String.IsNullOrEmpty(privateExponent) && !String.IsNullOrEmpty(publicExponent) && !String.IsNullOrEmpty(modulus))
				{
					settings.SigningKey = new SigningKeyPair();
					settings.SigningKey.PublicKey.Exponent = System.Convert.FromBase64String(publicExponent);
					settings.SigningKey.PublicKey.Modulus = System.Convert.FromBase64String(modulus);
					settings.SigningKey.PrivateKey.Exponent = System.Convert.FromBase64String(privateExponent);
					settings.SigningKey.PrivateKey.Modulus = settings.SigningKey.PublicKey.Modulus;
				}
			}

			// Parse project dynamic keychain keys
			if (inProjectDirectory != null)
			{
				ConfigHierarchy gameIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game, inProjectDirectory, inTargetPlatform);
				if (gameIni != null)
				{
					string filename;
					if (gameIni.GetString("ContentEncryption", "ProjectKeyChain", out filename))
					{
						FileReference projectKeyChainFile = FileReference.Combine(inProjectDirectory, "Content", filename);
						List<EncryptionKey>? encryptionKeysInFile = s_encryptionKeyCache.GetOrAdd(projectKeyChainFile, static projectKeyChainFile => new Lazy<List<EncryptionKey>?>(() =>
						{
							if (!FileReference.Exists(projectKeyChainFile))
							{
								return null;
							}

							List<EncryptionKey> encryptionKeys = [];

							string[] lines = FileReference.ReadAllLines(projectKeyChainFile);
							foreach (string line in lines)
							{
								string[] keyParts = line.Split(':');
								if (keyParts.Length == 4)
								{
									EncryptionKey newKey = new();

									newKey.Name = keyParts[0];
									newKey.Guid = keyParts[2];
									newKey.Key = System.Convert.FromBase64String(keyParts[3]);

									EncryptionKey? existingKey = encryptionKeys.Find((EncryptionKey otherKey) => { return otherKey.Guid == newKey.Guid; });
									if (existingKey != null && !CompareKey(existingKey.Key!, newKey.Key))
									{
										throw new Exception("Found multiple encryption keys with the same guid but different AES keys while merging secondary keys from the project key-chain!");
									}

									encryptionKeys.Add(newKey);
								}
							}

							return encryptionKeys;
						})).Value;

						if (encryptionKeysInFile != null)
						{
							List<EncryptionKey> encryptionKeys = [];
							if (settings.SecondaryEncryptionKeys != null)
							{
								encryptionKeys.AddRange(settings.SecondaryEncryptionKeys);
							}

							encryptionKeys.AddRange(encryptionKeysInFile);

							settings.SecondaryEncryptionKeys = [.. encryptionKeys];
						}
					}
				}
			}

			if (!settings.DataCryptoRequired)
			{
				CryptoSettings newSettings = new();
				newSettings.SecondaryEncryptionKeys = settings.SecondaryEncryptionKeys;
				settings = newSettings;
			}
			else
			{
				if (!settings.PakSigningRequired)
				{
					settings.EnablePakSigning = false;
					settings.SigningKey = null;
				}

				if (!settings.PakEncryptionRequired)
				{
					settings.EnablePakFullAssetEncryption = false;
					settings.EnablePakIndexEncryption = false;
					settings.EnablePakIniEncryption = false;
					settings.EncryptionKey = null;
					settings.SigningKey = null;
				}
			}

			// Check if we have a valid signing key that is of the old short form
			if (settings.SigningKey != null && settings.SigningKey.IsValid() && settings.SigningKey.IsUnsecureLegacyKey())
			{
				Log.TraceWarningOnce("Project signing keys found in '{0}' are of the old insecure short format. Please regenerate them using the project crypto settings panel in the editor!", inProjectDirectory);
			}

			// Validate the settings we have read
			if (settings.DataCryptoRequired && settings.EnablePakSigning && (settings.SigningKey == null || !settings.SigningKey.IsValid()))
			{
				Log.TraceWarningOnce("Pak signing is enabled, but no valid signing keys were found. Please generate a key in the editor project crypto settings. Signing will be disabled");
				settings.EnablePakSigning = false;
			}

			bool encryptionKeyValid = (settings.EncryptionKey != null && settings.EncryptionKey.IsValid());
			bool anyEncryptionRequested = settings.EnablePakFullAssetEncryption || settings.EnablePakIndexEncryption || settings.EnablePakIniEncryption || settings.EnablePakUAssetEncryption;
			if (settings.DataCryptoRequired && anyEncryptionRequested && !encryptionKeyValid)
			{
				Log.TraceWarningOnce("Pak encryption is enabled, but no valid encryption key was found. Please generate a key in the editor project crypto settings. Encryption will be disabled");
				settings.EnablePakUAssetEncryption = false;
				settings.EnablePakFullAssetEncryption = false;
				settings.EnablePakIndexEncryption = false;
				settings.EnablePakIniEncryption = false;
			}

			return settings;
		}

		/// <summary>
		/// Take a hex string and parse into an array of bytes
		/// </summary>
		private static byte[] ParseHexStringToByteArray(string inString, int inMinimumLength)
		{
			if (inString.StartsWith("0x", StringComparison.Ordinal))
			{
				inString = inString.Substring(2);
			}

			List<byte> bytes = [];
			while (inString.Length > 0)
			{
				int charsToParse = Math.Min(2, inString.Length);
				string value = inString.Substring(inString.Length - charsToParse);
				inString = inString.Substring(0, inString.Length - charsToParse);
				bytes.Add(Byte.Parse(value, System.Globalization.NumberStyles.AllowHexSpecifier));
			}

			while (bytes.Count < inMinimumLength)
			{
				bytes.Add(0);
			}

			return [.. bytes];
		}

		private static byte[] ParseAnsiStringToByteArray(string inString, int inRequiredLength)
		{
			List<byte> bytes = [];

			if (inString.Length > inRequiredLength)
			{
				inString = inString.Substring(0, inRequiredLength);
			}

			foreach (char c in inString)
			{
				bytes.Add((byte)c);
			}

			while (bytes.Count < inRequiredLength)
			{
				bytes.Add(0);
			}

			return [.. bytes];
		}
	}
}
