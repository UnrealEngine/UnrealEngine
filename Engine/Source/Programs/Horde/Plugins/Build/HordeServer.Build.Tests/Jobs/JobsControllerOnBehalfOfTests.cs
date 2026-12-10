// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using System.Security.Claims;
using EpicGames.Horde;
using EpicGames.Horde.Acls;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Bisect;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Users;
using HordeServer.Acls;
using HordeServer.Authentication;
using HordeServer.Jobs;
using HordeServer.Jobs.Bisect;
using HordeServer.Notifications;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;

namespace HordeServer.Tests.Jobs
{
	/// <summary>
	/// Tests for a service account from an external issuer starting a job on behalf of a user, through the job controller.
	/// The controller is called directly, so the filter that refuses the header on other actions is tested on its own.
	/// </summary>
	[TestClass]
	public class JobsControllerOnBehalfOfTests : BuildTestSetup
	{
		const string RoleId = "build-automation";
		const string BotLogin = "corp:acme.build-bot";
		const string BotScheme = "ExternalIssuer:corp";

		// The authentication type of an identity from a token that Horde issued itself, such as the one a job's steps run with
		const string HordeTokenScheme = OnBehalfOf.ServerTokenAuthenticationType;

		Fixture _fixture = null!;
		IUser _bot = null!;
		IUser _jane = null!;

		// Creates the stream and the users, and grants the service account's role the given actions on the stream
		async Task SetupAsync(params AclAction[] streamActions)
		{
			_fixture = await CreateFixtureAsync();
			_bot = await UserCollection.FindOrAddUserByLoginAsync(BotLogin);
			_jane = await UserCollection.FindOrAddUserByLoginAsync("jane.doe", "Jane Doe", "jane.doe@example.com");

			PerforceService.AddChange(_fixture.StreamId, 100, _jane, "A change", new[] { "file.cpp" });

			await UpdateConfigAsync(config => _fixture.StreamConfig!.Acl.Entries = [CreateRoleEntry(streamActions)]);
		}

		static AclEntryConfig CreateRoleEntry(params AclAction[] actions)
			=> new AclEntryConfig(new AclClaimConfig(HordeClaimTypes.ExternalRole, RoleId), actions);

		// The identity that the external issuer's handler creates for the service account
		ClaimsIdentity CreateBotIdentity(string authenticationType = BotScheme, string? ownerLogin = null)
		{
			List<Claim> claims =
			[
				new Claim(ClaimTypes.Name, BotLogin),
				new Claim(HordeClaimTypes.Version, HordeClaimTypes.CurrentVersion),
				new Claim(HordeClaimTypes.UserId, _bot.Id.ToString()),
				new Claim(HordeClaimTypes.User, BotLogin),
				new Claim(HordeClaimTypes.ExternalSubject, BotLogin),
				new Claim(HordeClaimTypes.ExternalRole, RoleId),
			];
			if (ownerLogin != null)
			{
				// The handler adds this for an account that the global config gives an owner
				claims.Add(new Claim(HordeClaimTypes.ExternalOwner, ownerLogin));
			}
			return new ClaimsIdentity(claims, authenticationType);
		}

		ClaimsPrincipal Bot => new ClaimsPrincipal(CreateBotIdentity());

		static ClaimsIdentity CreateAdminIdentity()
			=> new ClaimsIdentity([HordeClaims.AdminClaim.ToClaim()], "Cookies");

		// The principal of a request that carries a second credential as well as the service account's token. The server lists
		// the schemes of external issuers last, and the identity of a later scheme comes first in the principal.
		static ClaimsPrincipal WithSecondCredential(ClaimsIdentity account, ClaimsIdentity other)
			=> new ClaimsPrincipal([account, other]);

		// The principal of a token that Horde issued from the claims stored on a job, such as the one that its steps run with
		static ClaimsPrincipal CreateJobToken(IJob job)
			=> new ClaimsPrincipal(new ClaimsIdentity(job.Claims.Select(x => new Claim(x.Type, x.Value)), HordeTokenScheme));

		static ClaimsPrincipal CreateUserPrincipal(UserId userId)
			=> new ClaimsPrincipal(new ClaimsIdentity([new Claim(HordeClaimTypes.UserId, userId.ToString())], "Cookies"));

		async Task<ActionResult<CreateJobResponse>> CreateJobAsync(ClaimsPrincipal user, string? onBehalfOf, Action<CreateJobRequest>? configure = null, TemplateId? templateId = null)
		{
			JobsController controller = JobsController;
			controller.ControllerContext.HttpContext.User = user;
			if (onBehalfOf != null)
			{
				controller.ControllerContext.HttpContext.Request.Headers[HordeHttpHeaders.OnBehalfOf] = onBehalfOf;
			}

			CreateJobRequest request = new CreateJobRequest(_fixture.StreamId, templateId ?? _fixture.TemplateRefId1);
			configure?.Invoke(request);
			return await controller.CreateJobAsync(request);
		}

