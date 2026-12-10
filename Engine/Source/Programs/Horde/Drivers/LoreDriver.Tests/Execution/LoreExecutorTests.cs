// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Logs;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using JobDriver.Execution;
using LoreDriver.Execution;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;

namespace LoreDriver.Tests.Execution;

[TestClass]
public sealed class LoreExecutorTests
{
	private static readonly TracerProvider s_tracerProvider = OpenTelemetry.Sdk.CreateTracerProviderBuilder().Build();
	private static readonly Tracer s_tracer = s_tracerProvider.GetTracer("LoreDriver.Tests");

	[TestMethod]
	[DataRow(null, true)]
	[DataRow("", true)]
	[DataRow("name=Lore", true)]
	[DataRow("name=Lore&cleanupStepInputs=true", true)]
	[DataRow("name=Lore&cleanupStepInputs=TRUE", true)]
	[DataRow("name=Lore&cleanupStepInputs=false", false)]
	[DataRow("name=Lore&cleanupStepInputs=False", false)]
	[DataRow("name=Lore&cleanupStepInputs=FALSE", false)]
	[DataRow("cleanupStepInputs=false", false)]
	public void MethodStringControlsStepInputTracking(string? method, bool expected)
	{
		Assert.AreEqual(expected, LoreExecutor.ShouldCleanupStepInputs(method));
	}

