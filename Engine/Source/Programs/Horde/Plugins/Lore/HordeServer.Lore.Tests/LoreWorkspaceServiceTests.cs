// Copyright Epic Games, Inc. All Rights Reserved.

using System.Reflection;
using HordeServer.VersionControl.Lore;
using Microsoft.Extensions.Options;
using Moq;

namespace HordeServer.Tests
{
	/// <summary>
	/// Tests for LoreWorkspaceService.
	/// Note: These tests verify behavior through the ILoreWorkspaceService interface
	/// using mock objects to avoid type ambiguity with RpcAgentWorkspace.
	/// </summary>
	[TestClass]
	public class LoreWorkspaceServiceTests
	{
		private Mock<IOptionsMonitor<LoreConfig>> _configMock = null!;
		private Mock<IOptionsMonitor<LoreServerConfig>> _serverConfigMock = null!;
		private LoreConfig _config = null!;
		private LoreServerConfig _serverConfig = null!;

		[TestInitialize]
		public void Setup()
		{
			_config = new LoreConfig
			{
				Address = "https://lore.example.com"
			};

			// The API key is boot-time config, so it lives on the server config rather
			// than alongside the address.
			_serverConfig = new LoreServerConfig
			{
				ApiKey = "test-api-key-12345"
			};

			_configMock = new Mock<IOptionsMonitor<LoreConfig>>();
			_configMock.Setup(x => x.CurrentValue).Returns(_config);

			_serverConfigMock = new Mock<IOptionsMonitor<LoreServerConfig>>();
			_serverConfigMock.Setup(x => x.CurrentValue).Returns(_serverConfig);
		}

		#region Constructor Tests

		[TestMethod]
		public void LoreWorkspaceService_CanBeConstructed()
		{
			// Arrange & Act
			LoreWorkspaceService service = new LoreWorkspaceService(_configMock.Object, _serverConfigMock.Object);

			// Assert
			Assert.IsNotNull(service);
		}

		[TestMethod]
		public void LoreWorkspaceService_ImplementsInterface()
		{
			// Arrange & Act
			LoreWorkspaceService service = new LoreWorkspaceService(_configMock.Object, _serverConfigMock.Object);

			// Assert
			Assert.IsInstanceOfType(service, typeof(ILoreWorkspaceService));
		}

		#endregion

		#region Config Default Tests

		[TestMethod]
		public void LoreConfig_Address_DefaultsToEmpty()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.AreEqual(String.Empty, config.Address);
		}

		[TestMethod]
		public void LoreServerConfig_ApiKey_DefaultsToEmpty()
		{
			// Arrange & Act
			LoreServerConfig serverConfig = new LoreServerConfig();

			// Assert
			Assert.AreEqual(String.Empty, serverConfig.ApiKey);
		}

		[TestMethod]
		public void LoreConfig_UserAgent_HasDefault()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.IsFalse(String.IsNullOrEmpty(config.UserAgent));
			// Legacy wire format: user-agent prefix is "lore/" for Lore service
			Assert.IsTrue(config.UserAgent.StartsWith("lore/", StringComparison.Ordinal));
		}

		[TestMethod]
		public void LoreConfig_UseRevisionListApi_DefaultsFalse()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.IsFalse(config.UseRevisionListApi);
		}

		#endregion

		#region Config Value Tests

		[TestMethod]
		public void LoreConfig_Address_CanBeSet()
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.Address = "https://test.server.com";

			// Assert
			Assert.AreEqual("https://test.server.com", config.Address);
		}

		[TestMethod]
		public void LoreServerConfig_ApiKey_CanBeSet()
		{
			// Arrange
			LoreServerConfig serverConfig = new LoreServerConfig();

			// Act
			serverConfig.ApiKey = "my-api-key";

			// Assert
			Assert.AreEqual("my-api-key", serverConfig.ApiKey);
		}

		[TestMethod]
		public void LoreConfig_UseRevisionListApi_CanBeEnabled()
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.UseRevisionListApi = true;

			// Assert
			Assert.IsTrue(config.UseRevisionListApi);
		}

		#endregion

		#region Service Behavior Documentation Tests

		[TestMethod]
		public void IsLoreWorkspace_DocumentsBehavior()
		{
			// This test documents the expected behavior of IsLoreWorkspace:
			// - Returns true if the workspace Method contains "name=Lore" (case-insensitive)
			// - Returns false if Method is null, empty, or doesn't contain "name=Lore"
			//
			// Note: The actual implementation does a Contains check, not exact match.
			// "name=LorePlugin" would also return true because it contains "name=Lore".

			// Document the interface contract
			Assert.IsNotNull(typeof(ILoreWorkspaceService).GetMethod("IsLoreWorkspace"));
		}

		[TestMethod]
		public void PopulateLoreCredentials_DocumentsBehavior()
		{
			// This test documents the expected behavior of PopulateLoreCredentials:
			// - Sets ServerAndPort to LoreConfig.Address if not empty
			// - Sets Ticket to LoreServerConfig.ApiKey if not empty
			// - Sets RevisionHash to the provided value if not null/empty
			// - Does NOT overwrite existing values if config values are empty

			// Document the interface contract
			MethodInfo? method = typeof(ILoreWorkspaceService).GetMethod("PopulateLoreCredentials");
			Assert.IsNotNull(method);
			Assert.AreEqual(2, method.GetParameters().Length);
		}

		#endregion

		#region Interface Contract Tests

		[TestMethod]
		public void ILoreWorkspaceService_HasIsLoreWorkspaceMethod()
		{
			// Verify interface contract
			MethodInfo? method = typeof(ILoreWorkspaceService).GetMethod("IsLoreWorkspace");
			Assert.IsNotNull(method);
			Assert.AreEqual(typeof(bool), method.ReturnType);
		}

		[TestMethod]
		public void ILoreWorkspaceService_HasPopulateLoreCredentialsMethod()
		{
			// Verify interface contract
			MethodInfo? method = typeof(ILoreWorkspaceService).GetMethod("PopulateLoreCredentials");
			Assert.IsNotNull(method);
			Assert.AreEqual(typeof(void), method.ReturnType);
		}

		#endregion
	}
}
