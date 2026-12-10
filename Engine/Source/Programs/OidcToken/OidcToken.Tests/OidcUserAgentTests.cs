// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Net;
using System.Reflection;
using System.Text;
using System.Text.Json;
using EpicGames.OIDC;
using IdentityModel;
using IdentityModel.OidcClient;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;

namespace OidcToken.Tests
{
	/// <summary>Exercises invocation identity on real IdentityModel requests and operation resource ownership.</summary>
	[TestClass]
	public class OidcUserAgentTests
	{
		const string Header = "UnrealEngine/6.0.0 (Linux) OidcToken/1.0.0-CL123456 UnrealEditor-Cook";

		/// <summary>Checks CLI binding and runtime assembly/platform identity.</summary>
		[TestMethod]
		[DataRow("UnrealEditor")]
		[DataRow("UnrealEditor-Cook")]
		[DataRow(null)]
		public void CommandLineIdentityUsesAssemblyMetadata(string? caller)
		{
			string[] args = caller == null ? [] : ["--CallerName", caller];
			OidcInvocationContext invocation = ParseInvocation(args);
			Assert.AreEqual(ExpectedDefaultUserAgent() + (caller == null ? "" : $" {caller}"), invocation.UserAgent);
			Assert.AreEqual(caller, invocation.CallerName);
		}

		static OidcInvocationContext ParseInvocation(string[] args)
		{
			IConfiguration configuration = new ConfigurationBuilder().AddCommandLine(args).Build();
			return new OidcInvocationContext(configuration[nameof(TokenServiceOptions.CallerName)]);
		}

		/// <summary>Rejects invalid product names before provider activity.</summary>
		[TestMethod]
		[DataRow("")]
		[DataRow("Editor Cook")]
		[DataRow(" Editor")]
		[DataRow("Editor ")]
		[DataRow("Editor/1")]
		[DataRow("Editor\r\nInjected: yes")]
		[DataRow("Editor(Cook)")]
		public void InvalidCallerIsRejected(string caller)
		{
			ArgumentException error = Assert.Throws<ArgumentException>(() => ParseInvocation(["--CallerName", caller]));
			Assert.AreEqual("callerName", error.ParamName);
		}

		/// <summary>Allows a host to configure a complete User-Agent.</summary>
		[TestMethod]
		public void CustomUserAgentIsPreserved()
		{
			OidcInvocationContext invocation = new() { UserAgent = Header };
			Assert.AreEqual(Header, invocation.UserAgent);
		}

		/// <summary>Rejects invalid custom headers when the host configures its invocation.</summary>
		[TestMethod]
		public void InvalidCustomUserAgentIsRejected()
		{
			Assert.Throws<FormatException>(() => new OidcInvocationContext { UserAgent = "Client/1\r\nInjected: yes" });
			Assert.Throws<ArgumentException>(() => new OidcInvocationContext { UserAgent = " " });
		}

		/// <summary>Keeps invocation labels independent of configuration and preserves shared DI construction.</summary>
		[TestMethod]
		public void InvocationOverridesConfigurationDefaultsAndDefaultFactoryStillConstructs()
		{
			using InMemoryTokenStore store = new();
			ServiceCollection services = new();
			IConfiguration config = new ConfigurationBuilder().AddInMemoryCollection(new Dictionary<string, string?> { ["CallerName"] = "ConfigDefault" }).Build();
			OidcInvocationContext invocation = ParseInvocation([]);
			services.AddOptions<TokenServiceOptions>().Bind(config)
				.PostConfigure(options => options.CallerName = invocation.CallerName);
			services.AddSingleton<ITokenStore>(store);
			using ServiceProvider provider = services.BuildServiceProvider();
			Assert.IsNull(provider.GetRequiredService<IOptions<TokenServiceOptions>>().Value.CallerName);
			OidcTokenClient client = new OidcTokenClientFactory(provider).CreateTokenClient("test", CreateProvider(true), TimeSpan.FromSeconds(5));
			Assert.AreEqual("test", client.Name);
		}

