// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.OIDC;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class OidcAuthStateTests
	{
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
			public TaskCompletionSource<IOidcTokenInfo?>? PendingAccessToken { get; set; }
			public TaskCompletionSource RenewalStarted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public int AccessTokenRequestCount => Volatile.Read(ref _accessTokenRequestCount);
			public int LoginCount => Volatile.Read(ref _loginCount);

			public Task<IOidcTokenInfo> LoginAsync(string providerIdentifier, CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _loginCount);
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
