// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Security.Claims;
using EpicGames.Horde;
using EpicGames.Horde.Users;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Primitives;

namespace HordeServer.Users
{
	/// <summary>
	/// Outcome of resolving the user named by the on-behalf-of header
	/// </summary>
	public sealed class OnBehalfOfResult
	{
		/// <summary>
		/// The user that was named. Null if the header could not be resolved.
		/// </summary>
		public IUser? User { get; }

		/// <summary>
		/// Why the header could not be resolved. Null if <see cref="User"/> is set.
		/// </summary>
		public string? Error { get; }

		OnBehalfOfResult(IUser? user, string? error)
		{
			User = user;
			Error = error;
		}

		internal static OnBehalfOfResult Success(IUser user) => new OnBehalfOfResult(user, null);

		internal static OnBehalfOfResult Failure(string error) => new OnBehalfOfResult(null, error);
	}

	/// <summary>
	/// Support for the header a service account sends to name the user it is acting for (<see cref="HordeHttpHeaders.OnBehalfOf"/>).
	/// The header changes who an operation is attributed to. It never changes what the caller may do: the service account's own
	/// permissions decide that, and each endpoint that honours the header checks its own permission for doing so.
	/// </summary>
	public static class OnBehalfOf
	{
		/// <summary>
		/// Start of the authentication type of an identity that an external token issuer authenticated. The issuer's name follows.
		/// </summary>
		public const string ExternalIssuerSchemePrefix = "ExternalIssuer:";

		/// <summary>
		/// Authentication type of an identity from a token that this server issued, such as the one that a job's steps run with
		/// </summary>
		public const string ServerTokenAuthenticationType = "ServerJwt";

		/// <summary>
		/// Longest header value that is accepted
		/// </summary>
		public const int MaxValueLength = 256;

		/// <summary>
		/// Tests whether a request carries the header
		/// </summary>
		/// <param name="request">The request to check</param>
		public static bool IsRequested(HttpRequest request)
			=> request.Headers.ContainsKey(HordeHttpHeaders.OnBehalfOf);

		/// <summary>
		/// Finds the service account that is making a request: the identity that an external token issuer authenticated.
		///
		/// This looks at how the identity was authenticated, never at its claims. The token that a job's steps run with carries
		/// the claims of whoever started the job, including those of a service account, and must not be able to act for a user.
		/// The result holds that one identity, so that a permission is checked against the service account alone when the
		/// request carried a second credential.
		/// </summary>
		/// <param name="user">The principal making the request</param>
		/// <returns>A principal for the service account, or null if no external issuer authenticated the request</returns>
		public static ClaimsPrincipal? FindServiceAccount(ClaimsPrincipal user)
		{
			foreach (ClaimsIdentity identity in user.Identities)
			{
				if (IsFromExternalIssuer(identity))
				{
					return new ClaimsPrincipal(identity);
				}
			}
			return null;
		}

		static bool IsFromExternalIssuer(ClaimsIdentity identity)
			=> identity.IsAuthenticated && identity.AuthenticationType != null && identity.AuthenticationType.StartsWith(ExternalIssuerSchemePrefix, StringComparison.Ordinal);

		/// <summary>
		/// Finds the service account that is starting a job, when that account has an owner. The server puts the owner on the
		/// account's identity from the global config, and the token of a job that the account started carries it too, so a job
		/// started from inside such a job is attributed in the same way. The owner only changes who a job is attributed to.
		///
		/// The owner only counts on an identity that an external issuer authenticated, or on a token that this server issued.
		/// Those are the two places the server itself puts it. The same claim on any other identity, such as one from a token of
		/// the identity provider or from an account with configured claims, is ignored.
		///
		/// The identity has to hold one user id, one external subject and one owner. A token that the server issued for a
		/// request with more than one credential holds the claims of all of them as a single identity, and nothing in it says
		/// which of them the owner belongs to.
		///
		/// The result is the account's identity by itself. The caller checks what the account may do against it, because the
		/// principal making the request can hold a second credential with permissions that the account does not have.
		/// </summary>
		/// <param name="user">The principal making the request</param>
		/// <param name="starterId">Id of the user that the job would otherwise be recorded as started by</param>
		/// <param name="account">Receives the identity of the account</param>
		/// <param name="ownerLogin">Receives the login of the account's owner</param>
		/// <returns>True if the starter is a service account with an owner</returns>
		public static bool TryFindOwnedAccount(ClaimsPrincipal user, UserId starterId, [NotNullWhen(true)] out ClaimsIdentity? account, [NotNullWhen(true)] out string? ownerLogin)
		{
			foreach (ClaimsIdentity identity in user.Identities)
			{
				if (!IsFromExternalIssuer(identity) && !String.Equals(identity.AuthenticationType, ServerTokenAuthenticationType, StringComparison.Ordinal))
				{
					continue;
				}

				string? userId = FindOnlyValue(identity, HordeClaimTypes.UserId);
				if (userId == null || !UserId.TryParse(userId, out UserId identityUserId) || identityUserId != starterId)
				{
					continue;
				}

				string? owner = FindOnlyValue(identity, HordeClaimTypes.ExternalOwner);
				if (!String.IsNullOrEmpty(owner) && !String.IsNullOrEmpty(FindOnlyValue(identity, HordeClaimTypes.ExternalSubject)))
				{
					account = identity;
					ownerLogin = owner;
					return true;
				}
			}

			account = null;
			ownerLogin = null;
			return false;
		}

