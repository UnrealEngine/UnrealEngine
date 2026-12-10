// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text.RegularExpressions;
using HordeServer.Users;

namespace HordeServer.Authentication
{
	/// <summary>
	/// An external OIDC issuer whose RS256 bearer tokens are accepted by the server
	/// </summary>
	public class ExternalIssuerConfig
	{
		/// <summary>
		/// Unique name for this issuer. Used to name the authentication scheme, and as the default subject prefix.
		/// </summary>
		public string Name { get; set; } = String.Empty;

		/// <summary>
		/// Expected value of the "iss" claim. Also used as the OIDC authority to fetch signing keys, unless
		/// <see cref="MetadataAddress"/> is set.
		/// </summary>
		public string Issuer { get; set; } = String.Empty;

		/// <summary>
		/// Expected value of the "aud" claim
		/// </summary>
		public string Audience { get; set; } = String.Empty;

		/// <summary>
		/// Optional URL of the OIDC discovery document. Defaults to {Issuer}/.well-known/openid-configuration.
		/// </summary>
		public string? MetadataAddress { get; set; }

		/// <summary>
		/// Prefix for subjects from this issuer. A token with "sub" equal to "foo" authenticates as the Horde user
		/// "{SubjectPrefix}:foo", which is also the value of the external subject claim. Defaults to <see cref="Name"/>.
		/// </summary>
		public string? SubjectPrefix { get; set; }

		/// <summary>
		/// Regular expression that the whole token subject ("sub") must match. Checked before a Horde user is created for the
		/// subject, so it bounds which of the issuer's principals can reach Horde at all. For an issuer that names accounts
		/// "{org}.{name}", where the name has no dots, "acme\.[a-z0-9_-]+" accepts only accounts of the org "acme". A plain prefix
		/// check would also accept an org called "acme.ops". When empty, any subject is accepted.
		/// </summary>
		public string? SubjectPattern { get; set; }

		/// <summary>
		/// Claims that a token must carry, with their required values (compared case-insensitively; a claim that occurs more than
		/// once is accepted if any one of its values matches). For example, { "account_type": "service" } only accepts service
		/// accounts. An issuer that mints tokens of more than one type should also pin the type, since a token meant for another
		/// service has the same subject and audience.
		/// </summary>
		public Dictionary<string, string> RequiredClaims { get; set; } = new Dictionary<string, string>();

		/// <summary>
		/// Maximum time since a token was issued ("iat"), regardless of its expiry time. Required. Tokens without an "iat"
		/// claim are rejected. Horde never asks the issuer whether a token has been revoked, so this bounds how long a token
		/// stays usable after its credential is revoked by the issuer.
		/// </summary>
		public TimeSpan? MaxTokenAge { get; set; }

		/// <summary>
		/// Claims to check, in order, for the display name of a principal from this issuer. When empty, "name" and then
		/// "preferred_username" are used.
		/// </summary>
		public List<string> NameClaims { get; set; } = new List<string>();

		/// <summary>
		/// The claims checked for a display name, in order
		/// </summary>
		internal IReadOnlyList<string> EffectiveNameClaims => NameClaims.Count > 0 ? NameClaims : s_defaultNameClaims;

		static readonly string[] s_defaultNameClaims = ["name", "preferred_username"];

		/// <summary>
		/// Name of the authentication scheme registered for this issuer. Also the authentication type of the identities it
		/// creates, which is how a request from one of its service accounts is recognised (see <see cref="OnBehalfOf.FindServiceAccount"/>).
		/// </summary>
		public string AuthenticationScheme => $"{OnBehalfOf.ExternalIssuerSchemePrefix}{Name}";

		/// <summary>
		/// Prefix applied to subjects from this issuer
		/// </summary>
		public string EffectiveSubjectPrefix => String.IsNullOrEmpty(SubjectPrefix) ? Name : SubjectPrefix;

		// The compiled form of SubjectPattern, kept with the pattern it was built from so a changed pattern is never matched by a stale
		// regex. A class, so that publishing it from a request thread is a single reference write.
		sealed record SubjectMatcher(string Pattern, Regex Regex);

		SubjectMatcher? _subjectMatcher;

		/// <summary>
		/// Checks a token subject against <see cref="SubjectPattern"/>
		/// </summary>
		/// <param name="subject">The "sub" claim of the token</param>
		internal bool IsSubjectAllowed(string subject)
		{
			string? pattern = SubjectPattern;
			if (String.IsNullOrEmpty(pattern))
			{
				return true;
			}

			SubjectMatcher? matcher = _subjectMatcher;
			if (matcher == null || !String.Equals(matcher.Pattern, pattern, StringComparison.Ordinal))
			{
				matcher = new SubjectMatcher(pattern, CreateSubjectRegex(pattern));
				_subjectMatcher = matcher;
			}

			try
			{
				return matcher.Regex.IsMatch(subject);
			}
			catch (RegexMatchTimeoutException)
			{
				return false;
			}
		}

		// Anchored at both ends, with \z rather than $ so that a trailing newline does not match
		static Regex CreateSubjectRegex(string pattern)
		{
			// On its own first, so that a pattern which only becomes valid inside the anchors, such as ")|(", is refused
			_ = new Regex(pattern, RegexOptions.CultureInvariant, TimeSpan.FromMilliseconds(100.0));
			return new Regex($@"\A(?:{pattern})\z", RegexOptions.CultureInvariant, TimeSpan.FromMilliseconds(100.0));
		}

		/// <summary>
		/// Checks that the required properties are set
		/// </summary>
		public void Validate()
		{
			if (String.IsNullOrWhiteSpace(Name))
			{
				throw new ArgumentException("External issuer has no Name");
			}
			if (String.IsNullOrWhiteSpace(Issuer))
			{
				throw new ArgumentException($"External issuer '{Name}' has no Issuer");
			}
			if (Issuer.EndsWith('/'))
			{
				// Compared exactly with the "iss" claim, so a trailing slash here would reject every token without saying why
				throw new ArgumentException($"External issuer '{Name}' has an Issuer ending in '/'. It must match the issuer in the tokens exactly.");
			}
			if (String.IsNullOrWhiteSpace(Audience))
			{
				throw new ArgumentException($"External issuer '{Name}' has no Audience");
			}
			if (EffectiveSubjectPrefix.Contains(':', StringComparison.Ordinal))
			{
				// "a" + "b:c" and "a:b" + "c" would both be the external subject "a:b:c"
				throw new ArgumentException($"External issuer '{Name}' has a subject prefix containing ':'");
			}
			if (MaxTokenAge == null)
			{
				throw new ArgumentException($"External issuer '{Name}' has no MaxTokenAge. Tokens cannot be revoked once issued, so a maximum age is required.");
			}
			if (MaxTokenAge.Value <= TimeSpan.Zero)
			{
				throw new ArgumentException($"External issuer '{Name}' has a MaxTokenAge that is not positive");
			}
			if (!String.IsNullOrEmpty(SubjectPattern))
			{
				try
				{
					CreateSubjectRegex(SubjectPattern);
				}
				catch (ArgumentException ex)
				{
					throw new ArgumentException($"External issuer '{Name}' has a SubjectPattern that is not a valid regular expression: {ex.Message}");
				}
			}
		}
	}
}
