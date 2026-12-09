// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests
{
	/// <summary>UBA Cloud unit tests: credentials, redaction, signing, caps, budget, user data. No network.</summary>
	[TestClass]
	public class UbaCloudTests
	{
		// fake key ids are assembled from two literals, so no source line matches a real AWS key-id pattern (EMA upload screen)
		const string AwsKeyPrefix = "AK" + "IA";
		const string TestKeyId = AwsKeyPrefix + "UBACLOUDTESTKEY1";
		const string EnvKeyId = AwsKeyPrefix + "UBACLOUDENVKEY01";
		const string ProfileKeyId = "AS" + "IA" + "UBACLOUDPROFILE1";
		const string TestSecret = "ubacloud-unit-test-secret-0123456789";

		[TestMethod]
		public void SecretNeverPrints()
		{
			UbaCloudSecret secret = new(TestSecret);
			Assert.AreEqual("<redacted>", secret.ToString());
			Assert.AreEqual("<redacted>", $"{secret}");
			Assert.AreEqual(TestSecret, secret.Reveal());
		}

		[TestMethod]
		public void RedactorScrubsRegisteredSecrets()
		{
			_ = new UbaCloudSecret(TestSecret);
			string text = UbaCloudRedactor.Redact($"error: signature for {TestSecret} did not match");
			Assert.IsFalse(text.Contains(TestSecret, StringComparison.Ordinal));
			Assert.IsTrue(text.Contains("<redacted>", StringComparison.Ordinal));
			Assert.AreEqual("short", UbaCloudRedactor.Redact("short"));
		}

		[TestMethod]
		public void CredentialsToStringMasksKeyId()
		{
			UbaCloudAwsCredentials credentials = new(TestKeyId, new UbaCloudSecret(TestSecret), null, "test", null);
			string text = credentials.ToString();
			Assert.IsFalse(text.Contains(TestKeyId, StringComparison.Ordinal));
			Assert.IsFalse(text.Contains(TestSecret, StringComparison.Ordinal));
			Assert.IsTrue(text.Contains("AKIA...KEY1", StringComparison.Ordinal));
		}

		[TestMethod]
		public void RootArnIsRecognised()
		{
			Assert.IsTrue(UbaCloudCredentials.IsRootArn("arn:aws:iam::123456789012:root"));
			Assert.IsFalse(UbaCloudCredentials.IsRootArn("arn:aws:iam::123456789012:user/build"));
			Assert.IsFalse(UbaCloudCredentials.IsRootArn("arn:aws:sts::123456789012:assumed-role/UbaCloud/session"));
		}

		[TestMethod]
		public void KeyIdShape()
		{
			Assert.IsTrue(UbaCloudCredentials.IsPlausibleAwsKeyId(TestKeyId));
			Assert.IsTrue(UbaCloudCredentials.IsPlausibleAwsKeyId("ASIAUBACLOUDTESTKEY2"));
			Assert.IsFalse(UbaCloudCredentials.IsPlausibleAwsKeyId("akiaubacloudtestkey1"));
			Assert.IsFalse(UbaCloudCredentials.IsPlausibleAwsKeyId("XKIAUBACLOUDTESTKEY1"));
			Assert.IsFalse(UbaCloudCredentials.IsPlausibleAwsKeyId("AKIA123"));
		}

		[TestMethod]
		public void ParsesCredentialProcessJson()
		{
			string json = $"{{\"Version\":1,\"AccessKeyId\":\"ASIAUBACLOUDTESTKEY2\",\"SecretAccessKey\":\"{TestSecret}\",\"SessionToken\":\"token-0123456789abcdef\",\"Expiration\":\"2026-11-01T00:00:00Z\"}}";
			UbaCloudAwsCredentials? credentials = UbaCloudCredentials.ParseProcessCredentials(json, "profile x");
			Assert.IsNotNull(credentials);
			Assert.AreEqual("ASIAUBACLOUDTESTKEY2", credentials.AccessKeyId);
			Assert.IsTrue(credentials.IsTemporary);
			Assert.IsNotNull(credentials.Expiration);
			Assert.IsNull(UbaCloudCredentials.ParseProcessCredentials("not json", "x"));
			Assert.IsNull(UbaCloudCredentials.ParseProcessCredentials("{\"AccessKeyId\":\"\"}", "x"));
		}

		[TestMethod]
		public async Task ResolveOrderProfileThenEnvironmentThenKeychainAsync()
		{
			UbaCloudMemoryCredentialStore store = new();
			UbaCloudCredentials.StoreAwsKey(store, "t", TestKeyId, new UbaCloudSecret(TestSecret));
			Dictionary<string, string?> env = new() { ["AWS_ACCESS_KEY_ID"] = EnvKeyId, ["AWS_SECRET_ACCESS_KEY"] = "env-secret-0123456789" };
			string profileJson = $"{{\"AccessKeyId\":\"{ProfileKeyId}\",\"SecretAccessKey\":\"{TestSecret}\"}}";

			UbaCloudAwsCredentials? fromProfile = await UbaCloudCredentials.ResolveAwsAsync("dev", "t", store, NullLogger.Instance, env,
				(profile, ct) => Task.FromResult<string?>(profile == "dev" ? profileJson : null));
			Assert.AreEqual(ProfileKeyId, fromProfile?.AccessKeyId);

			UbaCloudAwsCredentials? fromEnv = await UbaCloudCredentials.ResolveAwsAsync(null, "t", store, NullLogger.Instance, env,
				(profile, ct) => Task.FromResult<string?>(null));
			Assert.AreEqual(EnvKeyId, fromEnv?.AccessKeyId);
			Assert.AreEqual("environment variables", fromEnv?.Source);

			UbaCloudAwsCredentials? fromStore = await UbaCloudCredentials.ResolveAwsAsync(null, "t", store, NullLogger.Instance,
				new Dictionary<string, string?>(), (profile, ct) => Task.FromResult<string?>(null));
			Assert.AreEqual(TestKeyId, fromStore?.AccessKeyId);
			Assert.AreEqual("the OS keychain", fromStore?.Source);

			Assert.IsTrue(UbaCloudCredentials.DeleteAwsKey(store, "t"));
			UbaCloudAwsCredentials? none = await UbaCloudCredentials.ResolveAwsAsync(null, "t", store, NullLogger.Instance,
				new Dictionary<string, string?>(), (profile, ct) => Task.FromResult<string?>(null));
			Assert.IsNull(none);
		}

		[TestMethod]
		public void StoreRefusesWrongKeyIdShape()
		{
			Assert.ThrowsExactly<ArgumentException>(() => UbaCloudCredentials.StoreAwsKey(new UbaCloudMemoryCredentialStore(), "t", "not-a-key", new UbaCloudSecret(TestSecret)));
		}

		[TestMethod]
		public void SigV4IsDeterministicAndKeyed()
		{
			DateTime when = new(2026, 10, 31, 12, 0, 0, DateTimeKind.Utc);
			string body = AwsSigV4.FormBody([new("Version", "2016-11-15"), new("Action", "DescribeInstances")]);
			Assert.AreEqual("Action=DescribeInstances&Version=2016-11-15", body);
			(string a1, string date, string hash) = AwsSigV4.Sign("ec2.us-east-1.amazonaws.com", "us-east-1", "ec2", body, TestKeyId, new UbaCloudSecret(TestSecret), null, when);
			(string a2, _, _) = AwsSigV4.Sign("ec2.us-east-1.amazonaws.com", "us-east-1", "ec2", body, TestKeyId, new UbaCloudSecret(TestSecret), null, when);
			(string a3, _, _) = AwsSigV4.Sign("ec2.us-east-1.amazonaws.com", "us-east-1", "ec2", body, TestKeyId, new UbaCloudSecret(TestSecret + "x"), null, when);
			Assert.AreEqual(a1, a2);
			Assert.AreNotEqual(a1, a3);
			Assert.AreEqual("20261031T120000Z", date);
			Assert.AreEqual(64, hash.Length);
			StringAssert.StartsWith(a1, $"AWS4-HMAC-SHA256 Credential={TestKeyId}/20261031/us-east-1/ec2/aws4_request, SignedHeaders=content-type;host;x-amz-date, Signature=", StringComparison.Ordinal);
			Assert.IsFalse(a1.Contains(TestSecret, StringComparison.Ordinal));
			Assert.AreEqual("a%20b%2Fc~", AwsSigV4.UriEncode("a b/c~"));
		}

		[TestMethod]
		public void SigV4MatchesTheAwsEmptyPayloadHash()
		{
			// SHA-256 of the empty string, as AWS's SigV4 documentation lists it
			Assert.AreEqual("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", AwsSigV4.Sha256Hex([]));
		}

		[TestMethod]
		public void BudgetCapsHelpersAndCores()
		{
			UbaCloudConfig config = new() { MaxHelpers = 4, MaxCores = 96, CoresPerHelper = 32 };
			UbaCloudBudget budget = new(config, ledgerPath: null);
			List<UbaCloudHelper> live = [new UbaCloudHelper { Id = "a", Cores = 32, State = UbaCloudHelperState.Running }];
			Assert.AreEqual(2, budget.HelpersAllowed(live, 32)); // cores: (96 - 32) / 32
			live.Add(new UbaCloudHelper { Id = "b", Cores = 32, State = UbaCloudHelperState.Terminated });
			Assert.AreEqual(2, budget.HelpersAllowed(live, 32)); // a terminated helper frees its place
			config.MaxCores = 4096;
			Assert.AreEqual(3, budget.HelpersAllowed(live, 32)); // helpers cap: 4 - 1
		}

		[TestMethod]
		public void ConfigClampsCaps()
		{
			UbaCloudConfig config = new() { MaxHelpers = 1000, MaxCores = 1_000_000, MaxSessionMinutes = 1, LoopbackHelpers = 99 };
			config.Clamp();
			Assert.AreEqual(64, config.MaxHelpers);
			Assert.AreEqual(4096, config.MaxCores);
			Assert.AreEqual(5, config.MaxSessionMinutes);
			Assert.AreEqual(8, config.LoopbackHelpers);
		}

		[TestMethod]
		public void MonthlyBudgetRefusesWhenSpent()
		{
			string dir = Path.Combine(Path.GetTempPath(), "ubacloud-test-" + Guid.NewGuid().ToString("N"));
			string ledger = Path.Combine(dir, "ledger.jsonl");
			try
			{
				UbaCloudConfig config = new() { MonthlyBudgetUsd = 1.0, PricePerCoreHourUsd = 0.5 };
				UbaCloudBudget budget = new(config, ledger);
				DateTime now = new(2026, 10, 31, 12, 0, 0, DateTimeKind.Utc);
				Assert.IsNull(budget.BudgetRefusal(now));
				UbaCloudHelper helper = new() { Id = "h", Cores = 2, LaunchedUtc = now.AddHours(-1), EndedUtc = now };
				Assert.AreEqual(2.0, UbaCloudBudget.CoreHours([helper], now), 1e-6);
				Assert.AreEqual(1.0, budget.EstimateUsd([helper], now), 1e-6);
				budget.Record([helper], now, "Aws");
				Assert.IsNotNull(budget.BudgetRefusal(now));
				Assert.IsNull(budget.BudgetRefusal(now.AddMonths(1))); // a new month starts at zero
			}
			finally
			{
				if (Directory.Exists(dir))
				{
					Directory.Delete(dir, true);
				}
			}
		}

		[TestMethod]
		public void BakeArchiveHoldsScriptsAndAgent()
		{
			string dir = Path.Combine(Path.GetTempPath(), "ubacloud-bake-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(dir);
			try
			{
				foreach (string name in new[] { "UbaAgent.exe", "UbaWine.dll.so", "bake.sh", "start-agent.sh" })
				{
					File.WriteAllText(Path.Combine(dir, name), name);
				}
				(byte[] archive, string innerSha) = UbaCloudAwsBake.PackArchive(dir, dir);
				Assert.IsTrue(archive.Length > 100);
				Assert.AreEqual(64, innerSha.Length);
				File.Delete(Path.Combine(dir, "UbaWine.dll.so"));
				Assert.ThrowsExactly<FileNotFoundException>(() => UbaCloudAwsBake.PackArchive(dir, dir));
			}
			finally
			{
				Directory.Delete(dir, true);
			}
		}

		[TestMethod]
		public void PresignedUrlIsSignedAndRedacted()
		{
			UbaCloudAwsCredentials credentials = new(TestKeyId, new UbaCloudSecret(TestSecret), null, "test", null);
			string url = AwsSigV4.Presign("https", "uba-cloud-bake-x.s3.us-east-1.amazonaws.com", "/bake.tgz", "us-east-1", "s3", credentials, 3600,
				new DateTime(2026, 10, 31, 12, 0, 0, DateTimeKind.Utc));
			StringAssert.Contains(url, "X-Amz-Expires=3600", StringComparison.Ordinal);
			StringAssert.Contains(url, "X-Amz-Signature=", StringComparison.Ordinal);
			Assert.IsFalse(url.Contains(TestSecret, StringComparison.Ordinal));
			Assert.IsFalse(UbaCloudRedactor.Redact($"see {url}").Contains("X-Amz-Signature", StringComparison.Ordinal));
			string userData = UbaCloudAwsBake.BuilderUserData(url, new string('a', 64), new string('b', 64));
			StringAssert.Contains(userData, "sha256sum -c -", StringComparison.Ordinal);
			StringAssert.Contains(userData, "shutdown -h now", StringComparison.Ordinal);
		}

		[TestMethod]
		public void GcpLabelsAreLabelSafe()
		{
			Assert.AreEqual("my-studio-ue59", UbaCloudGcpProvider.LabelValue("My.Studio UE59"));
			Assert.AreEqual("v5-8-1-uba_v1-0-0-56050371", UbaCloudGcpProvider.LabelValue("v5.8.1-Uba_v1.0.0-56050371"));
		}

		[TestMethod]
		public async Task GcpBulkInsertIsSpotDeletedAndLabelledAsync()
		{
			UbaCloudConfig config = new() { Provider = "Gcp", GcpProject = "p", InstallId = "Studio", LaunchTemplate = "uba-helper", MaxSessionMinutes = 60, MachineType = "n2-standard-32" };
			await using UbaCloudGcpProvider provider = new(config, NullLogger.Instance);
			string key = UBAExecutor.CreateCrypto();
			System.Text.Json.Nodes.JsonObject body = provider.BulkInsertBody(2, new UbaCloudSecret(key));
			System.Text.Json.Nodes.JsonNode props = body["instanceProperties"]!;
			Assert.AreEqual("2", body["count"]!.GetValue<string>());
			Assert.AreEqual("SPOT", props["scheduling"]!["provisioningModel"]!.GetValue<string>());
			Assert.AreEqual("DELETE", props["scheduling"]!["instanceTerminationAction"]!.GetValue<string>());
			Assert.AreEqual("3600", props["scheduling"]!["maxRunDuration"]!["seconds"]!.GetValue<string>());
			Assert.AreEqual("studio", props["labels"]!["uba-cloud-install"]!.GetValue<string>());
			Assert.AreEqual("uba-cloud-studio", props["tags"]!["items"]![0]!.GetValue<string>());
			Assert.AreEqual("projects/p/global/images/uba-helper", props["disks"]![0]!["initializeParams"]!["sourceImage"]!.GetValue<string>());
			StringAssert.Contains(props["metadata"]!["items"]![0]!["value"]!.GetValue<string>(), $"--crypto {key}", StringComparison.Ordinal);
			Assert.IsFalse(UbaCloudRedactor.Redact(body.ToJsonString()).Contains(key, StringComparison.Ordinal));
		}

		[TestMethod]
		public void GcpBuilderScriptUsesTheMetadataTokenAndChecksHashes()
		{
			string script = UbaCloudGcpBake.BuilderStartupScript("uba-cloud-bake-x-1", new string('a', 64), new string('b', 64));
			StringAssert.Contains(script, "computeMetadata/v1/instance/service-accounts/default/token", StringComparison.Ordinal);
			StringAssert.Contains(script, "/storage/v1/b/uba-cloud-bake-x-1/o/bake.tgz?alt=media", StringComparison.Ordinal);
			StringAssert.Contains(script, $"echo '{new string('a', 64)}  bake.tgz' | sha256sum -c -", StringComparison.Ordinal);
			StringAssert.Contains(script, $"uba.tar.gz {new string('b', 64)}", StringComparison.Ordinal);
			StringAssert.Contains(script, "shutdown -h now", StringComparison.Ordinal);
		}

		[TestMethod]
		public void GcpServiceAccountJwtIsSignedRs256()
		{
			using System.Security.Cryptography.RSA rsa = System.Security.Cryptography.RSA.Create(2048);
			string pem = rsa.ExportPkcs8PrivateKeyPem();
			string json = System.Text.Json.JsonSerializer.Serialize(new Dictionary<string, string>
			{
				["type"] = "service_account", ["client_email"] = "uba@p.iam.gserviceaccount.com", ["private_key"] = pem, ["token_uri"] = "https://oauth2.googleapis.com/token",
			});
			Assert.AreEqual("uba@p.iam.gserviceaccount.com", UbaCloudGcpAuth.ClientEmail(json));
			string jwt = UbaCloudGcpAuth.JwtAssertion(json, DateTimeOffset.FromUnixTimeSeconds(1_800_000_000));
			string[] parts = jwt.Split('.');
			Assert.AreEqual(3, parts.Length);
			static byte[] FromB64Url(string s) => Convert.FromBase64String(s.Replace('-', '+').Replace('_', '/') + new string('=', (4 - s.Length % 4) % 4));
			string claims = System.Text.Encoding.UTF8.GetString(FromB64Url(parts[1]));
			StringAssert.Contains(claims, "\"scope\":\"https://www.googleapis.com/auth/compute\"", StringComparison.Ordinal);
			StringAssert.Contains(claims, "\"exp\":1800003600", StringComparison.Ordinal);
			Assert.IsTrue(rsa.VerifyData(System.Text.Encoding.ASCII.GetBytes($"{parts[0]}.{parts[1]}"), FromB64Url(parts[2]),
				System.Security.Cryptography.HashAlgorithmName.SHA256, System.Security.Cryptography.RSASignaturePadding.Pkcs1));
		}

		[TestMethod]
		public async Task AzureVmIsSpotDeletedTaggedAndHasNoIdentityAsync()
		{
			UbaCloudConfig config = new() { Provider = "Azure", InstallId = "Studio", LaunchTemplate = "uba-helper-studio", MaxSessionMinutes = 60, HelperPort = 7001, MaxIdleSeconds = 60 };
			await using UbaCloudAzureProvider provider = new(config, NullLogger.Instance);
			string key = UBAExecutor.CreateCrypto();
			string sub = "00000000-0000-0000-0000-0000000000a1";
			System.Text.Json.Nodes.JsonObject body = provider.VmBody(sub, "uba-studio-x-01", "Standard_F32s_v2", new UbaCloudSecret(key), 1_800_000_000);
			System.Text.Json.Nodes.JsonNode props = body["properties"]!;
			Assert.AreEqual("eastus", body["location"]!.GetValue<string>());
			Assert.AreEqual("Spot", props["priority"]!.GetValue<string>());
			Assert.AreEqual("Delete", props["evictionPolicy"]!.GetValue<string>());
			Assert.AreEqual(-1, props["billingProfile"]!["maxPrice"]!.GetValue<int>());
			Assert.IsNull(body["identity"]);
			Assert.AreEqual("studio", body["tags"]!["uba-cloud-install"]!.GetValue<string>());
			Assert.AreEqual("1800000000", body["tags"]!["uba-cloud-expires"]!.GetValue<string>());
			Assert.AreEqual($"/subscriptions/{sub}/resourceGroups/uba-cloud-studio/providers/Microsoft.Compute/images/uba-helper-studio",
				props["storageProfile"]!["imageReference"]!["id"]!.GetValue<string>());
			Assert.AreEqual("Delete", props["storageProfile"]!["osDisk"]!["deleteOption"]!.GetValue<string>());
			Assert.AreEqual("Delete", props["networkProfile"]!["networkInterfaces"]![0]!["properties"]!["deleteOption"]!.GetValue<string>());
			Assert.IsTrue(props["osProfile"]!["linuxConfiguration"]!["disablePasswordAuthentication"]!.GetValue<bool>());
			StringAssert.StartsWith(props["osProfile"]!["linuxConfiguration"]!["ssh"]!["publicKeys"]![0]!["keyData"]!.GetValue<string>(), "ssh-rsa AAAAB3NzaC1yc2E", StringComparison.Ordinal);
			string customData = System.Text.Encoding.UTF8.GetString(Convert.FromBase64String(props["osProfile"]!["customData"]!.GetValue<string>()));
			StringAssert.Contains(customData, $"--port 7001 --maxidle 60 --crypto {key}", StringComparison.Ordinal);
			Assert.IsFalse(UbaCloudRedactor.Redact(body.ToJsonString()).Contains(key, StringComparison.Ordinal));
			Assert.IsFalse(UbaCloudRedactor.Redact(body.ToJsonString()).Contains(props["osProfile"]!["customData"]!.GetValue<string>(), StringComparison.Ordinal));
			System.Text.Json.Nodes.JsonObject nic = provider.NicBody(sub, "uba-studio-x-01", 1_800_000_000);
			System.Text.Json.Nodes.JsonNode ip = nic["properties"]!["ipConfigurations"]![0]!["properties"]!;
			StringAssert.EndsWith(ip["subnet"]!["id"]!.GetValue<string>(), "/virtualNetworks/uba-cloud-studio-vnet/subnets/helpers", StringComparison.Ordinal);
			Assert.AreEqual("Delete", ip["publicIPAddress"]!["properties"]!["deleteOption"]!.GetValue<string>());
			config.AllowOnDemand = true;
			Assert.IsNull(provider.VmBody(sub, "n", "s", new UbaCloudSecret(key), 1)["properties"]!["priority"]);
		}

		[TestMethod]
		public async Task AzureShutdownScheduleAndNsgRuleAsync()
		{
			UbaCloudConfig config = new() { Provider = "Azure", InstallId = "s", Region = "westeurope" };
			await using UbaCloudAzureProvider provider = new(config, NullLogger.Instance);
			System.Text.Json.Nodes.JsonObject schedule = provider.ShutdownScheduleBody("/subscriptions/x/vm", new DateTimeOffset(2026, 10, 31, 21, 5, 0, TimeSpan.Zero), 1);
			Assert.AreEqual("2105", schedule["properties"]!["dailyRecurrence"]!["time"]!.GetValue<string>());
			Assert.AreEqual("UTC", schedule["properties"]!["timeZoneId"]!.GetValue<string>());
			Assert.AreEqual("westeurope", schedule["location"]!.GetValue<string>());
			System.Text.Json.Nodes.JsonObject rule = UbaCloudAzureAdmin.NsgRule(7001, "198.51.100.7");
			Assert.AreEqual("198.51.100.7/32", rule["properties"]!["sourceAddressPrefix"]!.GetValue<string>());
			Assert.AreEqual("7001", rule["properties"]!["destinationPortRange"]!.GetValue<string>());
			Assert.AreEqual("Inbound", rule["properties"]!["direction"]!.GetValue<string>());
		}

		[TestMethod]
		public void AzureServicePrincipalParsingAndTokenForm()
		{
			string tenant = "11111111-2222-3333-4444-555555555555", client = "66666666-7777-8888-9999-000000000000", sub = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
			UbaCloudAzureServicePrincipal? cli = UbaCloudAzureAuth.ParseServicePrincipalJson($"{{\"appId\":\"{client}\",\"displayName\":\"uba\",\"password\":\"{TestSecret}\",\"tenant\":\"{tenant}\"}}", sub);
			Assert.IsNotNull(cli);
			Assert.AreEqual(sub, cli!.SubscriptionId);
			Assert.IsFalse(cli!.ToString().Contains(TestSecret, StringComparison.Ordinal));
			UbaCloudAzureServicePrincipal? sdk = UbaCloudAzureAuth.ParseServicePrincipalJson($"{{\"clientId\":\"{client}\",\"clientSecret\":\"{TestSecret}\",\"tenantId\":\"{tenant}\",\"subscriptionId\":\"{sub}\"}}", null);
			Assert.AreEqual(sub, sdk!.SubscriptionId);
			Assert.IsNull(UbaCloudAzureAuth.ParseServicePrincipalJson("{\"appId\":\"not-a-guid\",\"password\":\"x\",\"tenant\":\"y\"}", null));
			Assert.IsNull(UbaCloudAzureAuth.ParseServicePrincipalJson("not json", null));
			UbaCloudAzureServicePrincipal? stored = UbaCloudAzureAuth.FromStored(UbaCloudAzureAuth.UserName(tenant, client, sub), new UbaCloudSecret(TestSecret));
			Assert.AreEqual(client, stored!.ClientId);
			Dictionary<string, string> form = new(UbaCloudAzureAuth.TokenRequestForm(stored));
			Assert.AreEqual("client_credentials", form["grant_type"]);
			Assert.AreEqual("https://management.azure.com/.default", form["scope"]);
		}

		[TestMethod]
		public async Task AzureTokenSkipsCliAndKeychainForAFakeAsync()
		{
			UbaCloudMemoryCredentialStore store = new();
			store.Write(UbaCloudAzureAuth.KeyTarget("t"), UbaCloudAzureAuth.UserName("11111111-2222-3333-4444-555555555555", "66666666-7777-8888-9999-000000000000", "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"), new UbaCloudSecret(TestSecret));
			bool cliCalled = false;
			using System.Net.Http.HttpClient http = new();
			(UbaCloudSecret? token, string source, string _) = await UbaCloudAzureAuth.GetTokenAsync(new UbaCloudConfig { InstallId = "t", Endpoint = "http://127.0.0.1:1/" }, store, NullLogger.Instance, http,
				new Dictionary<string, string?>(), _ =>
				{
					cliCalled = true;
					return Task.FromResult<string?>("{\"accessToken\":\"real-token-must-not-be-used\"}");
				});
			Assert.IsNull(token);
			Assert.IsFalse(cliCalled);
			Assert.AreEqual("none", source);
			(token, source, string subscription) = await UbaCloudAzureAuth.GetTokenAsync(new UbaCloudConfig { InstallId = "t", AzureSubscription = "aaaaaaaa-bbbb-cccc-dddd-000000000001" }, store, NullLogger.Instance, http,
				new Dictionary<string, string?>(), _ => Task.FromResult<string?>("{\"accessToken\":\"cli-token-0123456789\",\"subscription\":\"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee\"}"));
			Assert.AreEqual("cli-token-0123456789", token!.Reveal());
			Assert.AreEqual("the Azure CLI login", source);
			Assert.AreEqual("aaaaaaaa-bbbb-cccc-dddd-000000000001", subscription);
		}

		[TestMethod]
		public void AzureSshKeyIsAnOpenSshRsaKey()
		{
			string key = UbaCloudAzureProvider.SshRsaPublicKey();
			string[] parts = key.Split(' ');
			Assert.AreEqual("ssh-rsa", parts[0]);
			byte[] blob = Convert.FromBase64String(parts[1]);
			Assert.AreEqual(7, (blob[0] << 24) | (blob[1] << 16) | (blob[2] << 8) | blob[3]);
			Assert.AreEqual("ssh-rsa", System.Text.Encoding.ASCII.GetString(blob, 4, 7));
			Assert.AreNotEqual(key, UbaCloudAzureProvider.SshRsaPublicKey()); // a fresh key per session; the private half is never kept
		}

		[TestMethod]
		public void AzureBuilderDownloadsChecksDeprovisionsAndPowersOff()
		{
			string script = UbaCloudAzureBake.BuilderCustomData("https://a.blob.core.windows.net/bake/bake.tgz?sv=x&sp=r&sig=s", new string('a', 64), new string('b', 64));
			StringAssert.Contains(script, "curl -fsSL 'https://a.blob.core.windows.net/bake/bake.tgz?sv=x&sp=r&sig=s' -o bake.tgz", StringComparison.Ordinal);
			StringAssert.Contains(script, $"echo '{new string('a', 64)}  bake.tgz' | sha256sum -c -", StringComparison.Ordinal);
			StringAssert.Contains(script, $"uba.tar.gz {new string('b', 64)}", StringComparison.Ordinal);
			StringAssert.Contains(script, "waagent -deprovision+user -force", StringComparison.Ordinal);
			Assert.IsTrue(script.IndexOf("waagent -deprovision", StringComparison.Ordinal) < script.IndexOf("shutdown -h now", StringComparison.Ordinal));
		}

		[TestMethod]
		public void AzureBudgetIsMonthlyFromTheFirstWithAlerts()
		{
			System.Text.Json.Nodes.JsonObject body = UbaCloudAzureAdmin.BudgetBody(1000, "dev@example.com", new DateTime(2026, 10, 31, 13, 0, 0, DateTimeKind.Utc), "\"e1\"");
			System.Text.Json.Nodes.JsonNode p = body["properties"]!;
			Assert.AreEqual(1000, p["amount"]!.GetValue<double>());
			Assert.AreEqual("Monthly", p["timeGrain"]!.GetValue<string>());
			Assert.AreEqual("2026-10-01T00:00:00Z", p["timePeriod"]!["startDate"]!.GetValue<string>());
			Assert.AreEqual("\"e1\"", body["eTag"]!.GetValue<string>());
			Assert.AreEqual(3, p["notifications"]!.AsObject().Count);
			Assert.AreEqual("dev@example.com", p["notifications"]!["Actual_GreaterThan_80_Percent"]!["contactEmails"]![0]!.GetValue<string>());
			Assert.AreEqual("Forecasted", p["notifications"]!["Forecasted_GreaterThan_100_Percent"]!["thresholdType"]!.GetValue<string>());
			System.Text.Json.Nodes.JsonObject owners = UbaCloudAzureAdmin.BudgetBody(1000, null, DateTime.UtcNow);
			Assert.AreEqual("Owner", owners["properties"]!["notifications"]!["Actual_GreaterThan_100_Percent"]!["contactRoles"]![0]!.GetValue<string>());
			Assert.IsNull(owners["eTag"]);
		}

		[TestMethod]
		public void AzureEmailFromTokenClaims()
		{
			static string B64(string s) => Convert.ToBase64String(System.Text.Encoding.UTF8.GetBytes(s)).TrimEnd('=').Replace('+', '-').Replace('/', '_');
			string user = $"{B64("{\"alg\":\"none\"}")}.{B64("{\"upn\":\"dev@example.com\",\"oid\":\"x\"}")}.sig";
			Assert.AreEqual("dev@example.com", UbaCloudAzureAuth.EmailFromToken(new UbaCloudSecret(user)));
			string app = $"{B64("{\"alg\":\"none\"}")}.{B64("{\"appid\":\"66666666-7777-8888-9999-000000000000\"}")}.sig";
			Assert.IsNull(UbaCloudAzureAuth.EmailFromToken(new UbaCloudSecret(app)));
			Assert.IsNull(UbaCloudAzureAuth.EmailFromToken(new UbaCloudSecret("not-a-jwt-token")));
		}

		[TestMethod]
		public void BudgetDefaultIs1000()
		{
			Assert.AreEqual(1000, new UbaCloudConfig().MonthlyBudgetUsd);
		}

		[TestMethod]
		public void UserDataCarriesTheSessionKeyAndDeadManTimer()
		{
			UbaCloudConfig config = new() { MaxSessionMinutes = 90, HelperPort = 7001, MaxIdleSeconds = 60 };
			string key = UBAExecutor.CreateCrypto();
			string userData = UbaCloudAwsProvider.UserData(config, new UbaCloudSecret(key));
			StringAssert.Contains(userData, "shutdown -h +90", StringComparison.Ordinal);
			StringAssert.Contains(userData, $"--crypto {key}", StringComparison.Ordinal);
			StringAssert.Contains(userData, "--port 7001 --maxidle 60", StringComparison.Ordinal);
			Assert.AreEqual(32, key.Length);
			Assert.IsFalse(UbaCloudRedactor.Redact($"x {key} y").Contains(key, StringComparison.Ordinal));
		}

		// --- R5 review fixes (A2c, 2026-10-31) ---------------------------------------------------------------------------

		[TestMethod]
		public void BudgetSkipsBadLinesAndCountsTheRunningSession()
		{
			string dir = Path.Combine(Path.GetTempPath(), "ubacloud-test-" + Guid.NewGuid().ToString("N"));
			string ledger = Path.Combine(dir, "ledger.jsonl");
			try
			{
				Directory.CreateDirectory(dir);
				File.WriteAllLines(ledger, [
					"{\"utc\":\"2026-10-01T00:00:00Z\",\"usd\":\"lots\"}",   // a string usd threw and refused every session
					"{\"utc\":\"2026-10-01T00:00:00Z\",\"usd\":0.25}",
					"not json"]);
				UbaCloudConfig config = new() { MonthlyBudgetUsd = 1.0, PricePerCoreHourUsd = 0.5 };
				UbaCloudBudget budget = new(config, ledger);
				DateTime now = new(2026, 10, 31, 12, 0, 0, DateTimeKind.Utc);
				Assert.AreEqual(0.25, budget.MonthToDateUsd(now), 1e-9);
				Assert.IsNull(budget.BudgetRefusal(now));
				Assert.IsNotNull(budget.BudgetRefusal(now, sessionUsd: 0.8)); // the running session's estimate counts too
			}
			finally
			{
				if (Directory.Exists(dir))
				{
					Directory.Delete(dir, true);
				}
			}
		}

		[TestMethod]
		public void InstallIdIsNameSafe()
		{
			Assert.IsTrue(UbaCloudConfig.IsValidInstallId("studio-ue59"));
			Assert.IsTrue(UbaCloudConfig.IsValidInstallId("fake"));
			Assert.IsFalse(UbaCloudConfig.IsValidInstallId("Studio"));
			Assert.IsFalse(UbaCloudConfig.IsValidInstallId("my_studio"));
			Assert.IsFalse(UbaCloudConfig.IsValidInstallId("-x"));
			Assert.IsFalse(UbaCloudConfig.IsValidInstallId(new string('a', 21)));
			Assert.IsFalse(UbaCloudConfig.IsValidInstallId(""));
		}

		[TestMethod]
		public async Task GcpBulkInsertNamesEveryInstanceAsync()
		{
			UbaCloudConfig config = new() { Provider = "Gcp", GcpProject = "p", InstallId = "studio", LaunchTemplate = "uba-helper", MaxSessionMinutes = 60 };
			await using UbaCloudGcpProvider provider = new(config, NullLogger.Instance);
			List<string> first = provider.NextNames(2);
			List<string> second = provider.NextNames(2);
			Assert.AreEqual(4, new HashSet<string>([.. first, .. second]).Count); // never the same name twice in a session
			System.Text.Json.Nodes.JsonObject body = provider.BulkInsertBody(second, new UbaCloudSecret(UBAExecutor.CreateCrypto()));
			Assert.IsNull(body["namePattern"]);
			CollectionAssert.AreEquivalent(second, new List<string>(body["perInstanceProperties"]!.AsObject().Select(p => p.Key)));
			Assert.AreEqual("2", body["count"]!.GetValue<string>());
			StringAssert.StartsWith(second[0], "uba-studio-", StringComparison.Ordinal);
		}

		[TestMethod]
		public void AwsBuilderUserDataStopsAndMarksAFailedBake()
		{
			string data = UbaCloudAwsBake.BuilderUserData("https://x/bake.tgz", new string('a', 64), new string('b', 64));
			int trap = data.IndexOf("trap ", StringComparison.Ordinal);
			Assert.IsTrue(trap > 0 && trap < data.IndexOf("curl ", StringComparison.Ordinal), "the trap is set before the first step");
			StringAssert.Contains(data, "UBA-BAKE-FAILED", StringComparison.Ordinal);
			StringAssert.Contains(UbaCloudGcpBake.BuilderStartupScript("b", new string('a', 64), new string('b', 64)), "UBA-BAKE-FAILED", StringComparison.Ordinal);
		}

		[TestMethod]
		public void AwsPolicyConditionsImagesAndTagsOnTheInstall()
		{
			string path = Path.Combine(UnrealBuildBase.Unreal.EngineDirectory.FullName, "Extras", "UBACloud", "Images", "iam-policy-aws.json");
			using System.Text.Json.JsonDocument doc = System.Text.Json.JsonDocument.Parse(File.ReadAllText(path));
			bool createImageUnconditioned = false, tagsWithoutInstall = false, runWithoutTypes = true;
			foreach (System.Text.Json.JsonElement s in doc.RootElement.GetProperty("Statement").EnumerateArray())
			{
				string actions = s.GetProperty("Action").ToString();
				string condition = s.TryGetProperty("Condition", out System.Text.Json.JsonElement c) ? c.ToString() : String.Empty;
				string resource = s.GetProperty("Resource").ToString();
				if (actions.Contains("ec2:CreateImage", StringComparison.Ordinal) && !condition.Contains("uba-cloud:install", StringComparison.Ordinal))
				{
					createImageUnconditioned = true;
				}
				if (actions.Contains("ec2:CreateTags", StringComparison.Ordinal) && !condition.Contains("aws:RequestTag/uba-cloud:install", StringComparison.Ordinal))
				{
					tagsWithoutInstall = true;
				}
				if (actions.Contains("ec2:RunInstances", StringComparison.Ordinal) && resource.Contains("instance/", StringComparison.Ordinal))
				{
					runWithoutTypes = !condition.Contains("ec2:InstanceType", StringComparison.Ordinal);
				}
			}
			Assert.IsFalse(createImageUnconditioned, "CreateImage must be conditioned on the install tag");
			Assert.IsFalse(tagsWithoutInstall, "CreateTags must require the install id as the requested tag value");
			Assert.IsFalse(runWithoutTypes, "RunInstances on instances must be conditioned on an instance-type allowlist");
		}

		[TestMethod]
		public void AwsPolicyAllowsEveryApiActionTheCodeCalls()
		{
			// the sandbox smoke is the first run against real IAM: a call the policy lacks fails only there (T12's
			// RevokeSecurityGroupIngress would have), so every EC2/STS action in the AWS sources must be in the policy
			string engine = UnrealBuildBase.Unreal.EngineDirectory.FullName;
			string policy = File.ReadAllText(Path.Combine(engine, "Extras", "UBACloud", "Images", "iam-policy-aws.json"));
			string cloud = Path.Combine(engine, "Source", "Programs", "UnrealBuildTool", "Executors", "UnrealBuildAccelerator", "Cloud");
			System.Text.RegularExpressions.Regex call = new("(?:new\\(\"Action\", \"|TagFilter\\(\")([A-Za-z]+)\"");
			List<string> missing = [];
			int found = 0;
			foreach (string file in Directory.GetFiles(cloud, "UbaCloudAws*.cs"))
			{
				foreach (System.Text.RegularExpressions.Match m in call.Matches(File.ReadAllText(file)))
				{
					++found;
					string action = (m.Groups[1].Value == "GetCallerIdentity" ? "sts:" : "ec2:") + m.Groups[1].Value;
					if (!policy.Contains($"\"{action}\"", StringComparison.Ordinal) && !missing.Contains(action))
					{
						missing.Add(action);
					}
				}
			}
			Assert.IsTrue(found > 20, "the AWS sources were found and scanned");
			Assert.AreEqual(0, missing.Count, "iam-policy-aws.json lacks: " + String.Join(", ", missing));
		}

		[TestMethod]
		public void SessionMinutesOverrideIsClamped()
		{
			UbaCloudConfig config = new() { MaxSessionMinutes = 1 };
			config.Clamp();
			Assert.AreEqual(5, config.MaxSessionMinutes, "a dead-man limit under 5 minutes is raised to 5");
			config.MaxSessionMinutes = 30;
			config.Clamp();
			Assert.AreEqual(30, config.MaxSessionMinutes);
		}
	}
}
