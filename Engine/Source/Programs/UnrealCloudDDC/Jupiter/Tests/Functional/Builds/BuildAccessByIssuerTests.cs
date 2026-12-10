// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IdentityModel.Tokens.Jwt;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Claims;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Authentication;
using Microsoft.AspNetCore.Authentication.JwtBearer;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.IdentityModel.Tokens;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Serilog.Core;

namespace Jupiter.FunctionalTests.Builds
{
	/// <summary>
	/// Build access decided by storage groups or resource permissions alone, from trusted issuers: a person's (Okta-like),
	/// a workload broker's limited to one namespace, and a resource issuer's (narrowed tokens, its issuer named differently than its url, also
	/// limited to one namespace). Real routes, real JWT validation, real policies; storage in memory.
	/// </summary>
	[TestClass]
	public class BuildAccessByIssuerTests : FunctionalTestBase
	{
		const string PersonIssuer = "https://okta.test/oauth2/storage";
		const string WorkloadIssuer = "https://workload-broker.test"; // a token broker, minting a build-storage token by exchange
		const string Audience = "build-storage";
		// the resource issuer: discovery at its url, but its tokens name it differently, and every token's audience is the same value
		const string ResourceAuthority = "https://resource-issuer.test";
		const string ResourceIssuerName = "RESOURCE_ISSUER_TEST";
		const string ResourceAudience = ".epicgames.test";
		const string FortniteResource = "build-storage:org1:fortnite.oplog";
		const string SecretResource = "build-storage:org1:secret.oplog";
		const string ProjectGroup = "app-ue-storage-project-fn";
		const string PlatformGroup = "app-ue-storage-platform-desktop";
		const string WriterGroup = "app-ue-storage-buildfarm-fn";
		const string Bucket = "fortnitegame.staged-build.fortnite-main.windows-client";
		static readonly string[] s_readers = { ProjectGroup, PlatformGroup };

		readonly RSA _personKey = RSA.Create(2048);
		readonly RSA _workloadKey = RSA.Create(2048);
		readonly RSA _strangerKey = RSA.Create(2048);
		readonly RSA _resourceKey = RSA.Create(2048);

		static readonly JupiterAclAction[] s_read = { JupiterAclAction.ReadObject, JupiterAclAction.ReadBuildPart, JupiterAclAction.EnumerateBucket };
		static readonly JupiterAclAction[] s_write = { JupiterAclAction.WriteObject, JupiterAclAction.WriteBuildPart };

		static AclPolicy Policy(string name, string[] groups, IEnumerable<JupiterAclAction> actions) => new()
		{
			Name = name,
			Claims = groups.Select(g => $"groups={g}").ToList(),
			Actions = actions.ToList(),
			Scope = new AclScope
			{
				Namespaces = new() { new AclScopeEntry { Values = new() { "*" } } },
				Buckets = new() { new AclScopeEntry { Values = new() { "*" } } },
			},
		};

		// Today: the project and platform groups get every build action, read and write alike.
		static List<AclPolicy> TodaysRules() => new() { Policy("builds-fn", s_readers, s_read.Concat(s_write)) };

		// Proposed: those groups read; only the build farm's group writes, and not the restricted parts (symbols, sensitive),
		// as build storage's own sensitive-parts policy does. No rule names a caller.
		static List<AclPolicy> SplitRules()
		{
			AclPolicy write = Policy("builds-fn-write", new[] { WriterGroup }, s_read.Concat(s_write));
			write.Scope!.Resources = new() { new AclResourceScopeEntry { ResourceType = "parts", Values = new() { "symbols", "sensitive" }, Not = true } };
			return new() { Policy("builds-fn-read", s_readers, s_read), write };
		}

		static AclPolicy ResourcePolicy(string name, string permission, IEnumerable<JupiterAclAction> actions)
		{
			AclPolicy policy = Policy(name, Array.Empty<string>(), actions);
			policy.Claims = new() { $"{ResourcePermissionClaims.ResourcePermissionClaim}={permission}" };
			return policy;
		}

		// The split rules, plus rules on resource permissions: reader reads, writer writes. Still no rule names a caller.
		static List<AclPolicy> ResourceRules()
		{
			List<AclPolicy> rules = SplitRules();
			rules.Add(ResourcePolicy("builds-fn-resource-read", $"{FortniteResource}#reader", s_read));
			rules.Add(ResourcePolicy("builds-fn-resource-write", $"{FortniteResource}#writer", s_read.Concat(s_write)));
			rules.Add(ResourcePolicy("builds-secret-resource-read", $"{SecretResource}#reader", s_read));
			return rules;
		}

