// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IdentityModel.Tokens.Jwt;
using System.Net;
using System.Net.Http.Headers;
using System.Security.Claims;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EpicGames.Horde;
using EpicGames.Horde.Acls;
using EpicGames.Horde.Jobs;
using HordeServer.Acls;
using HordeServer.Agents;
using HordeServer.Authentication;
using HordeServer.Configuration;
using HordeServer.Jobs;
using HordeServer.Jobs.Graphs;
using HordeServer.Jobs.Templates;
using HordeServer.Notifications;
using HordeServer.Plugins;
using HordeServer.Server;
using HordeServer.Tests.Stubs.Services;
using HordeServer.Users;
using HordeServer.Utilities;
using HordeServer.VersionControl.Perforce;
using Microsoft.AspNetCore.Authentication.JwtBearer;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.IdentityModel.Protocols;
using Microsoft.IdentityModel.Protocols.OpenIdConnect;
using Microsoft.IdentityModel.Tokens;

namespace HordeServer.Tests.Jobs
{
	/// <summary>
	/// Drives the on-behalf-of header through the whole server: the authentication schemes, the MVC filters and the job
	/// controller, over HTTP. The other tests call the controller directly, which runs neither of the first two.
	///
	/// The server runs with anonymous authentication, which gives every request an administrator identity. A request with a
	/// service account's token therefore carries two identities, which is the case the header's permission checks must not be
	/// fooled by.
	/// </summary>
	[TestClass]
	[DoNotParallelize]
	public sealed class JobsControllerOnBehalfOfPipelineTests : IDisposable
	{
		const string Issuer = "https://auth.example.com";
		const string Audience = "horde";
		const string RoleId = "build-automation";

		// Unique to each run. The issuer's handler caches the user id of a subject in a static, and each run has a new database.
		readonly string _botSubject = $"acme.build-bot-{Guid.NewGuid():N}";
		string BotLogin => $"corp:{_botSubject}";

		readonly RSA _rsa = RSA.Create(2048);
		readonly RsaSecurityKey _signingKey;

		public JobsControllerOnBehalfOfPipelineTests()
		{
			_signingKey = new RsaSecurityKey(_rsa) { KeyId = "test-key" };
		}

		public void Dispose()
		{
			_rsa.Dispose();
		}

		// A token as the external issuer would sign it for the service account
		string CreateServiceAccountToken()
		{
			DateTime issuedAt = DateTime.UtcNow.AddMinutes(-1.0);
			List<Claim> claims =
			[
				new Claim(JwtRegisteredClaimNames.Sub, _botSubject),
				new Claim(JwtRegisteredClaimNames.Iat, EpochTime.GetIntDate(issuedAt).ToString(), ClaimValueTypes.Integer64),
				new Claim("name", "Build Bot"),
			];
			JwtSecurityToken token = new JwtSecurityToken(Issuer, Audience, claims, issuedAt, DateTime.UtcNow.AddHours(1.0), new SigningCredentials(_signingKey, SecurityAlgorithms.RsaSha256));
			return new JwtSecurityTokenHandler().WriteToken(token);
		}

		FakeHordeWebApp CreateApp()
		{
			Dictionary<string, string> settings = new Dictionary<string, string>
			{
				["Horde:ExternalIssuers:0:Name"] = "corp",
				["Horde:ExternalIssuers:0:Issuer"] = Issuer,
				["Horde:ExternalIssuers:0:Audience"] = Audience,
				["Horde:ExternalIssuers:0:MaxTokenAge"] = "08:00:00",
			};

			return new FakeHordeWebApp(services =>
			{
				services.AddSingleton<IPerforceService, PerforceServiceStub>();

				// Give the issuer's handler its signing key directly, rather than through the issuer's discovery document
				OpenIdConnectConfiguration configuration = new OpenIdConnectConfiguration { Issuer = Issuer };
				configuration.SigningKeys.Add(_signingKey);
				services.PostConfigure<JwtBearerOptions>("ExternalIssuer:corp", options =>
				{
					options.Configuration = configuration;
					options.ConfigurationManager = new StaticConfigurationManager<OpenIdConnectConfiguration>(configuration);
				});
			}, settings);
		}

		// Grants the service account's role the given actions on the stream
		void GrantRole(IServiceProvider services, Fixture fixture, params AclAction[] actions)
			=> GrantRole(services, fixture, null, actions);

