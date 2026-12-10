// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Auth;
using EpicGames.Horde.Utilities;
using EpicGames.OIDC;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Horde.Tests;

/// <summary>
/// Clock whose time only moves when the test says so
/// </summary>
sealed class ManualClock : IClock
{
	public DateTime UtcNow { get; set; } = new DateTime(2026, 1, 1, 0, 0, 0, DateTimeKind.Utc);

	public TimeZoneInfo TimeZone => TimeZoneInfo.Utc;

	public void Advance(TimeSpan time) => UtcNow += time;

	public ITicker AddTicker(string name, TimeSpan interval, Func<CancellationToken, ValueTask<TimeSpan?>> tickAsync, ILogger logger)
		=> throw new NotSupportedException();

	public ITicker AddSharedTicker(string name, TimeSpan interval, Func<CancellationToken, ValueTask> tickAsync, ILogger logger)
		=> throw new NotSupportedException();
}

/// <summary>
/// Stands in for a token endpoint. Records the form of each request, and answers with whatever the test supplies.
/// </summary>
sealed class FakeTokenEndpoint : HttpMessageHandler
{
	readonly Func<int, HttpResponseMessage> _respond;
	readonly List<Dictionary<string, string>> _requests = [];
	readonly List<string> _userAgents = [];

	/// <summary>Held until the test completes it, so a test can overlap callers</summary>
	public TaskCompletionSource? Gate { get; set; }

	/// <summary>Completes when the first request has arrived</summary>
	public TaskCompletionSource Entered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);

	public FakeTokenEndpoint(Func<int, HttpResponseMessage> respond)
		=> _respond = respond;

	public IReadOnlyList<Dictionary<string, string>> Requests
	{
		get
		{
			lock (_requests)
			{
				return [.. _requests];
			}
		}
	}

	public int CallCount => Requests.Count;

	public IReadOnlyList<string> UserAgents
	{
		get
		{
			lock (_requests)
			{
				return [.. _userAgents];
			}
		}
	}

	public static HttpResponseMessage Json(HttpStatusCode status, string json)
		=> new(status) { Content = new StringContent(json, Encoding.UTF8, "application/json") };

	public static HttpResponseMessage Token(string accessToken, int? expiresInSeconds)
		=> Json(HttpStatusCode.OK, expiresInSeconds == null ? $"{{\"access_token\":\"{accessToken}\",\"token_type\":\"Bearer\"}}" : $"{{\"access_token\":\"{accessToken}\",\"token_type\":\"Bearer\",\"expires_in\":{expiresInSeconds}}}");

	protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
	{
		string body = await request.Content!.ReadAsStringAsync(cancellationToken);
		Dictionary<string, string> form = body.Split('&', StringSplitOptions.RemoveEmptyEntries)
			.Select(x => x.Split('=', 2))
			.ToDictionary(x => Uri.UnescapeDataString(x[0].Replace('+', ' ')), x => Uri.UnescapeDataString(x[1].Replace('+', ' ')));

		int count;
		lock (_requests)
		{
			_requests.Add(form);
			_userAgents.Add(request.Headers.UserAgent.ToString());
			count = _requests.Count;
		}

		Entered.TrySetResult();
		if (Gate != null)
		{
			await Gate.Task.WaitAsync(cancellationToken);
		}
		return _respond(count);
	}
}

[TestClass]
public sealed class TokenExchangeAuthStateTests
{
	const string Credential = "key-id.very-secret-value";
	const string TokenType = "urn:example:params:token-type:api-key";
	static readonly Uri s_endpoint = new("https://auth.example.com/oauth2/token");

	static TokenExchangeAuthStateConfig CreateConfig(
		TokenExchangeClientAuthentication clientAuthentication = TokenExchangeClientAuthentication.None,
		TimeSpan? maxTokenAge = null,
		TimeSpan? renewMargin = null,
		Func<string>? credential = null)
		=> new(s_endpoint, credential ?? (() => Credential), TokenType, "bot-client", clientAuthentication, maxTokenAge, renewMargin);

	static TokenExchangeAuthState CreateState(FakeTokenEndpoint endpoint, ManualClock clock, TokenExchangeAuthStateConfig? config = null)
		=> new(endpoint, config ?? CreateConfig(), clock);