		/// <summary>Covers discovery, keys, code exchange, user-info and subsequent cache hits.</summary>
		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public async Task LoginIdentifiesDiscoveryKeysExchangeAndUserInfoAsync(bool explicitDiscovery)
		{
			using InMemoryTokenStore store = new();
			RecordingProvider provider = new() { InitialUserAgent = "ExistingClient/1" };
			TestClient client = new(provider, store, Header, explicitDiscovery);
			IOidcTokenInfo result = await client.LoginAsync(CancellationToken.None);
			Assert.AreEqual("access", result.AccessToken);
			Assert.IsTrue(store.TryGetRefreshToken("test", out string refresh));
			Assert.AreEqual("rotated", refresh);
			CollectionAssert.AreEqual(new[] { "/oauth2/default/.well-known/openid-configuration", "/oauth2/default/keys", "/oauth2/default/token", "/oauth2/default/userinfo" }, provider.Requests.Select(r => r.Path).Distinct().ToArray());
			AssertRequests(provider, Header);
			Assert.IsTrue(client.Server.Stopped);
			Assert.IsTrue(client.Server.ResponseWritten);
			int requestCount = provider.Requests.Count;
			await client.GetAccessTokenAsync(CancellationToken.None);
			Assert.AreEqual(OidcStatus.Connected, client.GetStatus());
			Assert.AreEqual(requestCount, provider.Requests.Count, "Cache/status queries must not send HTTP requests.");
		}

		/// <summary>Uses each invocation label while sharing the same rotated refresh token.</summary>
		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public async Task RefreshUsesCurrentInvocationWithoutSplittingTheStoreAsync(bool explicitDiscovery)
		{
			using InMemoryTokenStore store = new();
			store.AddRefreshToken("test", "initial");
			RecordingProvider first = new();
			RecordingProvider second = new();
			TestClient firstClient = new(first, store, Header, explicitDiscovery);
			TestClient secondClient = new(second, store, Header.Replace("UnrealEditor-Cook", "UnrealBuildTool", StringComparison.Ordinal), explicitDiscovery);
			await firstClient.GetAccessTokenAsync(CancellationToken.None);
			await secondClient.GetAccessTokenAsync(CancellationToken.None);
			AssertRequests(first, Header);
			AssertRequests(second, Header.Replace("UnrealEditor-Cook", "UnrealBuildTool", StringComparison.Ordinal));
			StringAssert.Contains(first.Requests.Last().Body, "refresh_token=initial");
			StringAssert.Contains(second.Requests.Last().Body, "refresh_token=rotated");
			Assert.IsFalse(second.Requests.Last().Body.Contains("UnrealBuildTool", StringComparison.Ordinal));
		}

		/// <summary>Preserves preconfigured headers for shared-library consumers without an invocation header.</summary>
		[TestMethod]
		public async Task SharedCallerWithoutHeaderRetainsExistingHeadersAsync()
		{
			using InMemoryTokenStore store = new();
			store.AddRefreshToken("test", "initial");
			RecordingProvider provider = new() { InitialUserAgent = "ExistingClient/1" };
			await new TestClient(provider, store, null, true).GetAccessTokenAsync(CancellationToken.None);
			AssertRequests(provider, "ExistingClient/1");
		}

		/// <summary>Identifies direct library consumers on login and refresh through both discovery paths.</summary>
		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public async Task SharedCallerDefaultsToEntryAssemblyAsync(bool explicitDiscovery)
		{
			using InMemoryTokenStore store = new();
			RecordingProvider provider = new();
			await new TestClient(provider, store, null, explicitDiscovery).LoginAsync(CancellationToken.None);
			await new TestClient(provider, store, null, explicitDiscovery).GetAccessTokenAsync(CancellationToken.None);
			AssertRequests(provider, ExpectedDefaultUserAgent());
			Assert.IsTrue(provider.Requests.Any(r => r.Body.Contains("grant_type=authorization_code", StringComparison.Ordinal)));
			Assert.IsTrue(provider.Requests.Any(r => r.Body.Contains("grant_type=refresh_token", StringComparison.Ordinal)));
		}

		static string ExpectedDefaultUserAgent()
		{
			Assembly entryAssembly = Assembly.GetEntryAssembly()!;
			Assert.IsNotNull(entryAssembly);
			Assert.AreNotEqual(typeof(OidcTokenClient).Assembly, entryAssembly);
			string version = entryAssembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()!.InformationalVersion;
			string engineVersion = typeof(OidcTokenClient).Assembly.GetName().Version!.ToString(3);
			string platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "Mac" : "Linux";
			return $"UnrealEngine/{engineVersion} ({platform}) {entryAssembly.GetName().Name}/{version}";
		}

