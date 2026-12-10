// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using HordeServer.VersionControl.Lore;

namespace HordeServer.Tests
{
	/// <summary>
	/// Tests to verify constants and defaults in the Lore integration are correct.
	/// These tests document and validate the expected values for connection pooling,
	/// caching, and other configurable limits.
	/// Note: Some values that were previously hardcoded constants are now configurable
	/// via LoreConfig. Those tests verify the default values.
	/// </summary>
	[TestClass]
	public class LoreConstantsTests
	{
		#region Connection Pool Constants

		[TestMethod]
		public void MaxPoolSize_Is10()
		{
			// The maximum number of pooled gRPC connections - now configurable via LoreConfig
			LoreConfig config = new LoreConfig();

			Assert.AreEqual(10, config.ConnectionPoolMaxSize, "ConnectionPoolMaxSize should default to 10");
		}

		[TestMethod]
		public void ConnectionLifetime_Is1Hour()
		{
			// Connection lifetime before refresh - now configurable via LoreConfig (in minutes)
			LoreConfig config = new LoreConfig();

			Assert.AreEqual(60, config.ConnectionLifetimeMinutes, "ConnectionLifetimeMinutes should default to 60 (1 hour)");
		}

		#endregion

		#region Revision Query Constants

		[TestMethod]
		public void MaxFiles_Is1000()
		{
			// Maximum number of files to query per revision
			int? maxFiles = GetProtectedConstant<int>(typeof(LoreService), "MaxFiles");

			Assert.IsNotNull(maxFiles, "MaxFiles constant not found");
			Assert.AreEqual(1000, maxFiles!.Value, "MaxFiles should be 1000");
		}

		#endregion

		#region Cache Duration Constants

		[TestMethod]
		public void EnvironmentCacheTTL_Is30Minutes()
		{
			// Environment info cache duration
			TimeSpan? envCacheDuration = GetPrivateStaticField<TimeSpan>(typeof(LoreService), "s_environmentCacheDuration");

			Assert.IsNotNull(envCacheDuration, "s_environmentCacheDuration field not found");
			Assert.AreEqual(TimeSpan.FromMinutes(30), envCacheDuration!.Value, "Environment cache duration should be 30 minutes");
		}

		[TestMethod]
		public void RevisionCacheTTL_Is1Hour()
		{
			// Signature-keyed revision cache duration. Entries are immutable content-addressed
			// records, so the TTL only bounds memory, not staleness.
			TimeSpan? revisionCacheDuration = GetPrivateStaticField<TimeSpan>(typeof(LoreService), "s_revisionCacheDuration");

			Assert.IsNotNull(revisionCacheDuration, "s_revisionCacheDuration field not found");
			Assert.AreEqual(TimeSpan.FromHours(1), revisionCacheDuration!.Value, "Revision cache duration should be 1 hour");
		}

		#endregion

		#region Token Expiry Constants

		[TestMethod]
		public void TokenExpiryBuffer_Is5Minutes()
		{
			// The IsExpired property uses a 5-minute early refresh window
			// Test this by verifying the behavior of LoreCredentials.IsExpired

			LoreCredentials credentials = new LoreCredentials("test-key");

			// Set token to expire in 6 minutes - well beyond the 5-minute buffer
			credentials.SetUserToken("token", DateTime.UtcNow.AddMinutes(6));
			Assert.IsFalse(credentials.IsExpired, "Token expiring in 6 minutes should not be marked expired");

			// Set token to expire in 4 minutes - within the 5-minute buffer
			credentials.SetUserToken("token", DateTime.UtcNow.AddMinutes(4));
			Assert.IsTrue(credentials.IsExpired, "Token expiring in 4 minutes should be marked expired (within 5-minute buffer)");

			// Set token to expire in 10 minutes - should definitely NOT be expired
			credentials.SetUserToken("token", DateTime.UtcNow.AddMinutes(10));
			Assert.IsFalse(credentials.IsExpired, "Token expiring in 10 minutes should not be marked expired");
		}

		#endregion

		#region Config Default Values

		[TestMethod]
		public void LoreConfig_UserAgent_HasDefaultValue()
		{
			LoreConfig config = new LoreConfig();

			Assert.IsFalse(String.IsNullOrEmpty(config.UserAgent), "UserAgent should have a default value");
			// The Lore server classifies traffic by user-agent pattern; Horde identifies itself
			// rather than impersonating the Lore CLI.
			Assert.IsTrue(config.UserAgent.StartsWith("horde-server/", StringComparison.Ordinal), "UserAgent should start with 'horde-server/'");
		}

		[TestMethod]
		public void LoreConfig_Address_DefaultsToEmpty()
		{
			LoreConfig config = new LoreConfig();

			Assert.AreEqual(String.Empty, config.Address, "Address should default to empty string");
		}

		[TestMethod]
		public void LoreServerConfig_ApiKey_DefaultsToEmpty()
		{
			LoreServerConfig serverConfig = new LoreServerConfig();

			Assert.AreEqual(String.Empty, serverConfig.ApiKey, "ApiKey should default to empty string");
		}

		#endregion

		#region Helper Methods

		/// <summary>
		/// Gets a protected const field value using reflection
		/// </summary>
		private static T? GetProtectedConstant<T>(Type type, string fieldName) where T : struct
		{
			FieldInfo? field = type.GetField(fieldName, BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.FlattenHierarchy);
			if (field == null || !field.IsLiteral)
			{
				return null;
			}
			return (T?)field.GetRawConstantValue();
		}

		/// <summary>
		/// Gets a private static readonly field value using reflection
		/// </summary>
		private static T? GetPrivateStaticField<T>(Type type, string fieldName) where T : struct
		{
			FieldInfo? field = type.GetField(fieldName, BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.FlattenHierarchy);
			if (field == null)
			{
				return null;
			}
			return (T?)field.GetValue(null);
		}

		#endregion
	}
}
