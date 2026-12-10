// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using EpicGames.OIDC;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class OidcAuthStateTests
	{
		sealed class FailingAuthConfig : IOidcAuthStateConfig
		{
			int _requestCount;

			public Exception? Failure { get; set; }
			public int RequestCount => Volatile.Read(ref _requestCount);

			public Task<string> GetOidcProviderAsync(CancellationToken cancellationToken)
			{
				Interlocked.Increment(ref _requestCount);
				return Failure == null ? Task.FromResult("Horde") : Task.FromException<string>(Failure);
			}
		}

		sealed class ToolFeedHandler : HttpMessageHandler
		{
			public List<string?> RequestedPaths { get; } = new();
			public List<string?> AccessTokens { get; } = new();

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				RequestedPaths.Add(request.RequestUri?.AbsolutePath);
				AccessTokens.Add(request.Headers.Authorization?.Parameter);
				string response = request.RequestUri?.AbsolutePath switch
				{
					"/api/v1/tools" => """{"tools":[{"id":"unrealtoolbox","name":"UnrealToolbox"}]}""",
					"/api/v1/tools/unrealtoolbox" => """
						{"id":"unrealtoolbox","name":"UnrealToolbox","description":"Toolbox",
						 "deployments":[{"id":"0123456789abcdef01234567","version":"6.0.0-recovered",
						 "state":"Complete","progress":1,"duration":"00:00:00","refName":"toolbox","locator":"toolbox"}]}
						""",
					_ => throw new InvalidOperationException("Unexpected tool feed request")
				};
				return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent(response) });
			}
		}

		sealed class OverlappingAuthTokenManager : IOidcTokenManager
		{
			readonly TaskCompletionSource _firstStatusStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _releaseFirstStatus = new(TaskCreationOptions.RunContinuationsAsynchronously);
			int _statusCallCount;

			public Task FirstStatusStarted => _firstStatusStarted.Task;

			public void ReleaseFirstStatus() => _releaseFirstStatus.TrySetResult();

			public Task<IOidcTokenInfo> LoginAsync(string providerIdentifier, CancellationToken cancellationToken = default)
				=> throw new NotSupportedException();

			public Task<IOidcTokenInfo> GetAccessToken(string providerIdentifier, CancellationToken cancellationToken = default)
				=> throw new NotSupportedException();

			public Task<IOidcTokenInfo?> TryGetAccessToken(string providerIdentifier, CancellationToken cancellationToken = default)
				=> Task.FromResult<IOidcTokenInfo?>(null);

			public async Task<OidcStatus> GetStatusForProvider(string providerIdentifier, CancellationToken cancellationToken = default)
			{
				if (Interlocked.Increment(ref _statusCallCount) == 1)
				{
					_firstStatusStarted.TrySetResult();
					await _releaseFirstStatus.Task;
				}
				return OidcStatus.NotLoggedIn;
			}
		}

		sealed class SharedInteractiveLoginTokenManager : IOidcTokenManager
		{
			readonly TaskCompletionSource _loginStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<IOidcTokenInfo> _loginCompletion = new(TaskCreationOptions.RunContinuationsAsynchronously);
			int _loginCount;

			public Task LoginStarted => _loginStarted.Task;
			public int LoginCount => Volatile.Read(ref _loginCount);

			public Task<IOidcTokenInfo> LoginAsync(string providerIdentifier, CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _loginCount);
				_loginStarted.TrySetResult();
				return _loginCompletion.Task.WaitAsync(cancellationToken);
			}

			public void CompleteLogin()
			{
				_loginCompletion.TrySetResult(new OidcTokenInfo
				{
					AccessToken = "shared-access-token",
					RefreshToken = "shared-refresh-token",
					TokenExpiry = DateTimeOffset.MaxValue
				});
			}

			public Task<IOidcTokenInfo> GetAccessToken(string providerIdentifier, CancellationToken cancellationToken = default)
				=> throw new NotSupportedException();

			public Task<IOidcTokenInfo?> TryGetAccessToken(string providerIdentifier, CancellationToken cancellationToken = default)
				=> Task.FromResult<IOidcTokenInfo?>(null);

			public Task<OidcStatus> GetStatusForProvider(string providerIdentifier, CancellationToken cancellationToken = default)
				=> Task.FromResult(OidcStatus.NotLoggedIn);
		}

		sealed class CachedAuthTokenManager : IOidcTokenManager
		{
			int _accessTokenRequestCount;
			int _loginCount;

			public IOidcTokenInfo? TokenInfo { get; set; }
			public OidcStatus Status { get; set; } = OidcStatus.Connected;
			public Exception? LoginFailure { get; set; }
			public TaskCompletionSource<IOidcTokenInfo?>? PendingAccessToken { get; set; }
			public TaskCompletionSource RenewalStarted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public int AccessTokenRequestCount => Volatile.Read(ref _accessTokenRequestCount);
			public int LoginCount => Volatile.Read(ref _loginCount);

			public Task<IOidcTokenInfo> LoginAsync(string providerIdentifier, CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _loginCount);
				if (LoginFailure != null)
				{
					return Task.FromException<IOidcTokenInfo>(LoginFailure);
				}
				return Task.FromResult(TokenInfo ?? throw new NotSupportedException());
			}

			public Task<IOidcTokenInfo> GetAccessToken(string providerIdentifier, CancellationToken cancellationToken = default)
				=> throw new NotSupportedException();

			public Task<IOidcTokenInfo?> TryGetAccessToken(string providerIdentifier, CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _accessTokenRequestCount);
				if (PendingAccessToken != null)
				{
					RenewalStarted.TrySetResult();
					return PendingAccessToken.Task.WaitAsync(cancellationToken);
				}
				return Task.FromResult(TokenInfo);
			}

			public Task<OidcStatus> GetStatusForProvider(string providerIdentifier, CancellationToken cancellationToken = default)
				=> Task.FromResult(Status);
		}

		[Theory]
		[InlineData(null)]
		[InlineData(HttpStatusCode.RequestTimeout)]
		[InlineData(HttpStatusCode.TooManyRequests)]
		[InlineData(HttpStatusCode.InternalServerError)]
		[InlineData(HttpStatusCode.BadGateway)]
		[InlineData(HttpStatusCode.ServiceUnavailable)]
		[InlineData(HttpStatusCode.GatewayTimeout)]
		public async Task TransientHttpDiscoveryFailureAllowsLaterCatalogAndUpdateRequests(HttpStatusCode? statusCode)
		{
			await AssertCatalogAndUpdateRecoverAsync(new HttpRequestException("Authentication discovery failed", null, statusCode));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task DiscoveryTimeoutAllowsLaterCatalogAndUpdateRequests(bool httpClientTimeout)
		{
			Exception failure = httpClientTimeout
				? new TaskCanceledException("HTTP request timed out", new TimeoutException())
				: new TimeoutException("Authentication discovery timed out");
			await AssertCatalogAndUpdateRecoverAsync(failure);
		}

		static async Task AssertCatalogAndUpdateRecoverAsync(Exception failure)
		{
			FailingAuthConfig config = new() { Failure = failure };
			CachedAuthTokenManager tokenManager = new()
			{
				TokenInfo = new OidcTokenInfo
				{
					AccessToken = "recovered-access-token",
					RefreshToken = "refresh-token",
					TokenExpiry = DateTimeOffset.MaxValue
				}
			};
			await using OidcAuthState authState = new(tokenManager, new NullStaticAccessTokenProvider(), new StubClock(), config, NullLogger<OidcAuthState>.Instance);
			using ToolFeedHandler feed = new();
			using HttpOidcAuthHandler authHandler = new(feed, authState, new HttpOidcAuthHandlerConfig("Horde-AllowInteractiveLogin", AllowInteractiveLogin: false));
			using HttpClient httpClient = new(authHandler) { BaseAddress = new Uri("https://horde.example.com/") };
			using HordeHttpClient client = new(httpClient);

			Assert.Same(failure, await Record.ExceptionAsync(() => client.GetToolsAsync().WaitAsync(TimeSpan.FromSeconds(5))));
			Assert.Equal(1, config.RequestCount);
			Assert.Empty(feed.RequestedPaths);

			config.Failure = null;
			GetToolResponse update = await client.GetToolAsync(new ToolId("unrealtoolbox")).WaitAsync(TimeSpan.FromSeconds(5));
			GetToolsSummaryResponse catalog = await client.GetToolsAsync().WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Equal("6.0.0-recovered", Assert.Single(update.Deployments).Version);
			Assert.Equal(update.Id, Assert.Single(catalog.Tools).Id);
			Assert.Equal(new[] { "/api/v1/tools/unrealtoolbox", "/api/v1/tools" }, feed.RequestedPaths);
			Assert.All(feed.AccessTokens, token => Assert.Equal("recovered-access-token", token));
			Assert.Equal(2, config.RequestCount);
			Assert.Equal(1, tokenManager.AccessTokenRequestCount);
			Assert.Equal(0, tokenManager.LoginCount);
		}

		[Theory]
		[InlineData(HttpStatusCode.Unauthorized)]
		[InlineData(HttpStatusCode.Forbidden)]
		[InlineData(HttpStatusCode.BadRequest)]
		public async Task RejectedDiscoveryRemainsCachedUntilExplicitReset(HttpStatusCode statusCode)
		{
			HttpRequestException failure = new("Authentication discovery rejected", null, statusCode);
			FailingAuthConfig config = new() { Failure = failure };
			await using OidcAuthState authState = new(new CachedAuthTokenManager(), new NullStaticAccessTokenProvider(), new StubClock(), config, NullLogger<OidcAuthState>.Instance);

			Assert.Same(failure, await Record.ExceptionAsync(() => authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5))));
			config.Failure = null;
			Assert.Same(failure, await Record.ExceptionAsync(() => authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5))));
			Assert.Equal(1, config.RequestCount);

			authState.Reset();
			Assert.Null(await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.Equal(2, config.RequestCount);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task CancelledOrDeniedLoginIsNotAutomaticallyRepeated(bool cancelled)
		{
			Exception failure = cancelled ? new OperationCanceledException("Login cancelled") : new LoginFailedException("access_denied", "Login denied");
			CachedAuthTokenManager tokenManager = new() { Status = OidcStatus.NotLoggedIn, LoginFailure = failure };
			await using OidcAuthState authState = new(tokenManager, new NullStaticAccessTokenProvider(), new StubClock(), new OidcAuthStateConfig("Horde"), NullLogger<OidcAuthState>.Instance);

			Assert.Same(failure, await Record.ExceptionAsync(() => authState.GetAccessTokenAsync(true, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5))));
			tokenManager.LoginFailure = null;
			Assert.Same(failure, await Record.ExceptionAsync(() => authState.GetAccessTokenAsync(true, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5))));
			Assert.Same(failure, await Record.ExceptionAsync(() => authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5))));
			Assert.Equal(1, tokenManager.LoginCount);
		}

		[Fact]
		public async Task ConcurrentRetriesShareAuthenticationAndCancelledWaiterDoesNotCancelIt()
		{
			FailingAuthConfig config = new() { Failure = new HttpRequestException("Authentication discovery failed") };
			CachedAuthTokenManager tokenManager = new();
			await using OidcAuthState authState = new(tokenManager, new NullStaticAccessTokenProvider(), new StubClock(), config, NullLogger<OidcAuthState>.Instance);
			using CancellationTokenSource cancelledWaiter = new();

			try
			{
				await Assert.ThrowsAsync<HttpRequestException>(() => authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				config.Failure = null;
				tokenManager.PendingAccessToken = new(TaskCreationOptions.RunContinuationsAsynchronously);
				Task<string?> firstRequest = authState.GetAccessTokenAsync(false, cancelledWaiter.Token);
				await tokenManager.RenewalStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task<string?> secondRequest = authState.GetAccessTokenAsync(false, CancellationToken.None);

				cancelledWaiter.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => firstRequest);
				Assert.False(secondRequest.IsCompleted);
				Assert.Equal(2, config.RequestCount);
				Assert.Equal(1, tokenManager.AccessTokenRequestCount);

				tokenManager.PendingAccessToken.TrySetResult(new OidcTokenInfo
				{
					AccessToken = "recovered-access-token",
					RefreshToken = "refresh-token",
					TokenExpiry = DateTimeOffset.MaxValue
				});
				Assert.Equal("recovered-access-token", await secondRequest.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(0, tokenManager.LoginCount);
			}
			finally
			{
				tokenManager.PendingAccessToken?.TrySetResult(null);
			}
		}

		[Fact]
		public async Task ExpiredInteractiveLoginRenewsSilentlyAndRemainsCachedUntilExpiry()
		{
			StubClock clock = new() { UtcNow = DateTime.UnixEpoch };
			CachedAuthTokenManager tokenManager = new()
			{
				Status = OidcStatus.NotLoggedIn,
				TokenInfo = new OidcTokenInfo
				{
					AccessToken = "original-access-token",
					RefreshToken = "refresh-token",
					TokenExpiry = clock.UtcNow.AddMinutes(15)
				}
			};
			OidcAuthState authState = new(tokenManager, new NullStaticAccessTokenProvider(), clock, new OidcAuthStateConfig("Horde"), NullLogger<OidcAuthState>.Instance);

			try
			{
				Assert.Equal("original-access-token", await authState.GetAccessTokenAsync(true, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(1, tokenManager.LoginCount);

				tokenManager.Status = OidcStatus.TokenRefreshRequired;
				tokenManager.TokenInfo = new OidcTokenInfo
				{
					AccessToken = "renewed-access-token",
					RefreshToken = "refresh-token",
					TokenExpiry = clock.UtcNow.AddMinutes(30)
				};
				clock.Advance(TimeSpan.FromMinutes(15));
				Assert.True(authState.IsLoggedIn);
				Assert.Equal("original-access-token", await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(0, tokenManager.AccessTokenRequestCount);

				clock.Advance(TimeSpan.FromTicks(1));
				Assert.False(authState.IsLoggedIn);
				Assert.Null(authState.CurrentAccessToken);
				Assert.Equal("renewed-access-token", await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.True(authState.IsLoggedIn);
				Assert.Equal("renewed-access-token", authState.CurrentAccessToken);
				Assert.Equal("renewed-access-token", await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(1, tokenManager.AccessTokenRequestCount);
				Assert.Equal(1, tokenManager.LoginCount);
			}
			finally
			{
				await authState.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
		}

		[Fact]
		public async Task ConcurrentExpiredTokenRequestsShareRenewalAndCancelledWaiterDoesNotCancelIt()
		{
			StubClock clock = new() { UtcNow = DateTime.UnixEpoch };
			CachedAuthTokenManager tokenManager = new()
			{
				TokenInfo = new OidcTokenInfo
				{
					AccessToken = "original-access-token",
					RefreshToken = "refresh-token",
					TokenExpiry = clock.UtcNow.AddMinutes(15)
				}
			};
			OidcAuthState authState = new(tokenManager, new NullStaticAccessTokenProvider(), clock, new OidcAuthStateConfig("Horde"), NullLogger<OidcAuthState>.Instance);
			using CancellationTokenSource cancelledWaiter = new();

			try
			{
				Assert.Equal("original-access-token", await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				clock.Advance(TimeSpan.FromMinutes(16));
				tokenManager.PendingAccessToken = new(TaskCreationOptions.RunContinuationsAsynchronously);

				Task<string?> firstRequest = authState.GetAccessTokenAsync(false, cancelledWaiter.Token);
				await tokenManager.RenewalStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task<string?> secondRequest = authState.GetAccessTokenAsync(false, CancellationToken.None);
				Assert.Equal(2, tokenManager.AccessTokenRequestCount);

				cancelledWaiter.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => firstRequest);
				Assert.False(secondRequest.IsCompleted);

				tokenManager.PendingAccessToken.TrySetResult(new OidcTokenInfo
				{
					AccessToken = "renewed-access-token",
					RefreshToken = "refresh-token",
					TokenExpiry = clock.UtcNow.AddMinutes(15)
				});
				Assert.Equal("renewed-access-token", await secondRequest.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.True(authState.IsLoggedIn);
				Assert.Equal(2, tokenManager.AccessTokenRequestCount);
				Assert.Equal(0, tokenManager.LoginCount);
			}
			finally
			{
				tokenManager.PendingAccessToken?.TrySetResult(null);
				await authState.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
		}

		[Fact]
		public async Task FailedSilentAuthRemainsCachedUntilExplicitReset()
		{
			StubClock clock = new() { UtcNow = DateTime.UnixEpoch };
			CachedAuthTokenManager tokenManager = new();
			OidcAuthState authState = new(tokenManager, new NullStaticAccessTokenProvider(), clock, new OidcAuthStateConfig("Horde"), NullLogger<OidcAuthState>.Instance);

			try
			{
				Assert.Null(await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				clock.Advance(TimeSpan.FromHours(1));
				Assert.Null(await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.False(authState.IsLoggedIn);
				Assert.Equal(1, tokenManager.AccessTokenRequestCount);
				Assert.Equal(0, tokenManager.LoginCount);

				authState.Reset();
				Assert.Null(await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(2, tokenManager.AccessTokenRequestCount);
			}
			finally
			{
				await authState.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
		}

		[Fact]
		public async Task AnonymousAuthorizationRemainsCachedAsClockAdvances()
		{
			StubClock clock = new() { UtcNow = DateTime.UnixEpoch };
			CachedAuthTokenManager tokenManager = new() { TokenInfo = new AnonymousOidcTokenInfo() };
			OidcAuthState authState = new(tokenManager, new NullStaticAccessTokenProvider(), clock, new OidcAuthStateConfig("Horde"), NullLogger<OidcAuthState>.Instance);

			try
			{
				Assert.Null(await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.True(authState.IsLoggedIn);
				clock.Advance(TimeSpan.FromDays(1));
				Assert.Null(await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.True(authState.IsLoggedIn);
				Assert.Equal(1, tokenManager.AccessTokenRequestCount);
				Assert.Equal(0, tokenManager.LoginCount);
			}
			finally
			{
				await authState.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
		}

		[Fact]
		public async Task ConcurrentInteractiveRequestsShareOneLoginAndCancelledWaiterDoesNotCancelIt()
		{
			SharedInteractiveLoginTokenManager tokenManager = new();
			OidcAuthState authState = new(
				tokenManager,
				new NullStaticAccessTokenProvider(),
				new StubClock(),
				new OidcAuthStateConfig("Horde"),
				NullLogger<OidcAuthState>.Instance);
			using CancellationTokenSource cancelledWaiter = new();

			try
			{
				Task<string?> firstRequest = authState.GetAccessTokenAsync(true, cancelledWaiter.Token);
				await tokenManager.LoginStarted.WaitAsync(TimeSpan.FromSeconds(5));

				Task<string?> secondRequest = authState.GetAccessTokenAsync(true, CancellationToken.None);
				Assert.Equal(1, tokenManager.LoginCount);

				cancelledWaiter.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => firstRequest);
				Assert.False(secondRequest.IsCompleted);

				tokenManager.CompleteLogin();
				Assert.Equal("shared-access-token", await secondRequest.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(1, tokenManager.LoginCount);
			}
			finally
			{
				tokenManager.CompleteLogin();
				await authState.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
		}

		[Fact]
		public async Task ResetCompletesExistingRequestsWithReplacementAuthState()
		{
			OverlappingAuthTokenManager tokenManager = new();
			OidcAuthState authState = new(
				tokenManager,
				new NullStaticAccessTokenProvider(),
				new StubClock(),
				new OidcAuthStateConfig("Horde"),
				NullLogger<OidcAuthState>.Instance);

			try
			{
				Task<string?> firstRequest = authState.GetAccessTokenAsync(false, CancellationToken.None);
				await tokenManager.FirstStatusStarted.WaitAsync(TimeSpan.FromSeconds(5));

				authState.Reset();
				Task<string?> replacementRequest = authState.GetAccessTokenAsync(false, CancellationToken.None);
				Assert.Null(await replacementRequest.WaitAsync(TimeSpan.FromSeconds(5)));

				tokenManager.ReleaseFirstStatus();
				Assert.Null(await firstRequest.WaitAsync(TimeSpan.FromSeconds(5)));
			}
			finally
			{
				tokenManager.ReleaseFirstStatus();
				await authState.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
		}

		[Fact]
		public async Task DisposeCompletesAfterOverlappingAuthWorkersFinish()
		{
			OverlappingAuthTokenManager tokenManager = new();
			OidcAuthState authState = new(
				tokenManager,
				new NullStaticAccessTokenProvider(),
				new StubClock(),
				new OidcAuthStateConfig("Horde"),
				NullLogger<OidcAuthState>.Instance);
			using CancellationTokenSource firstRequestCancellation = new();

			Task<string?> firstRequest = authState.GetAccessTokenAsync(false, firstRequestCancellation.Token);
			await tokenManager.FirstStatusStarted.WaitAsync(TimeSpan.FromSeconds(5));
			firstRequestCancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => firstRequest);

			authState.Reset();
			Assert.Null(await authState.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));

			// Allow the replacement worker to begin waiting for the first worker to finish.
			await Task.Delay(100);
			tokenManager.ReleaseFirstStatus();

			// Shutdown must not lose its continuation when overlapping auth workers unwind.
			await authState.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
		}
	}
}