		/// <summary>Disposes operation clients when provider requests fail.</summary>
		[TestMethod]
		[DataRow("/.well-known/openid-configuration")]
		[DataRow("/keys")]
		[DataRow("/token")]
		public async Task RequestFailureDisposesAllClientsAsync(string failurePath)
		{
			using InMemoryTokenStore store = new();
			store.AddRefreshToken("test", "initial");
			RecordingProvider provider = new() { FailurePath = failurePath };
			TestClient client = new(provider, store, Header, true);
			await Assert.ThrowsAsync<Exception>(() => client.GetAccessTokenAsync(CancellationToken.None));
			AssertRequests(provider, Header);
		}

		/// <summary>Disposes login clients on discovery, code-exchange and user-info failure.</summary>
		[TestMethod]
		[DataRow("/.well-known/openid-configuration")]
		[DataRow("/token")]
		[DataRow("/userinfo")]
		public async Task LoginRequestFailureDisposesClientsAsync(string failurePath)
		{
			using InMemoryTokenStore store = new();
			RecordingProvider provider = new() { FailurePath = failurePath };
			await Assert.ThrowsAsync<Exception>(() => new TestClient(provider, store, Header, true).LoginAsync(CancellationToken.None));
			AssertRequests(provider, Header);
		}

		/// <summary>Awaits an active token request after the login timeout cancels it.</summary>
		[TestMethod]
		public async Task LoginTimeoutWaitsForHttpCompletionAsync()
		{
			using InMemoryTokenStore store = new();
			RecordingProvider provider = new() { BlockTokenRequest = true };
			TestClient client = new(provider, store, Header, true, TimeSpan.FromMilliseconds(100));
			await Assert.ThrowsAsync<LoginFailedException>(() => client.LoginAsync(CancellationToken.None));
			Assert.IsTrue(provider.TokenRequestStarted.Task.IsCompleted);
			AssertRequests(provider, Header);
		}

		/// <summary>Stops a blocked listener and observes its callback on login timeout.</summary>
		[TestMethod]
		public async Task LoginTimeoutStopsListenerAndObservesCallbackBeforeDisposalAsync()
		{
			using InMemoryTokenStore store = new();
			RecordingProvider provider = new();
			TestClient client = new(provider, store, Header, true, TimeSpan.FromMilliseconds(50));
			client.Server.WaitForStop = true;
			await Assert.ThrowsAsync<LoginFailedException>(() => client.LoginAsync(CancellationToken.None));
			Assert.IsTrue(client.Server.Stopped);
			Assert.IsTrue(client.Server.Completed);
			AssertRequests(provider, Header);
		}

		/// <summary>Keeps the HTTP client alive until cancellation finishes the active token request.</summary>
		[TestMethod]
		public async Task LoginCancellationWaitsForActiveHttpBeforeDisposalAsync()
		{
			using InMemoryTokenStore store = new();
			using CancellationTokenSource cancellation = new();
			RecordingProvider provider = new() { BlockTokenRequest = true };
			TestClient client = new(provider, store, Header, true);
			Task<IOidcTokenInfo> login = client.LoginAsync(cancellation.Token);
			await provider.TokenRequestStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => login);
			AssertRequests(provider, Header);
		}

		/// <summary>Covers refresh timeout and persistence after external cancellation during rotation.</summary>
		[TestMethod]
		public async Task RefreshTimeoutDisposesClientAndRotationIgnoresCallerCancellationAsync()
		{
			using InMemoryTokenStore store = new();
			using CancellationTokenSource timeout = new(TimeSpan.FromMilliseconds(100));
			RecordingProvider blocked = new() { BlockTokenRequest = true };
			TestClient blockedClient = new(blocked, store, Header, true);
			await Assert.ThrowsAsync<OperationCanceledException>(() => blockedClient.RefreshForTestAsync(timeout.Token));
			AssertRequests(blocked, Header);

			using CancellationTokenSource caller = new();
			store.AddRefreshToken("test", "initial");
			RecordingProvider rotating = new() { OnTokenRequest = () => caller.Cancel() };
			TestClient rotatingClient = new(rotating, store, Header, true);
			await rotatingClient.GetAccessTokenAsync(caller.Token);
			Assert.IsTrue(caller.IsCancellationRequested);
			Assert.IsTrue(store.TryGetRefreshToken("test", out string token));
			Assert.AreEqual("rotated", token);
			AssertRequests(rotating, Header);
		}

