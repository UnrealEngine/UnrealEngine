// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using IdentityModel.Client;
using Microsoft.Extensions.Logging;

namespace EpicGames.OIDC;

/// <summary>
/// How a <see cref="TokenExchangeAuthState"/> authenticates itself at the token endpoint
/// </summary>
public enum TokenExchangeClientAuthentication
{
	/// <summary>
	/// Public client: only the client id is sent
	/// </summary>
	None,

	/// <summary>
	/// The credential being exchanged is also sent as the client secret, in the request body (client_secret_post). For
	/// issuers that identify the client by the credential it is exchanging.
	/// </summary>
	SecretPost,
}

/// <summary>
/// Configuration for a <see cref="TokenExchangeAuthState"/>
/// </summary>
/// <param name="TokenEndpoint">Token endpoint of the issuer. Must use HTTPS, or HTTP for a loopback address.</param>
/// <param name="SubjectTokenProvider">Returns the credential to exchange. Called for every exchange, so a rotated credential is picked up.</param>
/// <param name="SubjectTokenType">Value for the subject_token_type parameter, naming the kind of credential</param>
/// <param name="ClientId">Value for the client_id parameter, if the issuer needs one</param>
/// <param name="ClientAuthentication">How to authenticate the client</param>
/// <param name="MaxTokenAge">Longest time a token may be used, counted from when it was requested, regardless of its expiry time. For a
/// server that rejects tokens older than a fixed age. Unset means only the token's own expiry applies.</param>
/// <param name="RenewMargin">How long before a token reaches its limit that a new one is requested. Capped at half of the token's lifetime.</param>
/// <param name="ExchangeTimeout">Longest time to wait for the token endpoint, from sending the request to reading all of the response. Defaults to 30 seconds.</param>
public sealed record TokenExchangeAuthStateConfig(
	Uri TokenEndpoint,
	Func<string> SubjectTokenProvider,
	string SubjectTokenType,
	string? ClientId = null,
	TokenExchangeClientAuthentication ClientAuthentication = TokenExchangeClientAuthentication.None,
	TimeSpan? MaxTokenAge = null,
	TimeSpan? RenewMargin = null,
	TimeSpan? ExchangeTimeout = null)
{
	/// <summary>
	/// Default for <see cref="ExchangeTimeout"/>
	/// </summary>
	public static readonly TimeSpan DefaultExchangeTimeout = TimeSpan.FromSeconds(30.0);

	/// <summary>
	/// Default for <see cref="RenewMargin"/>
	/// </summary>
	public static readonly TimeSpan DefaultRenewMargin = TimeSpan.FromMinutes(5.0);
}

/// <summary>
/// Gets access tokens by exchanging a long-lived credential at an OAuth 2.0 token endpoint (RFC 8693), and renews them before
/// they expire. For non-interactive callers, such as services and scripts, that hold a credential instead of a user login.
/// </summary>
/// <remarks>
/// Renewal happens on demand, in the request that finds the token near its limit, and is shared between concurrent callers.
/// There is no background thread, so short-lived tools exit cleanly. If a renewal fails, the previous token keeps being used
/// until its limit, so a brief outage at the issuer does not fail requests that could still succeed.
/// The credential and the tokens are never written to the log.
/// </remarks>
public sealed class TokenExchangeAuthState : IOidcAuthState, IAsyncDisposable
{
	// A token rejected this soon after it was issued is being refused for a reason a new exchange will not change (audience,
	// subject or claim rules at the server), so it is not exchanged again. Bounds the load a persistent 401 puts on the issuer.
	static readonly TimeSpan s_minTokenAgeForInvalidation = TimeSpan.FromSeconds(30.0);

	// After a failed exchange with no usable token, calls fail immediately for this long instead of each one calling the issuer
	static readonly TimeSpan s_failedExchangeBackoff = TimeSpan.FromSeconds(5.0);

	sealed record Token(string AccessToken, DateTime RequestedAt, DateTime? ExpiresAt);

	// Longer than any real token lifetime, and far from overflowing a DateTime
	const long MaxLifetimeSeconds = 100L * 365 * 24 * 3600;
	static readonly TimeSpan s_maxDuration = TimeSpan.FromSeconds(MaxLifetimeSeconds);

