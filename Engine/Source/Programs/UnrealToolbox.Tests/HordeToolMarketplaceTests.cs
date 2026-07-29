// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Security.Authentication;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Secrets;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Tools;
using Grpc.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class HordeToolMarketplaceTests
	{
		sealed class FakeToolCollection : IToolCollection
		{
			public int GetAllCalls { get; private set; }

			public Task<ITool?> GetAsync(ToolId id, CancellationToken cancellationToken = default)
				=> Task.FromResult<ITool?>(null);

			public Task<IReadOnlyList<ITool>> GetAllAsync(CancellationToken cancellationToken = default)
			{
				GetAllCalls++;
				return Task.FromResult<IReadOnlyList<ITool>>(Array.Empty<ITool>());
			}
		}

		sealed class FakeHordeClient : IHordeClient
		{
			readonly Queue<bool> _loginResults;
			bool _hasValidAccessToken;

			public Uri ServerUrl { get; } = new Uri("https://horde.example.com");
			public IArtifactCollection Artifacts => throw new NotImplementedException();
			public IComputeClient Compute => throw new NotImplementedException();
			public IProjectCollection Projects => throw new NotImplementedException();
			public ISecretCollection Secrets => throw new NotImplementedException();
			public IToolCollection Tools => ToolCollection;
			public FakeToolCollection ToolCollection { get; } = new FakeToolCollection();
			public List<bool> LoginInteractiveValues { get; } = new List<bool>();

			public event Action? OnAccessTokenStateChanged
			{
				add { }
				remove { }
			}

			public FakeHordeClient(bool hasValidAccessToken, params bool[] loginResults)
			{
				_hasValidAccessToken = hasValidAccessToken;
				_loginResults = new Queue<bool>(loginResults);
			}

			public Task<bool> LoginAsync(bool interactive, CancellationToken cancellationToken)
			{
				LoginInteractiveValues.Add(interactive);
				_hasValidAccessToken = _loginResults.Dequeue();
				return Task.FromResult(_hasValidAccessToken);
			}

			public bool HasValidAccessToken() => _hasValidAccessToken;
			public Task<string?> GetAccessTokenAsync(bool interactive, CancellationToken cancellationToken = default) => throw new NotImplementedException();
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

		sealed class FakeHordeClientProvider : IHordeClientProvider
		{
			readonly IHordeClient _client;

			public event Action? OnStateChanged
			{
				add { }
				remove { }
			}

			public event Action? OnAccessTokenStateChanged
			{
				add { }
				remove { }
			}

			public FakeHordeClientProvider(IHordeClient client) => _client = client;
			public void Reset() => throw new NotImplementedException();
			public IHordeClientRef GetClientRef() => new FakeHordeClientRef(_client);
		}

		static HordeToolMarketplace CreateMarketplace(FakeHordeClient client)
			=> new HordeToolMarketplace(new FakeHordeClientProvider(client), NullLogger<HordeToolMarketplace>.Instance);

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
	}
}