		/// <summary>
		/// Gets the value of a claim that an identity holds exactly once
		/// </summary>
		static string? FindOnlyValue(ClaimsIdentity identity, string type)
		{
			string? value = null;
			foreach (Claim claim in identity.FindAll(type))
			{
				if (value != null)
				{
					return null;
				}
				value = claim.Value;
			}
			return value;
		}

		/// <summary>
		/// Tests whether a login belongs to a principal from an external issuer. Those have the form "{prefix}:{subject}", and
		/// an issuer's prefix cannot contain a colon.
		/// </summary>
		/// <param name="login">Login of a user</param>
		public static bool IsExternalSubjectLogin(string login)
			=> login.Contains(':', StringComparison.Ordinal);

		/// <summary>
		/// Tests whether a principal is acting from inside a job that a service account started on behalf of a user. Such a job
		/// stores a claim (<see cref="HordeClaimTypes.OnBehalfOf"/>) that the token for its steps carries. A principal that
		/// holds it may not start jobs, or cause them to be started.
		/// </summary>
		/// <param name="user">The principal making the request</param>
		public static bool IsFromJobStartedOnBehalfOf(ClaimsPrincipal user)
			=> user.HasClaim(x => String.Equals(x.Type, HordeClaimTypes.OnBehalfOf, StringComparison.OrdinalIgnoreCase));

		/// <summary>
		/// Resolves the user named by the header on a request. The value is a login, which is unique. If it contains an '@' it
		/// may also be an email address, which is accepted only if exactly one user has it. A value that is the login of one
		/// user and the email address of another is refused rather than guessed at.
		///
		/// Call this after checking that the caller may use the header, so that a caller without the permission cannot use the
		/// answer to find out which users exist.
		/// </summary>
		/// <param name="request">The request carrying the header</param>
		/// <param name="userCollection">Collection of users</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		public static async Task<OnBehalfOfResult> ResolveUserAsync(HttpRequest request, IUserCollection userCollection, CancellationToken cancellationToken = default)
		{
			const string Header = HordeHttpHeaders.OnBehalfOf;

			StringValues values = request.Headers[Header];
			if (values.Count != 1)
			{
				return OnBehalfOfResult.Failure($"The {Header} header must be sent once, with one value");
			}

			string value = (values[0] ?? String.Empty).Trim();
			if (value.Length == 0)
			{
				return OnBehalfOfResult.Failure($"The {Header} header is empty");
			}
			if (value.Length > MaxValueLength)
			{
				return OnBehalfOfResult.Failure($"The {Header} header is longer than {MaxValueLength} characters");
			}
			if (value.Contains(',', StringComparison.Ordinal))
			{
				// Repeated headers can reach the server joined into one value
				return OnBehalfOfResult.Failure($"The {Header} header must name one user");
			}

			IUser? user = await userCollection.FindUserByLoginAsync(value, cancellationToken);
			if (value.Contains('@', StringComparison.Ordinal))
			{
				// The value may be one user's login and another user's email address. Anything that names a user can create a
				// record with that login, so the login is not preferred: the two lookups have to name the same user.
				IReadOnlyList<IUser> users = await userCollection.FindUsersByEmailAsync(value, 2, cancellationToken);
				if (users.Count > 1)
				{
					return OnBehalfOfResult.Failure($"More than one user has the email address '{value}'. Name the user by login instead.");
				}
				if (users.Count == 1)
				{
					if (user != null && user.Id != users[0].Id)
					{
						return OnBehalfOfResult.Failure($"The {Header} header names '{value}', which is the login of one user and the email address of another");
					}
					user = users[0];
				}
			}
			if (user == null)
			{
				return OnBehalfOfResult.Failure($"The {Header} header names '{value}', which is not the login or email address of a user");
			}
			if (IsExternalSubjectLogin(user.Login))
			{
				return OnBehalfOfResult.Failure($"The {Header} header names '{user.Login}', which is a service account");
			}

			return OnBehalfOfResult.Success(user);
		}
	}
}
