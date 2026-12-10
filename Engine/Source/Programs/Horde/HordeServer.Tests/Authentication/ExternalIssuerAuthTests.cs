// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IdentityModel.Tokens.Jwt;
using System.Linq;
using System.Security.Claims;
using System.Security.Cryptography;
using System.Text;
using System.Text.Encodings.Web;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde.Acls;
using EpicGames.Horde.Users;
using HordeServer.Acls;
using HordeServer.Authentication;
using HordeServer.Configuration;
using HordeServer.Plugins;
using HordeServer.Server;
using HordeServer.ServiceAccounts;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Authentication;
using Microsoft.AspNetCore.Authentication.JwtBearer;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.IdentityModel.Protocols;
using Microsoft.IdentityModel.Protocols.OpenIdConnect;
using Microsoft.IdentityModel.Tokens;
using Microsoft.Net.Http.Headers;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace HordeServer.Tests.Authentication
{
	[TestClass]
	public sealed class ExternalIssuerAuthTests : IDisposable
	{
		const string Issuer = "https://auth.example.com";
		const string Audience = "horde";

		static readonly UserId s_userId = UserId.Parse("65d4f282ff286703e0609c01");

		readonly RSA _rsa = RSA.Create(2048);
		readonly RsaSecurityKey _signingKey;

		public ExternalIssuerAuthTests()
		{
			_signingKey = new RsaSecurityKey(_rsa) { KeyId = "test-key" };
		}

		public void Dispose()
		{
			_rsa.Dispose();
		}

		static ExternalIssuerConfig CreateIssuerConfig()
		{
			return new ExternalIssuerConfig
			{
				Name = "corp",
				Issuer = Issuer,
				Audience = Audience,
				RequiredClaims = new Dictionary<string, string> { ["is_bot"] = "true" },
				MaxTokenAge = TimeSpan.FromHours(8.0)
			};
		}

		// Subjects are unique per test, since the subject to user id cache is shared
		static string NewSubject() => $"team.bot-{Guid.NewGuid():N}";

		string CreateToken(string subject, string issuer = Issuer, string audience = Audience, DateTime? issuedAt = null, DateTime? expires = null, bool isServiceAccount = true, IEnumerable<Claim>? extraClaims = null, SigningCredentials? signingCredentials = null)
		{
			DateTime iat = issuedAt ?? DateTime.UtcNow.AddMinutes(-1.0);
			List<Claim> claims =
			[
				new Claim(JwtRegisteredClaimNames.Sub, subject),
				new Claim(JwtRegisteredClaimNames.Iat, EpochTime.GetIntDate(iat).ToString(), ClaimValueTypes.Integer64),
				new Claim("name", subject),
				new Claim("is_bot", isServiceAccount ? "true" : "false", ClaimValueTypes.Boolean),
			];
			if (extraClaims != null)
			{
				claims.AddRange(extraClaims);
			}

			JwtSecurityToken token = new JwtSecurityToken(issuer, audience, claims, iat, expires ?? DateTime.UtcNow.AddHours(1.0), signingCredentials ?? new SigningCredentials(_signingKey, SecurityAlgorithms.RsaSha256));
			return new JwtSecurityTokenHandler().WriteToken(token);
		}

		static IUser CreateUser(string login)
		{
			Mock<IUser> user = new Mock<IUser>();
			user.SetupGet(x => x.Id).Returns(s_userId);
			user.SetupGet(x => x.Login).Returns(login);
			return user.Object;
		}

		async Task<AuthenticateResult> AuthenticateAsync(string? authorization, ExternalIssuerConfig? config = null, GlobalConfig? globalConfig = null, SecurityKey? extraTrustedKey = null, Mock<IUserCollection>? userCollection = null)
		{
			config ??= CreateIssuerConfig();

			JwtBearerOptions options = new JwtBearerOptions();
			new ExternalIssuerAuthHandler(config, requireHttpsMetadata: false).ConfigureOptions(options);

			// Supply the signing keys directly rather than through the discovery document. Outside of DI, the post-configure
			// step that wraps options.Configuration in a configuration manager does not run, so do it here.
			OpenIdConnectConfiguration configuration = new OpenIdConnectConfiguration { Issuer = config.Issuer };
			configuration.SigningKeys.Add(_signingKey);
			if (extraTrustedKey != null)
			{
				configuration.SigningKeys.Add(extraTrustedKey);
			}
			options.Configuration = configuration;
			options.ConfigurationManager = new StaticConfigurationManager<OpenIdConnectConfiguration>(configuration);

			if (userCollection == null)
			{
				// The user collection returns the login the user was first created with
				userCollection = new Mock<IUserCollection>();
				userCollection.Setup(x => x.FindOrAddUserByLoginAsync(It.IsAny<string>(), It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<CancellationToken>())).ReturnsAsync((string login, string? name, string? email, CancellationToken cancellationToken) => CreateUser(login));
			}

			if (globalConfig == null)
			{
				globalConfig = new GlobalConfig();
				globalConfig.PostLoad(new ServerSettings(), [], []);
			}

			ServiceCollection services = new ServiceCollection();
			services.AddSingleton(userCollection.Object);
			services.AddSingleton<IOptionsMonitor<GlobalConfig>>(new TestOptionsMonitor<GlobalConfig>(globalConfig));

			DefaultHttpContext httpContext = new DefaultHttpContext();
			httpContext.RequestServices = services.BuildServiceProvider();
			if (authorization != null)
			{
				httpContext.Request.Headers[HeaderNames.Authorization] = authorization;
			}

			JwtBearerHandler handler = new JwtBearerHandler(new TestOptionsMonitor<JwtBearerOptions>(options), NullLoggerFactory.Instance, UrlEncoder.Default);
			await handler.InitializeAsync(new AuthenticationScheme(config.AuthenticationScheme, null, typeof(JwtBearerHandler)), httpContext);
			return await handler.AuthenticateAsync();
		}

		static GlobalConfig CreateGlobalConfig(List<ExternalRoleConfig> roles, ServerSettings? serverSettings = null)
		{
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.ExternalRoles = roles;
			globalConfig.PostLoad(serverSettings ?? new ServerSettings(), Array.Empty<ILoadedPlugin>(), Array.Empty<IDefaultAclModifier>());
			return globalConfig;
		}

		static void AssertFailed(AuthenticateResult result, string expectedMessage)
		{
			Assert.IsFalse(result.Succeeded);
			Assert.IsFalse(result.None);
			StringAssert.Contains(result.Failure!.Message, expectedMessage, StringComparison.Ordinal);
		}

		[TestMethod]
		public async Task ValidTokenAsync()
		{
			string subject = NewSubject();
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(subject)}");
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);

			ClaimsPrincipal principal = result.Principal!;
			Assert.AreEqual($"corp:{subject}", principal.FindFirst(ClaimTypes.Name)!.Value);
			Assert.AreEqual($"corp:{subject}", principal.FindFirst(HordeClaimTypes.User)!.Value);
			Assert.AreEqual($"corp:{subject}", principal.FindFirst(HordeClaimTypes.ExternalSubject)!.Value);
			Assert.AreEqual(s_userId.ToString(), principal.FindFirst(HordeClaimTypes.UserId)!.Value);
			Assert.AreEqual(HordeClaimTypes.CurrentVersion, principal.FindFirst(HordeClaimTypes.Version)!.Value);
			Assert.IsNull(principal.FindFirst(HordeClaimTypes.ExternalRole));
		}

		[TestMethod]
		public async Task AuthenticatedPrincipalIsRecognisedAsAServiceAccountAsync()
		{
			// The on-behalf-of header is only honoured for a principal that an external issuer authenticated, which is told by the
			// authentication type that the handler gives the identity
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject())}");
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);

			ClaimsPrincipal? serviceAccount = OnBehalfOf.FindServiceAccount(result.Principal!);
			Assert.IsNotNull(serviceAccount);
			Assert.AreEqual(s_userId, serviceAccount.GetUserId());
		}

		[TestMethod]
		public async Task TokenClaimsAreNotCopiedAsync()
		{
			// Claims in the token must never reach the principal, or an issuer could grant itself ACL claims
			Claim[] extraClaims =
			[
				new Claim("role", "app-horde-admins"),
				new Claim(ClaimTypes.Role, "app-horde-admins"),
				new Claim("groups", "app-horde-admins"),
				new Claim(HordeClaimTypes.Role, "admin"),
			];
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), extraClaims: extraClaims)}");
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);

			ClaimsPrincipal principal = result.Principal!;
			Assert.IsFalse(principal.HasAdminClaim());
			Assert.IsFalse(principal.Claims.Any(x => x.Value == "app-horde-admins"));
			Assert.AreEqual(5, principal.Claims.Count());
		}

		[TestMethod]
		public async Task ExternalRolesAsync()
		{
			string subject = NewSubject();
			GlobalConfig globalConfig = CreateGlobalConfig(
			[
				new ExternalRoleConfig { Id = "build-automation", Owner = "Build Team", Members = [$"corp:{subject}"], Claims = [new AclClaimConfig("migrated-claim", "migrated-value")] },
				new ExternalRoleConfig { Id = "other-role", Owner = "Someone", Members = ["corp:team.bot-other"] },
			]);

			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(subject)}", globalConfig: globalConfig);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);

			ClaimsPrincipal principal = result.Principal!;
			CollectionAssert.AreEqual(new[] { "build-automation" }, principal.FindAll(HordeClaimTypes.ExternalRole).Select(x => x.Value).ToArray());
			Assert.IsTrue(principal.HasClaim("migrated-claim", "migrated-value"));
		}

		[TestMethod]
		public async Task OtherIssuerIsIgnoredAsync()
		{
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), issuer: "https://other.example.com")}");
			Assert.IsTrue(result.None);

			result = await AuthenticateAsync(null);
			Assert.IsTrue(result.None);

			result = await AuthenticateAsync("Bearer not-a-jwt");
			Assert.IsTrue(result.None);
		}

		[TestMethod]
		public async Task ExistingCredentialsAreIgnoredAsync()
		{
			// A V1 service account sends "Authorization: ServiceAccount <token>", and tokens that Horde mints itself are
			// "Bearer" JWTs with the server's own issuer. Neither may be claimed, or failed, by an external issuer scheme, or
			// they would stop reaching the handlers that own them.
			Mock<IUserCollection> userCollection = new Mock<IUserCollection>();

			AuthenticateResult result = await AuthenticateAsync("ServiceAccount 0123456789abcdef0123456789abcdef", userCollection: userCollection);
			Assert.IsTrue(result.None);

			result = await AuthenticateAsync("serviceaccount 0123456789abcdef", userCollection: userCollection);
			Assert.IsTrue(result.None);

			result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), issuer: "https://horde.example.com/")}", userCollection: userCollection);
			Assert.IsTrue(result.None);

			userCollection.Verify(x => x.FindOrAddUserByLoginAsync(It.IsAny<string>(), It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		public async Task WrongAudienceAsync()
		{
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), audience: "other-service")}");
			AssertFailed(result, "IDX10214"); // Audience validation failed
		}

		[TestMethod]
		public async Task ExpiredTokenAsync()
		{
			DateTime issuedAt = DateTime.UtcNow.AddHours(-2.0);
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), issuedAt: issuedAt, expires: DateTime.UtcNow.AddHours(-1.0))}");
			AssertFailed(result, "IDX10223"); // Lifetime validation failed
		}

		[TestMethod]
		public async Task MaxTokenAgeAsync()
		{
			// Still within its expiry time, but issued longer ago than MaxTokenAge
			ExternalIssuerConfig config = CreateIssuerConfig();
			config.MaxTokenAge = TimeSpan.FromHours(1.0);

			string token = CreateToken(NewSubject(), issuedAt: DateTime.UtcNow.AddHours(-2.0), expires: DateTime.UtcNow.AddHours(100.0));
			AuthenticateResult result = await AuthenticateAsync($"Bearer {token}", config);
			AssertFailed(result, "issued more than");
		}

		[TestMethod]
		public async Task RequiredClaimAsync()
		{
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), isServiceAccount: false)}");
			AssertFailed(result, "required claim is_bot=true");
		}

		[TestMethod]
		public async Task UntrustedSigningKeyAsync()
		{
			using RSA otherRsa = RSA.Create(2048);
			SigningCredentials credentials = new SigningCredentials(new RsaSecurityKey(otherRsa) { KeyId = "other-key" }, SecurityAlgorithms.RsaSha256);

			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), signingCredentials: credentials)}");
			AssertFailed(result, "IDX10503"); // Signature validation failed
		}

		[TestMethod]
		public async Task OnlyRs256IsAcceptedAsync()
		{
			// Signed with a key the handler trusts, but with HS256
			SymmetricSecurityKey symmetricKey = new SymmetricSecurityKey(Encoding.UTF8.GetBytes("0123456789abcdef0123456789abcdef0123456789abcdef")) { KeyId = "hmac-key" };
			SigningCredentials credentials = new SigningCredentials(symmetricKey, SecurityAlgorithms.HmacSha256);

			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), signingCredentials: credentials)}", extraTrustedKey: symmetricKey);
			AssertFailed(result, "not RS256");
		}

		[TestMethod]
		public void CheckTokenWithoutIssuedAt()
		{
			ExternalIssuerConfig config = CreateIssuerConfig();
			JwtSecurityToken token = new JwtSecurityToken(Issuer, Audience, [new Claim(JwtRegisteredClaimNames.Sub, "org.svc"), new Claim("is_bot", "true")]);
			Assert.IsNotNull(ExternalIssuerAuthHandler.CheckToken(token, config, DateTime.UtcNow));

			config.MaxTokenAge = null;
			Assert.IsNull(ExternalIssuerAuthHandler.CheckToken(token, config, DateTime.UtcNow));
		}

		[TestMethod]
		public async Task SubjectsThatDifferOnlyInCaseAreNotTheSameUserAsync()
		{
			// The user collection finds logins without regard to case, and answers with the login the user was created with
			string subject = NewSubject();
			string variant = subject.Replace("bot-", "Bot-", StringComparison.Ordinal);
			Assert.AreNotEqual(subject, variant);
			Mock<IUserCollection> userCollection = new Mock<IUserCollection>();
			userCollection.Setup(x => x.FindUserByLoginAsync(It.IsAny<string>(), It.IsAny<CancellationToken>())).ReturnsAsync(CreateUser($"corp:{subject}"));

			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(variant)}", userCollection: userCollection);
			AssertFailed(result, "differs only in case");

			// Adding a user also updates the one it finds, so the rejected token must not have reached it
			userCollection.Verify(x => x.FindOrAddUserByLoginAsync(It.IsAny<string>(), It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);

			result = await AuthenticateAsync($"Bearer {CreateToken(subject)}", userCollection: userCollection);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);
		}

		[TestMethod]
		public async Task ConfiguredNameClaimsReplaceTheDefaultsAsync()
		{
			string subject = NewSubject();
			Mock<IUserCollection> userCollection = new Mock<IUserCollection>();
			userCollection.Setup(x => x.FindOrAddUserByLoginAsync(It.IsAny<string>(), It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<CancellationToken>())).ReturnsAsync((string login, string? name, string? email, CancellationToken cancellationToken) => CreateUser(login));
			Claim[] extra = [new Claim("preferred_username", "preferred"), new Claim("display", "from-display")];

			// With none configured, "name" comes first and is the subject in these tokens
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(subject, extraClaims: extra)}", userCollection: userCollection);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);
			userCollection.Verify(x => x.FindOrAddUserByLoginAsync(It.IsAny<string>(), subject, null, It.IsAny<CancellationToken>()), Times.Once);

			// Configured claims are used on their own, not added to the defaults
			ExternalIssuerConfig config = CreateIssuerConfig();
			config.NameClaims = ["display"];
			subject = NewSubject();
			result = await AuthenticateAsync($"Bearer {CreateToken(subject, extraClaims: extra)}", config, userCollection: userCollection);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);
			userCollection.Verify(x => x.FindOrAddUserByLoginAsync(It.IsAny<string>(), "from-display", null, It.IsAny<CancellationToken>()), Times.Once);
		}

		[TestMethod]
		public void ExternalRoleListsThatAreNullOrHaveEmptyEntriesAreHandled()
		{
			// A list written as null in the config file must not stop the server with a null reference
			CreateGlobalConfig([new ExternalRoleConfig { Id = "role", Owner = "Owner", Claims = null!, Members = null! }]);

			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([new ExternalRoleConfig { Id = "role", Owner = "Owner", Members = [""] }]));
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([new ExternalRoleConfig { Id = "role", Owner = "Owner", Claims = [new AclClaimConfig(null!, "value")] }]));

			// A claim without a value would fail when a member's identity is built, and so fail every request of that member
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([new ExternalRoleConfig { Id = "role", Owner = "Owner", Claims = [new AclClaimConfig("type", null!)] }]));
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([new ExternalRoleConfig { Id = "role", Owner = "Owner", Claims = [null!] }]));
		}

		[TestMethod]
		public async Task AMalformedTokenIsNotClaimedAsync()
		{
			// A JWT shape with a header or payload that is not JSON must not escape the pre-filter as an exception
			string notJson = Convert.ToBase64String(Encoding.UTF8.GetBytes("not json")).TrimEnd('=').Replace('+', '-').Replace('/', '_');
			Assert.IsNull(ExternalIssuerAuthHandler.TryReadIssuer($"{notJson}.{notJson}.{notJson}"));

			AuthenticateResult result = await AuthenticateAsync($"Bearer {notJson}.{notJson}.{notJson}");
			Assert.IsTrue(result.None);
		}

		[TestMethod]
		public void AnEntryForAnyExternalSubjectCannotGrantAReservedAction()
		{
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:svc.listed"] };

			// A subject that no role lists is still authenticated, and still carries these claims
			AclEntryConfig unlisted = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalSubject, "corp:svc.unlisted"), [ServerAclAction.IssueBearerToken]);
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], unlisted));

			// So does every principal
			AclEntryConfig everyone = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.Version, HordeClaimTypes.CurrentVersion), [ServerAclAction.IssueBearerToken]);
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], everyone));

			// Entries that grant other actions are fine
			CreateGlobalConfigWithAcl([role], new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalSubject, "corp:svc.unlisted"), [ViewAction]));
		}

		[TestMethod]
		public void AnEntryForAnUnlistedSubjectThroughItsUserOrNameClaimCannotGrantAReservedAction()
		{
			// An unlisted subject still authenticates, and its user and name claims are its subject, which starts with the issuer prefix
			ServerSettings serverSettings = new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] };
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:svc.listed"] };
			foreach (string type in new[] { HordeClaimTypes.User, ClaimTypes.Name, HordeClaimTypes.ExternalSubject })
			{
				AclEntryConfig entry = new AclEntryConfig(new AclClaimConfig(type, "corp:svc.unlisted"), [AdminAclAction.AdminWrite]);
				Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl(serverSettings, [role], entry), type);
			}

			// Other users, and other actions, are not affected
			CreateGlobalConfigWithAcl(serverSettings, [role], new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.User, "someone.else"), [AdminAclAction.AdminWrite]));
			CreateGlobalConfigWithAcl(serverSettings, [role], new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.User, "corp:svc.unlisted"), [ViewAction]));
		}

		[TestMethod]
		public void AnExternalRoleCannotUseTheDefaultReadProfile()
		{
			// The built-in default-read profile includes IssueBearerToken, so an entry that uses it for an external role would grant it
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:svc.bot"] };
			AclEntryConfig entry = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, "bots"), null, [new AclProfileId("default-read")]);
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], entry));
		}

		[TestMethod]
		public void CheckTokenWithAnIssuedAtThatIsNotANumber()
		{
			ExternalIssuerConfig config = CreateIssuerConfig();
			JwtSecurityToken token = new JwtSecurityToken(Issuer, Audience, [new Claim(JwtRegisteredClaimNames.Sub, "org.svc"), new Claim("is_bot", "true"), new Claim(JwtRegisteredClaimNames.Iat, "yesterday")]);

			// IdentityModel reads it as the minimum date, so the token is refused as too old, and nothing is thrown
			Assert.IsNotNull(ExternalIssuerAuthHandler.CheckToken(token, config, DateTime.UtcNow));
		}

		[TestMethod]
		public void CheckTokenIssuedInTheFuture()
		{
			ExternalIssuerConfig config = CreateIssuerConfig();
			DateTime now = DateTime.UtcNow;
			Claim[] claims = [new Claim(JwtRegisteredClaimNames.Sub, "org.svc"), new Claim("is_bot", "true"), new Claim(JwtRegisteredClaimNames.Iat, EpochTime.GetIntDate(now.AddHours(5.0)).ToString(), ClaimValueTypes.Integer64)];
			JwtSecurityToken token = new JwtSecurityToken(Issuer, Audience, claims);

			// A negative age would otherwise pass the maximum age check
			StringAssert.Contains(ExternalIssuerAuthHandler.CheckToken(token, config, now), "in the future", StringComparison.Ordinal);

			// Inside the clock skew is fine
			claims[2] = new Claim(JwtRegisteredClaimNames.Iat, EpochTime.GetIntDate(now.AddSeconds(30.0)).ToString(), ClaimValueTypes.Integer64);
			Assert.IsNull(ExternalIssuerAuthHandler.CheckToken(new JwtSecurityToken(Issuer, Audience, claims), config, now));
		}

		sealed class TestAclModifier : IDefaultAclModifier
		{
			// The same shape as the built-in roles that plugins add: a role claim that grants actions in every scope
			public void Apply(DefaultAclBuilder builder)
			{
				builder.AddCustomRole(HordeClaims.ConfigureProjectsClaim, [new AclAction("CreateProject"), new AclAction("UpdateProject"), new AclAction("ViewProject")]);
				builder.AddCustomRole(new AclClaimConfig(ClaimTypes.Role, "internal:AgentRegistration"), [new AclAction("CreateAgent"), new AclAction("CreateSession")]);
				builder.AddCustomRole(new AclClaimConfig(HordeClaimTypes.Role, "viewer"), [new AclAction("ViewProject")]);
			}
		}

		[TestMethod]
		public void ExternalRoleCannotConferABuiltInRoleThatGrantsAReservedAction()
		{
			static GlobalConfig Load(AclClaimConfig conferred)
			{
				GlobalConfig globalConfig = new GlobalConfig();
				globalConfig.ExternalRoles = [new ExternalRoleConfig { Id = "role", Owner = "Owner", Members = ["corp:svc"], Claims = [conferred] }];
				globalConfig.PostLoad(new ServerSettings(), Array.Empty<ILoadedPlugin>(), [new TestAclModifier()]);
				return globalConfig;
			}

			// The role claim is allowed in general, so what matters is what the default ACL gives it
			Assert.ThrowsExactly<InvalidOperationException>(() => Load(HordeClaims.ConfigureProjectsClaim));
			Assert.ThrowsExactly<InvalidOperationException>(() => Load(new AclClaimConfig(ClaimTypes.Role, "internal:AgentRegistration")));
			Load(new AclClaimConfig(HordeClaimTypes.Role, "viewer"));
		}

		[TestMethod]
		public async Task ExternalRoleIsConstrainedByAclAsync()
		{
			// A role holder gets exactly the actions its ACL entry grants, and nothing else
			string subject = NewSubject();
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.ExternalRoles = [new ExternalRoleConfig { Id = "viewers", Owner = "Build team", Members = [$"corp:{subject}"] }];
			globalConfig.Acl.Entries = [new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, "viewers"), [ServiceAccountAclAction.ViewAccount])];
			globalConfig.PostLoad(new ServerSettings(), [], []);

			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(subject)}", globalConfig: globalConfig);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);

			Assert.IsTrue(globalConfig.Authorize(ServiceAccountAclAction.ViewAccount, result.Principal!));
			Assert.IsFalse(globalConfig.Authorize(ServiceAccountAclAction.CreateAccount, result.Principal!));
			Assert.IsFalse(globalConfig.Authorize(AdminAclAction.AdminWrite, result.Principal!));
		}

		[TestMethod]
		public void ExternalRoleCannotGrantAdmin()
		{
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "role", Owner = "Owner", Claims = [HordeClaims.AdminClaim] };
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([role]));

			// Claim types match case-insensitively when authorizing, so the check must too
			role.Claims = [new AclClaimConfig(HordeClaims.AdminClaim.Type.ToUpperInvariant(), HordeClaims.AdminClaim.Value)];
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([role]));

			ServerSettings serverSettings = new ServerSettings { AdminClaimType = ClaimTypes.Role, AdminClaimValue = "app-horde-admins" };
			role.Claims = [new AclClaimConfig(ClaimTypes.Role, "app-horde-admins")];
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([role], serverSettings));

			role.Claims = [new AclClaimConfig(HordeClaimTypes.ExternalSubject, "corp:someone-else")];
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([role]));
		}

		[TestMethod]
		public void ExternalRoleValidation()
		{
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([new ExternalRoleConfig { Id = "", Owner = "Owner" }]));
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([new ExternalRoleConfig { Id = "role", Owner = "" }]));
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([new ExternalRoleConfig { Id = "role", Owner = "A" }, new ExternalRoleConfig { Id = "ROLE", Owner = "B" }]));
		}

		[TestMethod]
		public async Task TokenTypeIsRequiredWhenConfiguredAsync()
		{
			// A token the issuer minted for another service (token use "refresh") has the same subject, audience and bot flag,
			// so only a required claim tells it apart from the access token (token use "access") that Horde should accept
			ExternalIssuerConfig config = CreateIssuerConfig();
			config.RequiredClaims["token_use"] = "access";

			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), extraClaims: [new Claim("token_use", "refresh")])}", config);
			AssertFailed(result, "required claim token_use=access");

			result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject())}", config);
			AssertFailed(result, "required claim token_use=access");

			result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), extraClaims: [new Claim("token_use", "access")])}", config);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);
		}

		[TestMethod]
		public async Task SubjectPatternAsync()
		{
			ExternalIssuerConfig config = CreateIssuerConfig();
			config.SubjectPattern = @"acme\.[^.]+";

			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken($"acme.bot-{Guid.NewGuid():N}")}", config);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);

			// The org "acme.ops" starts with "acme." but is not the org "acme". No user may be created for it.
			Mock<IUserCollection> userCollection = new Mock<IUserCollection>();
			result = await AuthenticateAsync($"Bearer {CreateToken("acme.ops.bot")}", config, userCollection: userCollection);
			AssertFailed(result, "allowed subject pattern");
			result = await AuthenticateAsync($"Bearer {CreateToken("other.bot")}", config, userCollection: userCollection);
			AssertFailed(result, "allowed subject pattern");
			userCollection.Verify(x => x.FindOrAddUserByLoginAsync(It.IsAny<string>(), It.IsAny<string?>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		public void SubjectPatternMatchesTheWholeSubject()
		{
			ExternalIssuerConfig config = CreateIssuerConfig();
			Assert.IsTrue(config.IsSubjectAllowed("anything.at.all"));

			config.SubjectPattern = @"acme\.[^.]+";
			Assert.IsTrue(config.IsSubjectAllowed("acme.bot"));
			Assert.IsFalse(config.IsSubjectAllowed("acme.bot.extra"));
			Assert.IsFalse(config.IsSubjectAllowed("xacme.bot"));
			Assert.IsFalse(config.IsSubjectAllowed("acme."));
			Assert.IsFalse(config.IsSubjectAllowed("ACME.bot"));

			// The pattern is anchored with \z, not $, which would accept a trailing newline after a character class that excludes it
			config.SubjectPattern = @"acme\.[a-z]+";
			Assert.IsTrue(config.IsSubjectAllowed("acme.bot"));
			Assert.IsFalse(config.IsSubjectAllowed("acme.bot\n"));

			// Alternatives are still anchored as a group
			config = CreateIssuerConfig();
			config.SubjectPattern = "a|b";
			Assert.IsTrue(config.IsSubjectAllowed("a"));
			Assert.IsFalse(config.IsSubjectAllowed("ab"));
		}

		[TestMethod]
		public async Task ClockSkewIsOneMinuteAsync()
		{
			// Expired 30 seconds ago is inside the tolerance, 2 minutes ago is outside it
			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), issuedAt: DateTime.UtcNow.AddMinutes(-10.0), expires: DateTime.UtcNow.AddSeconds(-30.0))}");
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);

			result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), issuedAt: DateTime.UtcNow.AddMinutes(-10.0), expires: DateTime.UtcNow.AddMinutes(-2.0))}");
			AssertFailed(result, "IDX10223"); // Lifetime validation failed
		}

		static GlobalConfig CreateGlobalConfigWithAcl(List<ExternalRoleConfig> roles, params AclEntryConfig[] entries)
			=> CreateGlobalConfigWithAcl(new ServerSettings(), roles, entries);

		static GlobalConfig CreateGlobalConfigWithAcl(ServerSettings serverSettings, List<ExternalRoleConfig> roles, params AclEntryConfig[] entries)
		{
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.ExternalRoles = roles;
			globalConfig.Acl.Entries = entries.ToList();
			globalConfig.PostLoad(serverSettings, [], []);
			return globalConfig;
		}

		[TestMethod]
		public void ExternalRoleCannotBeGrantedReservedActions()
		{
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:team.bot-bot"] };

			// Directly, through the role's own claim
			AclAction[] reserved = [ServerAclAction.IssueBearerToken, ServerAclAction.IssueExtendedBearerToken, AdminAclAction.AdminRead, AdminAclAction.AdminWrite, ServiceAccountAclAction.CreateAccount, ServiceAccountAclAction.UpdateAccount, ServerAclAction.Impersonate];
			foreach (AclAction action in reserved)
			{
				AclEntryConfig entry = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, "bots"), [ViewAction, action]);
				Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], entry), action.Name);
			}

			// The claim type is matched case-insensitively, as it is when authorizing
			AclEntryConfig upperCaseType = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole.ToUpperInvariant(), "bots"), [ServerAclAction.IssueBearerToken]);
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], upperCaseType));
		}

		static AclAction ViewAction => ServiceAccountAclAction.ViewAccount;

		[TestMethod]
		public void EveryReservedActionIsRefusedAtTheRoot()
		{
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:team.bot-bot"] };
			foreach (AclAction action in ExternalRoleConfig.ReservedActions)
			{
				AclEntryConfig entry = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, "bots"), [action]);
				Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], entry), action.Name);
			}
		}

		[TestMethod]
		public void ExternalRoleCanOnlyConferClaimsThatAclEntriesMatch()
		{
			// Horde reads these directly, outside the ACL, so conferring them would let a role act as an agent, a lease or an account
			// (The issue tracker files external issues as the user in the external-issue-user claim, so a role could file them as anyone.)
			string[] refused = [HordeClaimTypes.Agent, HordeClaimTypes.AgentSessionId, HordeClaimTypes.Lease, HordeClaimTypes.AgentEnrollmentKey, HordeClaimTypes.AccountId, HordeClaimTypes.ReadNamespace, HordeClaimTypes.WriteNamespace, HordeClaimTypes.JobArtifacts, HordeClaimTypes.LeaseStream, HordeClaimTypes.Version, HordeClaimTypes.ExternalIssueUser];
			foreach (string type in refused)
			{
				ExternalRoleConfig role = new ExternalRoleConfig { Id = "role", Owner = "Owner", Claims = [new AclClaimConfig(type, "anything")] };
				Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfig([role]), type);
			}

			// The claims of a migrated service account are matched by ACL entries, and so are these
			string[] allowed = [HordeClaimTypes.Role, HordeClaimTypes.Group, HordeClaimTypes.PerforceUser, HordeClaimTypes.ServiceAccount, "migrated-claim"];
			foreach (string type in allowed)
			{
				CreateGlobalConfig([new ExternalRoleConfig { Id = "role", Owner = "Owner", Claims = [new AclClaimConfig(type, "anything")] }]);
			}
		}

		[TestMethod]
		public void ExternalRoleCannotBeGrantedReservedActionsThroughAConferredClaim()
		{
			// A role that confers an existing claim inherits everything that claim is granted, including token issuing
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "migrated", Owner = "Owner", Claims = [new AclClaimConfig(HordeClaimTypes.Role, "existing-role")] };
			AclEntryConfig existingRoleEntry = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.Role, "existing-role"), [ServerAclAction.IssueBearerToken]);
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], existingRoleEntry));

			// Conferring a claim that only has harmless actions is fine
			AclEntryConfig viewerEntry = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.Role, "existing-role"), [ViewAction]);
			CreateGlobalConfigWithAcl([role], viewerEntry);
		}

		[TestMethod]
		public void ExternalSubjectCannotBeGrantedReservedActionsByName()
		{
			// An ACL entry that names the user directly is matched by the identity claims every principal of that subject carries
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:team.bot-bot"] };
			foreach (string claimType in new[] { HordeClaimTypes.User, HordeClaimTypes.ExternalSubject, ClaimTypes.Name })
			{
				AclEntryConfig entry = new AclEntryConfig(new AclClaimConfig(claimType, "corp:team.bot-bot"), [AdminAclAction.AdminWrite]);
				Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], entry), claimType);
			}
		}

		[TestMethod]
		public void ReservedActionsHeldByOtherPrincipalsAreNotAffected()
		{
			// Existing people and roles keep their token actions. Only claims an external principal can carry are checked.
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:team.bot-bot"] };
			AclEntryConfig[] entries =
			[
				new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.User, "someone.else"), [ServerAclAction.IssueExtendedBearerToken]),
				new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.Role, "existing-role"), [ServerAclAction.IssueBearerToken]),
				new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, "another-role"), [ServerAclAction.IssueBearerToken]),
				new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, "bots"), [ViewAction]),
			];
			CreateGlobalConfigWithAcl([role], entries);
		}

		[TestMethod]
		public void ExternalRoleCanStartJobsOnBehalfOfAUser()
		{
			// Starting a job for a named user is not impersonation: the job is attributed to the user, and the service account's own
			// permissions still decide what may be started. The actions belong to the Build plugin, which this project does not
			// reference, so they are named here.
			ExternalRoleConfig role = new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:team.bot-bot"] };
			AclAction[] actions = [new AclAction("CreateJob"), new AclAction("CreateJobOnBehalfOf")];
			Assert.IsFalse(actions.Any(x => ExternalRoleConfig.ReservedActions.Contains(x)));
			CreateGlobalConfigWithAcl([role], new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, "bots"), [.. actions]));

			// Acting as another principal stays reserved
			AclEntryConfig impersonate = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, "bots"), [.. actions, ServerAclAction.Impersonate]);
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl([role], impersonate));
		}

		static Mock<ILogger> CreateLogger()
		{
			Mock<ILogger> logger = new Mock<ILogger>();
			logger.Setup(x => x.IsEnabled(It.IsAny<LogLevel>())).Returns(true);
			return logger;
		}

		static void VerifyWarning(Mock<ILogger> logger, string text, Times times)
			=> logger.Verify(x => x.Log(LogLevel.Warning, It.IsAny<EventId>(), It.Is<It.IsAnyType>((v, t) => v.ToString()!.Contains(text, StringComparison.Ordinal)), null, It.IsAny<Func<It.IsAnyType, Exception?, string>>()), times);

		[TestMethod]
		public async Task OwnerOfAnAccountIsAddedToThePrincipalAsync()
		{
			// The owner comes from the global config. The job controller reads it from the principal to decide who a job that
			// the account starts is recorded as started by.
			string subject = NewSubject();
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.ExternalAccounts = [new ExternalAccountConfig { Subject = $"corp:{subject}", Owner = "jane.doe" }];
			globalConfig.PostLoad(new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] }, [], []);

			// A claim of that type in the token is not what sets it
			Claim[] extraClaims = [new Claim(HordeClaimTypes.ExternalOwner, "someone.else")];

			AuthenticateResult result = await AuthenticateAsync($"Bearer {CreateToken(subject, extraClaims: extraClaims)}", globalConfig: globalConfig);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);
			CollectionAssert.AreEqual(new[] { "jane.doe" }, result.Principal!.FindAll(HordeClaimTypes.ExternalOwner).Select(x => x.Value).ToArray());
			Assert.IsTrue(OnBehalfOf.TryFindOwnedAccount(result.Principal!, s_userId, out ClaimsIdentity? account, out string? ownerLogin));
			Assert.AreEqual("jane.doe", ownerLogin);
			Assert.AreSame(result.Principal!.Identity, account);

			// An account with no entry has no owner, whatever its token says
			result = await AuthenticateAsync($"Bearer {CreateToken(NewSubject(), extraClaims: extraClaims)}", globalConfig: globalConfig);
			Assert.IsTrue(result.Succeeded, result.Failure?.Message);
			Assert.IsNull(result.Principal!.FindFirst(HordeClaimTypes.ExternalOwner));
			Assert.IsFalse(OnBehalfOf.TryFindOwnedAccount(result.Principal!, s_userId, out _, out _));
		}

		[TestMethod]
		public async Task ExternalAccountsAreReadFromTheConfigFileAsync()
		{
			// The section as the documentation shows it, read the way the server reads its config files
			const string Json = """
				{
					"externalAccounts": [
						{ "subject": "corp:bot", "owner": "jane.doe" }
					],
					"externalRoles": [
						{ "id": "build-automation", "owner": "Build team", "members": [ "corp:bot" ] }
					]
				}
				""";

			InMemoryConfigSource source = new InMemoryConfigSource();
			Uri uri = new Uri("memory:///globals.json");
			source.Add(uri, Encoding.UTF8.GetBytes(Json));

			ConfigContext context = new ConfigContext(JsonUtils.DefaultSerializerOptions, new Dictionary<string, IConfigSource> { ["memory"] = source }, NullLogger.Instance);
			GlobalConfig globalConfig = await context.ReadAsync<GlobalConfig>(uri, CancellationToken.None);
			globalConfig.PostLoad(new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] }, [], []);

			Assert.AreEqual("jane.doe", globalConfig.FindExternalAccountOwner("corp:bot"));
			Assert.AreEqual(1, globalConfig.FindExternalRolesForSubject("corp:bot").Count);

			// The owner of the role is a different thing, and is not what jobs are attributed to
			Assert.AreEqual("Build team", globalConfig.ExternalRoles[0].Owner);
		}

		[TestMethod]
		public void ExternalAccountValidation()
		{
			static GlobalConfig Load(params ExternalAccountConfig[] accounts)
			{
				GlobalConfig globalConfig = new GlobalConfig();
				globalConfig.ExternalAccounts = accounts.ToList();
				globalConfig.PostLoad(new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] }, [], []);
				return globalConfig;
			}

			GlobalConfig valid = Load(new ExternalAccountConfig { Subject = "corp:team.bot-a", Owner = "jane.doe" }, new ExternalAccountConfig { Subject = "corp:team.bot-b", Owner = "jane.doe" });
			Assert.AreEqual("jane.doe", valid.FindExternalAccountOwner("corp:team.bot-a"));
			Assert.AreEqual("jane.doe", valid.FindExternalAccountOwner("corp:team.bot-b"));

			// Subjects are matched exactly, as role members are
			Assert.IsNull(valid.FindExternalAccountOwner("corp:TEAM.bot-a"));
			Assert.IsNull(valid.FindExternalAccountOwner("corp:team.bot-c"));

			Assert.ThrowsExactly<InvalidOperationException>(() => Load(new ExternalAccountConfig { Owner = "jane.doe" }));
			Assert.ThrowsExactly<InvalidOperationException>(() => Load(new ExternalAccountConfig { Subject = "corp:team.bot-a" }));
			Assert.ThrowsExactly<InvalidOperationException>(() => Load(new ExternalAccountConfig { Subject = "corp:team.bot-a", Owner = "  " }));

			// Subjects and logins are matched exactly, so a stray space is refused rather than left to match nothing
			Assert.ThrowsExactly<InvalidOperationException>(() => Load(new ExternalAccountConfig { Subject = "corp:team.bot-a", Owner = " jane.doe" }));
			Assert.ThrowsExactly<InvalidOperationException>(() => Load(new ExternalAccountConfig { Subject = "corp:team.bot-a ", Owner = "jane.doe" }));

			// An account is owned by a person, not by another account
			Assert.ThrowsExactly<InvalidOperationException>(() => Load(new ExternalAccountConfig { Subject = "corp:team.bot-a", Owner = "corp:team.bot-b" }));

			// One owner for each account
			Assert.ThrowsExactly<InvalidOperationException>(() => Load(new ExternalAccountConfig { Subject = "corp:team.bot-a", Owner = "jane.doe" }, new ExternalAccountConfig { Subject = "corp:team.bot-a", Owner = "john.doe" }));

			// A list written as null in the config file is an empty one
			GlobalConfig empty = new GlobalConfig();
			empty.ExternalAccounts = null!;
			empty.PostLoad(new ServerSettings(), [], []);
			Assert.IsNull(empty.FindExternalAccountOwner("corp:team.bot-a"));
		}

		[TestMethod]
		public void AccountWithoutAnOwnerIsWarnedAbout()
		{
			Mock<ILogger> logger = CreateLogger();

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.ExternalRoles = [new ExternalRoleConfig { Id = "bots", Owner = "Build team", Members = ["corp:team.bot-a", "corp:team.bot-b"] }];
			globalConfig.ExternalAccounts = [new ExternalAccountConfig { Subject = "corp:team.bot-a", Owner = "jane.doe" }, new ExternalAccountConfig { Subject = "typo:team.bot-c", Owner = "jane.doe" }];
			globalConfig.PostLoad(new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] }, [], [], logger.Object);

			// An account that holds a role and has no owner starts jobs as itself, which nothing else would point out
			VerifyWarning(logger, "'corp:team.bot-b' holds a role and has no owner", Times.Once());
			VerifyWarning(logger, "'corp:team.bot-a' holds a role and has no owner", Times.Never());

			// Neither mistake stops the config loading
			VerifyWarning(logger, "External account 'typo:team.bot-c' does not start with the subject prefix", Times.Once());
			Assert.AreEqual("jane.doe", globalConfig.FindExternalAccountOwner("corp:team.bot-a"));
		}

		[TestMethod]
		public void AnEntryForTheOwnerOfAnAccountCannotGrantAReservedAction()
		{
			// Every account that a user owns carries a claim with that user's login. An entry that matched it would grant
			// its actions to those accounts.
			AclEntryConfig entry = new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalOwner, "jane.doe"), [ServerAclAction.IssueBearerToken]);
			Assert.ThrowsExactly<InvalidOperationException>(() => CreateGlobalConfigWithAcl(new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] }, [], entry));

			// Other actions can be granted that way
			CreateGlobalConfigWithAcl(new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] }, [], new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalOwner, "jane.doe"), [ViewAction]));
		}

		[TestMethod]
		public void ExternalRoleMembersMatchExactly()
		{
			GlobalConfig globalConfig = CreateGlobalConfig([new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:org.bot"] }]);
			Assert.AreEqual(1, globalConfig.FindExternalRolesForSubject("corp:org.bot").Count);
			Assert.AreEqual(0, globalConfig.FindExternalRolesForSubject("corp:org.Bot").Count);
			Assert.AreEqual(0, globalConfig.FindExternalRolesForSubject("CORP:org.bot").Count);
		}

		[TestMethod]
		public void ExternalRoleMemberWithUnknownPrefixIsWarnedAbout()
		{
			Mock<ILogger> logger = new Mock<ILogger>();
			logger.Setup(x => x.IsEnabled(It.IsAny<LogLevel>())).Returns(true);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.ExternalRoles = [new ExternalRoleConfig { Id = "bots", Owner = "Owner", Members = ["corp:team.bot-a", "typo:team.bot-b"] }];
			globalConfig.PostLoad(new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] }, [], [], logger.Object);

			// A mistake in a role must not stop the config loading, but it must not be silent either
			logger.Verify(x => x.Log(LogLevel.Warning, It.IsAny<EventId>(), It.Is<It.IsAnyType>((v, t) => v.ToString()!.Contains("lists member 'typo:team.bot-b'", StringComparison.Ordinal)), null, It.IsAny<Func<It.IsAnyType, Exception?, string>>()), Times.Once);
			logger.Verify(x => x.Log(LogLevel.Warning, It.IsAny<EventId>(), It.Is<It.IsAnyType>((v, t) => v.ToString()!.Contains("lists member 'corp:team.bot-a'", StringComparison.Ordinal)), null, It.IsAny<Func<It.IsAnyType, Exception?, string>>()), Times.Never);
			Assert.AreEqual(1, globalConfig.FindExternalRolesForSubject("typo:team.bot-b").Count);
		}

		[TestMethod]
		public void ExternalIssuerSettingsHardening()
		{
			static void AssertRejected(params ExternalIssuerConfig[] issuers) => Assert.ThrowsExactly<ArgumentException>(() => new ServerSettings { ExternalIssuers = issuers.ToList() }.Validate());

			// A maximum token age is required
			ExternalIssuerConfig noMaxAge = CreateIssuerConfig();
			noMaxAge.MaxTokenAge = null;
			AssertRejected(noMaxAge);

			// The issuer is compared with the token's "iss" exactly, so a trailing slash would silently reject every token
			ExternalIssuerConfig trailingSlash = CreateIssuerConfig();
			trailingSlash.Issuer += "/";
			AssertRejected(trailingSlash);

			// A colon in a prefix makes "a" + "b:c" and "a:b" + "c" the same external subject
			ExternalIssuerConfig colonPrefix = CreateIssuerConfig();
			colonPrefix.SubjectPrefix = "a:b";
			AssertRejected(colonPrefix);
			ExternalIssuerConfig colonName = CreateIssuerConfig();
			colonName.Name = "a:b";
			AssertRejected(colonName);

			// Two issuers must not share a prefix, whether it comes from SubjectPrefix or from Name
			ExternalIssuerConfig first = CreateIssuerConfig();
			ExternalIssuerConfig sharedPrefix = CreateIssuerConfig();
			sharedPrefix.Name = "other";
			sharedPrefix.SubjectPrefix = "CORP";
			AssertRejected(first, sharedPrefix);
			ExternalIssuerConfig nameIsPrefix = CreateIssuerConfig();
			nameIsPrefix.Name = "second";
			nameIsPrefix.SubjectPrefix = "x";
			ExternalIssuerConfig prefixIsName = CreateIssuerConfig();
			prefixIsName.Name = "x";
			AssertRejected(nameIsPrefix, prefixIsName);

			// An issuer must not be this server, whose own tokens are handled elsewhere
			ExternalIssuerConfig self = CreateIssuerConfig();
			self.Issuer = "https://horde.example.com";
			Assert.ThrowsExactly<ArgumentException>(() => new ServerSettings { JwtIssuer = "https://horde.example.com/", ExternalIssuers = [self] }.Validate());

			// The external handler compares issuers exactly, so an issuer that differs only in case is another issuer
			self.Issuer = "https://Horde.example.com";
			new ServerSettings { JwtIssuer = "https://horde.example.com/", ExternalIssuers = [self] }.Validate();

			// Without debug mode the issuer and its metadata must be HTTPS, so that a mistake fails at startup and not on every request
			ExternalIssuerConfig plainHttp = CreateIssuerConfig();
			plainHttp.Issuer = "http://auth.example.com";
			Assert.ThrowsExactly<ArgumentException>(() => new ServerSettings { ExternalIssuers = [plainHttp] }.Validate());
			new ServerSettings { OidcDebugMode = true, ExternalIssuers = [plainHttp] }.Validate();
			ExternalIssuerConfig plainMetadata = CreateIssuerConfig();
			plainMetadata.MetadataAddress = "http://auth.example.com/.well-known/openid-configuration";
			Assert.ThrowsExactly<ArgumentException>(() => new ServerSettings { ExternalIssuers = [plainMetadata] }.Validate());
			ExternalIssuerConfig notAUrl = CreateIssuerConfig();
			notAUrl.Issuer = "auth.example.com";
			Assert.ThrowsExactly<ArgumentException>(() => new ServerSettings { OidcDebugMode = true, ExternalIssuers = [notAUrl] }.Validate());

			// A pattern that is only valid inside the anchors, and so would match any subject
			ExternalIssuerConfig brokenPattern = CreateIssuerConfig();
			brokenPattern.SubjectPattern = ")|(";
			Assert.ThrowsExactly<ArgumentException>(() => new ServerSettings { ExternalIssuers = [brokenPattern] }.Validate());

			// The issuer that users sign in with is handled as users, so it cannot also be an external issuer
			self.Issuer = "https://login.example.com";
			new ServerSettings { OidcAuthority = "https://other.example.com", ExternalIssuers = [self] }.Validate();
			Assert.ThrowsExactly<ArgumentException>(() => new ServerSettings { OidcAuthority = "https://login.example.com/", ExternalIssuers = [self] }.Validate());

			// An invalid pattern is reported when the settings load
			ExternalIssuerConfig badPattern = CreateIssuerConfig();
			badPattern.SubjectPattern = "(unclosed";
			AssertRejected(badPattern);
		}

		[TestMethod]
		public void ExternalIssuerSettingsValidation()
		{
			ServerSettings settings = new ServerSettings { ExternalIssuers = [CreateIssuerConfig(), CreateIssuerConfig()] };
			Assert.ThrowsExactly<ArgumentException>(() => settings.Validate());

			ExternalIssuerConfig noAudience = CreateIssuerConfig();
			noAudience.Audience = "";
			settings = new ServerSettings { ExternalIssuers = [noAudience] };
			Assert.ThrowsExactly<ArgumentException>(() => settings.Validate());

			settings = new ServerSettings { ExternalIssuers = [CreateIssuerConfig()] };
			settings.Validate();
		}
	}
}
