// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using EpicGames.Horde.Secrets;
using HordeServer.Plugins;
using HordeServer.Secrets;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Moq;

namespace HordeServer.Tests.Secrets
{
	[TestClass]
	public class SecretResolveTests
	{
		private static ISecretCollection s_secretCollection = default!;
		private static GlobalConfig s_globalConfig = default!;
		private static Mock<ILogger<SecretCollectionInternal>> s_logger = new();

		private class OptionsSnapshotStub<T>(T value) : IOptionsSnapshot<T> where T : class
		{
			public T Value { get; } = value;
			public T Get(string? name)
			{
				return Value;
			}
		}

		[ClassInitialize]
		public static async Task CreateSecretCollectionAsync(TestContext testContext)
		{
			string json = """
				{
					"secrets": [
						{ "id": "mySecret", "data": { "username": "j.doe", "password": "password123" } },
						{ "id": "misconfiguredSecret", "sources": [ { "provider": "secretProviderNotFound" } ] }
					]
				}
			""";
			SecretsConfig secretsConfig = JsonSerializer.Deserialize<SecretsConfig>(json, JsonUtils.DefaultSerializerOptions)!;
			SecretCollection secretCollection = new(new SecretCollectionInternal([], s_logger.Object), new OptionsSnapshotStub<SecretsConfig>(secretsConfig));
			GlobalConfig config = new();
			config.Plugins.AddSecretsConfig(secretsConfig);
			await config.PostLoadAsync(new ServerSettings(), [], []);
			s_globalConfig = config;
			s_secretCollection = secretCollection;
		}

		[TestMethod]
		[DataRow("horde:secret:mySecret.username", "username", "j.doe", DisplayName = "Get Username")]
		[DataRow("horde:secret:mySecret.password", "password", "password123", DisplayName = "Get Password")]
		public async Task ResolveSecretAsync(string value, string expectedName, string expectedValue)
		{
			ISecretProperty? secret = await s_secretCollection.ResolveAsync(value);
			Assert.IsNotNull(secret);
			Assert.AreEqual(expectedName, secret.Name);
			Assert.AreEqual(expectedValue, secret.Value);
		}

		[TestMethod]
		[DataRow("horde:secret:mySecret.username", "username", "j.doe", DisplayName = "Get Username")]
		[DataRow("horde:secret:mySecret.password", "password", "password123", DisplayName = "Get Password")]
		public async Task ResolveSecretWithConfigAsync(string value, string expectedName, string expectedValue)
		{
			ISecretProperty? secret = await s_secretCollection.ResolveAsync(value, s_globalConfig.Plugins[new PluginName("Secrets")]);
			Assert.IsNotNull(secret);
			Assert.AreEqual(expectedName, secret.Name);
			Assert.AreEqual(expectedValue, secret.Value);
		}

		[TestMethod]
		[ExpectedException(typeof(InvalidCastException))]
		public async Task ResolveSecretWithInvalidConfigAsync()
		{
			_ = await s_secretCollection.ResolveAsync("horde:secret:mySecret.password", new BuildConfig());
		}

		[TestMethod]
		[DataRow("", DisplayName = "Empty string")]
		[DataRow(null, DisplayName = "Null string")]
		[DataRow("invalid string", DisplayName = "Incorrect format")]
		[DataRow("horde:secret:doesNotExist.password", DisplayName = "Secret does not exist")]
		[DataRow("horde:secret:mySecret.doesNotExist", DisplayName = "Secret property does not exist")]
		public async Task ResolveInvalidSecretAsync(string value)
		{
			ISecretProperty? secret = await s_secretCollection.ResolveAsync(value);
			Assert.IsNull(secret);
		}

		[TestMethod]
		public async Task ResolveSecretWithMisconfiguredConfigAsync()
		{
			ISecretProperty? secret = await s_secretCollection.ResolveAsync("horde:secret:misconfiguredSecret.property");
			Assert.IsNull(secret);
			s_logger.Verify(x =>
				x.Log(
					LogLevel.Error,
					It.IsAny<EventId>(),
					It.Is<It.IsAnyType>((value, _) => value.ToString()!.Contains("Unable to resolve the string")),
					It.IsAny<KeyNotFoundException>(),
					It.IsAny<Func<It.IsAnyType, Exception?, string>>()
				)
			);
		}
	}
}
