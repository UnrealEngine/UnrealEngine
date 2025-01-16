// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Streams;
using Horde.Common.Rpc;
using HordeCommon.Rpc.Tasks;
using JobDriver.Execution;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace JobDriver.Tests.Execution
{
	[TestClass]
	public sealed class WorkspaceExecutorTest : IDisposable
	{
		private readonly StreamId _streamId = new StreamId("foo-main");
		private readonly JobId _jobId = JobId.Parse("65bd0655591b5d5d7d047b58");
		private readonly JobStepBatchId _batchId = new JobStepBatchId(0x1234);
		private const string AgentType = "BogusAgentType";

		private readonly ILogger<WorkspaceExecutorTest> _logger;
		private readonly DirectoryReference _workingDir = new DirectoryReference("workspace-test");
		private readonly FakeWorkspaceMaterializer _autoSdkWorkspace = new();
		private readonly FakeWorkspaceMaterializer _workspace = new();
		private readonly WorkspaceExecutor _executor;

		FakeHordeClient CreateHordeClient(ILogger logger)
		{
			FakeHordeClient hordeClient = new FakeHordeClient();
			hordeClient.AddStream(_streamId, "//Foo/Main");
			hordeClient.AddAgentType(_streamId, AgentType);
			hordeClient.AddJob(_jobId, _streamId, 1, 0);
			return hordeClient;
		}

		public WorkspaceExecutorTest()
		{
			using ILoggerFactory loggerFactory = LoggerFactory.Create(builder =>
			{
				builder.SetMinimumLevel(LogLevel.Debug);
				builder.AddSimpleConsole(options => { options.SingleLine = true; });
			});

			_logger = loggerFactory.CreateLogger<WorkspaceExecutorTest>();

			_autoSdkWorkspace.SetFile(1, "HostWin64/Android/base.h", "base");
			_workspace.SetFile(1, "main.cpp", "main");
			_workspace.SetFile(1, "foo/bar/baz.h", "baz");

			JobExecutorOptions executorOptions = new JobExecutorOptions(CreateHordeClient, _workingDir, null, _jobId, _batchId, default, new RpcJobOptions());
			_executor = new(executorOptions, _workspace, null, SimpleTestExecutor.NoOpTracer, NullLogger.Instance);
		}

		public void Dispose()
		{
			_executor.Dispose();
			_workspace.Dispose();
			_autoSdkWorkspace.Dispose();
		}

		[TestMethod]
		public async Task RegularWorkspaceAsync()
		{
			await using IHordeClientWithLifetime hordeClient = CreateHordeClient(NullLogger.Instance);

			RpcBeginBatchResponse batch = new RpcBeginBatchResponse { Change = 1 };
			await _executor.InitializeAsync(hordeClient, batch, _logger, CancellationToken.None);
			AssertWorkspaceFile(_workspace, "main.cpp", "main");
			AssertWorkspaceFile(_workspace, "foo/bar/baz.h", "baz");
			await _executor.FinalizeAsync(_logger, CancellationToken.None);
		}

		[TestMethod]
		public async Task RegularAndAutoSdkWorkspaceAsync()
		{
			JobExecutorOptions executorOptions = new JobExecutorOptions(CreateHordeClient, _workingDir, Array.Empty<ProcessToTerminate>(), _jobId, _batchId, default, new RpcJobOptions());
			using WorkspaceExecutor executor = new(executorOptions, _workspace, _autoSdkWorkspace, SimpleTestExecutor.NoOpTracer, NullLogger.Instance);

			await using IHordeClientWithLifetime hordeClient = CreateHordeClient(NullLogger.Instance);

			RpcBeginBatchResponse batch = new RpcBeginBatchResponse { Change = 1 };
			await executor.InitializeAsync(hordeClient, batch, _logger, CancellationToken.None);
			AssertWorkspaceFile(_autoSdkWorkspace, "HostWin64/Android/base.h", "base");
			AssertWorkspaceFile(_workspace, "main.cpp", "main");
			AssertWorkspaceFile(_workspace, "foo/bar/baz.h", "baz");
			await executor.FinalizeAsync(_logger, CancellationToken.None);
		}

		[TestMethod]
		public async Task EnvVarsAsync()
		{
			JobExecutorOptions executorOptions = new JobExecutorOptions(CreateHordeClient, _workingDir, Array.Empty<ProcessToTerminate>(), _jobId, _batchId, default, new RpcJobOptions());
			using WorkspaceExecutor executor = new(executorOptions, _workspace, _autoSdkWorkspace, SimpleTestExecutor.NoOpTracer, NullLogger.Instance);

			await using IHordeClientWithLifetime hordeClient = CreateHordeClient(NullLogger.Instance);

			RpcBeginBatchResponse batch = new RpcBeginBatchResponse { Change = 1, StreamName = "//UE5/Main" };
			await executor.InitializeAsync(hordeClient, batch, _logger, CancellationToken.None);

			IReadOnlyDictionary<string, string> envVars = executor.GetEnvVars();
			Assert.AreEqual("1", envVars["IsBuildMachine"]);
			Assert.AreEqual(_workspace.DirectoryPath.FullName, envVars["uebp_LOCAL_ROOT"]);
			Assert.AreEqual(batch.StreamName, envVars["uebp_BuildRoot_P4"]);
			Assert.AreEqual("++UE5+Main", envVars["uebp_BuildRoot_Escaped"]);
			Assert.AreEqual("1", envVars["uebp_CL"]);
			Assert.AreEqual("0", envVars["uebp_CodeCL"]);
			Assert.AreEqual(_autoSdkWorkspace.DirectoryPath.FullName, envVars["UE_SDKS_ROOT"]);

			await executor.FinalizeAsync(_logger, CancellationToken.None);
		}

		[TestMethod]
		public async Task JobWithPreflightAsync()
		{
			JobId preflightJobId = JobId.Parse("65bd0655591b5d5d7d047b59");

			FakeHordeClient CreatePreflightHordeClient(ILogger logger)
			{
				FakeHordeClient hordeClient = CreateHordeClient(logger);
				hordeClient.AddJob(preflightJobId, _streamId, 1, 1000);
				return hordeClient;
			}

			await using IHordeClientWithLifetime hordeClient = CreatePreflightHordeClient(NullLogger.Instance);

			_workspace.SetFile(1000, "New/Feature/Foo.cs", "foo");

			JobExecutorOptions executorOptions = new JobExecutorOptions(CreatePreflightHordeClient, _workingDir, Array.Empty<ProcessToTerminate>(), preflightJobId, _batchId, default, new RpcJobOptions());
			using WorkspaceExecutor executor = new(executorOptions, _workspace, null, SimpleTestExecutor.NoOpTracer, NullLogger.Instance);

			RpcBeginBatchResponse batch = new RpcBeginBatchResponse { Change = 1, PreflightChange = 1000 };
			await executor.InitializeAsync(hordeClient, batch, _logger, CancellationToken.None);
			AssertWorkspaceFile(_workspace, "main.cpp", "main");
			AssertWorkspaceFile(_workspace, "foo/bar/baz.h", "baz");
			AssertWorkspaceFile(_workspace, "New/Feature/Foo.cs", "foo");
			await executor.FinalizeAsync(_logger, CancellationToken.None);
		}

		[TestMethod]
		public async Task JobWithNoChangeAsync()
		{
			JobId noChangeJobId = JobId.Parse("65bd0655591b5d5d7d047b5a");

			FakeHordeClient CreateNoJobHordeClient(ILogger logger)
			{
				FakeHordeClient hordeClient = CreateHordeClient(logger);
				hordeClient.AddJob(noChangeJobId, _streamId, 0, 0);
				return hordeClient;
			}

			JobExecutorOptions executorOptions = new JobExecutorOptions(CreateNoJobHordeClient, _workingDir, Array.Empty<ProcessToTerminate>(), noChangeJobId, _batchId, default, new RpcJobOptions());
			using WorkspaceExecutor executor = new(executorOptions, _workspace, null, SimpleTestExecutor.NoOpTracer, NullLogger.Instance);

			await using IHordeClientWithLifetime hordeClient = CreateNoJobHordeClient(NullLogger.Instance);

			RpcBeginBatchResponse batch = new RpcBeginBatchResponse { };
			await Assert.ThrowsExceptionAsync<WorkspaceMaterializationException>(() => executor.InitializeAsync(hordeClient, batch, _logger, CancellationToken.None));
		}

		private static void AssertWorkspaceFile(IWorkspaceMaterializer workspace, string relativePath, string expectedContent)
		{
			DirectoryReference workspaceDir = workspace.DirectoryPath;
			Assert.AreEqual(expectedContent, File.ReadAllText(Path.Join(workspaceDir.FullName, relativePath)));
		}
	}
}
