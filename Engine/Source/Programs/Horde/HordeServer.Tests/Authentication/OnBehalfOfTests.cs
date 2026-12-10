// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Claims;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde;
using EpicGames.Horde.Users;
using HordeServer.Authentication;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.Mvc.Abstractions;
using Microsoft.AspNetCore.Mvc.ApplicationParts;
using Microsoft.AspNetCore.Mvc.Filters;
using Microsoft.AspNetCore.Routing;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace HordeServer.Tests.Authentication
{
	/// <summary>
	/// Controller for testing the header filter through the MVC pipeline, where the framework supplies the filters of an action
	/// </summary>
	[ApiController]
	[RejectUnsupportedOnBehalfOf]
	[Route("/api/v1/onbehalfoftest")]
	public class OnBehalfOfTestController : ControllerBase
	{
		/// <summary>An action that only reads</summary>
		[HttpGet]
		public ActionResult Read() => Ok("read");

		/// <summary>An action that honours the header</summary>
		[HttpPost]
		[SupportsOnBehalfOf]
		public ActionResult Create() => Ok("create");

		/// <summary>An action that changes something, and does not honour the header</summary>
		[HttpPut]
		public ActionResult Update() => Ok("update");

		/// <summary>Another action that changes something, and does not honour the header</summary>
		[HttpDelete]
		public ActionResult Delete() => Ok("delete");
	}

	[TestClass]
	public sealed class OnBehalfOfTests
	{
		static readonly UserId s_serviceAccountUserId = UserId.Parse("65d4f282ff286703e0609c01");
		static readonly UserId s_personUserId = UserId.Parse("65d4f282ff286703e0609c02");
		static readonly UserId s_otherPersonUserId = UserId.Parse("65d4f282ff286703e0609c03");

		const string ServiceAccountLogin = "corp:acme.build-bot";

		static ExternalIssuerConfig CreateIssuerConfig()
			=> new ExternalIssuerConfig { Name = "corp", Issuer = "https://auth.example.com", Audience = "horde", MaxTokenAge = TimeSpan.FromHours(8.0) };

		static ClaimsIdentity CreateServiceAccountIdentity(string? authenticationType = null)
			=> ExternalIssuerAuthHandler.CreateIdentity(ServiceAccountLogin, s_serviceAccountUserId, [], authenticationType ?? CreateIssuerConfig().AuthenticationScheme);

		static IUser CreateUser(UserId id, string login, string? email = null)
		{
			Mock<IUser> user = new Mock<IUser>();
			user.SetupGet(x => x.Id).Returns(id);
			user.SetupGet(x => x.Login).Returns(login);
			user.SetupGet(x => x.Name).Returns(login);
			user.SetupGet(x => x.Email).Returns(email);
			return user.Object;
		}

		// A user collection holding the given users. Logins and email addresses are matched without regard to case, as the real one does.
		static Mock<IUserCollection> CreateUserCollection(params IUser[] users)
		{
			Mock<IUserCollection> userCollection = new Mock<IUserCollection>();
			userCollection.Setup(x => x.FindUserByLoginAsync(It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync((string login, CancellationToken cancellationToken) => users.FirstOrDefault(x => String.Equals(x.Login, login, StringComparison.OrdinalIgnoreCase)));
			userCollection.Setup(x => x.FindUsersByEmailAsync(It.IsAny<string>(), It.IsAny<int>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync((string email, int maxResults, CancellationToken cancellationToken) => users.Where(x => String.Equals(x.Email, email, StringComparison.OrdinalIgnoreCase)).Take(maxResults).ToList());
			return userCollection;
		}

		static HttpRequest CreateRequest(params string[] headerValues)
		{
			DefaultHttpContext httpContext = new DefaultHttpContext();
			httpContext.Request.Method = HttpMethods.Post;
			if (headerValues.Length > 0)
			{
				httpContext.Request.Headers[HordeHttpHeaders.OnBehalfOf] = headerValues;
			}
			return httpContext.Request;
		}

		// The login of the owner that a job started by the given user is attributed to, if any
		static string? FindOwnerLogin(ClaimsPrincipal principal, UserId starterId)
			=> OnBehalfOf.TryFindOwnedAccount(principal, starterId, out _, out string? ownerLogin) ? ownerLogin : null;

		static ClaimsIdentity CreateOwnedAccountIdentity(string ownerLogin = "jane.doe")
			=> ExternalIssuerAuthHandler.CreateIdentity(ServiceAccountLogin, s_serviceAccountUserId, [], CreateIssuerConfig().AuthenticationScheme, ownerLogin);

		static void AssertFailed(OnBehalfOfResult result, string expectedMessage)
		{
			Assert.IsNull(result.User);
			Assert.IsNotNull(result.Error);
			StringAssert.Contains(result.Error, expectedMessage, StringComparison.Ordinal);
		}

		[TestMethod]
		public void SchemeNameStartsWithTheSharedPrefix()
		{
			// The helper recognises a service account by this name, and plugins cannot see the issuer configuration
			Assert.AreEqual("ExternalIssuer:corp", CreateIssuerConfig().AuthenticationScheme);
			Assert.IsTrue(CreateIssuerConfig().AuthenticationScheme.StartsWith(OnBehalfOf.ExternalIssuerSchemePrefix, StringComparison.Ordinal));
		}

		[TestMethod]
		public void ServiceAccountIsRecognisedByHowItAuthenticated()
		{
			ClaimsPrincipal? serviceAccount = OnBehalfOf.FindServiceAccount(new ClaimsPrincipal(CreateServiceAccountIdentity()));
			Assert.IsNotNull(serviceAccount);
			Assert.AreEqual(s_serviceAccountUserId, serviceAccount.GetUserId());
		}

		[TestMethod]
		public void TokenWithTheSameClaimsIsNotAServiceAccount()
		{
			// The token that a job's steps run with is issued by Horde, and carries the claims of whoever started the job
			foreach (string authenticationType in new[] { OnBehalfOf.ServerTokenAuthenticationType, "AuthenticationTypes.Federation", ServiceAccountAuthHandler.AuthenticationScheme, "externalissuer:corp" })
			{
				ClaimsIdentity identity = CreateServiceAccountIdentity(authenticationType);
				Assert.IsNotNull(identity.FindFirst(HordeClaimTypes.ExternalSubject));
				Assert.IsNull(OnBehalfOf.FindServiceAccount(new ClaimsPrincipal(identity)), authenticationType);
			}
		}

		[TestMethod]
		public void IdentityThatIsNotAuthenticatedIsNotAServiceAccount()
		{
			ClaimsIdentity identity = new ClaimsIdentity(CreateServiceAccountIdentity().Claims);
			Assert.IsFalse(identity.IsAuthenticated);
			Assert.IsNull(OnBehalfOf.FindServiceAccount(new ClaimsPrincipal(identity)));
		}

		[TestMethod]
		public void OnlyTheServiceAccountIdentityIsReturned()
		{
			// A request that carries two credentials has the identities of both. Permissions for the header are checked against
			// the service account alone.
			ClaimsIdentity person = new ClaimsIdentity([HordeClaims.AdminClaim.ToClaim(), new Claim(HordeClaimTypes.UserId, s_personUserId.ToString())], "Cookies");
			ClaimsPrincipal principal = new ClaimsPrincipal([person, CreateServiceAccountIdentity()]);
			Assert.IsTrue(principal.HasAdminClaim());

			ClaimsPrincipal? serviceAccount = OnBehalfOf.FindServiceAccount(principal);
			Assert.IsNotNull(serviceAccount);
			Assert.AreEqual(1, serviceAccount.Identities.Count());
			Assert.IsFalse(serviceAccount.HasAdminClaim());
			Assert.AreEqual(s_serviceAccountUserId, serviceAccount.GetUserId());
		}

		[TestMethod]
		public void PrincipalFromAJobStartedOnBehalfOfAUser()
		{
			Claim marker = new Claim(HordeClaimTypes.OnBehalfOf, s_personUserId.ToString());

			// The token for the job's steps is issued by Horde from the job's claims
			ClaimsIdentity jobToken = new ClaimsIdentity([.. CreateServiceAccountIdentity().Claims, marker], OnBehalfOf.ServerTokenAuthenticationType);
			Assert.IsTrue(OnBehalfOf.IsFromJobStartedOnBehalfOf(new ClaimsPrincipal(jobToken)));

			// A second credential on the request does not hide it
			ClaimsIdentity person = new ClaimsIdentity([HordeClaims.AdminClaim.ToClaim()], "Cookies");
			Assert.IsTrue(OnBehalfOf.IsFromJobStartedOnBehalfOf(new ClaimsPrincipal([person, jobToken])));

			// Claim types are compared without regard to case, as they are when a permission is checked
			ClaimsIdentity upperCase = new ClaimsIdentity([new Claim(HordeClaimTypes.OnBehalfOf.ToUpperInvariant(), s_personUserId.ToString())], OnBehalfOf.ServerTokenAuthenticationType);
			Assert.IsTrue(OnBehalfOf.IsFromJobStartedOnBehalfOf(new ClaimsPrincipal(upperCase)));

			// The service account itself, and the token of a job it started as itself, do not hold it
			Assert.IsFalse(OnBehalfOf.IsFromJobStartedOnBehalfOf(new ClaimsPrincipal(CreateServiceAccountIdentity())));
			Assert.IsFalse(OnBehalfOf.IsFromJobStartedOnBehalfOf(new ClaimsPrincipal(CreateServiceAccountIdentity(OnBehalfOf.ServerTokenAuthenticationType))));
		}

		[TestMethod]
		public void OwnerOfTheAccountThatStartsAJob()
		{
			ClaimsIdentity account = CreateOwnedAccountIdentity();
			Assert.IsTrue(OnBehalfOf.TryFindOwnedAccount(new ClaimsPrincipal(account), s_serviceAccountUserId, out ClaimsIdentity? found, out string? ownerLogin));
			Assert.AreSame(account, found);
			Assert.AreEqual("jane.doe", ownerLogin);

			// The token of a job that the account started carries the same claims, so a job started from inside it has the same owner
			ClaimsIdentity jobToken = new ClaimsIdentity(account.Claims, OnBehalfOf.ServerTokenAuthenticationType);
			Assert.AreEqual("jane.doe", FindOwnerLogin(new ClaimsPrincipal(jobToken), s_serviceAccountUserId));

			// An account with no owner
			Assert.IsFalse(OnBehalfOf.TryFindOwnedAccount(new ClaimsPrincipal(CreateServiceAccountIdentity()), s_serviceAccountUserId, out found, out ownerLogin));
			Assert.IsNull(found);
			Assert.IsNull(ownerLogin);

			// A job that somebody else starts is not the account's
			Assert.IsNull(FindOwnerLogin(new ClaimsPrincipal(account), s_personUserId));

			// The claim only counts on the identity of an external subject
			ClaimsIdentity other = new ClaimsIdentity([new Claim(HordeClaimTypes.UserId, s_serviceAccountUserId.ToString()), new Claim(HordeClaimTypes.ExternalOwner, "jane.doe")], OnBehalfOf.ServerTokenAuthenticationType);
			Assert.IsNull(FindOwnerLogin(new ClaimsPrincipal(other), s_serviceAccountUserId));
		}

		[TestMethod]
		public void OwnerOnlyCountsWhereTheServerPutIt()
		{
			// The server puts the owner on the identity that an external issuer authenticated, and it reaches the tokens that the
			// server issues for the account's jobs. The same claims anywhere else are ignored: a bearer token from the identity
			// provider, an account with configured claims, a session cookie, an identity that was not authenticated, or an
			// authentication type that only resembles one of the two
			ClaimsIdentity account = CreateOwnedAccountIdentity();
			foreach (string? authenticationType in new[] { "AuthenticationTypes.Federation", ServiceAccountAuthHandler.AuthenticationScheme, "Cookies", null, "externalissuer:corp", "serverjwt" })
			{
				ClaimsIdentity identity = new ClaimsIdentity(account.Claims, authenticationType);
				Assert.IsNull(FindOwnerLogin(new ClaimsPrincipal(identity), s_serviceAccountUserId), authenticationType ?? "(none)");
			}
		}

		[TestMethod]
		public void OwnedAccountIsReturnedWithoutASecondCredential()
		{
			// A request that carries two credentials has the identities of both. The server puts the identity of the external
			// issuer first, so the account is the one starting the job. What the account may start is checked against the
			// identity that is returned, which holds none of the other credential's claims. The order does not change that.
			ClaimsIdentity account = CreateOwnedAccountIdentity();
			ClaimsIdentity person = new ClaimsIdentity([HordeClaims.AdminClaim.ToClaim(), new Claim(HordeClaimTypes.UserId, s_personUserId.ToString())], "Cookies");
			Assert.AreEqual(s_serviceAccountUserId, new ClaimsPrincipal([account, person]).GetUserId());

			foreach (ClaimsPrincipal both in new[] { new ClaimsPrincipal([account, person]), new ClaimsPrincipal([person, account]) })
			{
				Assert.IsTrue(both.HasAdminClaim());

				Assert.IsTrue(OnBehalfOf.TryFindOwnedAccount(both, s_serviceAccountUserId, out ClaimsIdentity? found, out string? ownerLogin));
				Assert.AreSame(account, found);
				Assert.AreEqual("jane.doe", ownerLogin);
				Assert.IsFalse(new ClaimsPrincipal(found).HasAdminClaim());

				// A job that is started as the user is not the account's
				Assert.IsNull(FindOwnerLogin(both, s_personUserId));
			}
		}

		[TestMethod]
		public void OwnerOnAnIdentityThatHoldsTwoCredentialsIsIgnored()
		{
			// A token that the server issues for a request with two credentials holds the claims of both as one identity. Nothing
			// in it says which of the two user ids the owner belongs to, whichever comes first.
			ClaimsIdentity account = CreateOwnedAccountIdentity();
			Claim person = new Claim(HordeClaimTypes.UserId, s_personUserId.ToString());
			foreach (Claim[] claims in new Claim[][] { [.. account.Claims, person], [person, .. account.Claims] })
			{
				ClaimsPrincipal issued = new ClaimsPrincipal(new ClaimsIdentity(claims, OnBehalfOf.ServerTokenAuthenticationType));
				Assert.IsNull(FindOwnerLogin(issued, s_serviceAccountUserId));
				Assert.IsNull(FindOwnerLogin(issued, s_personUserId));
			}

			// The same goes for two owners, and for two external subjects
			ClaimsIdentity twoOwners = new ClaimsIdentity([.. account.Claims, new Claim(HordeClaimTypes.ExternalOwner, "john.doe")], OnBehalfOf.ServerTokenAuthenticationType);
			Assert.IsNull(FindOwnerLogin(new ClaimsPrincipal(twoOwners), s_serviceAccountUserId));

			ClaimsIdentity twoSubjects = new ClaimsIdentity([.. account.Claims, new Claim(HordeClaimTypes.ExternalSubject, "corp:acme.other-bot")], OnBehalfOf.ServerTokenAuthenticationType);
			Assert.IsNull(FindOwnerLogin(new ClaimsPrincipal(twoSubjects), s_serviceAccountUserId));

			// And for an owner with no value, or a user id that is not one
			ClaimsIdentity emptyOwner = new ClaimsIdentity([.. CreateServiceAccountIdentity().Claims, new Claim(HordeClaimTypes.ExternalOwner, String.Empty)], CreateIssuerConfig().AuthenticationScheme);
			Assert.IsNull(FindOwnerLogin(new ClaimsPrincipal(emptyOwner), s_serviceAccountUserId));

			ClaimsIdentity badUserId = new ClaimsIdentity([new Claim(HordeClaimTypes.UserId, "not-an-id"), new Claim(HordeClaimTypes.ExternalSubject, ServiceAccountLogin), new Claim(HordeClaimTypes.ExternalOwner, "jane.doe")], OnBehalfOf.ServerTokenAuthenticationType);
			Assert.IsNull(FindOwnerLogin(new ClaimsPrincipal(badUserId), s_serviceAccountUserId));
		}

		[TestMethod]
		public void ExternalSubjectLogins()
		{
			Assert.IsTrue(OnBehalfOf.IsExternalSubjectLogin(ServiceAccountLogin));
			Assert.IsFalse(OnBehalfOf.IsExternalSubjectLogin("jane.doe"));
			Assert.IsFalse(OnBehalfOf.IsExternalSubjectLogin("jane.doe@example.com"));
		}

		[TestMethod]
		public void RequestWithoutTheHeader()
		{
			Assert.IsFalse(OnBehalfOf.IsRequested(CreateRequest()));
			Assert.IsTrue(OnBehalfOf.IsRequested(CreateRequest("jane.doe")));

			// A header with no value still counts as sent, so that it is refused rather than ignored
			Assert.IsTrue(OnBehalfOf.IsRequested(CreateRequest("")));
			Assert.IsTrue(OnBehalfOf.IsRequested(CreateRequest("   ")));
		}

		[TestMethod]
		public async Task ResolvesALoginAsync()
		{
			IUser jane = CreateUser(s_personUserId, "jane.doe", "jane.doe@example.com");
			Mock<IUserCollection> userCollection = CreateUserCollection(jane);

			OnBehalfOfResult result = await OnBehalfOf.ResolveUserAsync(CreateRequest("  Jane.Doe "), userCollection.Object);
			Assert.IsNull(result.Error);
			Assert.AreSame(jane, result.User);

			// A value without an '@' is never tried as an email address
			userCollection.Verify(x => x.FindUsersByEmailAsync(It.IsAny<string>(), It.IsAny<int>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		public async Task ResolvesAnEmailAddressThatOneUserHasAsync()
		{
			IUser jane = CreateUser(s_personUserId, "jane.doe", "jane.doe@example.com");
			IUser john = CreateUser(s_otherPersonUserId, "john.doe", "john.doe@example.com");

			OnBehalfOfResult result = await OnBehalfOf.ResolveUserAsync(CreateRequest("JANE.DOE@example.com"), CreateUserCollection(jane, john).Object);
			Assert.IsNull(result.Error);
			Assert.AreSame(jane, result.User);
		}

		[TestMethod]
		public async Task ValueThatIsOneUsersLoginAndAnothersEmailAddressIsRefusedAsync()
		{
			// Anything that names a user can create a record with that login, so a login that is someone else's email address
			// must not capture a request that names them by it
			IUser byLogin = CreateUser(s_personUserId, "shared@example.com");
			IUser byEmail = CreateUser(s_otherPersonUserId, "john.doe", "shared@example.com");
			Mock<IUserCollection> userCollection = CreateUserCollection(byLogin, byEmail);

			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest("shared@example.com"), userCollection.Object), "the login of one user and the email address of another");

			// The other user can still be named by their own login
			Assert.AreSame(byEmail, (await OnBehalfOf.ResolveUserAsync(CreateRequest("john.doe"), userCollection.Object)).User);
		}

		[TestMethod]
		public async Task BothLookupsAreMadeForAValueWithAnAtSignAsync()
		{
			// A login match does not end the search: the email lookup is what finds a second user with a claim to the value
			IUser jane = CreateUser(s_personUserId, "jane.doe@example.com", "jane.doe@example.com");
			Mock<IUserCollection> userCollection = CreateUserCollection(jane);

			OnBehalfOfResult result = await OnBehalfOf.ResolveUserAsync(CreateRequest("jane.doe@example.com"), userCollection.Object);
			Assert.IsNull(result.Error);
			Assert.AreSame(jane, result.User);

			userCollection.Verify(x => x.FindUserByLoginAsync("jane.doe@example.com", It.IsAny<CancellationToken>()), Times.Once);
			userCollection.Verify(x => x.FindUsersByEmailAsync("jane.doe@example.com", 2, It.IsAny<CancellationToken>()), Times.Once);
		}

		[TestMethod]
		public async Task LoginThatIsAnEmailAddressCanBeNamedAsync()
		{
			// Some deployments use email addresses as logins. A user whose record has no email address of its own is still found.
			IUser jane = CreateUser(s_personUserId, "jane.doe@example.com");

			OnBehalfOfResult result = await OnBehalfOf.ResolveUserAsync(CreateRequest("jane.doe@example.com"), CreateUserCollection(jane).Object);
			Assert.IsNull(result.Error);
			Assert.AreSame(jane, result.User);
		}

		[TestMethod]
		public async Task LoginIsRefusedWhenTwoOtherUsersShareItAsAnEmailAddressAsync()
		{
			IUser byLogin = CreateUser(s_personUserId, "team@example.com", "team@example.com");
			IUser other = CreateUser(s_otherPersonUserId, "john.doe", "team@example.com");

			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest("team@example.com"), CreateUserCollection(byLogin, other).Object), "More than one user has the email address");
		}

		[TestMethod]
		public async Task EmailAddressSharedByTwoUsersIsRefusedAsync()
		{
			IUser first = CreateUser(s_personUserId, "jane.doe", "team@example.com");
			IUser second = CreateUser(s_otherPersonUserId, "john.doe", "team@example.com");

			OnBehalfOfResult result = await OnBehalfOf.ResolveUserAsync(CreateRequest("team@example.com"), CreateUserCollection(first, second).Object);
			AssertFailed(result, "More than one user has the email address");
		}

		[TestMethod]
		public async Task UnknownUserIsRefusedAsync()
		{
			Mock<IUserCollection> userCollection = CreateUserCollection(CreateUser(s_personUserId, "jane.doe", "jane.doe@example.com"));

			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest("nobody"), userCollection.Object), "not the login or email address of a user");
			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest("nobody@example.com"), userCollection.Object), "not the login or email address of a user");

			// Only a value with an '@' is tried as an email address
			userCollection.Verify(x => x.FindUsersByEmailAsync("nobody", It.IsAny<int>(), It.IsAny<CancellationToken>()), Times.Never);
			userCollection.Verify(x => x.FindUsersByEmailAsync("nobody@example.com", 2, It.IsAny<CancellationToken>()), Times.Once);
		}

		[TestMethod]
		public async Task ServiceAccountCannotBeNamedAsync()
		{
			IUser bot = CreateUser(s_serviceAccountUserId, ServiceAccountLogin);
			IUser botWithEmail = CreateUser(s_otherPersonUserId, "corp:acme.other-bot", "bots@example.com");
			Mock<IUserCollection> userCollection = CreateUserCollection(bot, botWithEmail);

			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest(ServiceAccountLogin), userCollection.Object), "which is a service account");
			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest("bots@example.com"), userCollection.Object), "which is a service account");
		}

		[TestMethod]
		public async Task MalformedHeaderIsRefusedAsync()
		{
			Mock<IUserCollection> userCollection = CreateUserCollection(CreateUser(s_personUserId, "jane.doe"), CreateUser(s_otherPersonUserId, "john.doe"));

			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest(), userCollection.Object), "must be sent once");
			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest("jane.doe", "john.doe"), userCollection.Object), "must be sent once");
			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest("   "), userCollection.Object), "is empty");
			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest("jane.doe, john.doe"), userCollection.Object), "must name one user");
			AssertFailed(await OnBehalfOf.ResolveUserAsync(CreateRequest(new string('a', OnBehalfOf.MaxValueLength + 1)), userCollection.Object), "is longer than");

			// None of these reach the user collection
			userCollection.Verify(x => x.FindUserByLoginAsync(It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		static ActionExecutingContext CreateActionContext(string method, bool sendHeader, params IFilterMetadata[] filters)
		{
			DefaultHttpContext httpContext = new DefaultHttpContext();
			httpContext.Request.Method = method;
			if (sendHeader)
			{
				httpContext.Request.Headers[HordeHttpHeaders.OnBehalfOf] = "jane.doe";
			}

			ActionContext actionContext = new ActionContext(httpContext, new RouteData(), new ActionDescriptor());
			return new ActionExecutingContext(actionContext, filters.ToList(), new Dictionary<string, object?>(), new object());
		}

		[TestMethod]
		public void HeaderIsRefusedOnAWriteThatDoesNotSupportIt()
		{
			RejectUnsupportedOnBehalfOfAttribute filter = new RejectUnsupportedOnBehalfOfAttribute();
			foreach (string method in new[] { HttpMethods.Post, HttpMethods.Put, HttpMethods.Patch, HttpMethods.Delete })
			{
				ActionExecutingContext context = CreateActionContext(method, sendHeader: true, filter);
				filter.OnActionExecuting(context);

				BadRequestObjectResult? result = context.Result as BadRequestObjectResult;
				Assert.IsNotNull(result, method);
				Assert.AreEqual(StatusCodes.Status400BadRequest, result.StatusCode);
			}
		}

		[TestMethod]
		public void HeaderIsAllowedOnAnActionThatSupportsIt()
		{
			RejectUnsupportedOnBehalfOfAttribute filter = new RejectUnsupportedOnBehalfOfAttribute();
			ActionExecutingContext context = CreateActionContext(HttpMethods.Post, sendHeader: true, filter, new SupportsOnBehalfOfAttribute());
			filter.OnActionExecuting(context);
			Assert.IsNull(context.Result);
		}

		[TestMethod]
		public void HeaderIsIgnoredOnARead()
		{
			RejectUnsupportedOnBehalfOfAttribute filter = new RejectUnsupportedOnBehalfOfAttribute();
			foreach (string method in new[] { HttpMethods.Get, HttpMethods.Head, HttpMethods.Options })
			{
				ActionExecutingContext context = CreateActionContext(method, sendHeader: true, filter);
				filter.OnActionExecuting(context);
				Assert.IsNull(context.Result, method);
			}
		}

		[TestMethod]
		public void WriteWithoutTheHeaderIsNotAffected()
		{
			RejectUnsupportedOnBehalfOfAttribute filter = new RejectUnsupportedOnBehalfOfAttribute();
			ActionExecutingContext context = CreateActionContext(HttpMethods.Put, sendHeader: false, filter);
			filter.OnActionExecuting(context);
			Assert.IsNull(context.Result);
		}

		[TestMethod]
		public async Task FilterRunsInTheMvcPipelineAsync()
		{
			// The tests above hand the filter its context. Here the framework builds it, which is what decides whether an attribute on
			// the controller runs for every action, and whether the attribute on an action that honours the header is seen.
			using IHost host = await new HostBuilder()
				.ConfigureWebHost(webBuilder => webBuilder
					.UseTestServer()
					.ConfigureServices(services =>
					{
						services.AddRouting();
						services.AddControllers().ConfigureApplicationPartManager(manager =>
						{
							manager.ApplicationParts.Clear();
							manager.ApplicationParts.Add(new AssemblyPart(typeof(OnBehalfOfTestController).Assembly));
						});
					})
					.Configure(app =>
					{
						app.UseRouting();
						app.UseEndpoints(endpoints => endpoints.MapControllers());
					}))
				.StartAsync();

			using HttpClient client = host.GetTestClient();

			async Task<HttpStatusCode> SendAsync(HttpMethod method, bool sendHeader)
			{
				using HttpRequestMessage request = new HttpRequestMessage(method, "/api/v1/onbehalfoftest");
				if (sendHeader)
				{
					request.Headers.Add(HordeHttpHeaders.OnBehalfOf, "jane.doe");
				}
				using HttpResponseMessage response = await client.SendAsync(request);
				return response.StatusCode;
			}

			Assert.AreEqual(HttpStatusCode.OK, await SendAsync(HttpMethod.Post, sendHeader: true));
			Assert.AreEqual(HttpStatusCode.BadRequest, await SendAsync(HttpMethod.Put, sendHeader: true));
			Assert.AreEqual(HttpStatusCode.BadRequest, await SendAsync(HttpMethod.Delete, sendHeader: true));
			Assert.AreEqual(HttpStatusCode.OK, await SendAsync(HttpMethod.Get, sendHeader: true));

			Assert.AreEqual(HttpStatusCode.OK, await SendAsync(HttpMethod.Put, sendHeader: false));
			Assert.AreEqual(HttpStatusCode.OK, await SendAsync(HttpMethod.Delete, sendHeader: false));

			await host.StopAsync();
		}
	}
}