	[TestMethod]
	[DataRow("Lore", "name=Lore", true)]
	[DataRow("Lore", "name=Lore&cleanupStepInputs=false", false)]
	[DataRow("Script", "name=Lore", true)]
	[DataRow("Script", "name=Lore&cleanupStepInputs=false", false)]
	public async Task FactoryCreatesExecutorWithTrackingFromMethodAsync(string executorName, string method, bool expected)
	{
		using FakeMaterializer materializer = new();
		SingleMaterializerFactory[] materializerFactories = [new SingleMaterializerFactory(materializer)];
		IJobExecutorFactory factory = (executorName == "Lore")
			? new LoreExecutorFactory(materializerFactories, s_tracer, NullLoggerFactory.Instance)
			: new ScriptExecutorFactory(materializerFactories, s_tracer, NullLoggerFactory.Instance);

		using JobExecutor executor = await factory.CreateExecutorAsync(new RpcAgentWorkspace { Method = method }, null, CreateOptions(materializer.SyncDir, executorName), CancellationToken.None);

		Assert.IsInstanceOfType<LoreExecutor>(executor);

		// The factory returns the production type, so the protected property is read by reflection
		bool tracks = (bool)typeof(JobExecutor).GetProperty("ShouldTrackStepInputs", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(executor)!;
		Assert.AreEqual(expected, tracks);
	}

	[TestMethod]
	public async Task FinalizeFiltersExtractedFilesBeforeMaterializerFinalizeAsync()
	{
		List<string> events = [];
		using RecordingMaterializer materializer = new(events);
		using TestLoreExecutor executor = new(CreateOptions(materializer.SyncDir, "Lore"), materializer, filter: () => RecordAsync(events, "filter"));

		await executor.FinalizeAsync(NullLogger.Instance, CancellationToken.None);

		CollectionAssert.AreEqual(new[] { "filter", "materializer" }, events);
	}

	[TestMethod]
	public async Task FinalizeStillFinalizesTheWorkspaceWhenTheStepInputsFailAsync()
	{
		List<string> events = [];
		using RecordingMaterializer materializer = new(events);
		using TestLoreExecutor executor = new(CreateOptions(materializer.SyncDir, "Lore"), materializer, filter: () => throw new System.InvalidOperationException());

		await Assert.ThrowsExactlyAsync<System.InvalidOperationException>(() => executor.FinalizeAsync(NullLogger.Instance, CancellationToken.None));

		CollectionAssert.AreEqual(new[] { "materializer" }, events);
	}

	[TestMethod]
	public async Task FinalizeFinalizesAutoSdkThenFiltersThenWorkspaceAsync()
	{
		List<string> events = [];
		using RecordingMaterializer materializer = new(events);
		using RecordingMaterializer autoSdk = new(events, "autosdk");
		using TestLoreExecutor executor = new(CreateOptions(materializer.SyncDir, "Lore"), materializer, autoSdk, filter: () => RecordAsync(events, "filter"));

		await executor.FinalizeAsync(NullLogger.Instance, CancellationToken.None);

		CollectionAssert.AreEqual(new[] { "autosdk", "filter", "materializer" }, events);
	}

	[TestMethod]
	[DataRow(true)]
	[DataRow(false)]
	public async Task FinalizeDeletesOnlyStepInputsTheMaterializerDidNotPreserveAsync(bool track)
	{
		List<string> events = [];
		using RecordingMaterializer materializer = new(events);
		using TestLoreExecutor executor = new(CreateOptions(materializer.SyncDir, "Lore"), materializer, trackStepInputs: track);
		FileReference preserved = FileReference.Combine(materializer.SyncDir, "preserved.txt");
		FileReference deleted = FileReference.Combine(materializer.SyncDir, "deleted.txt");
		await File.WriteAllTextAsync(preserved.FullName, "tracked");
		await File.WriteAllTextAsync(deleted.FullName, "untracked");
		materializer.Preserved.Add(preserved);
		executor.Track(preserved, deleted);

		await executor.FinalizeAsync(NullLogger.Instance, CancellationToken.None);

		Assert.IsTrue(File.Exists(preserved.FullName));
		Assert.AreEqual(!track, File.Exists(deleted.FullName));
	}

	private static Task RecordAsync(List<string> events, string name)
	{
		events.Add(name);
		return Task.CompletedTask;
	}

	private static JobExecutorOptions CreateOptions(DirectoryReference workingDir, string executor)
		=> new(new FakeHordeClient(new RecordingJobRpcClient()), workingDir, null,
			JobId.Parse("65bd0655591b5d5d7d047b58"), new JobStepBatchId(0x1234), default, default,
			LogId.Parse("65bd0655591b5d5d7d047b00"), new RpcJobOptions { Executor = executor, Container = new RpcJobContainerOptions() });

	private sealed class TestLoreExecutor : LoreExecutor
	{
		private readonly Func<Task>? _filter;

		public TestLoreExecutor(JobExecutorOptions options, IWorkspaceMaterializer workspace, IWorkspaceMaterializer? autoSdk = null, bool trackStepInputs = true, Func<Task>? filter = null)
			: base(options, workspace, autoSdk, s_tracer, NullLogger.Instance, trackStepInputs)
		{
			_filter = filter;
		}

		public void Track(params FileReference[] files)
		{
			foreach (FileReference file in files)
			{
				ExtractedStepInputFiles.Add(file);
			}
		}

		protected override Task FilterExtractedFilesAsync(ILogger logger, CancellationToken cancellationToken)
			=> _filter != null ? _filter() : base.FilterExtractedFilesAsync(logger, cancellationToken);
	}

	private sealed class RecordingMaterializer : IWorkspaceMaterializer
	{
		private readonly FakeMaterializer _inner = new();
		private readonly List<string> _events;
		private readonly string _name;

		public RecordingMaterializer(List<string> events, string name = "materializer")
		{
			_events = events;
			_name = name;
		}

		public DirectoryReference SyncDir => _inner.SyncDir;
		public DirectoryReference BaseDir => _inner.BaseDir;
		public string Identifier => _inner.Identifier;
		public string Name => _inner.Name;
		public IReadOnlyDictionary<string, string> EnvironmentVariables => _inner.EnvironmentVariables;
		public bool IsPerforceWorkspace => false;

		public ILogger GetLogger(ILogger logger) => logger;
		public Task SyncAsync(int changeNum, int preflightChangeNum, SyncOptions options, CancellationToken cancellationToken) => Task.CompletedTask;
		public Task ConformAsync(bool removeUntrackedFiles, CancellationToken cancellationToken) => Task.CompletedTask;
		public HashSet<FileReference> Preserved { get; } = [];

		public Task<int> PreserveTrackedFilesAsync(HashSet<FileReference> files, ILogger logger, CancellationToken cancellationToken)
			=> Task.FromResult(files.RemoveWhere(Preserved.Contains));

		public Task FinalizeAsync(CancellationToken cancellationToken)
		{
			_events.Add(_name);
			return Task.CompletedTask;
		}

		public void Dispose() => _inner.Dispose();
	}

	private sealed class SingleMaterializerFactory : IWorkspaceMaterializerFactory
	{
		private readonly IWorkspaceMaterializer _materializer;

		public SingleMaterializerFactory(IWorkspaceMaterializer materializer)
		{
			_materializer = materializer;
		}

		public Task<IWorkspaceMaterializer?> CreateMaterializerAsync(string name, RpcAgentWorkspace workspaceInfo, DirectoryReference workingDir, bool forAutoSdk = false, CancellationToken cancellationToken = default)
			=> Task.FromResult<IWorkspaceMaterializer?>(_materializer);
	}
}
