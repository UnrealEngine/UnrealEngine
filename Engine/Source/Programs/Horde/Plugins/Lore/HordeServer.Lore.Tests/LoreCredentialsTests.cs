// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.VersionControl.Lore;

namespace HordeServer.Tests
{
	[TestClass]
	public class LoreCredentialsTests
	{
		[TestMethod]
		public void Constructor_SetsApiKey()
		{
			// Arrange
			string apiKey = "test-api-key-12345";

			// Act
			LoreCredentials credentials = new LoreCredentials(apiKey);

			// Assert
			Assert.AreEqual(apiKey, credentials.ApiKey);
			Assert.IsNull(credentials.UserToken);
			Assert.IsNull(credentials.MultiresourceToken);
			Assert.IsNull(credentials.MultiresourceResourceId);
			Assert.IsNull(credentials.RepositoryId);
			Assert.IsNull(credentials.ExpiresAt);
		}

		[TestMethod]
		public void SetUserToken_UpdatesTokenAndExpiry()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			string userToken = "user-token-abc";
			DateTime expiresAt = DateTime.UtcNow.AddHours(1);

			// Act
			credentials.SetUserToken(userToken, expiresAt);

			// Assert
			Assert.AreEqual(userToken, credentials.UserToken);
			Assert.AreEqual(expiresAt, credentials.ExpiresAt);
		}

		[TestMethod]
		public void SetMultiresourceToken_UpdatesTokenAndRepositoryId()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			string token = "multiresource-token-xyz";
			byte[] repositoryId = new byte[] { 0x01, 0x02, 0x03, 0x04 };
			DateTime expiresAt = DateTime.UtcNow.AddHours(1);

			// Act
			credentials.SetMultiresourceToken(token, "urc-01020304", repositoryId, expiresAt);