		async Task<HttpClient> StartAsync(List<AclPolicy> policies)
		{
			Dictionary<string, string?> settings = new()
			{
				["UnrealCloudDDC:BlobIndexImplementation"] = UnrealCloudDDCSettings.BlobIndexImplementations.Memory.ToString(),
				["UnrealCloudDDC:ContentIdStoreImplementation"] = UnrealCloudDDCSettings.ContentIdStoreImplementations.Memory.ToString(),
				["UnrealCloudDDC:ReferencesDbImplementation"] = UnrealCloudDDCSettings.ReferencesDbImplementations.Memory.ToString(),
				["UnrealCloudDDC:BuildStoreImplementation"] = UnrealCloudDDCSettings.ReferencesDbImplementations.Memory.ToString(),
				["Auth:Enabled"] = "true",
				["Auth:DefaultScheme"] = "Person",
				["Auth:Schemes:Person:Implementation"] = "JWTBearer",
				["Auth:Schemes:Person:JwtAuthority"] = PersonIssuer,
				["Auth:Schemes:Person:JwtAudience"] = Audience,
				["Auth:Schemes:Workload:Implementation"] = "JWTBearer",
				["Auth:Schemes:Workload:JwtAuthority"] = WorkloadIssuer,
				["Auth:Schemes:Workload:JwtAudience"] = Audience,
				["Auth:Schemes:Workload:AllowedNamespaces:0"] = "fortnite.oplog",
				["Auth:Schemes:Resources:Implementation"] = "JWTBearer",
				["Auth:Schemes:Resources:JwtAuthority"] = ResourceAuthority,
				["Auth:Schemes:Resources:JwtIssuers:0"] = ResourceIssuerName,
				["Auth:Schemes:Resources:JwtAudience"] = ResourceAudience,
				["Auth:Schemes:Resources:ResourcePermissions"] = "true",
				["Auth:Schemes:Resources:NameClaim"] = "preferred_username",
				["Auth:Schemes:Resources:AllowedNamespaces:0"] = "fortnite.oplog",
				// both namespaces exist; access is decided by the policies above, not these legacy entries (no actions)
				["Namespaces:Policies:fortnite.oplog:Acls:0:Claims:0"] = "*",
				["Namespaces:Policies:secret.oplog:Acls:0:Claims:0"] = "*",
			};
			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(settings)
				.Build();
			Logger logger = new LoggerConfiguration().ReadFrom.Configuration(configuration).CreateLogger();

			IHost host = TrackHost(new HostBuilder()
				.ConfigureWebHost(webHostBuilder =>
				{
					webHostBuilder.UseTestServer()
						.UseConfiguration(configuration)
						.UseEnvironment("Testing")
						.ConfigureServices(collection => collection.AddSerilog(logger, dispose: true))
						.UseStartup<JupiterStartup>()
						.ConfigureTestServices(services =>
						{
							services.PostConfigure<AuthSettings>(auth =>
							{
								auth.Policies = policies;
								auth.UseLegacyConfiguration = false;
							});
							// each issuer's discovery document and keys, served in process
							services.Configure<JwtBearerOptions>("Person", o => o.BackchannelHttpHandler = new Discovery(PersonIssuer, _personKey));
							services.Configure<JwtBearerOptions>("Workload", o => o.BackchannelHttpHandler = new Discovery(WorkloadIssuer, _workloadKey));
							services.Configure<JwtBearerOptions>("Resources", o => o.BackchannelHttpHandler = new Discovery(ResourceAuthority, _resourceKey));
						});
				}).Build());
			await host.StartAsync();
			_host = host;
			return host.GetTestServer().CreateClient();
		}

		IHost? _host;

		async Task<string?> UserNameAsync(string scheme, string token)
		{
			using IServiceScope scope = _host!.Services.CreateScope();
			DefaultHttpContext context = new() { RequestServices = scope.ServiceProvider };
			context.Request.Headers.Authorization = "Bearer " + token;
			AuthenticateResult result = await context.AuthenticateAsync(scheme);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);
			return result.Principal!.Identity?.Name;
		}

		[TestMethod]
		public async Task ResourceTokenUserNameComesFromTheSchemesNameClaimAsync()
		{
			await StartAsync(ResourceRules());
			string token = ResourceToken(ResourceIssuerName, ResourceAudience, _resourceKey, "a-person-id",
				new[] { (FortniteResource, new[] { "reader" }) },
				new Dictionary<string, object> { ["preferred_username"] = "a.person" });
			Assert.AreEqual("a.person", await UserNameAsync("Resources", token));
		}