		/// <summary>Keeps the header and disposes each attempt when retrying a rotated token.</summary>
		[TestMethod]
		public async Task RefreshRetryOwnsNewClientsAndKeepsHeaderAsync()
		{
			using InMemoryTokenStore store = new();
			store.AddRefreshToken("test", "initial");
			RecordingProvider provider = new() { RejectFirstRefresh = true, OnTokenRequest = () => store.AddRefreshToken("test", "other-process") };
			await new TestClient(provider, store, Header, true).GetAccessTokenAsync(CancellationToken.None);
			Assert.AreEqual(2, provider.Requests.Count(r => r.Path.EndsWith("/token", StringComparison.Ordinal)));
			Assert.AreEqual(4, provider.Handlers.Count);
			AssertRequests(provider, Header);
		}

		/// <summary>Carries registered and default invocation identity through the shared factory onto real HTTP requests.</summary>
		[TestMethod]
		[DataRow("UnrealEditor", true, null)]
		[DataRow(null, true, null)]
		[DataRow(null, false, null)]
		[DataRow(null, true, "CustomProcess/2.3.4")]
		public async Task FactorySendsIdentityToProviderAsync(string? caller, bool registerInvocation, string? customUserAgent)
		{
			using System.Net.Sockets.TcpListener portReservation = new(IPAddress.Loopback, 0);
			portReservation.Start();
			int port = ((IPEndPoint)portReservation.LocalEndpoint).Port;
			portReservation.Stop();
			Uri authority = new($"http://localhost:{port}/");
			using HttpListener listener = new();
			listener.Prefixes.Add(authority.ToString());
			listener.Start();
			await VerifyFactoryRequestsAsync(listener, authority, caller, registerInvocation, customUserAgent);
		}

		static async Task VerifyFactoryRequestsAsync(HttpListener listener, Uri authority, string? caller, bool registerInvocation, string? customUserAgent)
		{
			using InMemoryTokenStore store = new();
			store.AddRefreshToken("test", "initial");
			ServiceCollection services = new();
			services.AddSingleton<ITokenStore>(store);
			OidcInvocationContext invocation = customUserAgent == null
				? ParseInvocation(caller == null ? [] : ["--CallerName", caller])
				: new OidcInvocationContext { UserAgent = customUserAgent };
			if (registerInvocation)
			{
				services.AddSingleton(invocation);
			}
			services.AddSingleton<IOidcTokenClientFactory, OidcTokenClientFactory>();
			using ServiceProvider serviceProvider = services.BuildServiceProvider();
			ProviderInfo provider = CreateProvider(true);
			provider.ServerUri = authority;
			OidcTokenClient client = serviceProvider.GetRequiredService<IOidcTokenClientFactory>().CreateTokenClient("test", provider, TimeSpan.FromSeconds(5));
			Task server = ServeRefreshAsync(listener, authority, registerInvocation ? invocation.UserAgent : ExpectedDefaultUserAgent());
			try
			{
				IOidcTokenInfo token = await client.GetAccessTokenAsync(CancellationToken.None);
				Assert.AreEqual("wire-access", token.AccessToken);
			}
			finally
			{
				listener.Stop();
				await server;
			}
		}

		static async Task ServeRefreshAsync(HttpListener listener, Uri authority, string expectedHeader)
		{
			for (int i = 0; i < 3; i++)
			{
				HttpListenerContext context = await listener.GetContextAsync().WaitAsync(TimeSpan.FromSeconds(10));
				using HttpListenerResponse response = context.Response;
				Assert.AreEqual(expectedHeader, context.Request.Headers["User-Agent"]);
				string path = context.Request.Url!.AbsolutePath;
				string json;
				if (path.EndsWith("/openid-configuration", StringComparison.Ordinal))
				{
					json = JsonSerializer.Serialize(new { issuer = authority.ToString(), authorization_endpoint = new Uri(authority, "authorize"), token_endpoint = new Uri(authority, "token"), jwks_uri = new Uri(authority, "keys") });
				}
				else if (path.EndsWith("/keys", StringComparison.Ordinal))
				{
					json = "{\"keys\":[]}";
				}
				else
				{
					Assert.AreEqual("/token", path);
					json = "{\"access_token\":\"wire-access\",\"refresh_token\":\"wire-refresh\",\"token_type\":\"Bearer\",\"expires_in\":3600}";
				}
				byte[] bytes = Encoding.UTF8.GetBytes(json);
				response.ContentType = "application/json";
				response.ContentLength64 = bytes.Length;
				await response.OutputStream.WriteAsync(bytes);
			}
		}

