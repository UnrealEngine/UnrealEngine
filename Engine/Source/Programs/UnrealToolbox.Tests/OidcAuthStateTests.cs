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