		[TestMethod]
		public async Task SchemeWithoutNameClaimKeepsTheDefaultUserNameAsync()
		{
			await StartAsync(ResourceRules());
			string token = Token(PersonIssuer, _personKey, "a.person", s_readers);
			Assert.IsNull(await UserNameAsync("Person", token));
		}

		static string Token(string issuer, RSA key, string subject, params string[] groups)
		{
			DateTime now = DateTime.UtcNow;
			JwtSecurityToken token = new(issuer, Audience,
				new[] { new Claim("sub", subject) }.Concat(groups.Select(g => new Claim("groups", g))),
				now.AddMinutes(-1), now.AddMinutes(10),
				new SigningCredentials(new RsaSecurityKey(key) { KeyId = "k" }, SecurityAlgorithms.RsaSha256));
			return new JwtSecurityTokenHandler().WriteToken(token);
		}

		// A token as a resource issuer mints it: t "z" with resources when narrowed, t "n" without. extra adds any other top-level claims.
		static string ResourceToken(string issuer, string audience, RSA key, string subject, (string Resource, string[] Permissions)[] resources, Dictionary<string, object>? extra = null)
		{
			long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
			JwtPayload payload = new()
			{
				["iss"] = issuer,
				["aud"] = audience,
				["sub"] = subject,
				["t"] = resources.Length == 0 ? "n" : "z",
				["is_service_account"] = false,
				["act"] = new Dictionary<string, object> { ["sub"] = "run-123" },
				["nbf"] = now - 60,
				["exp"] = now + 600,
			};
			if (resources.Length != 0)
			{
				payload["resources"] = resources.Select(r => new Dictionary<string, object> { ["resource_id"] = r.Resource, ["permission"] = r.Permissions }).ToArray();
			}
			foreach (KeyValuePair<string, object> claim in extra ?? new())
			{
				payload[claim.Key] = claim.Value;
			}
			JwtHeader header = new(new SigningCredentials(new RsaSecurityKey(key) { KeyId = "k" }, SecurityAlgorithms.RsaSha256));
			return new JwtSecurityTokenHandler().WriteToken(new JwtSecurityToken(header, payload));
		}

		static async Task<HttpStatusCode> ReadAsync(HttpClient client, string? token, string ns)
		{
			using HttpRequestMessage request = new(HttpMethod.Get, $"api/v2/builds/{ns}/{Bucket}/{"0123456789abcdef01234567"}");
			if (token != null)
			{
				request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", token);
			}
			using HttpResponseMessage response = await client.SendAsync(request);
			if (response.StatusCode == HttpStatusCode.InternalServerError)
			{
				Console.WriteLine("BODY " + (await response.Content.ReadAsStringAsync())[..Math.Min(600, (int)(response.Content.Headers.ContentLength ?? 600))]);
			}
			return response.StatusCode;
		}

		static async Task<HttpStatusCode> WriteAsync(HttpClient client, string? token, string ns)
		{
			using HttpRequestMessage request = new(HttpMethod.Put, $"api/v2/builds/{ns}/{Bucket}/{"0123456789abcdef01234567"}")
			{
				Content = new ByteArrayContent(Encoding.UTF8.GetBytes("{}")),
			};
			request.Content.Headers.ContentType = new MediaTypeHeaderValue("application/json");
			if (token != null)
			{
				request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", token);
			}
			using HttpResponseMessage response = await client.SendAsync(request);
			return response.StatusCode;
		}

		// Allowed means the access check passed and the route answered on its own terms: 404 no such build, 400 an empty body.
		// Refused is 403 (or 401 with no trusted token). Anything else is a broken test setup, not an answer.
		static bool Allowed(HttpStatusCode status) => status switch
		{
			HttpStatusCode.OK or HttpStatusCode.NotFound or HttpStatusCode.BadRequest => true,
			HttpStatusCode.Forbidden or HttpStatusCode.Unauthorized => false,
			_ => throw new AssertFailedException($"unexpected answer {(int)status} {status}"),
		};

		static void Row(string who, string what, HttpStatusCode status) => Console.WriteLine($"PROOF | {who,-34} | {what,-28} | {(int)status} {status}");

		[TestMethod]
		public async Task TodaysRulesLetAReaderWriteAsync()
		{
			HttpClient client = await StartAsync(TodaysRules());
			string reader = Token(PersonIssuer, _personKey, "machine-with-shared-secret", s_readers);
			HttpStatusCode read = await ReadAsync(client, reader, "fortnite.oplog");
			HttpStatusCode write = await WriteAsync(client, reader, "fortnite.oplog");
			Row("today: reader groups (Okta)", "read fortnite.oplog", read);
			Row("today: reader groups (Okta)", "write fortnite.oplog", write);
			Assert.IsTrue(Allowed(read));
			Assert.IsTrue(Allowed(write), "today any holder of the reader groups may also write");
		}

