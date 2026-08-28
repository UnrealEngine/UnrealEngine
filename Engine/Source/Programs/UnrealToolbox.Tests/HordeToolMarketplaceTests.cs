// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Claims;
using System.Security.Authentication;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde.Acls;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Secrets;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using Grpc.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class HordeToolMarketplaceTests
	{
		internal sealed class FakeToolCollection : IToolCollection
		{
			public int GetAllCalls { get; private set; }
			public IReadOnlyList<ITool> Tools { get; set; } = Array.Empty<ITool>();

			public Task<ITool?> GetAsync(ToolId id, CancellationToken cancellationToken = default)
				=> Task.FromResult<ITool?>(null);

			public Task<IReadOnlyList<ITool>> GetAllAsync(CancellationToken cancellationToken = default)
			{
				GetAllCalls++;
				return Task.FromResult(Tools);
			}
		}

		sealed class FakeTool : ITool
		{
			public ToolId Id { get; } = new ToolId("test-tool");
			public string Name => "Test Tool";
			public string Description => "Test tool description";
			public string? Category => null;
			public string? Group => null;
			public IReadOnlyList<string>? Platforms => null;
			public bool Public => true;
			public bool Bundled => false;
			public bool ShowInUgs => false;
			public bool ShowInDashboard => false;
			public bool ShowInToolbox => true;
			public IReadOnlyDictionary<string, string> Metadata { get; } = new Dictionary<string, string>();
			public IReadOnlyList<IToolDeployment> Deployments { get; }

			public FakeTool(params IToolDeployment[] deployments)
			{
				Deployments = deployments;
			}

			public bool Authorize(AclAction action, ClaimsPrincipal principal) => throw new NotImplementedException();
			public Task<ITool?> CreateDeploymentAsync(ToolDeploymentConfig options, Stream stream, CancellationToken cancellationToken = default) => throw new NotImplementedException();
			public Task<ITool?> CreateDeploymentAsync(ToolDeploymentConfig options, HashedBlobRefValue target, CancellationToken cancellationToken = default) => throw new NotImplementedException();
			public IStorageBackend GetStorageBackend() => throw new NotImplementedException();
			public IStorageNamespace GetStorageNamespace() => throw new NotImplementedException();
		}

		sealed class FakeToolDeployment : IToolDeployment
		{
			public ToolDeploymentId Id { get; }
			public string Version { get; }
			public ToolDeploymentState State { get; }
			public double Progress => State == ToolDeploymentState.Complete ? 1.0 : 0.0;
			public DateTime? StartedAt => null;
			public TimeSpan Duration => TimeSpan.Zero;
			public NamespaceId NamespaceId => new NamespaceId("test");
			public RefName RefName => new RefName("test");
			public IBlobRef<DirectoryNode> Content { get; }
			public string ContentMarker { get; }

			public FakeToolDeployment(string id, string version, ToolDeploymentState state, string contentMarker)
			{
				Id = ToolDeploymentId.Parse(id);
				Version = version;
				State = state;
				ContentMarker = contentMarker;
				Content = new ThrowingBlobRef(contentMarker);
			}

			public Task<IToolDeployment?> UpdateAsync(ToolDeploymentState state, CancellationToken cancellationToken = default) => throw new NotImplementedException();
			public Task<Stream> OpenZipStreamAsync(CancellationToken cancellationToken = default) => throw new NotImplementedException();
		}

		sealed class ThrowingBlobRef : IBlobRef<DirectoryNode>
		{
			readonly string _contentMarker;

			public BlobSerializerOptions? SerializerOptions => null;
			public IBlobRef Innermost => this;

			public ThrowingBlobRef(string contentMarker)
			{
				_contentMarker = contentMarker;
			}

			public ValueTask FlushAsync(CancellationToken cancellationToken = default) => ValueTask.CompletedTask;
			public ValueTask<BlobData> ReadBlobDataAsync(CancellationToken cancellationToken = default) => throw new InvalidOperationException(_contentMarker);
			public bool TryGetLocator(out BlobLocator locator)
			{
				locator = default;
				return false;
			}
		}

		internal sealed class FakeHordeClient : IHordeClient
		{
			readonly Queue<bool> _loginResults;
			bool _hasValidAccessToken;

			public Uri ServerUrl { get; set; } = new Uri("https://horde.example.com");
			public IArtifactCollection Artifacts => throw new NotImplementedException();
			public IComputeClient Compute => throw new NotImplementedException();
			public IProjectCollection Projects => throw new NotImplementedException();
			public ISecretCollection Secrets => throw new NotImplementedException();
			public IToolCollection Tools => ToolCollection;
			public FakeToolCollection ToolCollection { get; } = new FakeToolCollection();
			public List<bool> LoginInteractiveValues { get; } = new List<bool>();

			public event Action? OnAccessTokenStateChanged;
			public Func<CancellationToken, Task<string?>>? AccessTokenRequest { get; set; }
			public Func<bool>? AccessTokenValidityCheck { get; set; }

			public void SetAccessTokenValidity(bool isValid, bool notify = true)
			{
				_hasValidAccessToken = isValid;
				if (notify)
				{
					OnAccessTokenStateChanged?.Invoke();
				}
			}

			public FakeHordeClient(bool hasValidAccessToken, params bool[] loginResults)
			{
				_hasValidAccessToken = hasValidAccessToken;
				_loginResults = new Queue<bool>(loginResults);
			}

			public Task<bool> LoginAsync(bool interactive, CancellationToken cancellationToken)
				=> throw new InvalidOperationException("LoginAsync resets active authentication attempts.");

			public Task<string?> GetAccessTokenAsync(bool interactive, CancellationToken cancellationToken = default)
			{
				LoginInteractiveValues.Add(interactive);
				if (AccessTokenRequest != null)
				{
					return AccessTokenRequest(cancellationToken);
				}
				if (_loginResults.Count > 0)
				{
					SetAccessTokenValidity(_loginResults.Dequeue());
				}
				return Task.FromResult<string?>(_hasValidAccessToken ? "access-token" : null);
			}

			public bool HasValidAccessToken() => AccessTokenValidityCheck?.Invoke() ?? _hasValidAccessToken;
			public Task<TClient> CreateGrpcClientAsync<TClient>(CancellationToken cancellationToken = default) where TClient : ClientBase<TClient> => throw new NotImplementedException();
			public HordeHttpClient CreateHttpClient() => throw new NotImplementedException();
			public IStorageNamespace GetStorageNamespace(string relativePath, string? accessToken = null) => throw new NotImplementedException();
			public IServerLogger CreateServerLogger(LogId logId, LogLevel minimumLevel = LogLevel.Information) => throw new NotImplementedException();
		}

		sealed class FakeHordeClientRef : IHordeClientRef
		{
			public IHordeClient Client { get; }

			public FakeHordeClientRef(IHordeClient client) => Client = client;
			public void Dispose() { }
		}

		internal sealed class FakeHordeClientProvider : IHordeClientProvider
		{
			readonly Queue<IHordeClient> _replacementClients;
			IHordeClient _client;

			public event Action? OnStateChanged;

			public event Action? OnAccessTokenStateChanged;
			public int TokenStateSubscriberCount => OnAccessTokenStateChanged?.GetInvocationList().Length ?? 0;
			public int ClientRefCount { get; private set; }

			void ForwardAccessTokenStateChanged() => OnAccessTokenStateChanged?.Invoke();

			public int ResetCount { get; private set; }

			public FakeHordeClientProvider(IHordeClient client, params IHordeClient[] replacementClients)
			{
				_client = client;
				_client.OnAccessTokenStateChanged += ForwardAccessTokenStateChanged;
				_replacementClients = new Queue<IHordeClient>(replacementClients);
			}

			public void Reset()
			{
				ResetCount++;
				if (_replacementClients.Count > 0)
				{
					_client.OnAccessTokenStateChanged -= ForwardAccessTokenStateChanged;
					_client = _replacementClients.Dequeue();
					_client.OnAccessTokenStateChanged += ForwardAccessTokenStateChanged;
				}
				OnStateChanged?.Invoke();
			}

			public IHordeClientRef GetClientRef()
			{
				ClientRefCount++;
				return new FakeHordeClientRef(_client);
			}
		}

		static HordeToolMarketplace CreateMarketplace(FakeHordeClient client)
			=> new HordeToolMarketplace(new FakeHordeClientProvider(client), NullLogger<HordeToolMarketplace>.Instance);

		static async Task<MarketplaceTool> GetMarketplaceToolAsync(params IToolDeployment[] deployments)
		{
			FakeHordeClient client = new FakeHordeClient(true);
			client.ToolCollection.Tools = new[] { new FakeTool(deployments) };
			HordeToolMarketplace marketplace = CreateMarketplace(client);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);
			return Assert.Single(tools);
		}

		[Fact]
		public async Task LatestCompletedDeploymentProvidesInstallCandidate()
		{
			FakeToolDeployment earlierCompleted = new FakeToolDeployment("000000000000000000000010", "1.0", ToolDeploymentState.Complete, "earlier-complete");
			FakeToolDeployment latestCompleted = new FakeToolDeployment("000000000000000000000011", "2.0", ToolDeploymentState.Complete, "latest-complete");
			FakeToolDeployment laterPaused = new FakeToolDeployment("000000000000000000000012", "3.0", ToolDeploymentState.Paused, "later-paused");

			MarketplaceTool tool = await GetMarketplaceToolAsync(earlierCompleted, latestCompleted, laterPaused);
			MarketplaceToolDeployment? candidate = tool.LatestDeployment;

			Assert.NotNull(candidate);
			Assert.Equal(latestCompleted.Id, candidate!.Id);
			Assert.Equal(latestCompleted.Version, candidate.Version);

			InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => candidate.ExtractAsync(new DirectoryInfo("."), CancellationToken.None));
			Assert.Equal(latestCompleted.ContentMarker, exception.Message);
		}

		[Theory]
		[InlineData(ToolDeploymentState.Paused)]
		[InlineData(ToolDeploymentState.Active)]
		[InlineData(ToolDeploymentState.Cancelled)]
		public async Task LaterIncompleteDeploymentDoesNotReplaceCompletedCandidate(ToolDeploymentState laterState)
		{
			FakeToolDeployment completed = new FakeToolDeployment("000000000000000000000020", "2.0", ToolDeploymentState.Complete, "completed");
			FakeToolDeployment laterDeployment = new FakeToolDeployment("000000000000000000000021", "3.0", laterState, "later");

			MarketplaceTool tool = await GetMarketplaceToolAsync(completed, laterDeployment);

			Assert.Equal(completed.Id, tool.LatestDeployment?.Id);
			Assert.Equal(completed.Version, tool.LatestDeployment?.Version);
		}

		[Fact]
		public async Task ToolWithoutCompletedDeploymentHasNoInstallCandidate()
		{
			MarketplaceTool tool = await GetMarketplaceToolAsync(
				new FakeToolDeployment("000000000000000000000030", "1.0", ToolDeploymentState.Paused, "paused"),
				new FakeToolDeployment("000000000000000000000031", "2.0", ToolDeploymentState.Active, "active"),
				new FakeToolDeployment("000000000000000000000032", "3.0", ToolDeploymentState.Cancelled, "cancelled"));

			Assert.Null(tool.LatestDeployment);
		}

		[Fact]
		public async Task CachedCredentialsRefreshWithoutBrowserPrompt()
		{
			FakeHordeClient client = new FakeHordeClient(false, true);
			HordeToolMarketplace marketplace = CreateMarketplace(client);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			Assert.Equal(new[] { false }, client.LoginInteractiveValues);
			Assert.Equal(1, client.ToolCollection.GetAllCalls);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task CredentialsRequiringInteractionPromptBeforeReadingTools()
		{
			FakeHordeClient client = new FakeHordeClient(false, false, true);
			HordeToolMarketplace marketplace = CreateMarketplace(client);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			Assert.Equal(new[] { false, true }, client.LoginInteractiveValues);
			Assert.Equal(1, client.ToolCollection.GetAllCalls);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task CancelledStartupLoginIsNotRepeatedOnCatalogRetry()
		{
			FakeHordeClient client = new FakeHordeClient(false, false, false, false);
			HordeToolMarketplace marketplace = CreateMarketplace(client);

			await Assert.ThrowsAsync<InvalidCredentialException>(() => marketplace.GetToolsAsync(CancellationToken.None));
			await Assert.ThrowsAsync<InvalidCredentialException>(() => marketplace.GetToolsAsync(CancellationToken.None));

			Assert.Equal(new[] { false, true, false }, client.LoginInteractiveValues);
			Assert.Equal(0, client.ToolCollection.GetAllCalls);
			Assert.False(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task ExplicitExpiredSessionResetAllowsAnotherInteractiveCatalogLogin()
		{
			FakeHordeClient expiredClient = new FakeHordeClient(false, false, false);
			FakeHordeClient replacementClient = new FakeHordeClient(false, false, true);
			FakeHordeClientProvider provider = new FakeHordeClientProvider(expiredClient, replacementClient);
			HordeToolMarketplace marketplace = new HordeToolMarketplace(provider, NullLogger<HordeToolMarketplace>.Instance);

			await Assert.ThrowsAsync<InvalidCredentialException>(() => marketplace.GetToolsAsync(CancellationToken.None));
			Assert.Equal(new[] { false, true }, expiredClient.LoginInteractiveValues);

			Assert.True(provider.ResetIfSessionExpired());
			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			Assert.Equal(1, provider.ResetCount);
			Assert.Equal(new[] { false, true }, replacementClient.LoginInteractiveValues);
			Assert.Equal(1, replacementClient.ToolCollection.GetAllCalls);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public void ExpiredSessionResetPreservesAnAuthenticatedClient()
		{
			FakeHordeClientProvider provider = new FakeHordeClientProvider(new FakeHordeClient(true));

			Assert.False(provider.ResetIfSessionExpired());
			Assert.Equal(0, provider.ResetCount);
		}
	}
}