		static string GetMessage(ActionResult<CreateJobResponse> result)
			=> (result.Result as ObjectResult)?.Value?.ToString() ?? String.Empty;

		async Task<IJob> GetCreatedJobAsync(ActionResult<CreateJobResponse> result)
		{
			Assert.IsNotNull(result.Value, GetMessage(result));
			IJob? job = await JobService.GetJobAsync(JobId.Parse(result.Value.Id));
			Assert.IsNotNull(job);
			return job;
		}

		// The number of jobs in the stream, whoever started them
		async Task<int> CountJobsAsync()
			=> (await JobCollection.FindAsync(new FindJobOptions(StreamId: _fixture.StreamId))).Count;

		static void AssertRefused(ActionResult result, int statusCode, string expectedMessage)
		{
			ObjectResult? objectResult = result as ObjectResult;
			Assert.IsNotNull(objectResult);
			Assert.AreEqual(statusCode, objectResult.StatusCode, objectResult.Value?.ToString());
			StringAssert.Contains(objectResult.Value?.ToString() ?? String.Empty, expectedMessage, StringComparison.Ordinal);
		}

		static void AssertRefused(ActionResult<CreateJobResponse> result, int statusCode, string expectedMessage)
		{
			Assert.IsNull(result.Value);
			ObjectResult? objectResult = result.Result as ObjectResult;
			Assert.IsNotNull(objectResult);
			Assert.AreEqual(statusCode, objectResult.StatusCode, GetMessage(result));
			StringAssert.Contains(GetMessage(result), expectedMessage, StringComparison.Ordinal);
		}

		[TestMethod]
		public void OnlyCreateJobSupportsTheHeader()
		{
			Assert.IsNotNull(typeof(JobsController).GetCustomAttribute<RejectUnsupportedOnBehalfOfAttribute>());

			string[] supported = typeof(JobsController).GetMethods().Where(x => x.GetCustomAttribute<SupportsOnBehalfOfAttribute>() != null).Select(x => x.Name).ToArray();
			CollectionAssert.AreEqual(new[] { nameof(JobsController.CreateJobAsync) }, supported);
		}

		[TestMethod]
		public void ActionIsNotReservedAndNoDefaultRoleIncludesIt()
		{
			// An external role can be granted the action, unlike Impersonate
			Assert.AreEqual("CreateJobOnBehalfOf", JobAclAction.CreateJobOnBehalfOf.Name);
			Assert.IsFalse(ExternalRoleConfig.ReservedActions.Contains(JobAclAction.CreateJobOnBehalfOf));
			Assert.IsTrue(ExternalRoleConfig.ReservedActions.Contains(new AclAction("Impersonate")));

			// And it has to be granted: none of the roles and profiles that the Build plugin adds by default includes it
			DefaultAclBuilder acl = new DefaultAclBuilder();
			new BuildAclModifier().Apply(acl);
			AclConfig defaultAcl = acl.Build();

			List<AclAction> defaultActions = [];
			defaultActions.AddRange((defaultAcl.Entries ?? []).SelectMany(x => x.Actions ?? []));
			defaultActions.AddRange((defaultAcl.Profiles ?? []).SelectMany(x => x.Actions ?? []));
			Assert.IsTrue(defaultActions.Contains(JobAclAction.CreateJob));
			Assert.IsFalse(defaultActions.Contains(JobAclAction.CreateJobOnBehalfOf));
		}

		[TestMethod]
		public async Task StartsAJobOnBehalfOfAUserAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe"));

			// Attributed to the user, with the service account recorded beside them
			Assert.AreEqual(_jane.Id, job.StartedByUserId);
			Assert.AreEqual(_bot.Id, job.StartedViaUserId);

			// The job runs with the service account's claims, and the one that stops its steps from starting other jobs
			Assert.IsTrue(job.Claims.Any(x => x.Type == HordeClaimTypes.ExternalRole && x.Value == RoleId));
			Assert.IsTrue(job.Claims.Any(x => x.Type == HordeClaimTypes.UserId && x.Value == _bot.Id.ToString()));
			Assert.IsTrue(job.Claims.Any(x => x.Type == HordeClaimTypes.OnBehalfOf && x.Value == _jane.Id.ToString()));
			Assert.IsFalse(job.Claims.Any(x => x.Type == HordeClaimTypes.UserId && x.Value == _jane.Id.ToString()));

