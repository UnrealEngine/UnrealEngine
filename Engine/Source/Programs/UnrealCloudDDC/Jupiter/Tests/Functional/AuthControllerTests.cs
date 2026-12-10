// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Json;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading.Tasks;
using Jupiter.Controllers;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Serilog.Core;

namespace Jupiter.FunctionalTests.Auth
{
	[TestClass]
	public class AuthControllerTests : FunctionalTestBase, IDisposable
	{
		private HttpClient? _httpClient;
		private TestServer? _server;

		[TestInitialize]
		public async Task SetupAsync()
		{
			IConfigurationRoot configuration = new ConfigurationBuilder()
				// we are not reading the base appSettings here as we want exact control over what runs in the tests
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(new[]
				{
					new KeyValuePair<string, string?>("Auth:ClientOidcEncryptionKey", TestEncryptionKey),
					new KeyValuePair<string, string?>("Auth:ClientOidcConfiguration:Providers:Foo:DisplayName", "Bar"),
				})
				.AddEnvironmentVariables()
				.Build();

			Logger logger = new LoggerConfiguration()
				.ReadFrom.Configuration(configuration)
				.CreateLogger();

			IHost host = TrackHost(new HostBuilder()
				.ConfigureWebHostDefaults(webHostBuilder =>
				{
					webHostBuilder.UseTestServer()
						.UseConfiguration(configuration)
						.UseEnvironment("Testing")
						.ConfigureServices(collection => collection.AddSerilog(logger, dispose: true))
						.UseStartup<JupiterStartup>()
						.ConfigureTestServices(collection => collection.PostConfigure<AuthSettings>(settings =>
						{
							settings.Policies = new List<AclPolicy>
							{
								new AclPolicy
								{
									Name = "diagnostic-policy",
									Claims = new() { " Cache = full " },
									Actions = new() { JupiterAclAction.ReadObject },
									Scope = new AclScope
									{
										Namespaces = new() { new AclScopeEntry { Values = new() { "auth-test" } } },
										Buckets = new() { new AclScopeEntry { Values = new() { "bucket" } } },
									},
								},
								new AclPolicy
								{
									Name = "denied-policy", Claims = new() { "Cache", "missing" },
									Actions = new() { JupiterAclAction.WriteObject }, Scope = new AclScope(),
								},
							};
						}));
				}).Build());
			
			await host.StartAsync();
			_server = host.GetTestServer();
			_httpClient = _server.CreateClient();

			await Task.CompletedTask;
		}

		public string TestEncryptionKey { get; } = "dfc5c1ff52324677a2a49b66051ca7f1";

		[TestMethod]
		public async Task GetAuthConfigAsync()
		{
			HttpResponseMessage result = await _httpClient!.GetAsync(new Uri($"api/v1/auth/oidc-configuration", UriKind.Relative));
			await result.EnsureSuccessStatusCodeWithMessageAsync();
			byte[] b = await result.Content.ReadAsByteArrayAsync();
			using Aes aes = Aes.Create();
			int ivLength = aes.IV.Length;
			byte[] iv = new byte[ivLength];

			Array.Copy(b, iv, ivLength);

			byte[] key = Convert.FromHexString(TestEncryptionKey);
			MemoryStream ms = new MemoryStream(b, ivLength, b.Length - ivLength);
			await using CryptoStream cryptoStream = new(ms, aes.CreateDecryptor(key, iv), CryptoStreamMode.Read);
			ClientOidcConfiguration? config = await JsonSerializer.DeserializeAsync<ClientOidcConfiguration>(cryptoStream);
			Assert.IsNotNull(config);
			Assert.AreEqual("Bar", config.Providers["Foo"].DisplayName);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task ActionsPreserveMatchedClaimsAndDiagnosticsAsync(bool bucket)
		{
			string path = bucket ? "api/v1/auth/auth-test/bucket/actions" : "api/v1/auth/auth-test/actions";
			using HttpResponseMessage response = await _httpClient!.GetAsync(new Uri(path, UriKind.Relative));
			await response.EnsureSuccessStatusCodeWithMessageAsync();
			ActionsResult? result = await response.Content.ReadFromJsonAsync<ActionsResult>(new JsonSerializerOptions(JsonSerializerDefaults.Web) { Converters = { new JsonStringEnumConverter() } });
			Assert.IsNotNull(result);
			CollectionAssert.AreEqual(new[] { JupiterAclAction.ReadObject }, result.Actions);
			CollectionAssert.AreEqual(new[] { " Cache = full " }, result.MatchedPolicies[0].Claims);
			CollectionAssert.AreEqual(new[] { "Cache" }, result.MatchedPolicies[1].Claims);
			Assert.IsEmpty(result.MatchedPolicies[1].Actions);
			Assert.AreEqual("Found subset value claim  Cache   full  in policy 'diagnostic-policy'.", result.LogOutput[0]);
			Assert.AreEqual("One or more claims was missing for policy 'denied-policy'.", result.LogOutput.Last());
			if (bucket)
			{
				Assert.AreEqual("diagnostic-policy", result.MatchedPolicies[0].Name);
			}
		}

		[TestMethod]
		public async Task DeniedClaimsRemainVisibleInDiagnosticsAsync()
		{
			string claims = Uri.EscapeDataString(Convert.ToBase64String(Encoding.UTF8.GetBytes("{\"Cache\":\"denied\"}")));
			using HttpResponseMessage response = await _httpClient!.GetAsync(new Uri($"api/v1/auth/auth-test/bucket/actions?claims={claims}", UriKind.Relative));
			await response.EnsureSuccessStatusCodeWithMessageAsync();
			ActionsResult? result = await response.Content.ReadFromJsonAsync<ActionsResult>(new JsonSerializerOptions(JsonSerializerDefaults.Web) { Converters = { new JsonStringEnumConverter() } });
			Assert.IsNotNull(result);
			Assert.IsEmpty(result.Actions);
			Assert.IsEmpty(result.MatchedPolicies[0].Claims);
			CollectionAssert.AreEqual(new[] { "Cache" }, result.MatchedPolicies[1].Claims);
		}

		[TestMethod]
		public async Task VerifyEnforcesNamespaceScopeAsync()
		{
			using HttpResponseMessage allowed = await _httpClient!.GetAsync(new Uri("api/v1/auth/auth-test", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.OK, allowed.StatusCode);
			using HttpResponseMessage denied = await _httpClient.GetAsync(new Uri("api/v1/auth/other", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.Forbidden, denied.StatusCode);
		}

		protected virtual void Dispose(bool disposing)
		{
			if (disposing)
			{
				_httpClient?.Dispose();
				_server?.Dispose();
			}
		}

		public void Dispose()
		{
			Dispose(true);
			System.GC.SuppressFinalize(this);
		}
	}
}