	[TestMethod]
	public async Task ExchangesTheCredentialAndReusesTheTokenAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));
		clock.Advance(TimeSpan.FromMinutes(10.0));
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(1, endpoint.CallCount);

		Dictionary<string, string> form = endpoint.Requests[0];
		Assert.AreEqual("urn:ietf:params:oauth:grant-type:token-exchange", form["grant_type"]);
		Assert.AreEqual(Credential, form["subject_token"]);
		Assert.AreEqual(TokenType, form["subject_token_type"]);
		Assert.AreEqual("bot-client", form["client_id"]);
		Assert.IsFalse(form.ContainsKey("client_secret"));
	}

	[TestMethod]
	public async Task TheExchangeRequestSendsAUserAgentAsync()
	{
		// An issuer behind a load balancer that rejects requests without one answers 403 before the issuer is reached
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token-1", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

		await state.GetAccessTokenAsync(false, CancellationToken.None);
		Assert.AreEqual(1, endpoint.UserAgents.Count);
		StringAssert.StartsWith(endpoint.UserAgents[0], "EpicGames-Horde-TokenExchange/", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task SecretPostSendsTheCredentialAsTheClientSecretAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock(), CreateConfig(TokenExchangeClientAuthentication.SecretPost));

		await state.GetAccessTokenAsync(false, CancellationToken.None);
		Assert.AreEqual(Credential, endpoint.Requests[0]["client_secret"]);
	}

	[TestMethod]
	public async Task RenewsBeforeTheMaximumAgeEvenWhenTheTokenLivesLongerAsync()
	{
		// The token lives for a week, but the server rejects anything older than 8 hours. Renew an hour before that.
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 7 * 24 * 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, CreateConfig(maxTokenAge: TimeSpan.FromHours(8.0), renewMargin: TimeSpan.FromHours(1.0)));

		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));

		clock.Advance(TimeSpan.FromHours(6.0) + TimeSpan.FromMinutes(59.0));
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(1, endpoint.CallCount);

		clock.Advance(TimeSpan.FromMinutes(2.0));
		Assert.AreEqual("token-2", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(2, endpoint.CallCount);
	}

	[TestMethod]
	public async Task RenewsBeforeExpiryWhenTheTokenExpiresSoonerThanTheMaximumAgeAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, CreateConfig(maxTokenAge: TimeSpan.FromHours(8.0), renewMargin: TimeSpan.FromMinutes(1.0)));

		await state.GetAccessTokenAsync(false, CancellationToken.None);

		clock.Advance(TimeSpan.FromSeconds(539.0));
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));

		clock.Advance(TimeSpan.FromSeconds(2.0));
		Assert.AreEqual("token-2", await state.GetAccessTokenAsync(false, CancellationToken.None));
	}

	[TestMethod]
	public async Task MarginIsCappedAtHalfTheLifetimeAsync()
	{
		// A two minute token with the default five minute margin must not be renewed on every call
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 120));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		await state.GetAccessTokenAsync(false, CancellationToken.None);
		clock.Advance(TimeSpan.FromSeconds(59.0));
		await state.GetAccessTokenAsync(false, CancellationToken.None);
		Assert.AreEqual(1, endpoint.CallCount);

		clock.Advance(TimeSpan.FromSeconds(2.0));
		await state.GetAccessTokenAsync(false, CancellationToken.None);
		Assert.AreEqual(2, endpoint.CallCount);
	}

	[TestMethod]
	public async Task FailedRenewalKeepsTheCurrentTokenUntilItsLimitAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => count == 1 ? FakeTokenEndpoint.Token("token-1", 7 * 24 * 3600) : FakeTokenEndpoint.Json(HttpStatusCode.ServiceUnavailable, "{}"));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, CreateConfig(maxTokenAge: TimeSpan.FromHours(8.0), renewMargin: TimeSpan.FromHours(1.0)));

		await state.GetAccessTokenAsync(false, CancellationToken.None);

		// Inside the renewal window, the issuer is down: carry on with the token that still works
		clock.Advance(TimeSpan.FromHours(7.0) + TimeSpan.FromMinutes(1.0));
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(2, endpoint.CallCount);
		Assert.IsTrue(state.IsLoggedIn);

		// Past the limit there is nothing left to fall back to
		clock.Advance(TimeSpan.FromHours(1.0));
		HttpRequestException ex = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(HttpStatusCode.ServiceUnavailable, ex.StatusCode);
		Assert.IsFalse(state.IsLoggedIn);
		Assert.IsNull(state.CurrentAccessToken);
	}

	[TestMethod]
	public async Task ConcurrentCallersShareOneExchangeAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		endpoint.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		Task<string?>[] callers = [.. Enumerable.Range(0, 8).Select(_ => state.GetAccessTokenAsync(false, CancellationToken.None))];
		await endpoint.Entered.Task.WaitAsync(TimeSpan.FromSeconds(10.0));
		endpoint.Gate.SetResult();

		string?[] tokens = await Task.WhenAll(callers);
		Assert.IsTrue(tokens.All(x => x == "token-1"));
		Assert.AreEqual(1, endpoint.CallCount);
	}

	[TestMethod]
	public async Task InvalidateForcesANewExchangeAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));

		// A 401 for some other token says nothing about the current one
		state.Invalidate("some-other-token");
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(1, endpoint.CallCount);

		clock.Advance(TimeSpan.FromMinutes(1.0));
		state.Invalidate("token-1");
		Assert.AreEqual("token-2", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(2, endpoint.CallCount);

		state.Reset();
		Assert.AreEqual("token-3", await state.GetAccessTokenAsync(false, CancellationToken.None));
	}

	[TestMethod]
	public async Task ATokenRejectedRightAfterItWasIssuedIsNotExchangedAgainAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));

		// The server refusing a brand new token is not something another exchange fixes. Handing the same token back is what
		// makes the HTTP handler stop retrying.
		clock.Advance(TimeSpan.FromSeconds(5.0));
		state.Invalidate("token-1");
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(1, endpoint.CallCount);
	}

	[TestMethod]
	public async Task ATimeoutAtTheIssuerKeepsTheCurrentTokenAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => count == 1 ? FakeTokenEndpoint.Token("token-1", 7 * 24 * 3600) : throw new TaskCanceledException("The request was canceled due to the configured HttpClient.Timeout"));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, CreateConfig(maxTokenAge: TimeSpan.FromHours(8.0), renewMargin: TimeSpan.FromHours(1.0)));

		await state.GetAccessTokenAsync(false, CancellationToken.None);

		// A timeout is an OperationCanceledException that the caller did not ask for. It is a failed renewal like any other.
		clock.Advance(TimeSpan.FromHours(7.0) + TimeSpan.FromMinutes(1.0));
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));

		// With no token to fall back to it is reported, still as the timeout
		clock.Advance(TimeSpan.FromHours(1.0));
		TimeoutException timedOut = await Assert.ThrowsExactlyAsync<TimeoutException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		StringAssert.Contains(timedOut.Message, "did not answer", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task ACallerCancellingIsNotAFailedExchangeAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);
		using CancellationTokenSource cts = new();
		await cts.CancelAsync();

		await Assert.ThrowsAsync<OperationCanceledException>(() => state.GetAccessTokenAsync(false, cts.Token));
		Assert.IsTrue(state.IsLoggedIn);
	}

	[TestMethod]
	public async Task ASlowFailureBacksOffFromWhenItFailedAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count =>
		{
			if (count == 1)
			{
				return FakeTokenEndpoint.Token("token-1", 7 * 24 * 3600);
			}

			// The issuer hangs through the handler's timeouts and retries before failing
			clock.Advance(TimeSpan.FromMinutes(4.0));
			return FakeTokenEndpoint.Json(HttpStatusCode.ServiceUnavailable, "{}");
		});
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, CreateConfig(maxTokenAge: TimeSpan.FromHours(8.0), renewMargin: TimeSpan.FromHours(1.0)));

		await state.GetAccessTokenAsync(false, CancellationToken.None);
		clock.Advance(TimeSpan.FromHours(7.0) + TimeSpan.FromMinutes(1.0));
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(2, endpoint.CallCount);

		// The failure ended four minutes after it started, and the back-off counts from the end
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(2, endpoint.CallCount);
	}

	[TestMethod]
	public async Task ACallerWithAUsableTokenDoesNotWaitForAnExchangeAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 7 * 24 * 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, CreateConfig(maxTokenAge: TimeSpan.FromHours(8.0), renewMargin: TimeSpan.FromHours(1.0)));

		await state.GetAccessTokenAsync(false, CancellationToken.None);
		clock.Advance(TimeSpan.FromHours(7.0) + TimeSpan.FromMinutes(1.0));

		// One caller starts the renewal, and the issuer is slow
		endpoint.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		Task<string?> renewing = state.GetAccessTokenAsync(false, CancellationToken.None);
		for (int attempt = 0; endpoint.CallCount < 2; attempt++)
		{
			Assert.IsLessThan(1000, attempt, "The renewal never reached the endpoint");
			await Task.Delay(10);
		}

		// Everyone else carries on with the token that still works
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10.0)));

		endpoint.Gate.SetResult();
		Assert.AreEqual("token-2", await renewing);
	}

	[TestMethod]
	public async Task AnExchangeInFlightDoesNotOverwriteAResetAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		endpoint.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		Task<string?> exchanging = state.GetAccessTokenAsync(false, CancellationToken.None);
		await endpoint.Entered.Task.WaitAsync(TimeSpan.FromSeconds(10.0));
		state.Reset();
		endpoint.Gate.SetResult();

		// The caller that started it gets its token, but the state does not keep it
		Assert.AreEqual("token-1", await exchanging);
		Assert.IsNull(state.CurrentAccessToken);
		Assert.AreEqual("token-2", await state.GetAccessTokenAsync(false, CancellationToken.None));
	}

	[TestMethod]
	public void TheEndpointMustNotContainCredentials()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token", 3600));
		TokenExchangeAuthStateConfig config = new(new Uri("https://user:secret@auth.example.com/oauth2/token"), () => Credential, TokenType);
		Assert.ThrowsExactly<ArgumentException>(() => new TokenExchangeAuthState(endpoint, config, new ManualClock()));
	}

	sealed class FakeApi : HttpMessageHandler
	{
		public List<string?> Authorizations { get; } = [];

		public Func<string?, HttpStatusCode> Respond { get; set; } = _ => HttpStatusCode.OK;

		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
		{
			string? authorization = request.Headers.Authorization?.Parameter;
			Authorizations.Add(authorization);
			return Task.FromResult(new HttpResponseMessage(Respond(authorization)));
		}
	}

	[TestMethod]
	public async Task ATokenTheServerStopsAcceptingIsReplacedAndTheRequestRetriedAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		using FakeApi api = new();
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);
		using HttpOidcAuthHandler handler = new(api, state, new HttpOidcAuthHandlerConfig("allow-interactive", false));
		using HttpClient client = new(handler);

		Assert.AreEqual(HttpStatusCode.OK, (await client.GetAsync(new Uri("https://horde.example.com/api/v1/jobs"))).StatusCode);

		// The server now refuses the first token, as it does once the token is older than its maximum age
		clock.Advance(TimeSpan.FromMinutes(5.0));
		api.Respond = authorization => authorization == "token-1" ? HttpStatusCode.Unauthorized : HttpStatusCode.OK;
		Assert.AreEqual(HttpStatusCode.OK, (await client.GetAsync(new Uri("https://horde.example.com/api/v1/jobs"))).StatusCode);

		CollectionAssert.AreEqual(new[] { "token-1", "token-1", "token-2" }, api.Authorizations);
		Assert.AreEqual(2, endpoint.CallCount);
	}

	[TestMethod]
	public async Task ATokenRefusedRightAfterItWasIssuedStopsTheRetriesAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		using FakeApi api = new() { Respond = _ => HttpStatusCode.Unauthorized };
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);
		using HttpOidcAuthHandler handler = new(api, state, new HttpOidcAuthHandlerConfig("allow-interactive", false));
		using HttpClient client = new(handler);

		// A persistent refusal, for example an audience mismatch, costs one exchange rather than one per attempt
		Assert.AreEqual(HttpStatusCode.Unauthorized, (await client.GetAsync(new Uri("https://horde.example.com/api/v1/jobs"))).StatusCode);
		Assert.AreEqual(1, endpoint.CallCount);
		Assert.AreEqual(1, api.Authorizations.Count);
	}

	[TestMethod]
	public async Task AnEndpointThatNeverAnswersTimesOutAndTheCurrentTokenKeepsWorkingAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 7 * 24 * 3600));
		TokenExchangeAuthStateConfig config = CreateConfig(maxTokenAge: TimeSpan.FromHours(8.0), renewMargin: TimeSpan.FromHours(1.0)) with { ExchangeTimeout = TimeSpan.FromMilliseconds(200.0) };
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, config);

		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None));

		// The renewal hangs, and gives up on its own. The token that still works is used.
		clock.Advance(TimeSpan.FromHours(7.0) + TimeSpan.FromMinutes(1.0));
		endpoint.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		Assert.AreEqual("token-1", await state.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30.0)));

		// With nothing to fall back to, the caller gets the timeout rather than waiting for ever
		clock.Advance(TimeSpan.FromHours(2.0));
		TimeoutException timedOut = await Assert.ThrowsExactlyAsync<TimeoutException>(() => state.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30.0)));
		StringAssert.Contains(timedOut.Message, "did not answer within 0.2 seconds", StringComparison.Ordinal);
		Assert.IsFalse(state.IsLoggedIn);
	}

	[TestMethod]
	public async Task ACallerCancellingDuringTheExchangeIsNotAFailedExchangeAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		endpoint.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());
		using CancellationTokenSource cts = new();

		Task<string?> exchanging = state.GetAccessTokenAsync(false, cts.Token);
		await endpoint.Entered.Task.WaitAsync(TimeSpan.FromSeconds(10.0));
		await cts.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => exchanging);

		// Nobody was refused, so there is no back-off, and the next caller exchanges straight away
		Assert.IsTrue(state.IsLoggedIn);
		endpoint.Gate.SetResult();
		Assert.AreEqual("token-2", await state.GetAccessTokenAsync(false, CancellationToken.None));
	}

	[TestMethod]
	public async Task AFailedExchangeDoesNotOverwriteAResetAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => count == 1 ? FakeTokenEndpoint.Json(HttpStatusCode.ServiceUnavailable, "{}") : FakeTokenEndpoint.Token("token-2", 3600));
		endpoint.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		Task<string?> failing = state.GetAccessTokenAsync(false, CancellationToken.None);
		await endpoint.Entered.Task.WaitAsync(TimeSpan.FromSeconds(10.0));
		state.Reset();
		endpoint.Gate.SetResult();
		await Assert.ThrowsExactlyAsync<HttpRequestException>(() => failing);

		// The failure began before the reset, so it neither blocks the next exchange nor makes the client look logged out
		Assert.IsTrue(state.IsLoggedIn);
		Assert.AreEqual("token-2", await state.GetAccessTokenAsync(false, CancellationToken.None));
	}

	[TestMethod]
	public async Task AnExpiredTokenCanStillBeRenewedSoTheClientIsLoggedInAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		await state.GetAccessTokenAsync(false, CancellationToken.None);
		clock.Advance(TimeSpan.FromHours(2.0));

		// Nothing has failed, and the next call exchanges again
		Assert.IsNull(state.CurrentAccessToken);
		Assert.IsTrue(state.IsLoggedIn);
		Assert.AreEqual("token-2", await state.GetAccessTokenAsync(false, CancellationToken.None));
	}

	[TestMethod]
	public async Task ExpiryInOtherNumberFormsIsAcceptedAsync()
	{
		ManualClock clock = new();
		foreach (string expiresIn in new[] { "3600.0", "3600.7", "\"3600\"", "null" })
		{
			using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(HttpStatusCode.OK, $"{{\"access_token\":\"token\",\"token_type\":\"Bearer\",\"expires_in\":{expiresIn}}}"));
			await using TokenExchangeAuthState state = CreateState(endpoint, clock);
			Assert.AreEqual("token", await state.GetAccessTokenAsync(false, CancellationToken.None), expiresIn);
		}
	}

	[TestMethod]
	public void LimitsAreValidatedOnTheConfigurationToo()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token", 3600));
		ManualClock clock = new();

		// A negative margin would hold a token past its limit, and an enormous age would overflow a date
		Assert.ThrowsExactly<ArgumentException>(() => CreateState(endpoint, clock, CreateConfig(renewMargin: TimeSpan.FromSeconds(-1.0))));
		Assert.ThrowsExactly<ArgumentException>(() => CreateState(endpoint, clock, CreateConfig(renewMargin: TimeSpan.Zero)));
		Assert.ThrowsExactly<ArgumentException>(() => CreateState(endpoint, clock, CreateConfig(maxTokenAge: TimeSpan.MaxValue)));
		Assert.ThrowsExactly<ArgumentException>(() => CreateState(endpoint, clock, CreateConfig() with { ExchangeTimeout = TimeSpan.Zero }));
	}

	[TestMethod]
	public void EnvironmentValuesAreTrimmedAndBounded()
	{
		HordeTokenExchangeOptions options = new() { Endpoint = s_endpoint, SubjectTokenType = TokenType };

		// An environment variable often ends in a newline, which must not become part of the credential
		TokenExchangeAuthStateConfig? config = options.TryCreateConfig(s_hordeUrl, Env((HordeTokenExchangeOptions.SubjectTokenEnvVar, "  secret-value \r\n")));
		Assert.IsNotNull(config);
		Assert.AreEqual("secret-value", config.SubjectTokenProvider());

		foreach (string seconds in new[] { "Infinity", "NaN", "1e30", "-5", "0", "soon" })
		{
			Assert.ThrowsExactly<ArgumentException>(() => options.TryCreateConfig(s_hordeUrl, Env((HordeTokenExchangeOptions.SubjectTokenEnvVar, Credential), (HordeTokenExchangeOptions.MaxTokenAgeEnvVar, seconds))), seconds);
		}
	}

	[TestMethod]
	public void AnEnvironmentServerThatCannotBeReadDoesNotNameThisServer()
	{
		HordeTokenExchangeOptions options = new() { Endpoint = s_endpoint, SubjectToken = Credential, SubjectTokenType = TokenType };

		// Fail closed: the credential is not sent when the environment names a server that cannot be compared
		Assert.IsNull(options.TryCreateConfig(s_hordeUrl, Env((HordeEnvKeys.HordeUrl, "not a url"))));
	}

	[TestMethod]
	public async Task AFailedExchangeIsNotRetriedImmediatelyAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => count <= 2 ? FakeTokenEndpoint.Json(HttpStatusCode.ServiceUnavailable, "{}") : FakeTokenEndpoint.Token("token-3", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(1, endpoint.CallCount);

		// Callers arriving during the back-off fail without calling the issuer
		HttpRequestException waiting = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		StringAssert.Contains(waiting.Message, "HTTP 503", StringComparison.Ordinal);
		await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(1, endpoint.CallCount);

		clock.Advance(TimeSpan.FromSeconds(6.0));
		await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(2, endpoint.CallCount);

		clock.Advance(TimeSpan.FromSeconds(6.0));
		Assert.AreEqual("token-3", await state.GetAccessTokenAsync(false, CancellationToken.None));
	}

	[TestMethod]
	public async Task TheCredentialIsReadForEveryExchangeAsync()
	{
		// So a credential rotated on disk is picked up at the next renewal
		int reads = 0;
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, CreateConfig(credential: () => $"credential-{++reads}"));

		await state.GetAccessTokenAsync(false, CancellationToken.None);
		state.Reset();
		await state.GetAccessTokenAsync(false, CancellationToken.None);

		Assert.AreEqual("credential-1", endpoint.Requests[0]["subject_token"]);
		Assert.AreEqual("credential-2", endpoint.Requests[1]["subject_token"]);
	}

	[TestMethod]
	public async Task ErrorsDoNotRevealTheCredentialAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(HttpStatusCode.BadRequest, $"{{\"error\":\"invalid_grant\",\"error_description\":\"credential rejected\",\"echo\":\"{Credential}\"}}"));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

		HttpRequestException ex = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(HttpStatusCode.BadRequest, ex.StatusCode);
		StringAssert.Contains(ex.Message, "400", StringComparison.Ordinal);
		StringAssert.Contains(ex.Message, "invalid_grant", StringComparison.Ordinal);
		Assert.IsFalse(ex.Message.Contains(Credential, StringComparison.Ordinal));
		Assert.IsFalse(ex.Message.Contains("very-secret", StringComparison.Ordinal));

		// Free text from the endpoint is not reported either, because an endpoint could echo the request into it
		Assert.IsFalse(ex.Message.Contains("credential rejected", StringComparison.Ordinal));
	}

	[TestMethod]
	public void TheCredentialAsClientSecretNeedsAClientId()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token", 3600));

		// The library leaves the secret out when there is no client id, so the issuer would answer with a confusing refusal
		TokenExchangeAuthStateConfig config = new(s_endpoint, () => Credential, TokenType, null, TokenExchangeClientAuthentication.SecretPost);
		Assert.ThrowsExactly<ArgumentException>(() => new TokenExchangeAuthState(endpoint, config, new ManualClock()));

		HordeTokenExchangeOptions options = new() { Endpoint = s_endpoint, SubjectToken = Credential, SubjectTokenType = TokenType, ClientAuthentication = TokenExchangeClientAuthentication.SecretPost };
		Assert.ThrowsExactly<ArgumentException>(() => options.TryCreateConfig(s_hordeUrl, Env()));
		options.ClientId = "bot";
		Assert.IsNotNull(options.TryCreateConfig(s_hordeUrl, Env()));
	}

	[TestMethod]
	public async Task OnlyHttpsOrLoopbackHttpEndpointsAreAcceptedAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token", 3600));
		foreach (string address in new[] { "http://auth.example.com/token", "file:///tmp/token", "ftp://localhost/token", "ws://localhost/token" })
		{
			TokenExchangeAuthStateConfig config = new(new Uri(address), () => Credential, TokenType);
			Assert.ThrowsExactly<ArgumentException>(() => new TokenExchangeAuthState(endpoint, config, new ManualClock()), address);
		}

		foreach (string address in new[] { "https://auth.example.com/token", "http://localhost/token", "http://127.0.0.1:8080/token" })
		{
			TokenExchangeAuthStateConfig config = new(new Uri(address), () => Credential, TokenType);
			await using TokenExchangeAuthState state = new(endpoint, config, new ManualClock());
		}
	}

	[TestMethod]
	public async Task AnInvalidatedTokenIsNotTheFallbackWhenTheRenewalFailsAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => count == 1 ? FakeTokenEndpoint.Token("token-1", 7 * 24 * 3600) : FakeTokenEndpoint.Json(HttpStatusCode.ServiceUnavailable, "{}"));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock, CreateConfig(maxTokenAge: TimeSpan.FromHours(8.0), renewMargin: TimeSpan.FromHours(1.0)));
		await state.GetAccessTokenAsync(false, CancellationToken.None);

		// The server refuses the token while its renewal is in flight, and then the renewal fails
		clock.Advance(TimeSpan.FromHours(7.0) + TimeSpan.FromMinutes(1.0));
		endpoint.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		Task<string?> renewing = state.GetAccessTokenAsync(false, CancellationToken.None);
		while (endpoint.CallCount < 2)
		{
			await Task.Delay(10);
		}
		state.Invalidate("token-1");
		endpoint.Gate.SetResult();

		// The caller is not handed the token that the server just refused
		await Assert.ThrowsExactlyAsync<HttpRequestException>(() => renewing);
	}

	[TestMethod]
	public async Task ANetworkFailureSaysWhatKindItWasWithoutTheMessageAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => throw new HttpRequestException(HttpRequestError.NameResolutionError, "the host secret.internal.example could not be resolved"));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

		HttpRequestException ex = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		StringAssert.Contains(ex.Message, "NameResolutionError", StringComparison.Ordinal);
		Assert.IsFalse(ex.Message.Contains("secret.internal", StringComparison.Ordinal));
		Assert.IsNull(ex.InnerException);
	}

	[TestMethod]
	public async Task DisposingWhileCallersWaitDoesNotStrandThemAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		endpoint.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

		Task<string?> exchanging = state.GetAccessTokenAsync(false, CancellationToken.None);
		await endpoint.Entered.Task.WaitAsync(TimeSpan.FromSeconds(10.0));
		Task<string?> waiting = state.GetAccessTokenAsync(false, CancellationToken.None);

		await state.DisposeAsync();
		endpoint.Gate.SetResult();

		// Both finish: the waiting caller is woken by the exchange completing
		Assert.AreEqual("token-1", await exchanging.WaitAsync(TimeSpan.FromSeconds(10.0)));
		Assert.AreEqual("token-1", await waiting.WaitAsync(TimeSpan.FromSeconds(10.0)));
	}

	[TestMethod]
	public async Task NoClientIdIsSentWhenNoneIsConfiguredAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token-1", 3600));
		TokenExchangeAuthStateConfig config = new(s_endpoint, () => Credential, TokenType);
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock(), config);

		await state.GetAccessTokenAsync(false, CancellationToken.None);

		// Only what the grant needs: no empty client_id, no client_secret, and nothing the issuer may refuse
		CollectionAssert.AreEquivalent(new[] { "grant_type", "subject_token", "subject_token_type" }, endpoint.Requests[0].Keys.ToArray());
	}

	[TestMethod]
	public async Task AnOversizedResponseIsRefusedAsync()
	{
		// Far larger than any token endpoint answers, and not read into memory
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(HttpStatusCode.OK, "{\"access_token\":\"" + new string('x', 3 * 1024 * 1024) + "\"}"));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

		await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.IsNull(state.CurrentAccessToken);
	}

	[TestMethod]
	public async Task TheErrorCodeIsReportedForAnyStatusAsync()
	{
		// The library only reads the body of a 400, and an issuer answers 401 for a client it refuses
		foreach ((HttpStatusCode status, string code) in new[] { (HttpStatusCode.Unauthorized, "invalid_client"), (HttpStatusCode.Forbidden, "access_denied"), (HttpStatusCode.InternalServerError, "server_error") })
		{
			using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(status, $"{{\"error\":\"{code}\",\"error_description\":\"{Credential}\"}}"));
			await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

			HttpRequestException ex = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
			Assert.AreEqual(status, ex.StatusCode);
			StringAssert.Contains(ex.Message, code, StringComparison.Ordinal);
			Assert.IsFalse(ex.Message.Contains(Credential, StringComparison.Ordinal));
		}
	}

	[TestMethod]
	public async Task AnUnknownErrorCodeIsNotReportedAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(HttpStatusCode.BadRequest, $"{{\"error\":\"{Credential}\"}}"));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

		HttpRequestException ex = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		StringAssert.Contains(ex.Message, "400", StringComparison.Ordinal);
		Assert.IsFalse(ex.Message.Contains(Credential, StringComparison.Ordinal));
	}

	[TestMethod]
	public async Task AnUnusableExpiryIsAnInvalidResponseAsync()
	{
		foreach (string expiresIn in new[] { "0", "-5", "\"soon\"", "\"0\"", "99999999999999999", "true" })
		{
			// Treating it as missing would leave the token with no time limit
			using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(HttpStatusCode.OK, $"{{\"access_token\":\"token\",\"token_type\":\"Bearer\",\"expires_in\":{expiresIn}}}"));
			await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => state.GetAccessTokenAsync(false, CancellationToken.None), expiresIn);
		}
	}

	[TestMethod]
	public async Task AFailedFirstExchangeRaisesTheStateChangeAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(HttpStatusCode.ServiceUnavailable, "{}"));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());
		int changes = 0;
		state.OnStateChanged += () => changes++;

		Assert.IsTrue(state.IsLoggedIn);
		await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));

		// IsLoggedIn went from true to false, which listeners need to hear about
		Assert.IsFalse(state.IsLoggedIn);
		Assert.AreEqual(1, changes);
	}

	[TestMethod]
	public async Task TheExchangeNeverFollowsARedirectAsync()
	{
		using TcpListener target = new(IPAddress.Loopback, 0);
		using TcpListener redirector = new(IPAddress.Loopback, 0);
		target.Start();
		redirector.Start();
		int targetPort = ((IPEndPoint)target.LocalEndpoint).Port;
		int redirectorPort = ((IPEndPoint)redirector.LocalEndpoint).Port;

		Task serve = Task.Run(async () =>
		{
			using TcpClient client = await redirector.AcceptTcpClientAsync();
			await using NetworkStream stream = client.GetStream();
			int read = await stream.ReadAsync(new byte[8192]);
			Assert.IsGreaterThan(0, read);
			await stream.WriteAsync(Encoding.ASCII.GetBytes($"HTTP/1.1 307 Temporary Redirect\r\nLocation: http://127.0.0.1:{targetPort}/elsewhere\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"));
		});

		ServiceCollection services = new();
		services.AddHorde(options => options.ServerUrl = s_hordeUrl);
		await using ServiceProvider serviceProvider = services.BuildServiceProvider();
		HttpMessageHandler handler = serviceProvider.GetRequiredService<IHordeHttpMessageHandler>().TokenExchangeInstance;

		TokenExchangeAuthStateConfig config = new(new Uri($"http://127.0.0.1:{redirectorPort}/oauth2/token"), () => Credential, TokenType);
		await using TokenExchangeAuthState state = new(handler, config, new ManualClock());

		HttpRequestException ex = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		await serve.WaitAsync(TimeSpan.FromSeconds(10.0));

		// The redirect is reported, and the address it named never saw a connection, so it never saw the credential
		Assert.AreEqual(HttpStatusCode.TemporaryRedirect, ex.StatusCode);
		Assert.IsFalse(target.Pending());
	}

	[TestMethod]
	public void TheEnvironmentServerMustMatchInSchemeHostAndPort()
	{
		HordeTokenExchangeOptions options = new() { Endpoint = s_endpoint, SubjectToken = Credential, SubjectTokenType = TokenType };
		(string Name, string Value)[] environment = [(HordeEnvKeys.HordeUrl, "https://horde.example.com/")];

		Assert.IsNotNull(options.TryCreateConfig(new Uri("https://horde.example.com/"), Env(environment)));
		Assert.IsNotNull(options.TryCreateConfig(new Uri("https://horde.example.com:443/api"), Env(environment)));

		// Same host, but the credential would travel over another scheme or to another port
		Assert.IsNull(options.TryCreateConfig(new Uri("http://horde.example.com/"), Env(environment)));
		Assert.IsNull(options.TryCreateConfig(new Uri("https://horde.example.com:8443/"), Env(environment)));
	}

	[TestMethod]
	public void NonPositiveLimitsAreRejectedOnTheProperties()
	{
		HordeTokenExchangeOptions options = new() { Endpoint = s_endpoint, SubjectToken = Credential, SubjectTokenType = TokenType, RenewMargin = TimeSpan.FromSeconds(-1.0) };
		Assert.ThrowsExactly<ArgumentException>(() => options.TryCreateConfig(s_hordeUrl, Env()));

		// A negative margin would hold a token past its limit
		options.RenewMargin = TimeSpan.Zero;
		Assert.ThrowsExactly<ArgumentException>(() => options.TryCreateConfig(s_hordeUrl, Env()));

		options.RenewMargin = null;
		options.MaxTokenAge = TimeSpan.Zero;
		Assert.ThrowsExactly<ArgumentException>(() => options.TryCreateConfig(s_hordeUrl, Env()));
	}

	[TestMethod]
	public async Task AResponseWithoutATokenIsAnErrorAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(HttpStatusCode.OK, "{\"token_type\":\"Bearer\"}"));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
	}

	[TestMethod]
	public async Task LoggedInStateFollowsTheExchangeAsync()
	{
		// Nothing to log in to before the first exchange. After an exchange the issuer refused, there is nothing usable.
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Json(HttpStatusCode.Unauthorized, "{\"error\":\"invalid_client\"}"));
		await using TokenExchangeAuthState state = CreateState(endpoint, new ManualClock());

		Assert.IsTrue(state.IsLoggedIn);
		Assert.IsNull(state.CurrentAccessToken);

		await Assert.ThrowsExactlyAsync<HttpRequestException>(() => state.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.IsFalse(state.IsLoggedIn);
	}

	[TestMethod]
	public async Task StateChangeIsRaisedWhenTheTokenChangesAsync()
	{
		ManualClock clock = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"token-{count}", 3600));
		await using TokenExchangeAuthState state = CreateState(endpoint, clock);

		int changes = 0;
		state.OnStateChanged += () => changes++;

		await state.GetAccessTokenAsync(false, CancellationToken.None);
		await state.GetAccessTokenAsync(false, CancellationToken.None);
		Assert.AreEqual(1, changes);

		state.Reset();
		await state.GetAccessTokenAsync(false, CancellationToken.None);
		Assert.AreEqual(2, changes);
	}

	[TestMethod]
	public async Task TheEndpointMustBeSecureAsync()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token", 3600));

		TokenExchangeAuthStateConfig insecure = new(new Uri("http://auth.example.com/oauth2/token"), () => Credential, TokenType);
		Assert.ThrowsExactly<ArgumentException>(() => new TokenExchangeAuthState(endpoint, insecure, new ManualClock()));

		// Loopback is fine, for local testing
		TokenExchangeAuthStateConfig loopback = new(new Uri("http://localhost:8080/oauth2/token"), () => Credential, TokenType);
		await using TokenExchangeAuthState localhostState = new(endpoint, loopback, new ManualClock());
		TokenExchangeAuthStateConfig loopbackAddress = new(new Uri("http://127.0.0.1:8080/oauth2/token"), () => Credential, TokenType);
		await using TokenExchangeAuthState loopbackAddressState = new(endpoint, loopbackAddress, new ManualClock());
	}

	[TestMethod]
	public void InvalidSettingsAreRejected()
	{
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("token", 3600));

		Assert.ThrowsExactly<ArgumentException>(() => new TokenExchangeAuthState(endpoint, new TokenExchangeAuthStateConfig(s_endpoint, () => Credential, " "), new ManualClock()));
		Assert.ThrowsExactly<ArgumentException>(() => new TokenExchangeAuthState(endpoint, CreateConfig(maxTokenAge: TimeSpan.Zero), new ManualClock()));
	}

	// ---- Options ----

	static Func<string, string?> Env(params (string Name, string Value)[] variables)
	{
		Dictionary<string, string> values = variables.ToDictionary(x => x.Name, x => x.Value);
		return name => values.TryGetValue(name, out string? value) ? value : null;
	}

	static readonly Uri s_hordeUrl = new("https://horde.example.com/");

	[TestMethod]
	public void OptionsAreNotConfiguredUnlessEndpointCredentialAndTypeAreAllSet()
	{
		Assert.IsNull(new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env()));

		Assert.IsNull(new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env((HordeTokenExchangeOptions.EndpointEnvVar, s_endpoint.ToString()))));
		Assert.IsNull(new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env(
			(HordeTokenExchangeOptions.EndpointEnvVar, s_endpoint.ToString()),
			(HordeTokenExchangeOptions.SubjectTokenEnvVar, Credential))));
		Assert.IsNull(new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env(
			(HordeTokenExchangeOptions.SubjectTokenEnvVar, Credential),
			(HordeTokenExchangeOptions.SubjectTokenTypeEnvVar, TokenType))));
	}

	[TestMethod]
	public void OptionsResolveFromTheEnv()
	{
		TokenExchangeAuthStateConfig? config = new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env(
			(HordeTokenExchangeOptions.EndpointEnvVar, s_endpoint.ToString()),
			(HordeTokenExchangeOptions.SubjectTokenEnvVar, Credential),
			(HordeTokenExchangeOptions.SubjectTokenTypeEnvVar, TokenType),
			(HordeTokenExchangeOptions.ClientIdEnvVar, "bot-client"),
			(HordeTokenExchangeOptions.ClientAuthenticationEnvVar, "secret-post"),
			(HordeTokenExchangeOptions.MaxTokenAgeEnvVar, "28800"),
			(HordeTokenExchangeOptions.RenewMarginEnvVar, "3600")));

		Assert.IsNotNull(config);
		Assert.AreEqual(s_endpoint, config.TokenEndpoint);
		Assert.AreEqual(Credential, config.SubjectTokenProvider());
		Assert.AreEqual(TokenType, config.SubjectTokenType);
		Assert.AreEqual("bot-client", config.ClientId);
		Assert.AreEqual(TokenExchangeClientAuthentication.SecretPost, config.ClientAuthentication);
		Assert.AreEqual(TimeSpan.FromHours(8.0), config.MaxTokenAge);
		Assert.AreEqual(TimeSpan.FromHours(1.0), config.RenewMargin);
	}

	[TestMethod]
	public void OptionsWinOverTheEnv()
	{
		HordeTokenExchangeOptions options = new()
		{
			Endpoint = new Uri("https://other.example.com/token"),
			SubjectToken = "from-options",
			SubjectTokenType = "urn:example:other",
			ClientAuthentication = TokenExchangeClientAuthentication.None,
			MaxTokenAge = TimeSpan.FromHours(2.0),
		};

		TokenExchangeAuthStateConfig? config = options.TryCreateConfig(s_hordeUrl, Env(
			(HordeTokenExchangeOptions.EndpointEnvVar, s_endpoint.ToString()),
			(HordeTokenExchangeOptions.SubjectTokenEnvVar, Credential),
			(HordeTokenExchangeOptions.SubjectTokenTypeEnvVar, TokenType),
			(HordeTokenExchangeOptions.ClientAuthenticationEnvVar, "secret-post"),
			(HordeTokenExchangeOptions.MaxTokenAgeEnvVar, "28800")));

		Assert.IsNotNull(config);
		Assert.AreEqual(new Uri("https://other.example.com/token"), config.TokenEndpoint);
		Assert.AreEqual("from-options", config.SubjectTokenProvider());
		Assert.AreEqual("urn:example:other", config.SubjectTokenType);
		Assert.AreEqual(TokenExchangeClientAuthentication.None, config.ClientAuthentication);
		Assert.AreEqual(TimeSpan.FromHours(2.0), config.MaxTokenAge);
	}

	[TestMethod]
	public void TheCredentialFileIsReadEveryTime()
	{
		string path = Path.GetTempFileName();
		try
		{
			File.WriteAllText(path, "first-credential\n");
			TokenExchangeAuthStateConfig? config = new HordeTokenExchangeOptions { Endpoint = s_endpoint, SubjectTokenFile = path, SubjectTokenType = TokenType }.TryCreateConfig(s_hordeUrl, Env());
			Assert.IsNotNull(config);
			Assert.AreEqual("first-credential", config.SubjectTokenProvider());

			File.WriteAllText(path, "  rotated-credential  \r\n");
			Assert.AreEqual("rotated-credential", config.SubjectTokenProvider());

			File.WriteAllText(path, "\n");
			Assert.ThrowsExactly<InvalidOperationException>(() => config.SubjectTokenProvider());
		}
		finally
		{
			File.Delete(path);
		}
	}

	[TestMethod]
	public void CredentialsAreOnlySentToTheServerTheEnvironmentNames()
	{
		HordeTokenExchangeOptions options = new() { Endpoint = s_endpoint, SubjectToken = Credential, SubjectTokenType = TokenType };

		// The environment says which Horde server this is for, and the client is talking to another one
		Assert.IsNull(options.TryCreateConfig(new Uri("https://elsewhere.example.org/"), Env((HordeEnvKeys.HordeUrl, "https://horde.example.com/"))));

		// The same server, in any case, and with a different path
		Assert.IsNotNull(options.TryCreateConfig(new Uri("https://HORDE.example.com/api"), Env((HordeEnvKeys.HordeUrl, "https://horde.example.com/"))));

		// No server named, so the settings stand
		Assert.IsNotNull(options.TryCreateConfig(new Uri("https://elsewhere.example.org/"), Env()));
	}

	[TestMethod]
	public void UnusableEnvironmentValuesAreReported()
	{
		(string Name, string Value)[] valid =
		[
			(HordeTokenExchangeOptions.EndpointEnvVar, s_endpoint.ToString()),
			(HordeTokenExchangeOptions.SubjectTokenEnvVar, Credential),
			(HordeTokenExchangeOptions.SubjectTokenTypeEnvVar, TokenType),
		];

		Assert.ThrowsExactly<ArgumentException>(() => new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env([.. valid, (HordeTokenExchangeOptions.ClientAuthenticationEnvVar, "bogus")])));
		Assert.ThrowsExactly<ArgumentException>(() => new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env([.. valid, (HordeTokenExchangeOptions.MaxTokenAgeEnvVar, "-5")])));
		Assert.ThrowsExactly<ArgumentException>(() => new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env([.. valid, (HordeTokenExchangeOptions.RenewMarginEnvVar, "soon")])));
		Assert.ThrowsExactly<ArgumentException>(() => new HordeTokenExchangeOptions().TryCreateConfig(s_hordeUrl, Env((HordeTokenExchangeOptions.EndpointEnvVar, "not a url"))));
	}

	// ---- The Horde client ----

	// The client reads these from the process, and any of them set on the machine running the tests would change the result. The
	// tests that use this change global state, so they cannot run in parallel with each other.
	sealed class CleanEnvironmentScope : IDisposable
	{
		static readonly string[] s_names =
		[
			HordeEnvKeys.HordeUrl, HordeEnvKeys.HordeToken,
			HordeTokenExchangeOptions.EndpointEnvVar, HordeTokenExchangeOptions.SubjectTokenEnvVar, HordeTokenExchangeOptions.SubjectTokenFileEnvVar,
			HordeTokenExchangeOptions.SubjectTokenTypeEnvVar, HordeTokenExchangeOptions.ClientIdEnvVar, HordeTokenExchangeOptions.ClientAuthenticationEnvVar,
			HordeTokenExchangeOptions.MaxTokenAgeEnvVar, HordeTokenExchangeOptions.RenewMarginEnvVar,
		];

		readonly Dictionary<string, string?> _previous = s_names.ToDictionary(x => x, x => Environment.GetEnvironmentVariable(x));

		public CleanEnvironmentScope()
		{
			foreach (string name in s_names)
			{
				Environment.SetEnvironmentVariable(name, null);
			}
		}

		public void Dispose()
		{
			foreach ((string name, string? value) in _previous)
			{
				Environment.SetEnvironmentVariable(name, value);
			}
		}
	}

	sealed class FakeHordeHttpMessageHandler(HttpMessageHandler instance, HttpMessageHandler tokenExchangeInstance) : IHordeHttpMessageHandler
	{
		public HttpMessageHandler Instance { get; } = instance;

		public HttpMessageHandler TokenExchangeInstance { get; } = tokenExchangeInstance;
	}

	[TestMethod]
	[DoNotParallelize]
	public async Task HordeClientUsesTheExchangeWhenItIsConfiguredAsync()
	{
		using CleanEnvironmentScope cleanEnvironment = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token($"exchanged-{count}", 3600));
		using FakeTokenEndpoint ordinaryHandler = new(count => FakeTokenEndpoint.Token("not-for-the-exchange", 3600));

		ServiceCollection services = new();
		services.AddHorde(options =>
		{
			options.ServerUrl = s_hordeUrl;
			options.TokenExchange.Endpoint = s_endpoint;
			options.TokenExchange.SubjectToken = Credential;
			options.TokenExchange.SubjectTokenType = TokenType;
		});
		services.AddSingleton<IHordeHttpMessageHandler>(new FakeHordeHttpMessageHandler(ordinaryHandler, endpoint));

		await using ServiceProvider serviceProvider = services.BuildServiceProvider();
		await using HordeClient client = serviceProvider.GetRequiredService<HordeClientFactory>().Create(s_hordeUrl);

		Assert.IsTrue(client.HasValidAccessToken());
		Assert.AreEqual("exchanged-1", await client.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual("exchanged-1", await client.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(1, endpoint.CallCount);
		Assert.AreEqual(Credential, endpoint.Requests[0]["subject_token"]);

		// The credential goes through the handler that does not follow redirects, never the ordinary one that does
		Assert.AreEqual(0, ordinaryHandler.CallCount);
	}

	[TestMethod]
	[DoNotParallelize]
	public async Task HordeClientPrefersAnExplicitAccessTokenAsync()
	{
		using CleanEnvironmentScope cleanEnvironment = new();
		using FakeTokenEndpoint endpoint = new(count => FakeTokenEndpoint.Token("exchanged", 3600));

		ServiceCollection services = new();
		services.AddHorde(options =>
		{
			options.ServerUrl = s_hordeUrl;
			options.AccessToken = "explicit-token";
			options.TokenExchange.Endpoint = s_endpoint;
			options.TokenExchange.SubjectToken = Credential;
			options.TokenExchange.SubjectTokenType = TokenType;
		});
		services.AddSingleton<IHordeHttpMessageHandler>(new FakeHordeHttpMessageHandler(endpoint, endpoint));

		await using ServiceProvider serviceProvider = services.BuildServiceProvider();
		await using HordeClient client = serviceProvider.GetRequiredService<HordeClientFactory>().Create(s_hordeUrl);

		Assert.AreEqual("explicit-token", await client.GetAccessTokenAsync(false, CancellationToken.None));
		Assert.AreEqual(0, endpoint.CallCount);
	}
}
