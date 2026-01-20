// Copyright Epic Games, Inc. All Rights Reserved.

using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EpicGames.OIDC;

namespace OidcToken.Tests;

[TestClass]
public class FilesystemTokenStoreTests
{
	private readonly FileInfo _tempStorePath;
	private const string LegacyProvider = "legacy-test-provider";
	private const string LegacyRefreshToken = "legacy-refresh-token-foo";
	private const string NewProvider = "new-test-provider";
	private const string NewRefreshToken = "new-refresh-token-bar";
	private const string NewAccessToken = "new-access-token-baz";

	public FilesystemTokenStoreTests()
	{
		string tempDir = Path.Combine(Path.GetTempPath(), "OidcTokenTests", Guid.NewGuid().ToString());
		Directory.CreateDirectory(tempDir);
		_tempStorePath = new FileInfo(Path.Combine(tempDir, "testTokenStore.dat"));
	}

	[TestCleanup]
	public void Cleanup()
	{
		if (_tempStorePath.Directory?.Exists == true)
		{
			Directory.Delete(_tempStorePath.Directory.FullName, recursive: true);
		}
	}

	[TestMethod]
	public void BothTokensRoundTrip()
	{
		DateTimeOffset expiry = DateTimeOffset.UtcNow.AddHours(2);

		using (FilesystemTokenStore store = new(_tempStorePath))
		{
			store.AddRefreshToken(NewProvider, NewRefreshToken);
			store.AddAccessToken(NewProvider, NewAccessToken, expiry);
			store.Save();
		}

		using (FilesystemTokenStore store = new(_tempStorePath))
		{
			bool foundRefresh = store.TryGetRefreshToken(NewProvider, out string retrievedRefresh);
			Assert.IsTrue(foundRefresh);
			Assert.AreEqual(NewRefreshToken, retrievedRefresh);

			bool foundAccess = store.TryGetAccessToken(NewProvider, out string retrievedAccess, out DateTimeOffset retrievedExpiry);
			Assert.IsTrue(foundAccess);
			Assert.AreEqual(NewAccessToken, retrievedAccess);
			Assert.AreEqual(expiry.ToUnixTimeSeconds(), retrievedExpiry.ToUnixTimeSeconds());
		}
	}

	[TestMethod]
	public void LegacyProvidersBackwardsCompatibility()
	{
		// Create a legacy V1 format entry
		WriteLegacyRefreshToken(LegacyProvider, LegacyRefreshToken);

		// Verify we can read the legacy refresh token
		using (FilesystemTokenStore store = new(_tempStorePath))
		{
			bool found = store.TryGetRefreshToken(LegacyProvider, out string retrievedToken);
			Assert.IsTrue(found);
			Assert.AreEqual(LegacyRefreshToken, retrievedToken);
		}

		// Add a new provider and save - this should preserve legacy Providers
		using (FilesystemTokenStore store = new(_tempStorePath))
		{
			store.AddRefreshToken(NewProvider, NewRefreshToken);
			store.Save();
		}

		// Verify file structure: legacy in Providers, new in ProvidersV2
		using (FilesystemTokenStore store = new(_tempStorePath))
		{
			TokenStoreState? state = store.ReadRawState();
			Assert.IsNotNull(state);
			Assert.IsTrue(state.Providers.ContainsKey(LegacyProvider));
			Assert.IsTrue(state.ProvidersV2.ContainsKey(NewProvider));
			Assert.IsFalse(state.Providers.ContainsKey(NewProvider));
		}

		// Verify both tokens are still readable
		using (FilesystemTokenStore store = new(_tempStorePath))
		{
			bool foundLegacy = store.TryGetRefreshToken(LegacyProvider, out string retrievedLegacy);
			Assert.IsTrue(foundLegacy);
			Assert.AreEqual(LegacyRefreshToken, retrievedLegacy);

			bool foundNew = store.TryGetRefreshToken(NewProvider, out string retrievedNew);
			Assert.IsTrue(foundNew);
			Assert.AreEqual(NewRefreshToken, retrievedNew);
		}
	}

	/// <summary>
	/// Writes a legacy V1 format token to the store file for testing backwards compatibility.
	/// </summary>
	private void WriteLegacyRefreshToken(string providerName, string refreshToken)
	{
		using Aes aes = Aes.Create();
		TokenStoreState state = new(Convert.ToBase64String(aes.IV));

		// Encrypt using legacy format (same as V2 but stored directly in Providers)
		byte[] bytes = Encoding.Unicode.GetBytes(refreshToken);
		ICryptoTransform encryptor = aes.CreateEncryptor(FilesystemTokenStore.GetSeed(), aes.IV);
		byte[] encrypted = encryptor.TransformFinalBlock(bytes, 0, bytes.Length);
		state.Providers[providerName] = Convert.ToBase64String(encrypted);

		_tempStorePath.Directory?.Create();
		using FileStream fs = new(_tempStorePath.FullName, FileMode.Create, FileAccess.Write);
		using Utf8JsonWriter writer = new(fs);
		JsonSerializer.Serialize(writer, state, TokenStoreStateContext.Default.TokenStoreState);
	}
}