		static void AssertRequests(RecordingProvider provider, string expected)
		{
			Assert.IsTrue(provider.Requests.Count > 0);
			foreach (RecordedRequest request in provider.Requests)
			{
				Assert.AreEqual(expected, request.UserAgent, request.Path);
			}
			Assert.IsTrue(provider.Handlers.All(h => h.Disposed));
			Assert.IsFalse(provider.Handlers.Any(h => h.DisposedWhileSending));
		}

		static ProviderInfo CreateProvider(bool explicitDiscovery) => new()
		{
			ServerUri = new Uri("https://provider.test/oauth2/default"),
			RedirectUri = new Uri("http://localhost:12345/"),
			ClientId = "client", DisplayName = "Synthetic provider", UseDiscoveryDocument = explicitDiscovery,
			LoadClaimsFromUserProfile = true
		};

		sealed class TestClient(RecordingProvider provider, ITokenStore store, string? userAgent, bool explicitDiscovery, TimeSpan? timeout = null)
			: OidcTokenClient("test", CreateProvider(explicitDiscovery), timeout ?? TimeSpan.FromSeconds(5), store, invocation: userAgent == null ? null : new OidcInvocationContext { UserAgent = userAgent })
		{
			public CallbackServer Server { get; } = new();
			protected override HttpClient CreateHttpClient() => provider.CreateClient();
			public override OidcHttpServer CreateHttpServer() => Server;
			public override Process? OpenBrowser(string url)
			{
				string state = System.Web.HttpUtility.ParseQueryString(new Uri(url).Query)["state"]!;
				Server.Callback = "/?code=synthetic-code&state=" + Uri.EscapeDataString(state);
				return null;
			}
			public override OidcClient DoCreateOidcClient(OidcClientOptions options)
			{
				Assert.AreEqual(options.BackchannelTimeout, options.HttpClientFactory(options).Timeout);
				// Synthetic unsigned credentials; discovery, token exchange and user-info still use real IdentityModel HTTP.
				options.Policy.RequireIdentityTokenSignature = false;
				return base.DoCreateOidcClient(options);
			}
			public Task<TokenRefreshResult> RefreshForTestAsync(CancellationToken cancellationToken) => DoRefreshAsync("initial", cancellationToken);
		}

		sealed class CallbackServer : OidcHttpServer
		{
			readonly TaskCompletionSource _stopped = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public string Callback { get; set; } = "";
			public bool WaitForStop { get; set; }
			public bool Stopped { get; private set; }
			public bool Completed { get; private set; }
			public bool ResponseWritten { get; private set; }
			public override void AddPrefixes(string prefix) { }
			public override void Start() { }
			public override void Stop()
			{
				Stopped = true;
				_stopped.TrySetResult();
			}
			public override async Task<(OidcHttpRequest, IOidcHttpResponse)> ProcessNextRequestAsync()
			{
				try
				{
					if (WaitForStop)
					{
						await _stopped.Task;
						throw new HttpListenerException();
					}
					return (new OidcHttpRequest(Callback, "", "GET", Stream.Null, false, Encoding.UTF8), new NullOidcHttpResponse(new ResponseStream(() => ResponseWritten = true)));
				}
				finally
				{
					Completed = true;
				}
			}
		}

		sealed class ResponseStream(Action written) : MemoryStream
		{
			public override ValueTask WriteAsync(ReadOnlyMemory<byte> buffer, CancellationToken cancellationToken = default)
			{
				written();
				return base.WriteAsync(buffer, cancellationToken);
			}
		}

		record RecordedRequest(string Path, string UserAgent, string Body);

