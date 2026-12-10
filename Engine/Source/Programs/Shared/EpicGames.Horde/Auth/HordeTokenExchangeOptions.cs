// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Globalization;
using System.IO;
using EpicGames.Horde.Utilities;
using EpicGames.OIDC;

namespace EpicGames.Horde.Auth;

/// <summary>
/// Options for getting access tokens by exchanging a long-lived credential at an OAuth 2.0 token endpoint (RFC 8693), instead of
/// logging in interactively. For services and scripts that hold a credential, such as a service account key.
/// </summary>
/// <remarks>
/// Each setting can also come from an environment variable (listed on each property). A value set here wins over its
/// environment variable. The exchange is used only when the endpoint, the credential and its type are all set, and no explicit
/// access token is when the client is created.
/// </remarks>
public class HordeTokenExchangeOptions
{
	/// <summary>Environment variable for <see cref="Endpoint"/></summary>
	public const string EndpointEnvVar = "UE_HORDE_TOKEN_EXCHANGE_URL";

	/// <summary>Environment variable for <see cref="SubjectToken"/></summary>
	public const string SubjectTokenEnvVar = "UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN";

	/// <summary>Environment variable for <see cref="SubjectTokenFile"/></summary>
	public const string SubjectTokenFileEnvVar = "UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_FILE";

	/// <summary>Environment variable for <see cref="SubjectTokenType"/></summary>
	public const string SubjectTokenTypeEnvVar = "UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_TYPE";

	/// <summary>Environment variable for <see cref="ClientId"/></summary>
	public const string ClientIdEnvVar = "UE_HORDE_TOKEN_EXCHANGE_CLIENT_ID";

	/// <summary>Environment variable for <see cref="ClientAuthentication"/>: "none" or "secret-post"</summary>
	public const string ClientAuthenticationEnvVar = "UE_HORDE_TOKEN_EXCHANGE_CLIENT_AUTH";

	/// <summary>Environment variable for <see cref="MaxTokenAge"/>, in seconds</summary>
	public const string MaxTokenAgeEnvVar = "UE_HORDE_TOKEN_EXCHANGE_MAX_TOKEN_AGE_SECONDS";

	/// <summary>Environment variable for <see cref="RenewMargin"/>, in seconds</summary>
	public const string RenewMarginEnvVar = "UE_HORDE_TOKEN_EXCHANGE_RENEW_MARGIN_SECONDS";

	/// <summary>
	/// Token endpoint to exchange at. Must use HTTPS, or HTTP for a loopback address. Environment variable: UE_HORDE_TOKEN_EXCHANGE_URL.
	/// </summary>
	public Uri? Endpoint { get; set; }

	/// <summary>
	/// The credential to exchange. Prefer <see cref="SubjectTokenFile"/>, which keeps the secret out of the process environment.
	/// Takes precedence over <see cref="SubjectTokenFile"/>, whichever of the property and the environment variable each came from.
	/// Environment variable: UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN.
	/// </summary>
	public string? SubjectToken { get; set; }

	/// <summary>
	/// Path of a file holding the credential to exchange. Read again for every exchange, so a rotated credential is picked up.
	/// Used when <see cref="SubjectToken"/> is not set. Environment variable: UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_FILE.
	/// </summary>
	public string? SubjectTokenFile { get; set; }

	/// <summary>
	/// The kind of credential, sent as the subject_token_type parameter. Environment variable: UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_TYPE.
	/// </summary>
	public string? SubjectTokenType { get; set; }

	/// <summary>
	/// The client_id parameter, if the issuer needs one. Environment variable: UE_HORDE_TOKEN_EXCHANGE_CLIENT_ID.
	/// </summary>
	public string? ClientId { get; set; }

	/// <summary>
	/// How the client authenticates at the token endpoint. Defaults to <see cref="TokenExchangeClientAuthentication.None"/>.
	/// Environment variable: UE_HORDE_TOKEN_EXCHANGE_CLIENT_AUTH ("none" or "secret-post").
	/// </summary>
	public TokenExchangeClientAuthentication? ClientAuthentication { get; set; }

	/// <summary>
	/// Longest time a token is used for, counted from when it was requested, regardless of its own expiry time. Set this to the age
	/// limit of the server, if it has one. Environment variable: UE_HORDE_TOKEN_EXCHANGE_MAX_TOKEN_AGE_SECONDS.
	/// </summary>
	public TimeSpan? MaxTokenAge { get; set; }

	/// <summary>
	/// How long before a token reaches its limit that a new one is requested. Defaults to five minutes.
	/// Environment variable: UE_HORDE_TOKEN_EXCHANGE_RENEW_MARGIN_SECONDS.
	/// </summary>
	public TimeSpan? RenewMargin { get; set; }

