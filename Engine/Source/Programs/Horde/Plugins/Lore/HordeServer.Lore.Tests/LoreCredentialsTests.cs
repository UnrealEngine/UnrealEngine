// Copyright Epic Games, Inc. All Rights Reserved.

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
			credentials.SetMultiresourceToken(token, repositoryId, expiresAt);

			// Assert
			Assert.AreEqual(token, credentials.MultiresourceToken);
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
			credentials.SetMultiresourceToken("first-token", firstRepoId, firstExpiry);

			// Act
			credentials.SetMultiresourceToken("second-token", secondRepoId, secondExpiry);

			// Assert
			Assert.AreEqual("second-token", credentials.MultiresourceToken);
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
			credentials.SetMultiresourceToken("multiresource-token", repoId, multiresourceExpiry);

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
			credentials.SetMultiresourceToken("multi", new byte[] { 0x01 }, DateTime.UtcNow.AddHours(1));

			// Assert - API key should remain unchanged
			Assert.AreEqual(originalApiKey, credentials.ApiKey);
		}
	}
}
