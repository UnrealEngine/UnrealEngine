// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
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
using EpicGames.Horde.Storage.Bundles;
using EpicGames.Horde.Tools;
using Grpc.Core;
using Grpc.Net.Client;
using Horde.Common.Rpc;
using JobDriver.Execution;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace LoreDriver.Tests.Execution;

class FakeMaterializer : IWorkspaceMaterializer
{
	public DirectoryReference SyncDir { get; }
	public DirectoryReference BaseDir => SyncDir;
	public string Identifier => "fake-workspace";
	public string Name => nameof(FakeMaterializer);
	public IReadOnlyDictionary<string, string> EnvironmentVariables { get; } = new Dictionary<string, string>();
	public bool IsPerforceWorkspace => false;

	public FakeMaterializer()
	{
		SyncDir = new DirectoryReference(Path.Join(Path.GetTempPath(), "horde-script-" + Guid.NewGuid().ToString("N")));
		Directory.CreateDirectory(SyncDir.FullName);
	}

	public ILogger GetLogger(ILogger logger) => logger;
	public Task SyncAsync(int changeNum, int preflightChangeNum, SyncOptions options, CancellationToken cancellationToken) => Task.CompletedTask;
	public Task FinalizeAsync(CancellationToken cancellationToken) => Task.CompletedTask;
	public Task ConformAsync(bool removeUntrackedFiles, CancellationToken cancellationToken) => Task.CompletedTask;
	public Task<int> PreserveTrackedFilesAsync(HashSet<FileReference> files, ILogger logger, CancellationToken cancellationToken) => Task.FromResult(0);
	public void Dispose()
	{
		if (Directory.Exists(SyncDir.FullName))
		{
			Directory.Delete(SyncDir.FullName, true);
		}
	}
}

class RecordingJobRpcClient : JobRpc.JobRpcClient
{
	public RpcBeginBatchResponse BatchResponse { get; } = new() { AgentType = "Linux", Change = 7 };
	public Queue<RpcBeginStepResponse> BeginStepResponses { get; } = new();
	public List<RpcUpdateStepRequest> UpdateStepRequests { get; } = new();
	public List<RpcCreateJobArtifactRequestV2> CreateArtifactRequests { get; } = new();
	public List<RpcUpdateGraphRequest> UpdateGraphRequests { get; } = new();

	public override AsyncUnaryCall<RpcBeginBatchResponse> BeginBatchAsync(RpcBeginBatchRequest request, CallOptions options)
		=> Wrap(BatchResponse);

	public override AsyncUnaryCall<RpcBeginStepResponse> BeginStepAsync(RpcBeginStepRequest request, CallOptions options)
	{
		if (BeginStepResponses.Count == 0)
		{
			return Wrap(new RpcBeginStepResponse { State = RpcBeginStepResponse.Types.Result.Complete });
		}
		RpcBeginStepResponse response = BeginStepResponses.Dequeue();
		response.State = RpcBeginStepResponse.Types.Result.Ready;
		return Wrap(response);
	}

	public override AsyncUnaryCall<Google.Protobuf.WellKnownTypes.Empty> UpdateStepAsync(RpcUpdateStepRequest request, CallOptions options)
	{
		UpdateStepRequests.Add(request);
		return Wrap(new Google.Protobuf.WellKnownTypes.Empty());
	}

	public override AsyncUnaryCall<Google.Protobuf.WellKnownTypes.Empty> FinishBatchAsync(RpcFinishBatchRequest request, CallOptions options)
		=> Wrap(new Google.Protobuf.WellKnownTypes.Empty());

	public override AsyncUnaryCall<RpcGetStepResponse> GetStepAsync(RpcGetStepRequest request, CallOptions options)
		=> Wrap(new RpcGetStepResponse());

	public override AsyncUnaryCall<RpcUpdateGraphResponse> UpdateGraphAsync(RpcUpdateGraphRequest request, CallOptions options)
	{
		UpdateGraphRequests.Add(request);
		return Wrap(new RpcUpdateGraphResponse());
	}

	public override AsyncUnaryCall<RpcCreateJobArtifactResponseV2> CreateArtifactV2Async(RpcCreateJobArtifactRequestV2 request, CallOptions options)
	{
		CreateArtifactRequests.Add(request);
		return Wrap(new RpcCreateJobArtifactResponseV2 { Id = "65bd0655591b5d5d7d047b00", NamespaceId = "namespace", RefName = request.Name, Token = "token" });
	}

	public static AsyncUnaryCall<T> Wrap<T>(T response)
		=> new(Task.FromResult(response), Task.FromResult(Metadata.Empty), () => Status.DefaultSuccess, () => Metadata.Empty, null!);
}

class FakeHordeClient : IHordeClient
{
	private readonly JobRpc.JobRpcClient _jobRpcClient;
	public BundleStorageNamespace StorageNamespace { get; } = BundleStorageNamespace.CreateInMemory(NullLogger.Instance);

	public FakeHordeClient(JobRpc.JobRpcClient jobRpcClient)
	{
		_jobRpcClient = jobRpcClient;
	}

	public event Action? OnAccessTokenStateChanged
	{
		add { }
		remove { }
	}

	public Uri ServerUrl => new("http://fake-horde-server");
	public IArtifactCollection Artifacts => throw new NotImplementedException();
	public IComputeClient Compute => throw new NotImplementedException();
	public IProjectCollection Projects => throw new NotImplementedException();
	public ISecretCollection Secrets => throw new NotImplementedException();
	public IToolCollection Tools => throw new NotImplementedException();
	public IComputeClient CreateComputeClient() => throw new NotImplementedException();
	public Task<GrpcChannel> CreateGrpcChannelAsync(CancellationToken cancellationToken = default) => throw new NotImplementedException();
	public Task<TClient> CreateGrpcClientAsync<TClient>(CancellationToken cancellationToken = default) where TClient : ClientBase<TClient>
	{
		if (typeof(TClient) == typeof(JobRpc.JobRpcClient))
		{
			return Task.FromResult((TClient)(object)_jobRpcClient);
		}
		throw new NotImplementedException();
	}
	public HordeHttpClient CreateHttpClient() => throw new NotImplementedException();
	public IServerLogger CreateServerLogger(LogId logId, LogLevel minimumLevel = LogLevel.Information) => new FakeServerLogger();
	public IStorageNamespace GetStorageNamespace(string relativePath, string? accessToken = null) => StorageNamespace;
	public Task<string?> GetAccessTokenAsync(bool interactive, CancellationToken cancellationToken = default) => Task.FromResult<string?>("access-token");
	public bool HasValidAccessToken() => true;
	public Task<bool> LoginAsync(bool allowPrompt, CancellationToken cancellationToken) => throw new NotImplementedException();

	private sealed class FakeServerLogger : IServerLogger
	{
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => NullLogger.Instance.BeginScope(state);
		public ValueTask DisposeAsync() => ValueTask.CompletedTask;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) { }
		public Task StopAsync() => Task.CompletedTask;
	}
}

class ListLogger : ILogger
{
	public List<string> Lines { get; } = new();
	public IDisposable? BeginScope<TState>(TState state) where TState : notnull => NullLogger.Instance.BeginScope(state);
	public bool IsEnabled(LogLevel logLevel) => true;
	public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) => Lines.Add(formatter(state, exception));
}