		sealed class RecordingProvider
		{
			public List<RecordedRequest> Requests { get; } = [];
			public List<RecordingHandler> Handlers { get; } = [];
			public TaskCompletionSource TokenRequestStarted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public string InitialUserAgent { get; set; } = "";
			public string? FailurePath { get; set; }
			public bool BlockTokenRequest { get; set; }
			public bool RejectFirstRefresh { get; set; }
			public Action? OnTokenRequest { get; set; }
			public HttpClient CreateClient()
			{
				RecordingHandler handler = new(this);
				Handlers.Add(handler);
				HttpClient client = new(handler);
				if (!String.IsNullOrEmpty(InitialUserAgent))
				{
					client.DefaultRequestHeaders.UserAgent.ParseAdd(InitialUserAgent);
				}
				return client;
			}

			public async Task<HttpResponseMessage> RespondAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				string path = request.RequestUri!.AbsolutePath;
				string body = request.Content == null ? "" : await request.Content.ReadAsStringAsync(cancellationToken);
				Requests.Add(new RecordedRequest(path, request.Headers.UserAgent.ToString(), body));
				if (FailurePath != null && path.EndsWith(FailurePath, StringComparison.Ordinal))
				{
					return JsonResponse("{\"error\":\"provider_failure\"}", HttpStatusCode.BadRequest);
				}
				const string authority = "https://provider.test/oauth2/default";
				if (path.EndsWith("/openid-configuration", StringComparison.Ordinal))
				{
					return JsonResponse(JsonSerializer.Serialize(new
					{
						issuer = authority, authorization_endpoint = authority + "/authorize", token_endpoint = authority + "/token",
						jwks_uri = authority + "/keys", userinfo_endpoint = authority + "/userinfo",
						token_endpoint_auth_methods_supported = new[] { "none" }
					}));
				}
				if (path.EndsWith("/keys", StringComparison.Ordinal))
				{
					return JsonResponse("{\"keys\":[]}");
				}
				if (path.EndsWith("/userinfo", StringComparison.Ordinal))
				{
					return JsonResponse("{\"sub\":\"synthetic-user\",\"name\":\"Test\"}");
				}
				Assert.IsTrue(path.EndsWith("/token", StringComparison.Ordinal));
				TokenRequestStarted.TrySetResult();
				OnTokenRequest?.Invoke();
				if (BlockTokenRequest)
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				if (RejectFirstRefresh)
				{
					RejectFirstRefresh = false;
					return JsonResponse("{\"error\":\"invalid_grant\"}", HttpStatusCode.BadRequest);
				}
				Dictionary<string, object> token = new() { ["access_token"] = "access", ["refresh_token"] = "rotated", ["token_type"] = "Bearer", ["expires_in"] = 3600 };
				if (body.Contains("authorization_code", StringComparison.Ordinal))
				{
					string payload = JsonSerializer.Serialize(new { iss = authority, sub = "synthetic-user", aud = "client", exp = DateTimeOffset.UtcNow.AddHours(1).ToUnixTimeSeconds(), iat = DateTimeOffset.UtcNow.ToUnixTimeSeconds() });
					token["id_token"] = Base64Url.Encode(Encoding.UTF8.GetBytes("{\"alg\":\"none\"}")) + "." + Base64Url.Encode(Encoding.UTF8.GetBytes(payload)) + ".";
				}
				return JsonResponse(JsonSerializer.Serialize(token));
			}

			static HttpResponseMessage JsonResponse(string json, HttpStatusCode status = HttpStatusCode.OK) => new(status)
			{
				Content = new StringContent(json, Encoding.UTF8, "application/json")
			};
		}

		sealed class RecordingHandler(RecordingProvider provider) : HttpMessageHandler
		{
			int _active;
			public bool Disposed { get; private set; }
			public bool DisposedWhileSending { get; private set; }
			protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				Interlocked.Increment(ref _active);
				try
				{
					Assert.IsFalse(Disposed);
					return await provider.RespondAsync(request, cancellationToken);
				}
				finally
				{
					Interlocked.Decrement(ref _active);
				}
			}
			protected override void Dispose(bool disposing)
			{
				Disposed = true;
				DisposedWhileSending |= Volatile.Read(ref _active) != 0;
				base.Dispose(disposing);
			}
		}
	}
}
