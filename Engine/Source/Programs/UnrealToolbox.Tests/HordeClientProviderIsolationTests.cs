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
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Secrets;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Tools;
using EpicGames.OIDC;
using Grpc.Core;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class HordeClientProviderIsolationTests
	{
		static readonly TimeSpan s_waitTimeout = TimeSpan.FromSeconds(5);

		[Fact]
		public async Task Noninteractive_refs_use_a_lazy_independent_prompt_disabled_client()
		{
			ProviderFixture fixture = new();
			await using HordeClientProvider provider = fixture.Provider;
			Assert.Single(fixture.Clients);

			using IHordeClientRef normal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef normalAgain = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef silent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			using IHordeClientRef silentAgain = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());

			Assert.Equal(2, fixture.Clients.Count);
			Assert.Same(normal.Client, normalAgain.Client);
			Assert.Same(silent.Client, silentAgain.Client);
			Assert.NotSame(normal.Client, silent.Client);
			Assert.NotSame(fixture.Clients[0].AuthState, fixture.Clients[1].AuthState);
			Assert.All(fixture.Clients, client => Assert.False(client.AllowAuthPrompt));
			Assert.Equal(normal.Client.ServerUrl, silent.Client.ServerUrl);
			Assert.Equal(fixture.Endpoint, fixture.ConfiguredEndpoints[1]);
		}

		[Fact]
		public async Task Noninteractive_auth_finishes_without_completing_pending_Settings_login()
		{
			ProviderFixture fixture = new();
			await using HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef normal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			AuthTokenManager interactiveTokens = fixture.Clients[0].Tokens;
			Task<string?> interactive = normal.Client.GetAccessTokenAsync(true, CancellationToken.None);

			try
			{
				await interactiveTokens.LoginStarted.Task.WaitAsync(s_waitTimeout);
				using IHordeClientRef silent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
				Assert.Null(await silent.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
				Assert.False(interactive.IsCompleted);
				Assert.Equal(0, fixture.Clients[1].Tokens.LoginCount);
				Assert.Equal(0, interactiveTokens.LoginCancellationCount);
			}
			finally
			{
				interactiveTokens.CompleteLogin();
				await interactive.WaitAsync(s_waitTimeout);
			}
		}

		[Fact]
		public async Task Settings_login_does_not_replace_an_inflight_noninteractive_refresh()
		{
			ProviderFixture fixture = new();
			await using HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef normal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef silent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			AuthTokenManager interactiveTokens = fixture.Clients[0].Tokens;
			AuthTokenManager silentTokens = fixture.Clients[1].Tokens;
			silentTokens.Status = OidcStatus.TokenRefreshRequired;
			silentTokens.PendingAccessToken = new(TaskCreationOptions.RunContinuationsAsynchronously);
			Task<string?> silentRequest = silent.Client.GetAccessTokenAsync(false, CancellationToken.None);
			Task<string?>? interactive = null;

			try
			{
				await silentTokens.AccessTokenStarted.Task.WaitAsync(s_waitTimeout);
				interactive = normal.Client.GetAccessTokenAsync(true, CancellationToken.None);
				await interactiveTokens.LoginStarted.Task.WaitAsync(s_waitTimeout);
				silentTokens.PendingAccessToken.TrySetResult(CreateToken("silent-refresh-token"));
				Assert.Equal("silent-refresh-token", await silentRequest.WaitAsync(s_waitTimeout));
				Assert.False(interactive.IsCompleted);
				Assert.Equal(0, silentTokens.LoginCount);
				Assert.Equal(0, interactiveTokens.LoginCancellationCount);
			}
			finally
			{
				silentTokens.PendingAccessToken.TrySetResult(null);
				interactiveTokens.CompleteLogin();
				await silentRequest.WaitAsync(s_waitTimeout);
				if (interactive != null)
				{
					await interactive.WaitAsync(s_waitTimeout);
				}
			}
		}

		[Fact]
		public async Task Successful_Settings_login_replaces_a_cached_silent_failure_for_new_refs()
		{
			ProviderFixture fixture = new();
			await using HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef normal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef failedSilent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			AuthTokenManager interactiveTokens = fixture.Clients[0].Tokens;
			TaskCompletionSource tokenChanged = new(TaskCreationOptions.RunContinuationsAsynchronously);
			provider.OnAccessTokenStateChanged += () => tokenChanged.TrySetResult();
			Task<string?> interactive = normal.Client.GetAccessTokenAsync(true, CancellationToken.None);

			try
			{
				await interactiveTokens.LoginStarted.Task.WaitAsync(s_waitTimeout);
				Assert.Null(await failedSilent.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
				interactiveTokens.CompleteLogin();
				Assert.Equal("interactive-access-token", await interactive.WaitAsync(s_waitTimeout));
				await tokenChanged.Task.WaitAsync(s_waitTimeout);

				using IHordeClientRef retry = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
				Assert.NotSame(failedSilent.Client, retry.Client);
				Assert.False(fixture.Clients[1].DisposeStarted.Task.IsCompleted);
				Assert.Equal("interactive-access-token", await retry.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
				Assert.Equal(0, fixture.Clients[2].Tokens.LoginCount);
				Assert.Null(await failedSilent.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
			}
			finally
			{
				interactiveTokens.CompleteLogin();
				await interactive.WaitAsync(s_waitTimeout);
			}
		}

		[Fact]
		public async Task Released_silent_failure_is_retried_by_the_next_ref_without_a_Settings_login()
		{
			ProviderFixture fixture = new();
			await using HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef normal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			TaskCompletionSource tokenChanged = new(TaskCreationOptions.RunContinuationsAsynchronously);
			provider.OnAccessTokenStateChanged += () => tokenChanged.TrySetResult();
			Task<string?> interactive = normal.Client.GetAccessTokenAsync(true, CancellationToken.None);
			fixture.Clients[0].Tokens.CompleteLogin();
			Assert.Equal("interactive-access-token", await interactive.WaitAsync(s_waitTimeout));
			await tokenChanged.Task.WaitAsync(s_waitTimeout);

			IHordeClient failedClient;
			using (IHordeClientRef failed = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef()))
			{
				failedClient = failed.Client;
				AuthTokenManager silentTokens = fixture.Clients[1].Tokens;
				silentTokens.PendingAccessToken = new(TaskCreationOptions.RunContinuationsAsynchronously);
				silentTokens.PendingAccessToken.SetException(new HttpRequestException("Fixture network failure."));
				Assert.Null(await failed.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
				silentTokens.PendingAccessToken = null;
				Assert.Null(await failed.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
				Assert.Equal(1, silentTokens.AccessTokenCount);
			}

			Assert.True(normal.Client.HasValidAccessToken());
			IHordeClient retryClient;
			using (IHordeClientRef retry = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef()))
			{
				retryClient = retry.Client;
				Assert.NotSame(failedClient, retryClient);
				Assert.Equal("interactive-access-token", await retry.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
				Assert.Equal(0, fixture.Clients[2].Tokens.LoginCount);
			}

			using IHordeClientRef healthy = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			Assert.Same(retryClient, healthy.Client);
		}

		[Fact]
		public async Task Authenticated_metadata_payload_and_401_retry_remain_independent_of_Settings_login()
		{
			ProviderFixture fixture = new();
			await using HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef normal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef silent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			AuthTokenManager interactiveTokens = fixture.Clients[0].Tokens;
			AuthHordeClient silentClient = fixture.Clients[1];
			silentClient.Tokens.Status = OidcStatus.Connected;
			silentClient.Tokens.TokenInfo = CreateToken("cached-access-token");
			Assert.Equal("cached-access-token", await silent.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
			silentClient.Tokens.TokenInfo = CreateToken("renewed-access-token");
			silentClient.Transport.ReturnUnauthorizedOnce = true;
			Task<string?> interactive = normal.Client.GetAccessTokenAsync(true, CancellationToken.None);

			try
			{
				await interactiveTokens.LoginStarted.Task.WaitAsync(s_waitTimeout);
				using HordeHttpClient httpClient = silent.Client.CreateHttpClient();
				using HttpResponseMessage metadata = await httpClient.HttpClient.GetAsync("api/v1/tools/deploy-tool-windows", CancellationToken.None).WaitAsync(s_waitTimeout);
				using HttpResponseMessage payload = await httpClient.HttpClient.GetAsync("api/v1/tools/deploy-tool-windows/deployments/deployment?action=zip", CancellationToken.None).WaitAsync(s_waitTimeout);

				Assert.Equal(HttpStatusCode.OK, metadata.StatusCode);
				Assert.Equal(HttpStatusCode.OK, payload.StatusCode);
				Assert.Equal(new[] { "cached-access-token", "renewed-access-token", "renewed-access-token" }, silentClient.Transport.AccessTokens);
				Assert.Equal(2, silentClient.Tokens.AccessTokenCount);
				Assert.Equal(0, silentClient.Tokens.LoginCount);
				Assert.False(interactive.IsCompleted);
			}
			finally
			{
				interactiveTokens.CompleteLogin();
				await interactive.WaitAsync(s_waitTimeout);
			}
		}

		[Fact]
		public async Task Cancelling_one_noninteractive_waiter_preserves_refresh_and_Settings_login()
		{
			ProviderFixture fixture = new();
			await using HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef normal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef silent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			AuthTokenManager interactiveTokens = fixture.Clients[0].Tokens;
			AuthTokenManager silentTokens = fixture.Clients[1].Tokens;
			silentTokens.Status = OidcStatus.TokenRefreshRequired;
			silentTokens.PendingAccessToken = new(TaskCreationOptions.RunContinuationsAsynchronously);
			using CancellationTokenSource cancellation = new();
			Task<string?> interactive = normal.Client.GetAccessTokenAsync(true, CancellationToken.None);
			Task<string?> firstRequest = silent.Client.GetAccessTokenAsync(false, cancellation.Token);
			Task<string?>? secondRequest = null;

			try
			{
				await interactiveTokens.LoginStarted.Task.WaitAsync(s_waitTimeout);
				await silentTokens.AccessTokenStarted.Task.WaitAsync(s_waitTimeout);
				secondRequest = silent.Client.GetAccessTokenAsync(false, CancellationToken.None);
				cancellation.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => firstRequest.WaitAsync(s_waitTimeout));
				Assert.False(secondRequest.IsCompleted);
				Assert.False(interactive.IsCompleted);

				silentTokens.PendingAccessToken.TrySetResult(CreateToken("refreshed-access-token"));
				Assert.Equal("refreshed-access-token", await secondRequest.WaitAsync(s_waitTimeout));
				Assert.Equal(1, silentTokens.AccessTokenCount);
				Assert.Equal(0, silentTokens.LoginCount);
				Assert.Equal(0, interactiveTokens.LoginCancellationCount);
			}
			finally
			{
				silentTokens.PendingAccessToken.TrySetResult(null);
				interactiveTokens.CompleteLogin();
				if (secondRequest != null)
				{
					await secondRequest.WaitAsync(s_waitTimeout);
				}
				await interactive.WaitAsync(s_waitTimeout);
			}
		}

		[Fact]
		public async Task Noninteractive_refs_preserve_static_credentials_and_anonymous_authorization()
		{
			ProviderFixture staticFixture = new(staticAccessToken: "configured-access-token");
			await using HordeClientProvider staticProvider = staticFixture.Provider;
			using IHordeClientRef staticRef = Assert.IsAssignableFrom<IHordeClientRef>(staticProvider.GetNonInteractiveClientRef());
			Assert.Equal("configured-access-token", await staticRef.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
			Assert.True(staticRef.Client.HasValidAccessToken());
			Assert.Equal(0, staticFixture.Clients[1].Tokens.AccessTokenCount);
			Assert.Equal(0, staticFixture.Clients[1].Tokens.LoginCount);

			ProviderFixture anonymousFixture = new();
			await using HordeClientProvider anonymousProvider = anonymousFixture.Provider;
			using IHordeClientRef anonymousRef = Assert.IsAssignableFrom<IHordeClientRef>(anonymousProvider.GetNonInteractiveClientRef());
			anonymousFixture.Clients[1].Tokens.Status = OidcStatus.Connected;
			anonymousFixture.Clients[1].Tokens.TokenInfo = new AnonymousOidcTokenInfo();
			Assert.Null(await anonymousRef.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));
			Assert.True(anonymousRef.Client.HasValidAccessToken());
			Assert.Equal(0, anonymousFixture.Clients[1].Tokens.LoginCount);
		}

		[Fact]
		public async Task Reset_replaces_both_lifetimes_while_retained_refs_remain_usable()
		{
			ProviderFixture fixture = new();
			await using HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef oldNormal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef oldSilent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			fixture.Clients[1].Tokens.Status = OidcStatus.Connected;
			fixture.Clients[1].Tokens.TokenInfo = CreateToken("retained-access-token");
			fixture.Endpoint = new Uri("https://replacement.horde.example/");
			provider.Reset();
			Assert.Equal(3, fixture.Clients.Count);
			using IHordeClientRef newNormal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef newSilent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());

			Assert.NotSame(oldNormal.Client, newNormal.Client);
			Assert.NotSame(oldSilent.Client, newSilent.Client);
			Assert.Equal(fixture.Endpoint, newNormal.Client.ServerUrl);
			Assert.Equal(fixture.Endpoint, newSilent.Client.ServerUrl);
			Assert.False(fixture.Clients[0].DisposeStarted.Task.IsCompleted);
			Assert.False(fixture.Clients[1].DisposeStarted.Task.IsCompleted);
			Assert.Equal("retained-access-token", await oldSilent.Client.GetAccessTokenAsync(false, CancellationToken.None).WaitAsync(s_waitTimeout));

			oldNormal.Dispose();
			oldSilent.Dispose();
			await Task.WhenAll(fixture.Clients[0].DisposeCompleted.Task, fixture.Clients[1].DisposeCompleted.Task).WaitAsync(s_waitTimeout);
			Assert.Throws<ObjectDisposedException>(() => oldSilent.Client);
		}

		[Fact]
		public async Task Disposal_awaits_both_current_and_retired_clients_and_blocks_new_refs()
		{
			ProviderFixture fixture = new();
			HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef oldNormal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef oldSilent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			provider.Reset();
			using IHordeClientRef currentNormal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef currentSilent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			foreach (AuthHordeClient client in fixture.Clients)
			{
				client.DisposalRelease = new(TaskCreationOptions.RunContinuationsAsynchronously);
			}
			Task disposal = provider.DisposeAsync().AsTask();
			Exception? testFailure = null;

			try
			{
				Assert.Null(provider.GetClientRef());
				Assert.Null(provider.GetNonInteractiveClientRef());
				provider.Reset();
				Assert.Equal(4, fixture.Clients.Count);
				Assert.False(disposal.IsCompleted);
				oldNormal.Dispose();
				oldSilent.Dispose();
				currentNormal.Dispose();
				currentSilent.Dispose();
				await Task.WhenAll(fixture.Clients.ConvertAll(client => client.DisposeStarted.Task)).WaitAsync(s_waitTimeout);
				Assert.False(disposal.IsCompleted);

				for (int index = 0; index < fixture.Clients.Count - 1; index++)
				{
					fixture.Clients[index].DisposalRelease?.TrySetResult();
					await fixture.Clients[index].DisposeCompleted.Task.WaitAsync(s_waitTimeout);
				}
				Assert.False(disposal.IsCompleted);
				fixture.Clients[^1].DisposalRelease?.TrySetResult();
				await disposal.WaitAsync(s_waitTimeout);
				await provider.DisposeAsync().AsTask().WaitAsync(s_waitTimeout);
				Assert.All(fixture.Clients, client => Assert.Equal(1, client.DisposeCount));
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				oldNormal.Dispose();
				oldSilent.Dispose();
				currentNormal.Dispose();
				currentSilent.Dispose();
				foreach (AuthHordeClient client in fixture.Clients)
				{
					client.DisposalRelease?.TrySetResult();
				}
				try
				{
					await disposal.WaitAsync(s_waitTimeout);
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its provider cleanup both failed.", testFailure, cleanupFailure);
				}
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Disposal_does_not_depend_on_the_calling_synchronization_context(bool retainRefs)
		{
			ProviderFixture fixture = new();
			HordeClientProvider provider = fixture.Provider;
			using IHordeClientRef normal = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetClientRef());
			using IHordeClientRef silent = Assert.IsAssignableFrom<IHordeClientRef>(provider.GetNonInteractiveClientRef());
			foreach (AuthHordeClient client in fixture.Clients)
			{
				client.DisposalRelease = new(TaskCreationOptions.RunContinuationsAsynchronously);
			}
			if (!retainRefs)
			{
				normal.Dispose();
				silent.Dispose();
			}
			DeferredSynchronizationContext deferred = new();
			SynchronizationContext? previous = SynchronizationContext.Current;
			Task disposal;
			Exception? testFailure = null;
			try
			{
				SynchronizationContext.SetSynchronizationContext(deferred);
				disposal = provider.DisposeAsync().AsTask();
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previous);
			}

			try
			{
				normal.Dispose();
				silent.Dispose();
				await Task.WhenAll(fixture.Clients.ConvertAll(client => client.DisposeStarted.Task)).WaitAsync(s_waitTimeout);
				foreach (AuthHordeClient client in fixture.Clients)
				{
					client.DisposalRelease?.TrySetResult();
				}
				await disposal.WaitAsync(s_waitTimeout);
				Assert.Equal(0, deferred.PostCount);
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				foreach (AuthHordeClient client in fixture.Clients)
				{
					client.DisposalRelease?.TrySetResult();
				}
				try
				{
					await disposal.WaitAsync(s_waitTimeout);
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its provider cleanup both failed.", testFailure, cleanupFailure);
				}
			}
		}

		sealed class ProviderFixture
		{
			public Uri Endpoint { get; set; } = new("https://horde.example/");
			public List<AuthHordeClient> Clients { get; } = new();
			public List<Uri?> ConfiguredEndpoints { get; } = new();
			public HordeClientProvider Provider { get; }
			IOidcTokenInfo? _savedCredentials;

			public ProviderFixture(string? staticAccessToken = null)
			{
				Provider = new HordeClientProvider(NullLoggerFactory.Instance, services =>
				{
					HordeOptions options = services.GetRequiredService<IOptions<HordeOptions>>().Value;
					ConfiguredEndpoints.Add(options.ServerUrl);
					AuthTokenManager tokens = new()
					{
						Status = _savedCredentials == null ? OidcStatus.NotLoggedIn : OidcStatus.TokenRefreshRequired,
						TokenInfo = _savedCredentials,
						LoginCompleted = credentials => _savedCredentials = credentials
					};
					AuthHordeClient client = new(options.ServerUrl ?? Endpoint, options.AllowAuthPrompt, tokens, staticAccessToken);
					Clients.Add(client);
					return client;
				});
			}
		}

		sealed class AuthTokenManager : IOidcTokenManager
		{
			readonly TaskCompletionSource<IOidcTokenInfo> _loginCompletion = new(TaskCreationOptions.RunContinuationsAsynchronously);
			int _loginCount;
			int _loginCancellationCount;
			int _accessTokenCount;

			public OidcStatus Status { get; set; } = OidcStatus.NotLoggedIn;
			public IOidcTokenInfo? TokenInfo { get; set; }
			public TaskCompletionSource<IOidcTokenInfo?>? PendingAccessToken { get; set; }
			public Action<IOidcTokenInfo>? LoginCompleted { get; init; }
			public TaskCompletionSource LoginStarted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource AccessTokenStarted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public int LoginCount => Volatile.Read(ref _loginCount);
			public int LoginCancellationCount => Volatile.Read(ref _loginCancellationCount);
			public int AccessTokenCount => Volatile.Read(ref _accessTokenCount);

			public Task<OidcStatus> GetStatusForProvider(string providerIdentifier, CancellationToken cancellationToken = default)
				=> Task.FromResult(Status);

			public async Task<IOidcTokenInfo> LoginAsync(string providerIdentifier, CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _loginCount);
				LoginStarted.TrySetResult();
				try
				{
					IOidcTokenInfo credentials = await _loginCompletion.Task.WaitAsync(cancellationToken).ConfigureAwait(false);
					TokenInfo = credentials;
					Status = OidcStatus.Connected;
					LoginCompleted?.Invoke(credentials);
					return credentials;
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					Interlocked.Increment(ref _loginCancellationCount);
					throw;
				}
			}

			public void CompleteLogin() => _loginCompletion.TrySetResult(CreateToken("interactive-access-token"));

			public Task<IOidcTokenInfo> GetAccessToken(string providerIdentifier, CancellationToken cancellationToken = default)
				=> throw new NotSupportedException();

			public Task<IOidcTokenInfo?> TryGetAccessToken(string providerIdentifier, CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _accessTokenCount);
				AccessTokenStarted.TrySetResult();
				return PendingAccessToken?.Task.WaitAsync(cancellationToken) ?? Task.FromResult(TokenInfo);
			}
		}

		sealed class AuthHordeClient : IHordeClientWithLifetime
		{
			readonly HttpOidcAuthHandler _httpHandler;
			int _disposeCount;

			public Uri ServerUrl { get; }
			public bool AllowAuthPrompt { get; }
			public AuthTokenManager Tokens { get; }
			public OidcAuthState AuthState { get; }
			public RecordingHttpHandler Transport { get; } = new();
			public TaskCompletionSource DisposeStarted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource DisposeCompleted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource? DisposalRelease { get; set; }
			public int DisposeCount => Volatile.Read(ref _disposeCount);

			public IArtifactCollection Artifacts => throw new NotSupportedException();
			public IComputeClient Compute => throw new NotSupportedException();
			public IProjectCollection Projects => throw new NotSupportedException();
			public ISecretCollection Secrets => throw new NotSupportedException();
			public IToolCollection Tools => throw new NotSupportedException();

			public event Action? OnAccessTokenStateChanged;

			public AuthHordeClient(Uri serverUrl, bool allowAuthPrompt, AuthTokenManager tokens, string? staticAccessToken)
			{
				ServerUrl = serverUrl;
				AllowAuthPrompt = allowAuthPrompt;
				Tokens = tokens;
				AuthState = new OidcAuthState(tokens, new StaticAccessTokenProvider(staticAccessToken), new StubClock(), new OidcAuthStateConfig("Horde"), NullLogger<OidcAuthState>.Instance);
				AuthState.OnStateChanged += NotifyAuthStateChanged;
				_httpHandler = new HttpOidcAuthHandler(Transport, AuthState, new HttpOidcAuthHandlerConfig("Horde-AllowInteractiveLogin", allowAuthPrompt));
			}

			void NotifyAuthStateChanged() => OnAccessTokenStateChanged?.Invoke();

			public Task<string?> GetAccessTokenAsync(bool interactive, CancellationToken cancellationToken = default)
				=> AuthState.GetAccessTokenAsync(interactive, cancellationToken);

			public bool HasValidAccessToken() => AuthState.IsLoggedIn;

			public Task<bool> LoginAsync(bool interactive, CancellationToken cancellationToken)
				=> throw new NotSupportedException();

			public Task<TClient> CreateGrpcClientAsync<TClient>(CancellationToken cancellationToken = default) where TClient : ClientBase<TClient>
				=> throw new NotSupportedException();

			public HordeHttpClient CreateHttpClient()
				=> new(new HttpClient(_httpHandler, false) { BaseAddress = ServerUrl });

			public IStorageNamespace GetStorageNamespace(string relativePath, string? accessToken = null)
				=> throw new NotSupportedException();

			public IServerLogger CreateServerLogger(LogId logId, LogLevel minimumLevel = LogLevel.Information)
				=> throw new NotSupportedException();

			public async ValueTask DisposeAsync()
			{
				Interlocked.Increment(ref _disposeCount);
				DisposeStarted.TrySetResult();
				if (DisposalRelease != null)
				{
					await DisposalRelease.Task;
				}
				AuthState.OnStateChanged -= NotifyAuthStateChanged;
				await AuthState.DisposeAsync().ConfigureAwait(false);
				_httpHandler.Dispose();
				DisposeCompleted.TrySetResult();
			}
		}

		sealed class RecordingHttpHandler : HttpMessageHandler
		{
			public bool ReturnUnauthorizedOnce { get; set; }
			public List<string?> AccessTokens { get; } = new();

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				AccessTokens.Add(request.Headers.Authorization?.Parameter);
				HttpStatusCode status = ReturnUnauthorizedOnce ? HttpStatusCode.Unauthorized : HttpStatusCode.OK;
				ReturnUnauthorizedOnce = false;
				return Task.FromResult(new HttpResponseMessage(status));
			}
		}

		sealed class StaticAccessTokenProvider(string? accessToken) : IStaticAccessTokenProvider
		{
			public string? AccessToken => accessToken;
		}

		sealed class DeferredSynchronizationContext : SynchronizationContext
		{
			int _postCount;
			public int PostCount => Volatile.Read(ref _postCount);

			public override void Post(SendOrPostCallback callback, object? state)
			{
				Interlocked.Increment(ref _postCount);
			}
		}

		static OidcTokenInfo CreateToken(string accessToken) => new()
		{
			AccessToken = accessToken,
			RefreshToken = "stored-refresh-token",
			TokenExpiry = DateTimeOffset.MaxValue
		};
	}
}
