// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using EpicGames.Horde.Secrets;
using HordeServer.Secrets;
using HordeServer.Secrets.Providers;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Secrets
{
	[TestClass]
	public class SecretProviderTests
	{
		private class OptionsSnapshotStub<T>(T value) : IOptionsSnapshot<T> where T : class
		{
			public T Value { get; } = value;
			public T Get(string? name)
			{
				return Value;
			}
		}

		private class InMemoryProvider : ISecretProvider
		{
			private Dictionary<string, string> Secrets { get; } = new()
			{
				{ "secret/username", "user01" },
				{ "secret/password", "password01" }
			};
			public string Name { get; } = "InMemory";

			public Task<string> GetSecretAsync(string path, SecretProviderConfig? config, CancellationToken cancellationToken)
			{
				return Task.FromResult(Secrets[path]);
			}
		}

		private class StubHttpClientFactory : IHttpClientFactory
		{
			public HttpClient CreateClient(string name)
			{
				return new HttpClient();
			}
		}
		private static SecretCollection CreateSecretCollection()
		{
			SecretCollectionInternal secretCollectionInternal = new([
				new InMemoryProvider(),
				new HcpVaultSecretProvider(new StubHttpClientFactory(), NullLogger<HcpVaultSecretProvider>.Instance)
			]);
			SecretsConfig secretsConfig = new();
			secretsConfig.Secrets.Add(new SecretConfig()
			{
				Id = new SecretId("Secret"),
				Sources = [
					new ExternalSecretConfig()
					{
						Provider = "InMemory",
						Path = "secret/username",
						Key = "username"
					},
					new ExternalSecretConfig()
					{
						Provider = "InMemory",
						Path = "secret/password",
						Key = "password"
					}
				]
			});
			secretsConfig.Secrets.Add(new SecretConfig()
			{
				Id = new SecretId("SecretUsingProviderConfig"),
				Sources = [
					new ExternalSecretConfig()
					{
						ProviderConfig = "config-id",
						Path = "secret/username",
						Key = "username",
					},
					new ExternalSecretConfig()
					{
						ProviderConfig = "config-id",
						Path = "secret/password",
						Key = "password",
					}
				],
				Providers = [
					new SecretProviderConfig()
					{
						Name = "config-id",
						Provider = "InMemory"
					}
				]
			});
			secretsConfig.Secrets.Add(new SecretConfig()
			{
				Id = new SecretId("SecretUsingHcpVault"),
				Sources = [
					new ExternalSecretConfig
					{
						ProviderConfig = "pre-shared-key",
						Path = "/v1/secret/data/example",
						Format = ExternalSecretFormat.Json
					}
				],
				Providers = [
					new SecretProviderConfig()
					{
						Name = "pre-shared-key",
						Provider = "HcpVault",
						HcpVault = new HcpVaultConfig()
						{
							Credentials = HcpVaultCredentialsType.PreSharedKey,
							EndPoint = "http://127.0.0.1:8200",
							PreSharedKey = "replace"
						}
					}
				]
			});
			secretsConfig.Secrets.Add(new SecretConfig()
			{
				Id = new SecretId("SecretUsingHcpVaultAwsAuth"),
				Sources = [
					new ExternalSecretConfig
					{
						ProviderConfig = "vault-aws",
						Path = "/v1/secret/data/example",
						Format = ExternalSecretFormat.Json
					}
				],
				Providers = [
					new SecretProviderConfig()
					{
						Name = "vault-aws",
						Provider = "HcpVault",
						HcpVault = new HcpVaultConfig(){
							Credentials = HcpVaultCredentialsType.AwsAuth,
							EndPoint = "https://vault.example.com/",
							AwsIamServerId = "vault.example.com",
							AwsArnRole = "arn:aws:iam::1234567890:role/vault-example-role",
							Role = "vault-example"
						}
					}
				]
			});
			secretsConfig.Secrets.Add(new SecretConfig()
			{
				Id = new SecretId("EmptySecret"),
				Sources = [new ExternalSecretConfig() ]
			});
			SecretCollection secretCollection = new(secretCollectionInternal, new OptionsSnapshotStub<SecretsConfig>(secretsConfig));
			GlobalConfig config = new();
			config.Plugins.AddSecretsConfig(secretsConfig);
			config.PostLoad(new ServerSettings(), [], []);
			return secretCollection;
		}

		[TestMethod]
		public async Task GetSecretAsync()
		{
			SecretCollection secretCollection = CreateSecretCollection(); 
			ISecret? secret = await secretCollection.GetAsync(new SecretId("Secret"), CancellationToken.None);
			Assert.AreEqual(secret?.Data["username"], "user01");
			Assert.AreEqual(secret?.Data["password"], "password01");
		}

		[TestMethod]
		public async Task GetSecretFromProviderConfigAsync()
		{
			SecretCollection secretCollection = CreateSecretCollection(); 
			ISecret? secret = await secretCollection.GetAsync(new SecretId("SecretUsingProviderConfig"), CancellationToken.None);
			Assert.AreEqual(secret?.Data["username"], "user01");
			Assert.AreEqual(secret?.Data["password"], "password01");
		}

		[TestMethod]
		public async Task InvalidGetSecretAsync()
		{
			SecretCollection secretCollection = CreateSecretCollection();
			await Assert.ThrowsExceptionAsync<InvalidOperationException>(() => secretCollection.GetAsync(new SecretId("EmptySecret"), CancellationToken.None));
		}

		[Ignore("Requires access to a running HCP Vault server and a pre-shared key")]
		[TestMethod]
		public async Task GetSecretFromVaultAsync()
		{
			// To set up a local dev server with test data:
			// 1. install the vault executable https://developer.hashicorp.com/vault/install
			// 2. in a shell run: vault server -dev
			//    make a note of the token value called 'Root Token' printed to stdout 
			// 3. in a second shell set the environment variable VAULT_ADDR
			//    the addr will likely be http://127.0.0.1:8200
			// 4. in the second shell login in with the token: vault login
			// 5. in the second shell add the data: vault kv put secret/example username="User01" password="Password123"
			// 6. update the SecretProviderConfig options for the SecretId used in this test 
			SecretCollection secretCollection = CreateSecretCollection(); 
			ISecret? secret = await secretCollection.GetAsync(new SecretId("SecretUsingHcpVault"), CancellationToken.None);
			Assert.AreEqual(secret?.Data["username"], "User01");
			Assert.AreEqual(secret?.Data["password"], "Password123");
		}

		[Ignore("Requires access to a running HCP Vault server and supported AWS IAM")]
		[TestMethod]
		public async Task GetSecretFromVaultWithAwsAuthAsync()
		{
			// To run this test from your workstation
			// 1. log into AWS with: aws sso login
			// 2. set the environment variable AWS_PROFILE to a profile that can call AssumeRole for the required ARN
			// 3. restart IDE to pick up the environment change
			// 4. update the SecretProviderConfig options for the SecretId used in this test 
			SecretCollection secretCollection = CreateSecretCollection(); 
			ISecret? secret = await secretCollection.GetAsync(new SecretId("SecretUsingHcpVaultAwsAuth"), CancellationToken.None);
			Assert.AreEqual(secret?.Data["test"], "test");
		}

		[TestMethod]
		public void GetSecretConfigFromJson()
		{
			string json = """
				{
					"secrets": [
						{
							"id": "my-secrets",
							"sources":[
								{
									"ProviderConfig": "vault-aws-provider",
									"path": "path-to-secret",
									"format": "json"
								},
								{
									"ProviderConfig": "vault-pre-shared-key-provider",
									"path": "path-to-secret",
									"format": "json"
								}
							],
							"providers": [
								{
									"Name": "vault-aws-provider",
									"Provider": "HcpVault",
									"HcpVault": {
										"Credentials": "awsauth",
										"EndPoint": "https://vault.example.com",
										"AwsIamServerId": "vault.example.com",
										"AwsArnRole": "arn:aws:iam::1234567890:role/vault-example-role",
										"Role": "vault-role-name"
									}
								},
								{
									"Name": "vault-pre-shared-key-provider",
									"Provider": "HcpVault",
									"HcpVault": {
										"credentials": "presharedkey",
										"endpoint": "https://vault.example.com",
										"presharedkey": "Abc123Def"
									}
								}
							]
						}
					]
				}
			""";
			SecretsConfig secretsConfig = JsonSerializer.Deserialize<SecretsConfig>(json, JsonUtils.DefaultSerializerOptions)!;
			SecretConfig secretConfig = secretsConfig.Secrets[0];
			Assert.AreEqual(secretConfig.Id.ToString(), "my-secrets");

			ExternalSecretConfig externalSecretConfig0 = secretConfig.Sources[0];
			SecretProviderConfig secretProviderConfig0 = secretConfig.Providers[0];
			HcpVaultConfig hcpVaultConfig0 = secretProviderConfig0.HcpVault!;
			Assert.AreEqual(externalSecretConfig0.Format, ExternalSecretFormat.Json);
			Assert.AreEqual(externalSecretConfig0.Path, "path-to-secret");
			Assert.AreEqual(externalSecretConfig0.ProviderConfig, "vault-aws-provider");
			Assert.AreEqual(secretProviderConfig0.Name, "vault-aws-provider");
			Assert.AreEqual(secretProviderConfig0.Provider, "HcpVault");
			Assert.AreEqual(hcpVaultConfig0.EndPoint, "https://vault.example.com");
			Assert.AreEqual(hcpVaultConfig0.Credentials, HcpVaultCredentialsType.AwsAuth);
			Assert.AreEqual(hcpVaultConfig0.AwsArnRole, "arn:aws:iam::1234567890:role/vault-example-role");
			Assert.AreEqual(hcpVaultConfig0.AwsIamServerId, "vault.example.com");
			Assert.AreEqual(hcpVaultConfig0.Role, "vault-role-name");

			ExternalSecretConfig externalSecretConfig1 = secretConfig.Sources[1];
			SecretProviderConfig secretProviderConfig1 = secretConfig.Providers[1];
			HcpVaultConfig hcpVaultConfig1 = secretProviderConfig1.HcpVault!;
			Assert.AreEqual(externalSecretConfig1.Format, ExternalSecretFormat.Json);
			Assert.AreEqual(externalSecretConfig1.Path, "path-to-secret");
			Assert.AreEqual(externalSecretConfig1.ProviderConfig, "vault-pre-shared-key-provider");
			Assert.AreEqual(secretProviderConfig1.Name, "vault-pre-shared-key-provider");
			Assert.AreEqual(secretProviderConfig1.Provider, "HcpVault");
			Assert.AreEqual(hcpVaultConfig1.EndPoint, "https://vault.example.com");
			Assert.AreEqual(hcpVaultConfig1.Credentials, HcpVaultCredentialsType.PreSharedKey);
			Assert.AreEqual(hcpVaultConfig1.PreSharedKey, "Abc123Def");
		}
	}
}