	// Far larger than any token endpoint response
	const int MaxResponseBytes = 1024 * 1024;

	static readonly ProductInfoHeaderValue s_userAgent = new("EpicGames-Horde-TokenExchange", typeof(TokenExchangeAuthState).Assembly.GetName().Version?.ToString(3) ?? "1.0");

	// Error codes defined by RFC 6749 (sections 4.1.2.1 and 5.2), 6750, 7009 and 8693, the only part of an error response that is reported
	static readonly HashSet<string> s_errorCodes = new(StringComparer.Ordinal)
	{
		"invalid_request", "invalid_client", "invalid_grant", "unauthorized_client", "unsupported_grant_type", "invalid_scope",
		"invalid_target", "unsupported_token_type", "invalid_token", "insufficient_scope", "access_denied", "server_error", "temporarily_unavailable",
	};

	readonly HttpMessageHandler _httpMessageHandler;
	readonly TokenExchangeAuthStateConfig _config;
	readonly IClock _clock;
	readonly ILogger? _logger;
	// Not disposed, see DisposeAsync
#pragma warning disable CA2213
	readonly SemaphoreSlim _renewLock = new(1, 1);
#pragma warning restore CA2213

	// Everything below is written under _stateLock. _current and _lastExchangeFailed are also read without it, so they are volatile:
	// each is a single reference or bool, and a reader sees the latest write. _renewLock only decides which caller performs an exchange.
	readonly Lock _stateLock = new();
	volatile Token? _current;
	volatile bool _lastExchangeFailed;
	DateTime _retryNotBefore;
	string _lastFailure = String.Empty;
	long _generation;

	/// <inheritdoc/>
	public event Action? OnStateChanged;

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="httpMessageHandler">Handler used to call the token endpoint. Not disposed by this class.</param>
	/// <param name="config">Configuration</param>
	/// <param name="clock">Clock</param>
	/// <param name="logger">Logger</param>
	public TokenExchangeAuthState(HttpMessageHandler httpMessageHandler, TokenExchangeAuthStateConfig config, IClock clock, ILogger? logger = null)
	{
		if (!config.TokenEndpoint.IsAbsoluteUri || (config.TokenEndpoint.Scheme != Uri.UriSchemeHttps && !(config.TokenEndpoint.Scheme == Uri.UriSchemeHttp && config.TokenEndpoint.IsLoopback)))
		{
			// The credential is sent in the request body, so never over a connection that anyone on the path can read
			throw new ArgumentException("The token endpoint must be an absolute HTTPS URL, or an HTTP URL for a loopback address", nameof(config));
		}
		if (!String.IsNullOrEmpty(config.TokenEndpoint.UserInfo))
		{
			// The endpoint is written into error messages and logs
			throw new ArgumentException("The token endpoint must not contain credentials", nameof(config));
		}
		if (String.IsNullOrWhiteSpace(config.SubjectTokenType))
		{
			throw new ArgumentException("The subject token type is required", nameof(config));
		}
		if (config.ClientAuthentication == TokenExchangeClientAuthentication.SecretPost && String.IsNullOrEmpty(config.ClientId))
		{
			// The credential is sent as the client secret, which only goes with a client id
			throw new ArgumentException("A client id is required when the credential is sent as the client secret", nameof(config));
		}
		if (config.MaxTokenAge != null && (config.MaxTokenAge.Value <= TimeSpan.Zero || config.MaxTokenAge.Value > s_maxDuration))
		{
			throw new ArgumentException("The maximum token age must be positive, and not more than 100 years", nameof(config));
		}
		if (config.RenewMargin != null && (config.RenewMargin.Value <= TimeSpan.Zero || config.RenewMargin.Value > s_maxDuration))
		{
			// A negative margin would hold a token past its limit
			throw new ArgumentException("The renewal margin must be positive, and not more than 100 years", nameof(config));
		}
		if (config.ExchangeTimeout != null && (config.ExchangeTimeout.Value <= TimeSpan.Zero || config.ExchangeTimeout.Value > s_maxDuration))
		{
			throw new ArgumentException("The exchange timeout must be positive, and not more than 100 years", nameof(config));
		}

		_httpMessageHandler = httpMessageHandler;
		_config = config;
		_clock = clock;
		_logger = logger;
	}