	/// <summary>
	/// Resolves these options, and the environment, into the configuration for an exchange. The credential is only used for the server
	/// the environment names (same scheme, host and port), when it names one.
	/// </summary>
	/// <param name="serverUrl">The Horde server the tokens will be sent to</param>
	/// <param name="getEnvironmentVariable">Reads an environment variable. Defaults to the process environment.</param>
	/// <returns>The configuration, or null if the exchange is not configured, or is configured for another server</returns>
	/// <exception cref="ArgumentException">A setting has a value that cannot be used</exception>
	public TokenExchangeAuthStateConfig? TryCreateConfig(Uri serverUrl, Func<string, string?>? getEnvironmentVariable = null)
	{
		getEnvironmentVariable ??= Environment.GetEnvironmentVariable;

		// Never send a credential to a different server than the one it was set up for. When the environment names a Horde
		// server, only that server gets this client's tokens. Unlike UE_HORDE_TOKEN, which is used only when UE_HORDE_URL is set and is
		// compared by host alone, the exchange also runs when it is not set, and compares scheme, host and port.
		string? hordeUrlValue = getEnvironmentVariable(HordeEnvKeys.HordeUrl);
		if (!String.IsNullOrWhiteSpace(hordeUrlValue))
		{
			// A value that cannot be read as a server address does not name this server either
			if (!Uri.TryCreate(hordeUrlValue, UriKind.Absolute, out Uri? hordeUrl)
				|| !(String.Equals(hordeUrl.Host, serverUrl.Host, StringComparison.OrdinalIgnoreCase) && hordeUrl.Scheme == serverUrl.Scheme && hordeUrl.Port == serverUrl.Port))
			{
				return null;
			}
		}

		Uri? endpoint = Endpoint;
		if (endpoint == null)
		{
			string? value = getEnvironmentVariable(EndpointEnvVar);
			if (!String.IsNullOrWhiteSpace(value) && !Uri.TryCreate(value, UriKind.Absolute, out endpoint))
			{
				throw new ArgumentException($"{EndpointEnvVar} is not an absolute URL");
			}
		}

		string? subjectTokenType = FirstNonEmpty(SubjectTokenType, getEnvironmentVariable(SubjectTokenTypeEnvVar));

		Func<string>? subjectTokenProvider = null;
		string? subjectToken = FirstNonEmpty(SubjectToken, getEnvironmentVariable(SubjectTokenEnvVar));
		if (subjectToken != null)
		{
			subjectTokenProvider = () => subjectToken;
		}
		else
		{
			string? subjectTokenFile = FirstNonEmpty(SubjectTokenFile, getEnvironmentVariable(SubjectTokenFileEnvVar));
			if (subjectTokenFile != null)
			{
				// Resolved now, so that the credential is not looked for somewhere else if the working directory changes
				string fullPath = Path.GetFullPath(subjectTokenFile);
				subjectTokenProvider = () => ReadSubjectTokenFile(fullPath);
			}
		}

		if (endpoint == null || subjectTokenType == null || subjectTokenProvider == null)
		{
			return null;
		}

		TokenExchangeClientAuthentication clientAuthentication = ClientAuthentication ?? ParseClientAuthentication(getEnvironmentVariable(ClientAuthenticationEnvVar));
		TimeSpan? maxTokenAge = MaxTokenAge ?? ParseSeconds(MaxTokenAgeEnvVar, getEnvironmentVariable(MaxTokenAgeEnvVar));
		TimeSpan? renewMargin = RenewMargin ?? ParseSeconds(RenewMarginEnvVar, getEnvironmentVariable(RenewMarginEnvVar));
		string? clientId = FirstNonEmpty(ClientId, getEnvironmentVariable(ClientIdEnvVar));
		if (clientAuthentication == TokenExchangeClientAuthentication.SecretPost && clientId == null)
		{
			// The credential is sent as the client secret, which only goes with a client id
			throw new ArgumentException($"{nameof(ClientId)} is required when {nameof(ClientAuthentication)} is {nameof(TokenExchangeClientAuthentication.SecretPost)}");
		}
		if (maxTokenAge <= TimeSpan.Zero)
		{
			throw new ArgumentException($"{nameof(MaxTokenAge)} must be positive");
		}
		if (renewMargin <= TimeSpan.Zero)
		{
			// A negative margin would hold a token past its limit
			throw new ArgumentException($"{nameof(RenewMargin)} must be positive");
		}

		return new TokenExchangeAuthStateConfig(endpoint, subjectTokenProvider, subjectTokenType, clientId, clientAuthentication, maxTokenAge, renewMargin);
	}

	// Longer than any real token lifetime, and far from overflowing a DateTime
	const double MaxSeconds = 100.0 * 365 * 24 * 3600;

	// The first value that is set, without surrounding white space: an environment variable often ends in a newline
	static string? FirstNonEmpty(string? first, string? second)
		=> !String.IsNullOrWhiteSpace(first) ? first.Trim() : (!String.IsNullOrWhiteSpace(second) ? second.Trim() : null);

	static string ReadSubjectTokenFile(string path)
	{
		string token = File.ReadAllText(path).Trim();
		if (token.Length == 0)
		{
			throw new InvalidOperationException($"The token exchange credential file '{path}' is empty");
		}
		return token;
	}

	static TokenExchangeClientAuthentication ParseClientAuthentication(string? value)
	{
		if (String.IsNullOrWhiteSpace(value) || String.Equals(value, "none", StringComparison.OrdinalIgnoreCase))
		{
			return TokenExchangeClientAuthentication.None;
		}
		if (String.Equals(value, "secret-post", StringComparison.OrdinalIgnoreCase))
		{
			return TokenExchangeClientAuthentication.SecretPost;
		}
		throw new ArgumentException($"{ClientAuthenticationEnvVar} must be \"none\" or \"secret-post\"");
	}

	static TimeSpan? ParseSeconds(string name, string? value)
	{
		if (String.IsNullOrWhiteSpace(value))
		{
			return null;
		}
		if (!Double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out double seconds) || !Double.IsFinite(seconds) || seconds <= 0.0 || seconds > MaxSeconds)
		{
			throw new ArgumentException($"{name} must be a positive number of seconds, and not more than 100 years");
		}
		return TimeSpan.FromSeconds(seconds);
	}
}