		[TestMethod]
		public async Task SplitRulesKeepReadersFromWritingAsync()
		{
			HttpClient client = await StartAsync(SplitRules());
			string person = Token(PersonIssuer, _personKey, "a.person", s_readers);
			string buildFarm = Token(PersonIssuer, _personKey, "build-farm", WriterGroup);
			string noGroups = Token(PersonIssuer, _personKey, "someone-else");

			(string Who, string What, HttpStatusCode Status, bool Expected)[] rows =
			{
				("person, reader groups (Okta)", "read fortnite.oplog", await ReadAsync(client, person, "fortnite.oplog"), true),
				("person, reader groups (Okta)", "write fortnite.oplog", await WriteAsync(client, person, "fortnite.oplog"), false),
				("build farm, writer group (Okta)", "write fortnite.oplog", await WriteAsync(client, buildFarm, "fortnite.oplog"), true),
				("person, no storage groups (Okta)", "read fortnite.oplog", await ReadAsync(client, noGroups, "fortnite.oplog"), false),
			};
			foreach ((string who, string what, HttpStatusCode status, bool expected) in rows)
			{
				Row(who, what, status);
				Assert.AreEqual(expected, Allowed(status), $"{who}: {what} answered {status}");
			}
		}

		[TestMethod]
		public async Task AWorkloadIssuersGroupsCountOnlyInItsNamespacesAsync()
		{
			HttpClient client = await StartAsync(SplitRules());
			// the same reader groups, from each issuer
			string person = Token(PersonIssuer, _personKey, "a.person", s_readers);
			string workload = Token(WorkloadIssuer, _workloadKey, "a.build.service", s_readers);
			string workloadWriter = Token(WorkloadIssuer, _workloadKey, "some.service", WriterGroup);

			(string Who, string What, HttpStatusCode Status, bool Expected)[] rows =
			{
				("workload, reader groups (broker)", "read fortnite.oplog", await ReadAsync(client, workload, "fortnite.oplog"), true),
				("workload, reader groups (broker)", "write fortnite.oplog", await WriteAsync(client, workload, "fortnite.oplog"), false),
				("workload, reader groups (broker)", "read secret.oplog", await ReadAsync(client, workload, "secret.oplog"), false),
				("workload, writer group (broker)", "write secret.oplog", await WriteAsync(client, workloadWriter, "secret.oplog"), false),
				("person, reader groups (Okta)", "read secret.oplog", await ReadAsync(client, person, "secret.oplog"), true),
			};
			foreach ((string who, string what, HttpStatusCode status, bool expected) in rows)
			{
				Row(who, what, status);
				Assert.AreEqual(expected, Allowed(status), $"{who}: {what} answered {status}");
			}
		}

		[TestMethod]
		public async Task UntrustedTokensAreRefusedAsync()
		{
			HttpClient client = await StartAsync(SplitRules());
			string stranger = Token("https://stranger.test", _strangerKey, "x", s_readers);
			string forged = Token(WorkloadIssuer, _strangerKey, "x", s_readers);
			(string Who, HttpStatusCode Status)[] rows =
			{
				("no token", await ReadAsync(client, null, "fortnite.oplog")),
				("untrusted issuer, reader groups", await ReadAsync(client, stranger, "fortnite.oplog")),
				("broker issuer, wrong signing key", await ReadAsync(client, forged, "fortnite.oplog")),
			};
			foreach ((string who, HttpStatusCode status) in rows)
			{
				Row(who, "read fortnite.oplog", status);
				Assert.AreEqual(HttpStatusCode.Unauthorized, status, who);
			}
		}