	/// <inheritdoc/>
	public ValueTask DisposeAsync()
	{
		// _renewLock is not disposed: a caller that is waiting on it is only woken by the holder releasing it, and a SemaphoreSlim that
		// has not been asked for its wait handle holds no unmanaged resource
		return default;
	}

	/// <inheritdoc/>
	public bool IsLoggedIn
	{
		get
		{
			// A token that cannot be used any more can be renewed, so the client counts as logged in until an exchange fails. Before the
			// first exchange there is nothing for a user to log in to.
			Token? token = _current;
			return (token != null && IsUsable(token, _clock.UtcNow)) || !_lastExchangeFailed;
		}
	}

	/// <inheritdoc/>
	public string? CurrentAccessToken
	{
		get
		{
			Token? token = _current;
			return (token != null && IsUsable(token, _clock.UtcNow)) ? token.AccessToken : null;
		}
	}

	/// <inheritdoc/>
	public void Reset()
	{
		lock (_stateLock)
		{
			// An exchange already in flight must not install its result over this reset
			_generation++;
			_current = null;
			_retryNotBefore = default;
			_lastFailure = String.Empty;
			_lastExchangeFailed = false;
		}
	}

	/// <inheritdoc/>
	public void Invalidate(string? accessToken)
	{
		lock (_stateLock)
		{
			Token? token = _current;
			if (token != null && String.Equals(token.AccessToken, accessToken, StringComparison.Ordinal))
			{
				if (_clock.UtcNow - token.RequestedAt < s_minTokenAgeForInvalidation)
				{
					_logger?.LogWarning("The server rejected an access token that was issued less than {Seconds}s ago. Keeping it: a new exchange would be refused for the same reason.", (int)s_minTokenAgeForInvalidation.TotalSeconds);
					return;
				}
				_logger?.LogInformation("Access token invalidated (likely received HTTP 401). Will request a new one.");
				_current = null;
			}
		}
	}

	/// <inheritdoc/>
	/// <remarks>The interactive flag is ignored: there is no interactive step in a token exchange.</remarks>
	public async Task<string?> GetAccessTokenAsync(bool interactive, CancellationToken cancellationToken)
	{
		// Fast path, with no locking
		Token? token = _current;
		DateTime now = _clock.UtcNow;
		if (token != null && !NeedsRenewal(token, now))
		{
			return token.AccessToken;
		}

		if (token != null && IsUsable(token, now))
		{
			// A caller whose token still works does not wait for another caller's exchange, which can take as long as the exchange
			// timeout when the issuer is down
			if (!await _renewLock.WaitAsync(0, cancellationToken))
			{
				return token.AccessToken;
			}
		}
		else
		{
			await _renewLock.WaitAsync(cancellationToken);
		}

		bool changed = false;
		bool loggedInBefore = IsLoggedIn;
		try
		{
			long generation;
			DateTime retryNotBefore;
			string lastFailure;
			lock (_stateLock)
			{
				// Another caller may have renewed while this one waited
				token = _current;
				generation = _generation;
				retryNotBefore = _retryNotBefore;
				lastFailure = _lastFailure;
			}

			now = _clock.UtcNow;
			if (token != null && !NeedsRenewal(token, now))
			{
				return token.AccessToken;
			}

			if (now < retryNotBefore)
			{
				if (token != null && IsUsable(token, now))
				{
					return token.AccessToken;
				}
				throw new HttpRequestException($"{lastFailure} (not trying again until {retryNotBefore:O})");
			}

			try
			{
				Token renewed = await ExchangeAsync(cancellationToken);
				lock (_stateLock)
				{
					if (generation == _generation)
					{
						_current = renewed;
						_lastExchangeFailed = false;
						_retryNotBefore = default;
						changed = true;
					}
				}
				return renewed.AccessToken;
			}
			catch (Exception ex) when (!cancellationToken.IsCancellationRequested)
			{
				// Includes a timeout of the exchange, which is a failure like any other. The exchange can take a while to fail, so the
				// back-off and the fallback are judged from when it failed.
				DateTime failedAt = _clock.UtcNow;
				Token? fallback;
				lock (_stateLock)
				{
					// A failure that began before a Reset says nothing about the state after it
					if (generation == _generation)
					{
						_lastExchangeFailed = true;
						_lastFailure = ex.Message;
						_retryNotBefore = failedAt + s_failedExchangeBackoff;
					}

					// The token that is current now, which an Invalidate or Reset during the exchange may have removed
					fallback = _current;
				}
				if (fallback != null && IsUsable(fallback, failedAt))
				{
					_logger?.LogWarning("Unable to renew the access token ({Message}). Continuing with the current token until it reaches its limit.", ex.Message);
					return fallback.AccessToken;
				}
				throw;
			}
		}
		finally
		{
			_renewLock.Release();

			// A failed first exchange also changes the state: the client was able to log in, and now it is not
			if (changed || IsLoggedIn != loggedInBefore)
			{
				RaiseStateChanged();
			}
		}
	}