			// The user is subscribed to the job, though the service account may not create subscriptions. The service account is not.
			Assert.IsNotNull(job.NotificationTriggerId);
			INotificationSubscription? subscription = await NotificationService.GetSubscriptionsAsync(job.NotificationTriggerId.Value, CreateUserPrincipal(_jane.Id), CancellationToken.None);
			Assert.IsNotNull(subscription);
			Assert.IsTrue(subscription.Slack);
			Assert.IsNull(await NotificationService.GetSubscriptionsAsync(job.NotificationTriggerId.Value, CreateUserPrincipal(_bot.Id), CancellationToken.None));

			// The user's own settings are left alone
			IUserSettings settings = await UserCollection.GetSettingsAsync(_jane.Id);
			Assert.AreEqual(0, settings.PinnedJobIds.Count);
			Assert.IsTrue(settings.JobTemplateSettings == null || settings.JobTemplateSettings.Count == 0);

			// The response names both
			GetJobResponse response = (GetJobResponse)(await JobsController.GetJobAsync(job.Id)).Value!;
			Assert.IsNotNull(response.StartedByUserInfo);
			Assert.IsNotNull(response.StartedViaUserInfo);
			Assert.AreEqual(_jane.Id, response.StartedByUserInfo.Id);
			Assert.AreEqual(_bot.Id, response.StartedViaUserInfo.Id);
		}