		[TestMethod]
		public async Task ResourcePermissionsDecideAccessAsync()
		{
			HttpClient client = await StartAsync(ResourceRules());
			(string, string[])[] reader = { (FortniteResource, new[] { "reader" }) };
			string personReader = ResourceToken(ResourceIssuerName, ResourceAudience, _resourceKey, "a.person", reader);
			string writer = ResourceToken(ResourceIssuerName, ResourceAudience, _resourceKey, "build-farm", new[] { (FortniteResource, new[] { "writer", "reader" }) });
			string viaUrlIssuer = ResourceToken(ResourceAuthority, ResourceAudience, _resourceKey, "a.person", reader);
			string plain = ResourceToken(ResourceIssuerName, ResourceAudience, _resourceKey, "a.person", Array.Empty<(string, string[])>());
			string forged = ResourceToken(ResourceIssuerName, ResourceAudience, _resourceKey, "a.person", Array.Empty<(string, string[])>(),
				new() { [ResourcePermissionClaims.ResourcePermissionClaim] = $"{FortniteResource}#writer" });
			string otherResource = ResourceToken(ResourceIssuerName, ResourceAudience, _resourceKey, "a.person", new[] { ("repo-0123", new[] { "owner", "reader" }) });
			string secretReader = ResourceToken(ResourceIssuerName, ResourceAudience, _resourceKey, "a.person", new[] { (SecretResource, new[] { "reader" }) });
			// the setting is per scheme and off by default: an Okta token's resources claim means nothing
			string oktaWithResources = ResourceToken(PersonIssuer, Audience, _personKey, "a.person", new[] { (FortniteResource, new[] { "writer", "reader" }) });

			(string Who, string What, HttpStatusCode Status, bool Expected)[] rows =
			{
				("narrowed, reader on fortnite", "read fortnite.oplog", await ReadAsync(client, personReader, "fortnite.oplog"), true),
				("narrowed, reader on fortnite", "write fortnite.oplog", await WriteAsync(client, personReader, "fortnite.oplog"), false),
				("narrowed, writer on fortnite", "write fortnite.oplog", await WriteAsync(client, writer, "fortnite.oplog"), true),
				("resource issuer (iss = its url)", "read fortnite.oplog", await ReadAsync(client, viaUrlIssuer, "fortnite.oplog"), true),
				("narrowed, not narrowed (t n)", "read fortnite.oplog", await ReadAsync(client, plain, "fortnite.oplog"), false),
				("narrowed, own resource-permission", "write fortnite.oplog", await WriteAsync(client, forged, "fortnite.oplog"), false),
				("narrowed to another resource", "read fortnite.oplog", await ReadAsync(client, otherResource, "fortnite.oplog"), false),
				("narrowed, reader on secret", "read secret.oplog", await ReadAsync(client, secretReader, "secret.oplog"), false),
				("Okta token with resources claim", "write fortnite.oplog", await WriteAsync(client, oktaWithResources, "fortnite.oplog"), false),
			};
			foreach ((string who, string what, HttpStatusCode status, bool expected) in rows)
			{
				Row(who, what, status);
				Assert.AreEqual(expected, Allowed(status), $"{who}: {what} answered {status}");
			}
		}

		[TestMethod]
		public async Task ResourceTokensFromAnUntrustedKeyOrAudienceAreRefusedAsync()
		{
			HttpClient client = await StartAsync(ResourceRules());
			(string, string[])[] reader = { (FortniteResource, new[] { "reader" }) };
			(string Who, HttpStatusCode Status)[] rows =
			{
				("resource issuer name, wrong signing key", await ReadAsync(client, ResourceToken(ResourceIssuerName, ResourceAudience, _strangerKey, "x", reader), "fortnite.oplog")),
				("resource issuer name, wrong audience", await ReadAsync(client, ResourceToken(ResourceIssuerName, "elsewhere", _resourceKey, "x", reader), "fortnite.oplog")),
			};
			foreach ((string who, HttpStatusCode status) in rows)
			{
				Row(who, "read fortnite.oplog", status);
				Assert.AreEqual(HttpStatusCode.Unauthorized, status, who);
			}
		}

		[TestCleanup]
		public void DisposeKeys()
		{
			_personKey.Dispose();
			_workloadKey.Dispose();
			_strangerKey.Dispose();
			_resourceKey.Dispose();
		}

		/// <summary>An issuer's discovery document and signing keys.</summary>
		sealed class Discovery : HttpMessageHandler
		{
			readonly string _issuer;
			readonly string _keys;

			public Discovery(string issuer, RSA rsa)
			{
				_issuer = issuer;
				RSAParameters p = rsa.ExportParameters(false);
				_keys = JsonSerializer.Serialize(new { keys = new[] { new { kty = "RSA", kid = "k", use = "sig", alg = "RS256", n = Base64UrlEncoder.Encode(p.Modulus!), e = Base64UrlEncoder.Encode(p.Exponent!) } } });
			}

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				string path = request.RequestUri!.AbsolutePath;
				string body = path.EndsWith("/.well-known/openid-configuration", StringComparison.Ordinal)
					? JsonSerializer.Serialize(new Dictionary<string, object>
					{
						["issuer"] = _issuer,
						["jwks_uri"] = _issuer + "/keys",
						["id_token_signing_alg_values_supported"] = new[] { "RS256" },
					})
					: _keys;
				return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent(body, Encoding.UTF8, "application/json") });
			}
		}
	}
}