			// Assert
			Assert.AreEqual(token, credentials.MultiresourceToken);
			Assert.AreEqual("urc-01020304", credentials.MultiresourceResourceId);
			CollectionAssert.AreEqual(repositoryId, credentials.RepositoryId);
			Assert.AreEqual(expiresAt, credentials.ExpiresAt);
		}

		[TestMethod]
		public void IsExpired_ReturnsFalse_WhenNotExpired()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			// Set expiry to 1 hour from now (well beyond the 5-minute buffer)
			DateTime expiresAt = DateTime.UtcNow.AddHours(1);
			credentials.SetUserToken("token", expiresAt);

			// Act
			bool isExpired = credentials.IsExpired;

			// Assert
			Assert.IsFalse(isExpired);
		}

		[TestMethod]
		public void IsExpired_ReturnsTrue_WhenExpiredWithinFiveMinutes()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			// Set expiry to 3 minutes from now (within the 5-minute buffer)
			DateTime expiresAt = DateTime.UtcNow.AddMinutes(3);
			credentials.SetUserToken("token", expiresAt);

			// Act
			bool isExpired = credentials.IsExpired;

			// Assert
			Assert.IsTrue(isExpired);
		}

		[TestMethod]
		public void IsExpired_ReturnsFalse_JustOutsideFiveMinuteBoundary()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			// Set expiry to 5 minutes + 1 second from now (safely outside the buffer)
			DateTime expiresAt = DateTime.UtcNow.AddMinutes(5).AddSeconds(1);
			credentials.SetUserToken("token", expiresAt);

			// Act
			bool isExpired = credentials.IsExpired;

			// Assert
			Assert.IsFalse(isExpired);
		}

		[TestMethod]
		public void IsExpired_ReturnsTrue_JustInsideFiveMinuteBoundary()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			// Set expiry to 4 minutes 59 seconds from now (just inside the boundary)
			DateTime expiresAt = DateTime.UtcNow.AddMinutes(5).AddSeconds(-1);
			credentials.SetUserToken("token", expiresAt);

			// Act
			bool isExpired = credentials.IsExpired;

			// Assert
			Assert.IsTrue(isExpired);
		}

		[TestMethod]
		public void IsExpired_ReturnsFalse_WhenNoExpirySet()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			// Don't set any token - ExpiresAt remains null

			// Act
			bool isExpired = credentials.IsExpired;

			// Assert
			Assert.IsFalse(isExpired);
		}

		[TestMethod]
		public void IsExpired_ReturnsTrue_WhenAlreadyExpired()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			// Set expiry to 10 minutes ago
			DateTime expiresAt = DateTime.UtcNow.AddMinutes(-10);
			credentials.SetUserToken("token", expiresAt);

			// Act
			bool isExpired = credentials.IsExpired;

			// Assert
			Assert.IsTrue(isExpired);
		}

		[TestMethod]
		public void SetUserToken_OverwritesPreviousToken()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			DateTime firstExpiry = DateTime.UtcNow.AddHours(1);
			DateTime secondExpiry = DateTime.UtcNow.AddHours(2);
			credentials.SetUserToken("first-token", firstExpiry);

			// Act
			credentials.SetUserToken("second-token", secondExpiry);

			// Assert
			Assert.AreEqual("second-token", credentials.UserToken);
			Assert.AreEqual(secondExpiry, credentials.ExpiresAt);
		}

		[TestMethod]
		public void SetMultiresourceToken_OverwritesPreviousToken()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			byte[] firstRepoId = new byte[] { 0x01, 0x02 };
			byte[] secondRepoId = new byte[] { 0x03, 0x04 };
			DateTime firstExpiry = DateTime.UtcNow.AddHours(1);
			DateTime secondExpiry = DateTime.UtcNow.AddHours(2);
			credentials.SetMultiresourceToken("first-token", "urc-0102", firstRepoId, firstExpiry);

			// Act
			credentials.SetMultiresourceToken("second-token", "urc-0304", secondRepoId, secondExpiry);

			// Assert
			Assert.AreEqual("second-token", credentials.MultiresourceToken);
			Assert.AreEqual("urc-0304", credentials.MultiresourceResourceId);
			CollectionAssert.AreEqual(secondRepoId, credentials.RepositoryId);
			Assert.AreEqual(secondExpiry, credentials.ExpiresAt);
		}

		[TestMethod]
		public void SetMultiresourceToken_OverwritesUserTokenExpiry()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");
			DateTime userTokenExpiry = DateTime.UtcNow.AddHours(1);
			credentials.SetUserToken("user-token", userTokenExpiry);

			DateTime multiresourceExpiry = DateTime.UtcNow.AddMinutes(30);
			byte[] repoId = new byte[] { 0x01 };

			// Act
			credentials.SetMultiresourceToken("multiresource-token", "urc-01", repoId, multiresourceExpiry);

			// Assert
			// ExpiresAt should now reflect the multiresource token expiry
			Assert.AreEqual(multiresourceExpiry, credentials.ExpiresAt);
			// User token should still be there
			Assert.AreEqual("user-token", credentials.UserToken);
		}

		[TestMethod]
		public void ApiKey_IsImmutable()
		{
			// Arrange
			string originalApiKey = "original-api-key";
			LoreCredentials credentials = new LoreCredentials(originalApiKey);

			// Act - Set various tokens
			credentials.SetUserToken("token", DateTime.UtcNow.AddHours(1));
			credentials.SetMultiresourceToken("multi", "urc-01", new byte[] { 0x01 }, DateTime.UtcNow.AddHours(1));

			// Assert - API key should remain unchanged
			Assert.AreEqual(originalApiKey, credentials.ApiKey);
		}

		[TestMethod]
		public void NeedsMultiresourceRefresh_ReturnsTrue_WhenNoTokenSet()
		{
			// Arrange
			LoreCredentials credentials = new LoreCredentials("api-key");

			// Act & Assert
			Assert.IsTrue(credentials.NeedsMultiresourceRefresh("urc-01", DateTime.UtcNow));
		}

		[TestMethod]
		public void NeedsMultiresourceRefresh_ReturnsFalse_WhenTokenMatchesResource()
		{
			// Arrange
			DateTime utcNow = DateTime.UtcNow;
			LoreCredentials credentials = new LoreCredentials("api-key");
			credentials.SetMultiresourceToken("token", "urc-01", new byte[] { 0x01 }, utcNow.AddHours(1));

			// Act & Assert
			Assert.IsFalse(credentials.NeedsMultiresourceRefresh("urc-01", utcNow));
		}

		[TestMethod]
		public void NeedsMultiresourceRefresh_ReturnsTrue_OnResourceIdMismatch()
		{
			// A pooled connection can serve requests for different repositories; a fresh token
			// issued for repository A must not be presented for repository B.
			DateTime utcNow = DateTime.UtcNow;
			LoreCredentials credentials = new LoreCredentials("api-key");
			credentials.SetMultiresourceToken("token", "urc-01", new byte[] { 0x01 }, utcNow.AddHours(1));

			// Act & Assert
			Assert.IsTrue(credentials.NeedsMultiresourceRefresh("urc-02", utcNow));
		}

		[TestMethod]
		public void NeedsMultiresourceRefresh_ReturnsTrue_WhenExpired()
		{
			// Arrange - token for the right resource, but inside the 5-minute expiry buffer
			DateTime utcNow = DateTime.UtcNow;
			LoreCredentials credentials = new LoreCredentials("api-key");
			credentials.SetMultiresourceToken("token", "urc-01", new byte[] { 0x01 }, utcNow.AddMinutes(3));

			// Act & Assert
			Assert.IsTrue(credentials.NeedsMultiresourceRefresh("urc-01", utcNow));
		}

		[TestMethod]
		public void NeedsMultiresourceRefresh_ResourceIdComparison_IsCaseSensitive()
		{
			// Resource ids are lowercase hex by construction; a casing difference means the id
			// was built through some other path and should force a refresh rather than match.
			DateTime utcNow = DateTime.UtcNow;
			LoreCredentials credentials = new LoreCredentials("api-key");
			credentials.SetMultiresourceToken("token", "urc-0a", new byte[] { 0x0a }, utcNow.AddHours(1));

			// Act & Assert
			Assert.IsTrue(credentials.NeedsMultiresourceRefresh("urc-0A", utcNow));
		}

		[TestMethod]
		public void ClearMultiresourceToken_FallsBackToUserToken()
		{
			// The auth channel shares the CallCredentials interceptor, and the interceptor prefers
			// the multiresource token unconditionally. So the token exchange for repository B must
			// find the slot empty, or it authenticates with repository A's resource-scoped token.
			DateTime utcNow = DateTime.UtcNow;
			LoreCredentials credentials = new LoreCredentials("api-key");
			credentials.SetUserToken("user-token", utcNow.AddMinutes(55));
			credentials.SetMultiresourceToken("token-a", "urc-0a", new byte[] { 0x0a }, utcNow.AddMinutes(55));

			credentials.ClearMultiresourceToken();

			Assert.IsNull(credentials.MultiresourceToken, "the interceptor must fall through to the user token");
			Assert.IsNull(credentials.MultiresourceResourceId);
			Assert.IsNull(credentials.RepositoryId, "the urc-repository-id-bin header must not carry the old repository");
			Assert.AreEqual("user-token", credentials.UserToken, "the user token is what the exchange authenticates with");
		}

		[TestMethod]
		public void ClearMultiresourceToken_RestoresUserTokenExpiry()
		{
			// SetMultiresourceToken overwrites ExpiresAt with the multiresource expiry, so clearing
			// has to put the user token's own expiry back or EnsureAuthenticatedAsync judges the
			// user token against the wrong deadline.
			DateTime utcNow = DateTime.UtcNow;
			LoreCredentials credentials = new LoreCredentials("api-key");
			DateTime userExpiry = utcNow.AddMinutes(55);
			credentials.SetUserToken("user-token", userExpiry);
			credentials.SetMultiresourceToken("token-a", "urc-0a", new byte[] { 0x0a }, utcNow.AddMinutes(10));

			credentials.ClearMultiresourceToken();

			Assert.AreEqual(userExpiry, credentials.ExpiresAt);
			Assert.IsFalse(credentials.IsExpiredAt(utcNow), "a live user token must not read as expired after clearing");
		}

		[TestMethod]
		public void ClearMultiresourceToken_ForcesRefreshForAnyResource()
		{
			// After clearing, every resource id must require a refresh - including the one the
			// cleared token was originally issued for.
			DateTime utcNow = DateTime.UtcNow;
			LoreCredentials credentials = new LoreCredentials("api-key");
			credentials.SetUserToken("user-token", utcNow.AddMinutes(55));
			credentials.SetMultiresourceToken("token-a", "urc-0a", new byte[] { 0x0a }, utcNow.AddMinutes(55));

			credentials.ClearMultiresourceToken();

			Assert.IsTrue(credentials.NeedsMultiresourceRefresh("urc-0a", utcNow));
			Assert.IsTrue(credentials.NeedsMultiresourceRefresh("urc-0b", utcNow));
		}
	}
}
