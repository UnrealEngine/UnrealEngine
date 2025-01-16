// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Secrets;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Tools;
using Grpc.Core;
using Grpc.Net.Client;
using Horde.Common.Rpc;
using Microsoft.Extensions.Logging;

namespace JobDriver.Tests
{
	class FakeHordeClient : IHordeClientWithLifetime
	{
		class FakeJobRpc : JobRpc.JobRpcClient
		{
		}

		private readonly Dictionary<StreamId, RpcGetStreamResponse> _streamIdToStreamResponse = new();
		private readonly Dictionary<JobId, RpcGetJobResponse> _jobIdToJobResponse = new();

		public event Action? OnAccessTokenStateChanged
		{
			add { }
			remove { }
		}

		public ValueTask DisposeAsync() => default;

		public void AddStream(StreamId streamId, string streamName)
		{
			if (_streamIdToStreamResponse.ContainsKey(streamId))
			{
				throw new Exception($"Stream ID {streamId} already added");
			}

			_streamIdToStreamResponse[streamId] = new RpcGetStreamResponse
			{
				Name = streamName,
			};
		}

		public void AddAgentType(StreamId streamId, string agentType)
		{
			if (!_streamIdToStreamResponse.TryGetValue(streamId, out RpcGetStreamResponse? streamResponse))
			{
				throw new Exception($"Stream ID {streamId} not found");
			}

			string tempDir = Path.Join(Path.GetTempPath(), $"horde-agent-type-{agentType}-" + Guid.NewGuid().ToString()[..8]);
			Directory.CreateDirectory(tempDir);

			streamResponse.AgentTypes[agentType] = new RpcGetAgentTypeResponse
			{
				TempStorageDir = tempDir
			};
		}

		public void AddJob(JobId jobId, StreamId streamId, int change, int preflightChange)
		{
			if (!_streamIdToStreamResponse.ContainsKey(streamId))
			{
				throw new Exception($"Stream ID {streamId} not found");
			}

			_jobIdToJobResponse[jobId] = new RpcGetJobResponse
			{
				StreamId = streamId.ToString(),
				Change = change,
				PreflightChange = preflightChange
			};
		}

		public Uri ServerUrl
			=> new Uri("http://fake-horde-server");

		public IArtifactCollection Artifacts => throw new NotImplementedException();
		public IComputeClient Compute => throw new NotImplementedException();
		public IProjectCollection Projects => throw new NotImplementedException();
		public ISecretCollection Secrets => throw new NotImplementedException();
		public IToolCollection Tools => throw new NotImplementedException();

		public IComputeClient CreateComputeClient()
			=> throw new NotImplementedException();

		public Task<GrpcChannel> CreateGrpcChannelAsync(CancellationToken cancellationToken = default)
			=> throw new NotImplementedException();

		public Task<TClient> CreateGrpcClientAsync<TClient>(CancellationToken cancellationToken = default) where TClient : ClientBase<TClient>
		{
			if (typeof(TClient) == typeof(JobRpc.JobRpcClient))
			{
				return Task.FromResult((TClient)(object)new FakeJobRpc());
			}
			throw new NotImplementedException();
		}

		public HordeHttpClient CreateHttpClient()
			=> throw new NotImplementedException();

		public IServerLogger CreateServerLogger(LogId logId, LogLevel minimumLevel = LogLevel.Information)
			=> throw new NotImplementedException();

		public IStorageNamespace GetStorageNamespace(string relativePath, string? accessToken = null)
			=> throw new NotImplementedException();

		public Task<string?> GetAccessTokenAsync(bool interactive, CancellationToken cancellationToken = default)
			=> Task.FromResult<string?>("access-token");

		public bool HasValidAccessToken()
			=> true;

		public Task<bool> LoginAsync(bool allowPrompt, CancellationToken cancellationToken)
			=> throw new NotImplementedException();
	}
}