		// Grants the service account's role the given actions on the stream, and gives the account an owner
		void GrantRole(IServiceProvider services, Fixture fixture, string? ownerLogin, params AclAction[] actions)
		{
			GlobalConfig globalConfig = services.GetRequiredService<IOptionsMonitor<GlobalConfig>>().CurrentValue;
			globalConfig.ExternalRoles = [new ExternalRoleConfig { Id = RoleId, Owner = "Build team", Members = [BotLogin] }];
			globalConfig.ExternalAccounts = (ownerLogin == null) ? [] : [new ExternalAccountConfig { Subject = BotLogin, Owner = ownerLogin }];
			fixture.StreamConfig!.Acl.Entries = [new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, RoleId), actions)];
			globalConfig.PostLoad(services.GetRequiredService<IOptions<ServerSettings>>().Value, services.GetRequiredService<IPluginCollection>().LoadedPlugins, services.GetRequiredService<IEnumerable<IDefaultAclModifier>>());
			services.GetRequiredService<ConfigService>().OverrideConfig(globalConfig);
		}

		static async Task<(HttpStatusCode Status, string Body)> SendAsync(HttpClient client, HttpMethod method, string url, string? bearerToken, string? onBehalfOf, string? json)
		{
			using HttpRequestMessage request = new HttpRequestMessage(method, url);
			if (bearerToken != null)
			{
				request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", bearerToken);
			}
			if (onBehalfOf != null)
			{
				request.Headers.Add(HordeHttpHeaders.OnBehalfOf, onBehalfOf);
			}
			if (json != null)
			{
				request.Content = new StringContent(json, Encoding.UTF8, "application/json");
			}

			using HttpResponseMessage response = await client.SendAsync(request);
			return (response.StatusCode, await response.Content.ReadAsStringAsync());
		}

		static string GetMessage(string body)
		{
			using JsonDocument document = JsonDocument.Parse(body);
			return document.RootElement.GetProperty("message").GetString() ?? String.Empty;
		}

		static void AssertRefused((HttpStatusCode Status, string Body) response, HttpStatusCode status, string expectedText)
		{
			Assert.AreEqual(status, response.Status, response.Body);
			StringAssert.Contains(response.Body, expectedText, StringComparison.Ordinal);
		}

		[TestMethod]
		public async Task HeaderThroughTheWholeServerAsync()
		{
			await using FakeHordeWebApp app = CreateApp();
			using HttpClient client = app.CreateHttpClient();
			IServiceProvider services = app.ServiceProvider;

			Fixture fixture = await Fixture.CreateAsync(services.GetRequiredService<ConfigService>(), services.GetRequiredService<IGraphCollection>(), services.GetRequiredService<ITemplateCollectionInternal>(), services.GetRequiredService<JobService>(), services.GetRequiredService<AgentService>(), services.GetRequiredService<IPluginCollection>(), services.GetRequiredService<IOptions<ServerSettings>>().Value);

			IUserCollection userCollection = services.GetRequiredService<IUserCollection>();
			IUser jane = await userCollection.FindOrAddUserByLoginAsync("jane.doe", "Jane Doe", "jane.doe@example.com");
			((PerforceServiceStub)services.GetRequiredService<IPerforceService>()).AddChange(fixture.StreamId, 100, jane, "A change", new[] { "file.cpp" });

			JobService jobService = services.GetRequiredService<JobService>();
			string token = CreateServiceAccountToken();
			string createJob = $"{{\"streamId\":\"{fixture.StreamId}\",\"templateId\":\"{fixture.TemplateRefId1}\"}}";
			string jobUrl = $"/api/v1/jobs/{fixture.Job1.Id}";

			// --- The filter on the jobs controller ---

			// A route that changes something and does not support the header refuses it, before looking at the job
			AssertRefused(await SendAsync(client, HttpMethod.Put, jobUrl, null, "jane.doe", "{}"), HttpStatusCode.BadRequest, "is not supported by this endpoint");
			AssertRefused(await SendAsync(client, HttpMethod.Put, "/api/v1/jobs/000000000000000000000000", null, "jane.doe", "{}"), HttpStatusCode.BadRequest, "is not supported by this endpoint");
			AssertRefused(await SendAsync(client, HttpMethod.Delete, "/api/v1/jobs/000000000000000000000000", null, "jane.doe", null), HttpStatusCode.BadRequest, "is not supported by this endpoint");

			// The service account is refused in the same way. Its user record exists from its first request on.
			Assert.IsNull(await userCollection.FindUserByLoginAsync(BotLogin));
			AssertRefused(await SendAsync(client, HttpMethod.Put, jobUrl, token, "jane.doe", "{}"), HttpStatusCode.BadRequest, "is not supported by this endpoint");
			IUser? bot = await userCollection.FindUserByLoginAsync(BotLogin);
			Assert.IsNotNull(bot);

			// The same routes without the header, and a read with it, are not affected
			Assert.AreEqual(HttpStatusCode.OK, (await SendAsync(client, HttpMethod.Put, jobUrl, null, null, "{}")).Status);
			Assert.AreEqual(HttpStatusCode.NotFound, (await SendAsync(client, HttpMethod.Delete, "/api/v1/jobs/000000000000000000000000", null, null, null)).Status);
			Assert.AreEqual(HttpStatusCode.OK, (await SendAsync(client, HttpMethod.Get, jobUrl, null, "jane.doe", null)).Status);

			// --- Who may use the header ---

			// An administrator who is not a service account
			GrantRole(services, fixture, JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", null, "jane.doe", createJob), HttpStatusCode.Forbidden, "can only be used by a service account from an external issuer");

			// A service account that may name a user but not start jobs. The administrator identity on the same request does not count.
			GrantRole(services, fixture, JobAclAction.CreateJobOnBehalfOf);
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, "jane.doe", createJob), HttpStatusCode.Forbidden, "CreateJob permission");

			// A service account that may start jobs but not name a user, whether or not the user exists
			GrantRole(services, fixture, JobAclAction.CreateJob);
			(HttpStatusCode Status, string Body) forExistingUser = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, "jane.doe", createJob);
			(HttpStatusCode Status, string Body) forUnknownUser = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, "nobody", createJob);
			AssertRefused(forExistingUser, HttpStatusCode.Forbidden, "CreateJobOnBehalfOf");
			AssertRefused(forUnknownUser, HttpStatusCode.Forbidden, "CreateJobOnBehalfOf");
			Assert.AreEqual(GetMessage(forExistingUser.Body), GetMessage(forUnknownUser.Body));

			// --- A service account with both permissions ---

			GrantRole(services, fixture, JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, "nobody", createJob), HttpStatusCode.BadRequest, "not the login or email address of a user");
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, BotLogin, createJob), HttpStatusCode.BadRequest, "which is a service account");

			string createAutoSubmit = $"{{\"streamId\":\"{fixture.StreamId}\",\"templateId\":\"{fixture.TemplateRefId1}\",\"autoSubmit\":true}}";
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, "jane.doe", createAutoSubmit), HttpStatusCode.BadRequest, "cannot be submitted automatically");

			(HttpStatusCode status, string body) = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, "jane.doe@example.com", createJob);
			Assert.AreEqual(HttpStatusCode.OK, status, body);

			using JsonDocument created = JsonDocument.Parse(body);
			JobId jobId = JobId.Parse(created.RootElement.GetProperty("id").GetString()!);

			IJob? job = await jobService.GetJobAsync(jobId);
			Assert.IsNotNull(job);
			Assert.AreEqual(jane.Id, job.StartedByUserId);
			Assert.AreEqual(bot.Id, job.StartedViaUserId);

			// The job runs with the service account's claims alone: none of the administrator's, and the one that stops its steps from starting jobs
			Assert.IsTrue(job.Claims.Any(x => x.Type == HordeClaimTypes.ExternalRole && x.Value == RoleId));
			Assert.IsTrue(job.Claims.Any(x => x.Type == HordeClaimTypes.OnBehalfOf && x.Value == jane.Id.ToString()));
			Assert.IsFalse(job.Claims.Any(x => x.Type == HordeClaims.AdminClaim.Type && x.Value == HordeClaims.AdminClaim.Value));
			CollectionAssert.AreEqual(new[] { bot.Id.ToString() }, job.Claims.Where(x => x.Type == HordeClaimTypes.UserId).Select(x => x.Value).ToArray());

			// The named user is subscribed to the job
			Assert.IsNotNull(job.NotificationTriggerId);
			ClaimsPrincipal janePrincipal = new ClaimsPrincipal(new ClaimsIdentity([new Claim(HordeClaimTypes.UserId, jane.Id.ToString())], "Test"));
			INotificationSubscription? subscription = await services.GetRequiredService<INotificationService>().GetSubscriptionsAsync(job.NotificationTriggerId.Value, janePrincipal, CancellationToken.None);
			Assert.IsNotNull(subscription);
			Assert.IsTrue(subscription.Slack);

			// The response names both, under the names the dashboard reads
			(status, body) = await SendAsync(client, HttpMethod.Get, $"/api/v1/jobs/{jobId}", null, null, null);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument response = JsonDocument.Parse(body);
			Assert.AreEqual("Jane Doe", response.RootElement.GetProperty("startedByUserInfo").GetProperty("name").GetString());
			Assert.AreEqual("Build Bot", response.RootElement.GetProperty("startedViaUserInfo").GetProperty("name").GetString());

			// The dashboard shows the service account by its login, which unlike the name is not the account's own choice
			Assert.AreEqual(BotLogin, response.RootElement.GetProperty("startedViaUserInfo").GetProperty("login").GetString());

			// The jobs that the service account started for users can be listed
			(status, body) = await SendAsync(client, HttpMethod.Get, $"/api/v1/jobs?startedViaUserId={bot.Id}", null, null, null);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument found = JsonDocument.Parse(body);
			CollectionAssert.AreEqual(new[] { jobId.ToString() }, found.RootElement.EnumerateArray().Select(x => x.GetProperty("id").GetString()).ToArray());

			// The account is named by its id, and anything else is refused
			AssertRefused(await SendAsync(client, HttpMethod.Get, $"/api/v1/jobs?startedViaUserId={Uri.EscapeDataString(BotLogin)}", null, null, null), HttpStatusCode.BadRequest, "is not the id of a user");

			// --- What the job may not do ---

			// The token that the job's steps run with is issued by Horde from the job's claims
			string jobToken = await services.GetRequiredService<IAclService>().IssueBearerTokenAsync(job.Claims.Select(x => new Claim(x.Type, x.Value)), null);
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", jobToken, null, createJob), HttpStatusCode.Forbidden, "cannot start other jobs");
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", jobToken, "jane.doe", createJob), HttpStatusCode.Forbidden, "cannot start other jobs");

			// Nor can it start a bisect task, or restart or steer one, which also starts jobs
			string createBisect = $"{{\"jobId\":\"{jobId}\",\"nodeName\":\"Compile\"}}";
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/bisect", jobToken, null, createBisect), HttpStatusCode.Forbidden, "cannot start a bisect task");
			AssertRefused(await SendAsync(client, HttpMethod.Patch, "/api/v1/bisect/000000000000000000000000", jobToken, null, "{\"cancel\":false}"), HttpStatusCode.Forbidden, "cannot change a bisect task");

			// Nor can any job name it as its parent
			string createChild = $"{{\"streamId\":\"{fixture.StreamId}\",\"templateId\":\"{fixture.TemplateRefId1}\",\"parentJobId\":\"{jobId}\"}}";
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", null, null, createChild), HttpStatusCode.BadRequest, "cannot have child jobs");

			// --- Without the header ---

			// The service account starts the job as itself, and the token of that job cannot use the header either
			(status, body) = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, null, createJob);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument createdOwn = JsonDocument.Parse(body);
			IJob? ownJob = await jobService.GetJobAsync(JobId.Parse(createdOwn.RootElement.GetProperty("id").GetString()!));
			Assert.IsNotNull(ownJob);
			Assert.IsNull(ownJob.StartedViaUserId);

			Assert.AreEqual(bot.Id, ownJob.StartedByUserId);

			// A job that is started without the header stores the claims of every identity on the request, so that token holds
			// the administrator's claims as well as the service account's. It can start a job, which is recorded as the account's...
			string ownJobToken = await services.GetRequiredService<IAclService>().IssueBearerTokenAsync(ownJob.Claims.Select(x => new Claim(x.Type, x.Value)), null);
			(status, body) = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", ownJobToken, null, createJob);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument createdByToken = JsonDocument.Parse(body);
			Assert.AreEqual(bot.Id, (await jobService.GetJobAsync(JobId.Parse(createdByToken.RootElement.GetProperty("id").GetString()!)))?.StartedByUserId);

			// ...but it was not authenticated by the external issuer, so it cannot name a user
			AssertRefused(await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", ownJobToken, "jane.doe", createJob), HttpStatusCode.Forbidden, "can only be used by a service account from an external issuer");

			// --- The owner of the account ---

			// With an owner in the global config, a job that the account starts without naming a user is recorded as started by
			// the owner. The owner is read from the config on each request. The account needs the permission to start the job,
			// and no other.
			GrantRole(services, fixture, "jane.doe", JobAclAction.CreateJob);
			(status, body) = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, null, createJob);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument createdForOwner = JsonDocument.Parse(body);
			JobId ownerJobId = JobId.Parse(createdForOwner.RootElement.GetProperty("id").GetString()!);

			IJob? ownerJob = await jobService.GetJobAsync(ownerJobId);
			Assert.IsNotNull(ownerJob);
			Assert.AreEqual(jane.Id, ownerJob.StartedByUserId);
			Assert.AreEqual(bot.Id, ownerJob.StartedViaUserId);
			Assert.IsFalse(ownerJob.IsStartedOnBehalfOfUser());

			// The request carried the administrator identity as well. This job runs with the account's claims alone.
			CollectionAssert.AreEqual(new[] { bot.Id.ToString() }, ownerJob.Claims.Where(x => x.Type == HordeClaimTypes.UserId).Select(x => x.Value).ToArray());
			Assert.IsFalse(ownerJob.Claims.Any(x => x.Type == HordeClaims.AdminClaim.Type && x.Value == HordeClaims.AdminClaim.Value));
			Assert.IsTrue(ownerJob.Claims.Any(x => x.Type == HordeClaimTypes.ExternalOwner && x.Value == "jane.doe"));

			(status, body) = await SendAsync(client, HttpMethod.Get, $"/api/v1/jobs/{ownerJobId}", null, null, null);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument ownerResponse = JsonDocument.Parse(body);
			Assert.AreEqual("Jane Doe", ownerResponse.RootElement.GetProperty("startedByUserInfo").GetProperty("name").GetString());
			Assert.AreEqual(BotLogin, ownerResponse.RootElement.GetProperty("startedViaUserInfo").GetProperty("login").GetString());

			// A job started from inside that job, with its token, is attributed in the same way
			string ownerJobToken = await services.GetRequiredService<IAclService>().IssueBearerTokenAsync(ownerJob.Claims.Select(x => new Claim(x.Type, x.Value)), null);
			(status, body) = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", ownerJobToken, null, createJob);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument createdByOwnerJob = JsonDocument.Parse(body);
			IJob? childOfOwnerJob = await jobService.GetJobAsync(JobId.Parse(createdByOwnerJob.RootElement.GetProperty("id").GetString()!));
			Assert.AreEqual(jane.Id, childOfOwnerJob?.StartedByUserId);
			Assert.AreEqual(bot.Id, childOfOwnerJob?.StartedViaUserId);

			// A token that Horde issues for a request with both identities holds the claims of both. A job started with it is
			// recorded as the account's own: the token does not say which of its two users the owner belongs to.
			(status, body) = await SendAsync(client, HttpMethod.Get, "/api/v1/admin/token", token, null, null);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			string issuedToken = body.Trim().Trim('"');

			JwtSecurityToken issued = new JwtSecurityTokenHandler().ReadJwtToken(issuedToken);
			Assert.AreEqual(2, issued.Claims.Count(x => x.Type == HordeClaimTypes.UserId));
			Assert.IsTrue(issued.Claims.Any(x => x.Type == HordeClaimTypes.ExternalOwner && x.Value == "jane.doe"));

			(status, body) = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", issuedToken, null, createJob);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument createdByIssuedToken = JsonDocument.Parse(body);
			IJob? issuedTokenJob = await jobService.GetJobAsync(JobId.Parse(createdByIssuedToken.RootElement.GetProperty("id").GetString()!));
			Assert.AreEqual(bot.Id, issuedTokenJob?.StartedByUserId);
			Assert.IsNull(issuedTokenJob?.StartedViaUserId);

			// The owner answers for what the account itself may start. Here the role may start nothing, and the administrator
			// identity on the request is what lets the job through, so it is recorded as it was before accounts had owners.
			GrantRole(services, fixture, "jane.doe");
			(status, body) = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, null, createJob);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument createdWithoutPermission = JsonDocument.Parse(body);
			IJob? unattributedJob = await jobService.GetJobAsync(JobId.Parse(createdWithoutPermission.RootElement.GetProperty("id").GetString()!));
			Assert.AreEqual(bot.Id, unattributedJob?.StartedByUserId);
			Assert.IsNull(unattributedJob?.StartedViaUserId);

			// An owner that is not the login of a user: the job is the account's own, as it would be with no owner
			GrantRole(services, fixture, "nobody", JobAclAction.CreateJob);
			(status, body) = await SendAsync(client, HttpMethod.Post, "/api/v1/jobs", token, null, createJob);
			Assert.AreEqual(HttpStatusCode.OK, status, body);
			using JsonDocument createdForNobody = JsonDocument.Parse(body);
			IJob? fallbackJob = await jobService.GetJobAsync(JobId.Parse(createdForNobody.RootElement.GetProperty("id").GetString()!));
			Assert.AreEqual(bot.Id, fallbackJob?.StartedByUserId);
			Assert.IsNull(fallbackJob?.StartedViaUserId);
		}
	}
}