		[TestMethod]
		public async Task WithoutTheHeaderTheServiceAccountStartsTheJobAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, null));
			Assert.AreEqual(_bot.Id, job.StartedByUserId);
			Assert.IsNull(job.StartedViaUserId);
			Assert.IsFalse(job.Claims.Any(x => x.Type == HordeClaimTypes.OnBehalfOf));

			GetJobResponse response = (GetJobResponse)(await JobsController.GetJobAsync(job.Id)).Value!;
			Assert.IsNotNull(response.StartedByUserInfo);
			Assert.AreEqual(_bot.Id, response.StartedByUserInfo.Id);
			Assert.IsNull(response.StartedViaUserInfo);
		}

		[TestMethod]
		public async Task UserCanBeNamedByAnEmailAddressThatIsTheirsAloneAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "JANE.DOE@example.com"));
			Assert.AreEqual(_jane.Id, job.StartedByUserId);

			// Once a second user has the address it no longer names one user
			await UserCollection.FindOrAddUserByLoginAsync("jane.doe.admin", "Jane Doe (admin)", "jane.doe@example.com");
			AssertRefused(await CreateJobAsync(Bot, "jane.doe@example.com"), StatusCodes.Status400BadRequest, "More than one user has the email address");

			// The login still does
			job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe"));
			Assert.AreEqual(_jane.Id, job.StartedByUserId);
		}

		[TestMethod]
		public async Task UnknownUserIsRefusedAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			AssertRefused(await CreateJobAsync(Bot, "nobody"), StatusCodes.Status400BadRequest, "not the login or email address of a user");
			AssertRefused(await CreateJobAsync(Bot, "nobody@example.com"), StatusCodes.Status400BadRequest, "not the login or email address of a user");

			// Naming someone never creates a user for them
			Assert.IsNull(await UserCollection.FindUserByLoginAsync("nobody"));
		}

		[TestMethod]
		public async Task ServiceAccountCannotBeNamedAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			await UserCollection.FindOrAddUserByLoginAsync("corp:acme.other-bot");
			AssertRefused(await CreateJobAsync(Bot, "corp:acme.other-bot"), StatusCodes.Status400BadRequest, "which is a service account");
			AssertRefused(await CreateJobAsync(Bot, BotLogin), StatusCodes.Status400BadRequest, "which is a service account");
		}

		[TestMethod]
		public async Task HeaderNeedsItsOwnPermissionAsync()
		{
			await SetupAsync(JobAclAction.CreateJob);

			AssertRefused(await CreateJobAsync(Bot, "jane.doe"), StatusCodes.Status403Forbidden, JobAclAction.CreateJobOnBehalfOf.Name);

			// The permission is checked before the user is looked up, so the answer does not say whether a user exists
			AssertRefused(await CreateJobAsync(Bot, "nobody"), StatusCodes.Status403Forbidden, JobAclAction.CreateJobOnBehalfOf.Name);

			// And before the rest of the request is, so the answer is the same whatever else the request asks for
			AssertRefused(await CreateJobAsync(Bot, "jane.doe", x => x.AutoSubmit = true), StatusCodes.Status403Forbidden, JobAclAction.CreateJobOnBehalfOf.Name);

			// The service account can still start jobs as itself
			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, null));
			Assert.AreEqual(_bot.Id, job.StartedByUserId);
		}

		[TestMethod]
		public async Task PermissionIsCheckedForTheTemplateAsync()
		{
			// The stream lets the role start jobs. Only the first template lets it start them for a user.
			await SetupAsync(JobAclAction.CreateJob);
			await UpdateConfigAsync(config => _fixture.StreamConfig!.Templates.First(x => x.Id == _fixture.TemplateRefId1).Acl.Entries = [CreateRoleEntry(JobAclAction.CreateJobOnBehalfOf)]);

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe", templateId: _fixture.TemplateRefId1));
			Assert.AreEqual(_jane.Id, job.StartedByUserId);

			AssertRefused(await CreateJobAsync(Bot, "jane.doe", templateId: _fixture.TemplateRefId2), StatusCodes.Status403Forbidden, JobAclAction.CreateJobOnBehalfOf.Name);
		}

		[TestMethod]
		public async Task HeaderIsOnlyForServiceAccountsFromAnExternalIssuerAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			const string Message = "can only be used by a service account from an external issuer";
			int jobCount = await CountJobsAsync();

			// A user, even an administrator
			AssertRefused(await CreateJobAsync(new ClaimsPrincipal(CreateAdminIdentity()), "jane.doe"), StatusCodes.Status403Forbidden, Message);

			// A token issued by Horde with the service account's claims, such as the one the steps of its jobs run with
			AssertRefused(await CreateJobAsync(new ClaimsPrincipal(CreateBotIdentity(HordeTokenScheme)), "jane.doe"), StatusCodes.Status403Forbidden, Message);

			// Who is asking is decided before what else the request asks for
			AssertRefused(await CreateJobAsync(new ClaimsPrincipal(CreateAdminIdentity()), "jane.doe", x => x.AutoSubmit = true), StatusCodes.Status403Forbidden, Message);

			// Nothing was started, for the named user or for the caller
			Assert.AreEqual(jobCount, await CountJobsAsync());
		}

		[TestMethod]
		public async Task ServiceAccountNeedsItsOwnPermissionsAsync()
		{
			// The request carries the credentials of an administrator as well as the service account, which may name a user but
			// not start jobs. The administrator's permissions do not count towards a job started through the service account.
			await SetupAsync(JobAclAction.CreateJobOnBehalfOf);
			ClaimsPrincipal both = WithSecondCredential(CreateBotIdentity(), CreateAdminIdentity());

			AssertRefused(await CreateJobAsync(both, "jane.doe"), StatusCodes.Status403Forbidden, "CreateJob permission");
		}

		[TestMethod]
		public async Task HeaderCannotBeUsedWithRunAsSchedulerAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);
			ClaimsPrincipal both = WithSecondCredential(CreateBotIdentity(), CreateAdminIdentity());

			AssertRefused(await CreateJobAsync(both, "jane.doe", x => x.RunAsScheduler = true), StatusCodes.Status400BadRequest, "RunAsScheduler");
		}

		[TestMethod]
		public async Task JobStartedOnBehalfOfAUserCannotStartJobsAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe"));

			// The token that the job's steps run with is issued by Horde, and carries the job's claims
			ClaimsPrincipal jobToken = CreateJobToken(job);
			Assert.IsTrue(_fixture.StreamConfig!.Authorize(JobAclAction.CreateJob, jobToken));

			const string Message = "cannot start other jobs";
			AssertRefused(await CreateJobAsync(jobToken, null), StatusCodes.Status403Forbidden, Message);
			AssertRefused(await CreateJobAsync(jobToken, "jane.doe"), StatusCodes.Status403Forbidden, Message);

			// The token of a job that the service account started as itself is not affected
			IJob ownJob = await GetCreatedJobAsync(await CreateJobAsync(Bot, null));
			ClaimsPrincipal ownJobToken = CreateJobToken(ownJob);
			await GetCreatedJobAsync(await CreateJobAsync(ownJobToken, null));
		}

		[TestMethod]
		public async Task JobStartedOnBehalfOfAUserCannotHaveChildJobsAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe"));
			ClaimsPrincipal admin = new ClaimsPrincipal(CreateAdminIdentity());

			AssertRefused(await CreateJobAsync(admin, null, x => x.ParentJobId = job.Id.ToString()), StatusCodes.Status400BadRequest, "cannot have child jobs");

			// Any other job can
			await GetCreatedJobAsync(await CreateJobAsync(admin, null, x => x.ParentJobId = _fixture.Job1.Id.ToString()));
		}

		[TestMethod]
		public async Task SecondCredentialOnTheRequestAddsNothingAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			// A user's credential is on the request as well, with its own user id and the administrator role. The server puts the
			// service account's identity first. Nothing here depends on that, so both orders are tried.
			IUser admin = await UserCollection.FindOrAddUserByLoginAsync("an.admin");
			ClaimsIdentity adminIdentity = new ClaimsIdentity([HordeClaims.AdminClaim.ToClaim(), new Claim(HordeClaimTypes.UserId, admin.Id.ToString())], "Cookies");
			Assert.AreEqual(_bot.Id, WithSecondCredential(CreateBotIdentity(), adminIdentity).GetUserId());

			foreach (ClaimsPrincipal both in new[] { WithSecondCredential(CreateBotIdentity(), adminIdentity), new ClaimsPrincipal([adminIdentity, CreateBotIdentity()]) })
			{
				IJob job = await GetCreatedJobAsync(await CreateJobAsync(both, "jane.doe"));
				Assert.AreEqual(_jane.Id, job.StartedByUserId);
				Assert.AreEqual(_bot.Id, job.StartedViaUserId);

				// The job's claims are the service account's alone
				CollectionAssert.AreEqual(new[] { _bot.Id.ToString() }, job.Claims.Where(x => x.Type == HordeClaimTypes.UserId).Select(x => x.Value).ToArray());
				Assert.IsFalse(job.Claims.Any(x => x.Type == HordeClaims.AdminClaim.Type && x.Value == HordeClaims.AdminClaim.Value));
			}
		}

		[TestMethod]
		public async Task ServiceAccountNeedsCreateJobForTheTemplateAsync()
		{
			// The stream lets the role start jobs and name users. The second template does not inherit the stream's permissions,
			// and only lets the role name users.
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);
			await UpdateConfigAsync(config =>
			{
				AclConfig acl = _fixture.StreamConfig!.Templates.First(x => x.Id == _fixture.TemplateRefId2).Acl;
				acl.Inherit = false;
				acl.Entries = [CreateRoleEntry(JobAclAction.CreateJobOnBehalfOf)];
			});

			// An administrator's credential on the same request passes the checks that are made for any caller
			ClaimsPrincipal both = WithSecondCredential(CreateBotIdentity(), CreateAdminIdentity());
			AssertRefused(await CreateJobAsync(both, "jane.doe", templateId: _fixture.TemplateRefId2), StatusCodes.Status403Forbidden, "CreateJob permission");
			await GetCreatedJobAsync(await CreateJobAsync(both, "jane.doe", templateId: _fixture.TemplateRefId1));
		}

		[TestMethod]
		public async Task EmptyHeaderIsRefusedAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);
			int jobCount = await CountJobsAsync();

			// A header with no value is not the same as no header: the job must not be started as the service account's own
			AssertRefused(await CreateJobAsync(Bot, ""), StatusCodes.Status400BadRequest, "is empty");
			AssertRefused(await CreateJobAsync(Bot, "   "), StatusCodes.Status400BadRequest, "is empty");
			Assert.AreEqual(jobCount, await CountJobsAsync());
		}

		[TestMethod]
		public async Task PlantedLoginCannotCaptureAnEmailAddressAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			// A record whose login is the user's email address. Any route that names a user by login can create one.
			IUser planted = await UserCollection.FindOrAddUserByLoginAsync("jane.doe@example.com");
			Assert.AreNotEqual(_jane.Id, planted.Id);

			int jobCount = await CountJobsAsync();
			AssertRefused(await CreateJobAsync(Bot, "jane.doe@example.com"), StatusCodes.Status400BadRequest, "the login of one user and the email address of another");
			Assert.AreEqual(jobCount, await CountJobsAsync());

			// The user can still be named by login
			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe"));
			Assert.AreEqual(_jane.Id, job.StartedByUserId);
		}

		[TestMethod]
		public async Task JobStartedOnBehalfOfAUserIsNotSubmittedAutomaticallyAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			// The flag is refused when the job is started
			int jobCount = await CountJobsAsync();
			AssertRefused(await CreateJobAsync(Bot, "jane.doe", x => x.AutoSubmit = true), StatusCodes.Status400BadRequest, "cannot be submitted automatically");
			Assert.AreEqual(jobCount, await CountJobsAsync());

			// And afterwards, whoever asks
			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe"));
			AssertRefused(await JobsController.UpdateJobAsync(job.Id, new UpdateJobRequest { AutoSubmit = true }), StatusCodes.Status400BadRequest, "cannot be submitted automatically");
			Assert.IsFalse((await JobService.GetJobAsync(job.Id))!.AutoSubmit);

			// Other changes to the job are not affected, and neither is any other job
			Assert.IsInstanceOfType<OkResult>(await JobsController.UpdateJobAsync(job.Id, new UpdateJobRequest { Name = "renamed", AutoSubmit = false }));
			Assert.IsInstanceOfType<OkResult>(await JobsController.UpdateJobAsync(_fixture.Job1.Id, new UpdateJobRequest { AutoSubmit = true }));
			Assert.IsTrue((await JobService.GetJobAsync(_fixture.Job1.Id))!.AutoSubmit);
		}

		[TestMethod]
		public async Task JobStartedOnBehalfOfAUserCannotUseBisectTasksAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe"));
			ClaimsPrincipal jobToken = CreateJobToken(job);

			// A bisect task starts jobs, and so does restarting one or changing what it considers
			BisectTasksController controller = BisectTasksController;
			controller.ControllerContext.HttpContext.User = jobToken;
			AssertRefused((await controller.CreateAsync(new CreateBisectTaskRequest { JobId = job.Id, NodeName = "Compile" })).Result!, StatusCodes.Status403Forbidden, "cannot start a bisect task");
			AssertRefused(await controller.UpdateAsync(new BisectTaskId(BinaryIdUtils.CreateNew()), new UpdateBisectTaskRequest { Cancel = false }, CancellationToken.None), StatusCodes.Status403Forbidden, "cannot change a bisect task");

			// Any other caller gets past that check. Bisection is switched off in this configuration, which is the next thing checked.
			AssertRefused((await BisectTasksController.CreateAsync(new CreateBisectTaskRequest { JobId = job.Id, NodeName = "Compile" })).Result!, StatusCodes.Status400BadRequest, "Bisection is currently disabled");
		}

		[TestMethod]
		public async Task JobsStartedByAServiceAccountForUsersCanBeListedAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);

			IJob forJane = await GetCreatedJobAsync(await CreateJobAsync(Bot, "jane.doe"));
			IJob own = await GetCreatedJobAsync(await CreateJobAsync(Bot, null));

			// The jobs it started for users, and not the ones it started as itself
			List<GetJobResponse> jobs = (await JobsController.FindJobsAsync(startedViaUserId: _bot.Id.ToString())).Value!.ConvertAll(x => (GetJobResponse)x);
			CollectionAssert.AreEqual(new[] { forJane.Id }, jobs.Select(x => x.Id).ToArray());

			// The filter combines with the others
			jobs = (await JobsController.FindJobsAsync(startedViaUserId: _bot.Id.ToString(), startedByUserId: _jane.Id.ToString())).Value!.ConvertAll(x => (GetJobResponse)x);
			CollectionAssert.AreEqual(new[] { forJane.Id }, jobs.Select(x => x.Id).ToArray());

			jobs = (await JobsController.FindJobsAsync(startedViaUserId: _jane.Id.ToString())).Value!.ConvertAll(x => (GetJobResponse)x);
			Assert.AreEqual(0, jobs.Count);

			// Without it, both of the service account's jobs are found with the fixture's
			jobs = (await JobsController.FindJobsAsync()).Value!.ConvertAll(x => (GetJobResponse)x);
			Assert.IsTrue(jobs.Any(x => x.Id == forJane.Id) && jobs.Any(x => x.Id == own.Id));

			// The account is named by its id. Its login is refused, rather than answered with a server error.
			AssertRefused((await JobsController.FindJobsAsync(startedViaUserId: BotLogin)).Result!, StatusCodes.Status400BadRequest, "is not the id of a user");
		}

		[TestMethod]
		public async Task JobIsAttributedToTheOwnerOfTheServiceAccountAsync()
		{
			// The account names no user, and needs no permission beyond the one to start the job. It may also subscribe to its jobs.
			await SetupAsync(JobAclAction.CreateJob, NotificationAclAction.CreateSubscription);
			ClaimsPrincipal ownedBot = new ClaimsPrincipal(CreateBotIdentity(ownerLogin: "jane.doe"));

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(ownedBot, null));
			Assert.AreEqual(_jane.Id, job.StartedByUserId);
			Assert.AreEqual(_bot.Id, job.StartedViaUserId);

			// Only the attribution changes. This is not a job that was started on behalf of a user the account named, and for
			// notifications and preferences the account is still the one acting.
			Assert.IsFalse(job.IsStartedOnBehalfOfUser());
			Assert.IsFalse(job.Claims.Any(x => x.Type == HordeClaimTypes.OnBehalfOf));
			Assert.AreEqual(_bot.Id, job.GetActingUserId());

			// The job runs with the account's claims
			CollectionAssert.AreEqual(new[] { _bot.Id.ToString() }, job.Claims.Where(x => x.Type == HordeClaimTypes.UserId).Select(x => x.Value).ToArray());
			Assert.IsTrue(job.Claims.Any(x => x.Type == HordeClaimTypes.ExternalRole && x.Value == RoleId));

			// The owner did not ask for the job. The account is subscribed to it, as it was before it had an owner. The owner is
			// not, and their settings are left alone.
			Assert.IsNotNull(job.NotificationTriggerId);
			Assert.IsNull(await NotificationService.GetSubscriptionsAsync(job.NotificationTriggerId.Value, CreateUserPrincipal(_jane.Id), CancellationToken.None));
			INotificationSubscription? subscription = await NotificationService.GetSubscriptionsAsync(job.NotificationTriggerId.Value, CreateUserPrincipal(_bot.Id), CancellationToken.None);
			Assert.IsNotNull(subscription);
			Assert.IsTrue(subscription.Slack);
			IUserSettings settings = await UserCollection.GetSettingsAsync(_jane.Id);
			Assert.AreEqual(0, settings.PinnedJobIds.Count);
			Assert.IsTrue(settings.JobTemplateSettings == null || settings.JobTemplateSettings.Count == 0);

			// The response names both, and the job is listed with the others the account started for users
			GetJobResponse response = (GetJobResponse)(await JobsController.GetJobAsync(job.Id)).Value!;
			Assert.AreEqual(_jane.Id, response.StartedByUserInfo?.Id);
			Assert.AreEqual(_bot.Id, response.StartedViaUserInfo?.Id);

			List<GetJobResponse> jobs = (await JobsController.FindJobsAsync(startedViaUserId: _bot.Id.ToString())).Value!.ConvertAll(x => (GetJobResponse)x);
			CollectionAssert.AreEqual(new[] { job.Id }, jobs.Select(x => x.Id).ToArray());
		}

		[TestMethod]
		public async Task OwnerAnswersOnlyForWhatTheAccountMayStartAsync()
		{
			// The role may not start jobs. The request also carries the credential of an administrator, who may.
			await SetupAsync();
			IUser admin = await UserCollection.FindOrAddUserByLoginAsync("an.admin");
			ClaimsIdentity adminIdentity = new ClaimsIdentity([HordeClaims.AdminClaim.ToClaim(), new Claim(HordeClaimTypes.UserId, admin.Id.ToString())], "Cookies");

			// The account is the one starting the job
			ClaimsPrincipal both = WithSecondCredential(CreateBotIdentity(ownerLogin: "jane.doe"), adminIdentity);
			Assert.AreEqual(_bot.Id, both.GetUserId());
			AssertRefused(await CreateJobAsync(new ClaimsPrincipal(CreateBotIdentity(ownerLogin: "jane.doe")), null), StatusCodes.Status403Forbidden, "CreateJob permission");

			// The administrator's credential lets the job through. The owner does not answer for it: it is recorded as it would
			// have been before accounts had owners.
			IJob job = await GetCreatedJobAsync(await CreateJobAsync(both, null));
			Assert.AreEqual(_bot.Id, job.StartedByUserId);
			Assert.IsNull(job.StartedViaUserId);

			// The account may start jobs in the stream, and not from the second template, which does not inherit the stream's permissions
			await UpdateConfigAsync(config =>
			{
				_fixture.StreamConfig!.Acl.Entries = [CreateRoleEntry(JobAclAction.CreateJob)];
				_fixture.StreamConfig!.Templates.First(x => x.Id == _fixture.TemplateRefId2).Acl.Inherit = false;
			});

			job = await GetCreatedJobAsync(await CreateJobAsync(both, null, templateId: _fixture.TemplateRefId2));
			Assert.AreEqual(_bot.Id, job.StartedByUserId);
			Assert.IsNull(job.StartedViaUserId);

			// Where the account may start the job itself, its owner answers for it, and the job runs with the account's claims alone
			job = await GetCreatedJobAsync(await CreateJobAsync(both, null, templateId: _fixture.TemplateRefId1));
			Assert.AreEqual(_jane.Id, job.StartedByUserId);
			Assert.AreEqual(_bot.Id, job.StartedViaUserId);
			CollectionAssert.AreEqual(new[] { _bot.Id.ToString() }, job.Claims.Where(x => x.Type == HordeClaimTypes.UserId).Select(x => x.Value).ToArray());
			Assert.IsFalse(job.Claims.Any(x => x.Type == HordeClaims.AdminClaim.Type && x.Value == HordeClaims.AdminClaim.Value));

			// So a job that is started from inside that job is attributed in the same way
			IJob child = await GetCreatedJobAsync(await CreateJobAsync(CreateJobToken(job), null, templateId: _fixture.TemplateRefId1));
			Assert.AreEqual(_jane.Id, child.StartedByUserId);
			Assert.AreEqual(_bot.Id, child.StartedViaUserId);

			// The other way round: the second template lets the role start jobs, and the stream does not. Both are needed.
			await UpdateConfigAsync(config =>
			{
				_fixture.StreamConfig!.Acl.Entries = [];
				_fixture.StreamConfig!.Templates.First(x => x.Id == _fixture.TemplateRefId2).Acl.Entries = [CreateRoleEntry(JobAclAction.CreateJob)];
			});

			job = await GetCreatedJobAsync(await CreateJobAsync(both, null, templateId: _fixture.TemplateRefId2));
			Assert.AreEqual(_bot.Id, job.StartedByUserId);
			Assert.IsNull(job.StartedViaUserId);
		}

		[TestMethod]
		public async Task TokenThatHoldsTwoCredentialsIsNotAttributedToAnOwnerAsync()
		{
			await SetupAsync(JobAclAction.CreateJob);
			IUser admin = await UserCollection.FindOrAddUserByLoginAsync("an.admin");

			// A token that Horde issued for a request with two credentials holds the claims of both as one identity. The first
			// user id in it is the account's, so the account starts the job, but the token does not say whose the owner is.
			List<Claim> claims = [.. CreateBotIdentity(ownerLogin: "jane.doe").Claims, HordeClaims.AdminClaim.ToClaim(), new Claim(HordeClaimTypes.UserId, admin.Id.ToString())];
			ClaimsPrincipal issued = new ClaimsPrincipal(new ClaimsIdentity(claims, HordeTokenScheme));
			Assert.AreEqual(_bot.Id, issued.GetUserId());

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(issued, null));
			Assert.AreEqual(_bot.Id, job.StartedByUserId);
			Assert.IsNull(job.StartedViaUserId);

			// The token of that job holds the same claims, and a job started with it is recorded in the same way
			IJob child = await GetCreatedJobAsync(await CreateJobAsync(CreateJobToken(job), null));
			Assert.AreEqual(_bot.Id, child.StartedByUserId);
			Assert.IsNull(child.StartedViaUserId);
		}

		[TestMethod]
		public async Task OwnerThatIsNotAUserFallsBackToTheAccountAsync()
		{
			await SetupAsync(JobAclAction.CreateJob);
			await UserCollection.FindOrAddUserByLoginAsync("corp:acme.other-bot");

			// A login that no user has, another service account, and the account itself
			foreach (string ownerLogin in new[] { "nobody", "corp:acme.other-bot", BotLogin })
			{
				ClaimsPrincipal ownedBot = new ClaimsPrincipal(CreateBotIdentity(ownerLogin: ownerLogin));

				IJob job = await GetCreatedJobAsync(await CreateJobAsync(ownedBot, null));
				Assert.AreEqual(_bot.Id, job.StartedByUserId, ownerLogin);
				Assert.IsNull(job.StartedViaUserId, ownerLogin);
			}

			// Naming an owner never creates a user
			Assert.IsNull(await UserCollection.FindUserByLoginAsync("nobody"));
		}

		[TestMethod]
		public async Task NamedUserTakesPrecedenceOverTheOwnerAsync()
		{
			await SetupAsync(JobAclAction.CreateJob, JobAclAction.CreateJobOnBehalfOf);
			await UserCollection.FindOrAddUserByLoginAsync("john.doe");
			ClaimsPrincipal ownedBot = new ClaimsPrincipal(CreateBotIdentity(ownerLogin: "john.doe"));

			IJob job = await GetCreatedJobAsync(await CreateJobAsync(ownedBot, "jane.doe"));
			Assert.AreEqual(_jane.Id, job.StartedByUserId);
			Assert.AreEqual(_bot.Id, job.StartedViaUserId);
			Assert.IsTrue(job.IsStartedOnBehalfOfUser());
			Assert.AreEqual(_jane.Id, job.GetActingUserId());
		}

		[TestMethod]
		public async Task JobAttributedToAnOwnerIsNotRestrictedAsync()
		{
			await SetupAsync(JobAclAction.CreateJob);
			ClaimsPrincipal ownedBot = new ClaimsPrincipal(CreateBotIdentity(ownerLogin: "jane.doe"));

			// It can be submitted automatically, when it is started and afterwards
			IJob job = await GetCreatedJobAsync(await CreateJobAsync(ownedBot, null, x => x.AutoSubmit = true));
			Assert.AreEqual(_jane.Id, job.StartedByUserId);
			Assert.IsTrue(job.AutoSubmit);
			Assert.IsInstanceOfType<OkResult>(await JobsController.UpdateJobAsync(job.Id, new UpdateJobRequest { AutoSubmit = false }));
			Assert.IsInstanceOfType<OkResult>(await JobsController.UpdateJobAsync(job.Id, new UpdateJobRequest { AutoSubmit = true }));
			Assert.IsTrue((await JobService.GetJobAsync(job.Id))!.AutoSubmit);

			// Its steps can start jobs, as a child of it, and those are attributed in the same way
			ClaimsPrincipal jobToken = CreateJobToken(job);
			IJob child = await GetCreatedJobAsync(await CreateJobAsync(jobToken, null, x => x.ParentJobId = job.Id.ToString()));
			Assert.AreEqual(_jane.Id, child.StartedByUserId);
			Assert.AreEqual(_bot.Id, child.StartedViaUserId);

			// And its steps are not refused a bisect task. Bisection is switched off in this configuration, which is the next thing checked.
			BisectTasksController controller = BisectTasksController;
			controller.ControllerContext.HttpContext.User = jobToken;
			AssertRefused((await controller.CreateAsync(new CreateBisectTaskRequest { JobId = job.Id, NodeName = "Compile" })).Result!, StatusCodes.Status400BadRequest, "Bisection is currently disabled");
		}
	}
}
