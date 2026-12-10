// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IdentityModel.Tokens.Jwt;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Claims;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading.Tasks;
using Jupiter.Controllers;
using Jupiter.Implementation;
using Microsoft.AspNetCore.Authentication;
using Microsoft.AspNetCore.Authentication.JwtBearer;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.IdentityModel.Protocols.OpenIdConnect;
using Microsoft.IdentityModel.Tokens;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Functional
{
	[TestClass]
	public class AuthenticationForwardingTests : FunctionalTestBase
	{
		private const string JwtScheme = "TestJwt";
		private const string OktaScheme = "TestOkta";
		private const string ServiceAccountScheme = "TestServiceAccount";
		private const string JwtIssuer = "https://jwt.example.com";
		private const string JwtIssuerAlias = "https://issuer.example.com";
		private const string OktaIssuer = "https://test.okta.com/oauth2/default";
		private const string Audience = "api://jupiter";
		private const string InvalidHeaderToken = "A.e30.AA";
		private const string ArrayIssuerToken = "eyJhbGciOiJSUzI1NiJ9.eyJpc3MiOltdfQ.AA";

		[TestMethod]
		[DataRow(InvalidHeaderToken, "IDX12729", typeof(FormatException))]
		[DataRow(ArrayIssuerToken, "IDX12723", typeof(JsonException))]
		public void MalformedTokensPassReadabilityCheck(string token, string errorCode, Type innerExceptionType)
		{
			JwtSecurityTokenHandler handler = new JwtSecurityTokenHandler();
			Assert.IsTrue(handler.CanReadToken(token));
			ArgumentException exception = Assert.ThrowsExactly<ArgumentException>(() => handler.ReadJwtToken(token));
			StringAssert.StartsWith(exception.Message, errorCode, StringComparison.Ordinal);
			Assert.IsInstanceOfType(exception.InnerException, innerExceptionType);
		}

		[TestMethod]
		[DataRow(InvalidHeaderToken, JwtScheme)]
		[DataRow(ArrayIssuerToken, JwtScheme)]
		[DataRow(InvalidHeaderToken, OktaScheme)]
		[DataRow(ArrayIssuerToken, OktaScheme)]
		[DataRow(InvalidHeaderToken, ServiceAccountScheme)]
		[DataRow(ArrayIssuerToken, ServiceAccountScheme)]
		public async Task MalformedTokensRespectEndpointAuthorizationAsync(string token, string defaultScheme)
		{
			using RSA rsa = RSA.Create(2048);
			TestServer server = await CreateServerAsync(rsa, defaultScheme);
			using HttpClient client = server.CreateClient();
			client.DefaultRequestHeaders.Authorization = new AuthenticationHeaderValue("Bearer", token);

			// Status is protected; the health route is public. Both execute BaseStartup's
			// authentication middleware inside its production exception-handler pipeline.
			using HttpResponseMessage status = await client.GetAsync(new Uri("/api/v1/status", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.Unauthorized, status.StatusCode);
			using HttpResponseMessage health = await client.GetAsync(new Uri("/health/ready", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.OK, health.StatusCode);
			Assert.AreEqual("Healthy", await health.Content.ReadAsStringAsync());
			AssertSelectedScheme(server, "Bearer " + token, defaultScheme);
		}

		[TestMethod]
		[DataRow(JwtIssuer, JwtScheme)]
		[DataRow(JwtIssuerAlias, JwtScheme)]
		[DataRow(OktaIssuer, OktaScheme)]
		[DataRow(null, ServiceAccountScheme)]
		public async Task SupportedCredentialsSelectAndAuthenticateSchemeAsync(string? issuer, string expectedScheme)
		{
			using RSA rsa = RSA.Create(2048);
			TestServer server = await CreateServerAsync(rsa, ServiceAccountScheme);
			string authorization = issuer == null ? "ServiceAccount test-secret" : "Bearer " + CreateToken(rsa, issuer);
			await using AsyncServiceScope scope = server.Services.CreateAsyncScope();
			DefaultHttpContext context = new DefaultHttpContext { RequestServices = scope.ServiceProvider };
			context.Request.Headers.Authorization = authorization;
			AuthenticateResult result = await context.AuthenticateAsync();
			Assert.IsTrue(result.Succeeded, result.Failure?.ToString());
			Assert.AreEqual(expectedScheme, result.Ticket!.AuthenticationScheme);

			using HttpClient client = server.CreateClient();
			client.DefaultRequestHeaders.Add("Authorization", authorization);
			using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/status", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
		}

		[TestMethod]
		[DataRow(null)]
		[DataRow("Bearer not-a-jwt")]
		[DataRow("Bearer ")]
		[DataRow("Basic dGVzdA==")]
		[DataRow("ServiceAccount wrong-secret")]
		public async Task UnrecognizedCredentialsUseDefaultSchemeAsync(string? authorization)
		{
			using RSA rsa = RSA.Create(2048);
			TestServer server = await CreateServerAsync(rsa, ServiceAccountScheme);
			using HttpClient client = server.CreateClient();
			if (authorization != null)
			{
				client.DefaultRequestHeaders.TryAddWithoutValidation("Authorization", authorization);
			}
			using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/status", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.Unauthorized, response.StatusCode);
			AssertSelectedScheme(server, authorization, ServiceAccountScheme);
		}

		[TestMethod]
		[DataRow("signature")]
		[DataRow("issuer")]
		[DataRow("audience")]
		[DataRow("expired")]
		[DataRow("unsigned")]
		public async Task ForwardingDoesNotBypassTokenValidationAsync(string variant)
		{
			using RSA rsa = RSA.Create(2048);
			using RSA otherRsa = RSA.Create(2048);
			TestServer server = await CreateServerAsync(rsa, JwtScheme);
			using HttpClient client = server.CreateClient();
			string issuer = variant == "issuer" ? "https://unknown.example.com" : JwtIssuer;
			string token = CreateToken(variant == "signature" ? otherRsa : rsa, issuer, variant);
			client.DefaultRequestHeaders.Authorization = new AuthenticationHeaderValue("Bearer", token);
			using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/status", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.Unauthorized, response.StatusCode);
		}

		private static void AssertSelectedScheme(TestServer server, string? authorization, string expectedScheme)
		{
			DefaultHttpContext context = new DefaultHttpContext();
			context.Request.Headers.Authorization = authorization;
			PolicySchemeOptions options = server.Services.GetRequiredService<IOptionsMonitor<PolicySchemeOptions>>().Get("ForwardingScheme");
			Assert.AreEqual(expectedScheme, options.ForwardDefaultSelector!(context));
		}

		private async Task<TestServer> CreateServerAsync(RSA rsa, string defaultScheme)
		{
			IConfiguration configuration = new ConfigurationBuilder().AddInMemoryCollection(new Dictionary<string, string?>
			{
				["Auth:Enabled"] = "true",
				["Auth:DefaultScheme"] = defaultScheme,
				[$"Auth:Schemes:{JwtScheme}:Implementation"] = "JWTBearer",
				[$"Auth:Schemes:{JwtScheme}:JwtAuthority"] = JwtIssuer,
				[$"Auth:Schemes:{JwtScheme}:JwtIssuers:0"] = JwtIssuerAlias,
				[$"Auth:Schemes:{JwtScheme}:JwtAudience"] = Audience,
				[$"Auth:Schemes:{OktaScheme}:Implementation"] = "Okta",
				[$"Auth:Schemes:{OktaScheme}:OktaDomain"] = "https://test.okta.com",
				[$"Auth:Schemes:{OktaScheme}:OktaAuthorizationServerId"] = "default",
				[$"Auth:Schemes:{OktaScheme}:JwtAuthority"] = OktaIssuer,
				[$"Auth:Schemes:{OktaScheme}:JwtAudience"] = Audience,
				[$"Auth:Schemes:{ServiceAccountScheme}:Implementation"] = "ServiceAccount",
				["ServiceAccounts:Accounts:0:Token"] = "test-secret",
				["Jupiter:CurrentSite"] = "test",
				["OpenTelemetry:Enabled"] = "false",
			}).Build();
			AuthenticationStartup startup = new AuthenticationStartup(configuration);
			IHost host = TrackHost(new HostBuilder().ConfigureWebHost(webHost => webHost.UseTestServer().UseEnvironment("Testing")
				.ConfigureServices(services =>
				{
					startup.ConfigureServices(services);
					services.AddControllers().AddApplicationPart(typeof(StatusController).Assembly);
					services.AddSingleton<VersionFile>();
					services.AddSingleton(Mock.Of<IPeerStatusService>());
					services.AddSingleton<HttpClient>();
					foreach ((string scheme, string issuer) in new[] { (JwtScheme, JwtIssuer), (OktaScheme, OktaIssuer) })
					{
						services.AddOptions<JwtBearerOptions>(scheme).Configure<HttpClient>((options, backchannel) =>
						{
							// Supply discovery/signing keys locally; keep each authenticator's validation defaults.
							options.Backchannel = backchannel;
							options.Configuration = new OpenIdConnectConfiguration { Issuer = issuer };
							options.Configuration.SigningKeys.Add(new RsaSecurityKey(rsa) { KeyId = "test-key" });
						});
					}
				}).Configure((context, app) => startup.Configure(app, context.HostingEnvironment))).Build());
			await host.StartAsync();
			return host.GetTestServer();
		}

		private static string CreateToken(RSA rsa, string issuer, string? variant = null)
		{
			DateTime now = DateTime.UtcNow;
			JwtSecurityToken token = new JwtSecurityToken(
				issuer: issuer,
				audience: variant == "audience" ? "wrong-audience" : Audience,
				claims: new[] { new Claim("sub", "subject") },
				notBefore: now.AddHours(-1),
				expires: variant == "expired" ? now.AddMinutes(-30) : now.AddMinutes(5),
				signingCredentials: variant == "unsigned" ? null : new SigningCredentials(new RsaSecurityKey(rsa) { KeyId = "test-key" }, SecurityAlgorithms.RsaSha256));
			return new JwtSecurityTokenHandler().WriteToken(token);
		}

		private sealed class AuthenticationStartup : BaseStartup
		{
			public AuthenticationStartup(IConfiguration configuration) : base(configuration, NullLogger.Instance)
			{
			}

			protected override void OnAddHealthChecks(IServiceCollection services, IHealthChecksBuilder healthChecks)
			{
			}

			protected override void OnAddAuthorization(AuthorizationOptions authorizationOptions, List<string> defaultSchemes)
			{
			}

			protected override void OnAddService(IServiceCollection services)
			{
			}
		}
	}
}