	async Task<Token> ExchangeAsync(CancellationToken cancellationToken)
	{
		DateTime requestedAt = _clock.UtcNow;
		string subjectToken = _config.SubjectTokenProvider();
		string endpoint = _config.TokenEndpoint.GetLeftPart(UriPartial.Path);

		// The form (grant type, subject token and type, client id and secret) and the parsing of the answer are the library's. Nothing
		// else is sent: some issuers refuse a resource, audience or scope on this kind of exchange.
		using TokenExchangeTokenRequest request = new()
		{
			Address = _config.TokenEndpoint.AbsoluteUri,
			ClientId = _config.ClientId ?? String.Empty,
			ClientSecret = (_config.ClientAuthentication == TokenExchangeClientAuthentication.SecretPost) ? subjectToken : null,
			ClientCredentialStyle = ClientCredentialStyle.PostBody,
			SubjectToken = subjectToken,
			SubjectTokenType = _config.SubjectTokenType,
		};

		// Without a User-Agent, some issuers' load balancers answer with an HTML 403 before the request reaches the issuer
		request.Headers.UserAgent.Add(s_userAgent);

		// One timeout covers sending the request and reading the whole response, so an endpoint that stalls after its headers cannot
		// hold every caller. There are no retries: the caller decides when to try again.
		TimeSpan exchangeTimeout = _config.ExchangeTimeout ?? TokenExchangeAuthStateConfig.DefaultExchangeTimeout;
		using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		timeout.CancelAfter(exchangeTimeout);

		using HttpClient httpClient = new(_httpMessageHandler, false) { Timeout = Timeout.InfiniteTimeSpan, MaxResponseContentBufferSize = MaxResponseBytes };
		TokenResponse response;
		try
		{
			response = await httpClient.RequestTokenExchangeTokenAsync(request, timeout.Token);
		}
		catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
		{
			// The library rethrows cancellation, and this one is not the caller's, so the exchange ran out of time
			throw new TimeoutException($"Token exchange at {endpoint} did not answer within {exchangeTimeout.TotalSeconds:0.###} seconds");
		}

		if (response.ErrorType == ResponseErrorType.Exception)
		{
			// The library returns any other failure to send, or to read the response, as a response. Say what kind of failure, but not the
			// message of the exception, which for a failure to parse the response can quote part of it.
			Exception? cause = response.Exception;
			string kind = (cause is HttpRequestException requestException) ? $"{requestException.HttpRequestError}" : (cause?.GetType().Name ?? "unknown");
			throw new HttpRequestException($"Token exchange at {endpoint} did not complete ({kind})");
		}

		Uri? requestUri = response.HttpResponse?.RequestMessage?.RequestUri;
		if (requestUri != null && requestUri != _config.TokenEndpoint)
		{
			// Defence in depth: a handler supplied by a caller may follow redirects, in which case the credential may already have gone to
			// another address. Refuse the answer.
			throw new InvalidOperationException($"Token exchange at {endpoint} was redirected, which is not allowed");
		}

		if (response.IsError)
		{
			// Report the status and the standard error code only. Never the request, and never text from the response.
			throw new HttpRequestException($"Token exchange at {endpoint} failed with HTTP {(int)response.HttpStatusCode}{DescribeError(response.Raw)}", null, response.HttpStatusCode);
		}

		if (String.IsNullOrEmpty(response.AccessToken))
		{
			throw new InvalidOperationException($"Token exchange at {endpoint} returned no access token");
		}

		// The library reads expires_in as a whole number. Present but unusable (zero, negative, too large or not a number) is an invalid
		// response, because treating it as missing would leave the token without a time limit.
		DateTime? expiresAt = null;
		if (response.Json is JsonElement json && json.ValueKind == JsonValueKind.Object && json.TryGetProperty("expires_in", out JsonElement expiresInElement) && expiresInElement.ValueKind != JsonValueKind.Null)
		{
			double seconds = 0.0;
			bool valid = false;
			if (expiresInElement.ValueKind == JsonValueKind.Number)
			{
				valid = expiresInElement.TryGetDouble(out seconds);
			}
			else if (expiresInElement.ValueKind == JsonValueKind.String)
			{
				valid = Double.TryParse(expiresInElement.GetString(), NumberStyles.Float, CultureInfo.InvariantCulture, out seconds);
			}

			if (!valid || !Double.IsFinite(seconds) || seconds < 1.0 || seconds > MaxLifetimeSeconds)
			{
				throw new InvalidOperationException($"Token exchange at {endpoint} returned an invalid expires_in");
			}
			expiresAt = requestedAt + TimeSpan.FromSeconds(Math.Floor(seconds));
		}

		_logger?.LogDebug("Obtained an access token from {Endpoint} (expires in {Seconds}s)", endpoint, expiresAt == null ? null : (int)(expiresAt.Value - requestedAt).TotalSeconds);
		return new Token(response.AccessToken, requestedAt, expiresAt);
	}

	// Reads the standard OAuth 2.0 error code from an error response, if it has one. The library takes the error from the body of a 400
	// only, and the issuer may answer another status, such as 401 for a refused client.
	static string DescribeError(string? body)
	{
		if (String.IsNullOrEmpty(body))
		{
			return String.Empty;
		}

		try
		{
			using JsonDocument document = JsonDocument.Parse(body);
			if (document.RootElement.ValueKind == JsonValueKind.Object && document.RootElement.TryGetProperty("error", out JsonElement error) && error.ValueKind == JsonValueKind.String)
			{
				// Only a code from the standard set. The description is free text from the endpoint, which could echo the request.
				string? code = error.GetString();
				if (code != null && s_errorCodes.Contains(code))
				{
					return " (" + code + ")";
				}
			}
		}
		catch (JsonException)
		{
		}
		return String.Empty;
	}

	// The time after which the token must not be used, if it has one
	DateTime? GetLimit(Token token)
	{
		DateTime? limit = token.ExpiresAt;
		if (_config.MaxTokenAge != null)
		{
			DateTime ageLimit = token.RequestedAt + _config.MaxTokenAge.Value;
			if (limit == null || ageLimit < limit.Value)
			{
				limit = ageLimit;
			}
		}
		return limit;
	}

	bool IsUsable(Token token, DateTime now)
	{
		DateTime? limit = GetLimit(token);
		return limit == null || now < limit.Value;
	}

	bool NeedsRenewal(Token token, DateTime now)
	{
		DateTime? limit = GetLimit(token);
		if (limit == null)
		{
			return false;
		}

		// Cap the margin at half the lifetime, so a short-lived token is not renewed on every call
		TimeSpan margin = _config.RenewMargin ?? TokenExchangeAuthStateConfig.DefaultRenewMargin;
		TimeSpan halfLifetime = (limit.Value - token.RequestedAt) / 2;
		if (margin > halfLifetime)
		{
			margin = halfLifetime;
		}
		return now >= limit.Value - margin;
	}

	void RaiseStateChanged()
	{
		try
		{
			OnStateChanged?.Invoke();
		}
		catch (Exception ex)
		{
			_logger?.LogError(ex, "Exception while sending state change notifications: {Message}", ex.Message);
		}
	}
}
