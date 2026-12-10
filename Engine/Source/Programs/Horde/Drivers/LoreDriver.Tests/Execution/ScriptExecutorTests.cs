// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using Horde.Common.Rpc;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using JobDriver.Execution;
using LoreDriver.Execution;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;

namespace LoreDriver.Tests.Execution;

[TestClass]
public sealed class ScriptExecutorTests
{
	private static readonly TracerProvider s_tracerProvider = OpenTelemetry.Sdk.CreateTracerProviderBuilder().Build();
	private static readonly Tracer s_tracer = s_tracerProvider.GetTracer("LoreDriver.Tests");

	[TestMethod]
	public async Task ExitZeroIsSuccessAsync()
	{
		AssertLinux();
		await using TestContext context = new("exit 0");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
	}

	[TestMethod]
	public async Task ExitOneIsFailureAsync()
	{
		AssertLinux();
		await using TestContext context = new("echo boom; exit 1");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Failure, outcome);
		Assert.IsTrue(context.Logger.Lines.Exists(line => line.Contains("boom", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task EnvAndArgsReachScriptAsync()
	{
		AssertLinux();
		await using TestContext context = new("printf '%s\\n' \"$UE_HORDE_COMMITID\" \"$UE_HORDE_PREFLIGHT_COMMITID\" \"$UE_HORDE_CHANGE\" \"$@\" > result.txt", "ci", "--no-push");
		context.Batch.PreflightCommitId = new string('b', 64);

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		string[] lines = await File.ReadAllLinesAsync(Path.Join(context.Materializer.SyncDir.FullName, "result.txt"));
		CollectionAssert.AreEqual(new[] { new string('a', 64), new string('b', 64), "7", "ci", "--no-push" }, lines);
	}

	[TestMethod]
	public async Task TimeoutAndArtifactArgumentsAreNotPassedToScriptAsync()
	{
		AssertLinux();
		await using TestContext context = new("printf '%s\\n' \"$@\" > result.txt", "-Timeout=5", "ci", "-Artifact=horde-test-results:artifacts/test");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		string[] lines = await File.ReadAllLinesAsync(Path.Join(context.Materializer.SyncDir.FullName, "result.txt"));
		CollectionAssert.AreEqual(new[] { "ci" }, lines);
	}

	[TestMethod]
	public async Task QuotesAndSpacesReachScriptAsync()
	{
		AssertLinux();
		await using TestContext context = new("printf '%s\\n' \"$@\" > result.txt", "with space", "say \"hi\"");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		string[] lines = await File.ReadAllLinesAsync(Path.Join(context.Materializer.SyncDir.FullName, "result.txt"));
		CollectionAssert.AreEqual(new[] { "with space", "say \"hi\"" }, lines);
	}

	[TestMethod]
	[DataRow("it's")]
	[DataRow("a\\b")]
	public async Task ApostropheOrBackslashArgumentIsRejectedAsync(string argument)
	{
		AssertLinux();
		await using TestContext context = new("exit 0", argument);

		ArgumentException ex = await Assert.ThrowsAsync<ArgumentException>(() => context.InitializeAsync());
		StringAssert.Contains(ex.Message, "contains an apostrophe or a backslash", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task ContainerModeIsRejectedAsync()
	{
		AssertLinux();
		await using TestContext context = new(new RpcJobContainerOptions { Enabled = true }, "exit 0");

		ArgumentException ex = await Assert.ThrowsAsync<ArgumentException>(() => context.InitializeAsync());
		StringAssert.Contains(ex.Message, "does not support container mode", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task NonLinuxHostIsRejectedAsync()
	{
		if (RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
		{
			Assert.Inconclusive("This test checks the rejection on hosts other than Linux.");
		}
		await using TestContext context = new("exit 0");

		await Assert.ThrowsAsync<PlatformNotSupportedException>(() => context.InitializeAsync());
	}

	[TestMethod]
	public async Task LastTimeoutArgumentWinsAsync()
	{
		AssertLinux();
		await using TestContext context = new("exit 0", "-Timeout=1", "-Timeout=180");

		await context.InitializeAsync();

		Assert.AreEqual(TimeSpan.FromMinutes(180), context.Executor.ParsedTimeout);
	}

	[TestMethod]
	[DataRow("abc")]
	[DataRow("0")]
	[DataRow("-5")]
	public async Task InvalidTimeoutIsRejectedAsync(string timeout)
	{
		AssertLinux();
		await using TestContext context = new("exit 0", $"-Timeout={timeout}");

		ArgumentException ex = await Assert.ThrowsAsync<ArgumentException>(() => context.InitializeAsync());
		StringAssert.Contains(ex.Message, $"Invalid timeout '{timeout}'", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task MissingScriptArgumentIsRejectedAsync()
	{
		AssertLinux();
		await using TestContext context = new("exit 0");
		context.Batch.Arguments.Remove("-Script=build.sh");

		ArgumentException ex = await Assert.ThrowsAsync<ArgumentException>(() => context.InitializeAsync());
		StringAssert.Contains(ex.Message, "Missing script file name", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task MissingScriptFileIsRejectedAsync()
	{
		AssertLinux();
		await using TestContext context = new("exit 0", "-Script=missing.sh");

		ArgumentException ex = await Assert.ThrowsAsync<ArgumentException>(() => context.InitializeAsync());
		StringAssert.Contains(ex.Message, "must exist under", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task ScriptOutsideWorkspaceIsRejectedAsync()
	{
		AssertLinux();
		string outsideScript = Path.Join(Path.GetTempPath(), $"horde-script-outside-{Guid.NewGuid():N}.sh");
		await File.WriteAllTextAsync(outsideScript, "exit 0");
		try
		{
			await using TestContext context = new("exit 0", $"-Script=../{Path.GetFileName(outsideScript)}");

			ArgumentException ex = await Assert.ThrowsAsync<ArgumentException>(() => context.InitializeAsync());
			StringAssert.Contains(ex.Message, "must exist under", StringComparison.Ordinal);
		}
		finally
		{
			File.Delete(outsideScript);
		}
	}

	[TestMethod]
	[DataRow("link.sh")]
	[DataRow("linkdir/outside.sh")]
	public async Task ScriptReachedThroughSymlinkIsRejectedAsync(string scriptPath)
	{
		AssertLinux();
		string outsideDir = CreateOutsideDirectory();
		try
		{
			await File.WriteAllTextAsync(Path.Join(outsideDir, "outside.sh"), "exit 0");
			await using TestContext context = new("exit 0", $"-Script={scriptPath}");
			File.CreateSymbolicLink(Path.Join(context.Materializer.SyncDir.FullName, "link.sh"), Path.Join(outsideDir, "outside.sh"));
			Directory.CreateSymbolicLink(Path.Join(context.Materializer.SyncDir.FullName, "linkdir"), outsideDir);

			ArgumentException ex = await Assert.ThrowsAsync<ArgumentException>(() => context.InitializeAsync());
			StringAssert.Contains(ex.Message, "must not be a symlink", StringComparison.Ordinal);
		}
		finally
		{
			Directory.Delete(outsideDir, true);
		}
	}

	[TestMethod]
	public async Task ScriptInSubdirectoryRunsAsync()
	{
		AssertLinux();
		await using TestContext context = new("exit 0", "-Script=tools/ci.sh");
		Directory.CreateDirectory(Path.Join(context.Materializer.SyncDir.FullName, "tools"));
		await File.WriteAllTextAsync(Path.Join(context.Materializer.SyncDir.FullName, "tools", "ci.sh"), "touch ran.txt");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		Assert.IsTrue(File.Exists(Path.Join(context.Materializer.SyncDir.FullName, "ran.txt")));
	}

	[TestMethod]
	public async Task TimeoutFailsAsync()
	{
		AssertLinux();
		await using TestContext context = new("sleep 300", "-Timeout=2");
		context.Executor.TimeoutUnit = TimeSpan.FromSeconds(1);
		Stopwatch stopwatch = Stopwatch.StartNew();

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Failure, outcome);
		Assert.IsTrue(stopwatch.Elapsed < TimeSpan.FromSeconds(30));
		Assert.IsTrue(context.Logger.Lines.Exists(line => line.Contains("Script timed out after 00:00:02", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task TimeoutRunsCleanupAndUploadsArtifactsAsync()
	{
		AssertLinux();
		await using TestContext context = new("printf 'touch \"%s/cleanup-marker\"\\n' \"$PWD\" > \"$UE_HORDE_CLEANUP\"; mkdir -p artifacts/test; touch artifacts/test/x.trx; sleep 300", "-Timeout=2", "-Artifact=horde-test-results:artifacts/test");
		context.Executor.TimeoutUnit = TimeSpan.FromSeconds(1);

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Failure, outcome);
		Assert.IsTrue(context.Logger.Lines.Exists(line => line.Contains("Script timed out after", StringComparison.Ordinal)));
		Assert.IsTrue(File.Exists(Path.Join(context.Materializer.SyncDir.FullName, "cleanup-marker")));
		CollectionAssert.AreEqual(new[] { "horde-test-results" }, context.Rpc.CreateArtifactRequests.Select(x => x.Type).ToArray());
	}

	[TestMethod]
	public async Task CancelKillsTreeAndRunsCleanupAsync()
	{
		AssertLinux();
		await using (TestContext context = new("printf 'touch \"$(dirname \"$0\")/marker\"\\n' > \"$UE_HORDE_LEASE_CLEANUP\"; sleep 300 & echo $! > child.pid; wait"))
		{
			using CancellationTokenSource cancellationSource = new();
			Task<JobStepOutcome> runTask = context.RunAsync(cancellationSource.Token);
			string childFile = Path.Join(context.Materializer.SyncDir.FullName, "child.pid");
			await WaitForFileAsync(childFile, TimeSpan.FromSeconds(5));
			string childPid = (await File.ReadAllTextAsync(childFile)).Trim();

			await cancellationSource.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => runTask);
			await WaitForProcessExitAsync(childPid, TimeSpan.FromSeconds(5));
			await context.FinalizeAsync();
			Assert.IsTrue(File.Exists(Path.Join(context.Materializer.SyncDir.FullName, "marker")));
		}
	}

	[TestMethod]
	public async Task ArtifactsUploadedAsync()
	{
		AssertLinux();
		await using TestContext context = new("mkdir -p artifacts/test artifacts/agent/a; touch artifacts/test/x.trx artifacts/agent/a/b.txt", "-Artifact=horde-test-results:artifacts/test", "-Artifact=horde-agent-package:artifacts/agent", "-Artifact=missing:artifacts/missing");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		CollectionAssert.AreEqual(new[] { "horde-test-results", "horde-agent-package" }, context.Rpc.CreateArtifactRequests.Select(x => x.Type).ToArray());
		CollectionAssert.AreEqual(new[] { "x.trx", "b.txt" }, await GetArtifactNamesAsync(context));
		Assert.IsTrue(context.Logger.Lines.Exists(line => line.Contains("No files for artifact 'missing'", StringComparison.Ordinal) && line.Contains("does not exist", StringComparison.Ordinal)));
	}

	[TestMethod]
	[DataRow("no-separator")]
	[DataRow(":artifacts/test")]
	[DataRow("horde-test-results:")]
	public async Task InvalidArtifactArgumentIsIgnoredAsync(string artifact)
	{
		AssertLinux();
		await using TestContext context = new("mkdir -p artifacts/test; touch artifacts/test/x.trx", $"-Artifact={artifact}");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		Assert.AreEqual(0, context.Rpc.CreateArtifactRequests.Count);
		Assert.IsTrue(context.Logger.Lines.Exists(line => line.Contains($"Ignoring invalid artifact argument '{artifact}'", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task EmptyArtifactDirectoryIsIgnoredAsync()
	{
		AssertLinux();
		await using TestContext context = new("mkdir -p artifacts/empty", "-Artifact=empty:artifacts/empty");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		Assert.AreEqual(0, context.Rpc.CreateArtifactRequests.Count);
		Assert.IsTrue(context.Logger.Lines.Exists(line => line.Contains("No files for artifact 'empty' in ", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task ArtifactSymlinksAreSkippedAsync()
	{
		AssertLinux();
		string outsideDir = CreateOutsideDirectory();
		try
		{
			await File.WriteAllTextAsync(Path.Join(outsideDir, "secret.txt"), "secret");
			await using TestContext context = new("exit 0", "-Artifact=horde-test-results:artifacts/test");
			string artifactDir = Path.Join(context.Materializer.SyncDir.FullName, "artifacts", "test");
			Directory.CreateDirectory(artifactDir);
			await File.WriteAllTextAsync(Path.Join(artifactDir, "x.trx"), "result");
			File.CreateSymbolicLink(Path.Join(artifactDir, "link.txt"), Path.Join(outsideDir, "secret.txt"));
			Directory.CreateSymbolicLink(Path.Join(artifactDir, "linkdir"), outsideDir);

			JobStepOutcome outcome = await context.RunAsync();

			Assert.AreEqual(JobStepOutcome.Success, outcome);
			CollectionAssert.AreEqual(new[] { "x.trx" }, await GetArtifactNamesAsync(context));
		}
		finally
		{
			Directory.Delete(outsideDir, true);
		}
	}

	[TestMethod]
	public void FactoryNameIsScript()
	{
		ScriptExecutorFactory factory = new(Array.Empty<IWorkspaceMaterializerFactory>(), s_tracer, NullLoggerFactory.Instance);

		Assert.AreEqual("Script", factory.Name);
	}

	[TestMethod]
	public async Task FactoryCreatesScriptExecutorOnWorkspaceAsync()
	{
		using FakeMaterializer materializer = new();
		RecordingMaterializerFactory materializerFactory = new(materializer);
		ScriptExecutorFactory factory = new(new[] { materializerFactory }, s_tracer, NullLoggerFactory.Instance);
		JobExecutorOptions options = CreateOptions(new FakeHordeClient(new RecordingJobRpcClient()), materializer.SyncDir, new RpcJobContainerOptions());

		using JobExecutor executor = await factory.CreateExecutorAsync(new RpcAgentWorkspace(), null, options, CancellationToken.None);

		Assert.IsInstanceOfType<ScriptExecutor>(executor);
		CollectionAssert.AreEqual(new[] { ("Lore", false) }, materializerFactory.Requests);
	}

	[TestMethod]
	public async Task FactoryWithoutMaterializerFailsAsync()
	{
		ScriptExecutorFactory factory = new(new[] { new RecordingMaterializerFactory(null) }, s_tracer, NullLoggerFactory.Instance);
		JobExecutorOptions options = CreateOptions(new FakeHordeClient(new RecordingJobRpcClient()), new DirectoryReference(Path.GetTempPath()), new RpcJobContainerOptions());

		await Assert.ThrowsAsync<ArgumentException>(() => factory.CreateExecutorAsync(new RpcAgentWorkspace(), null, options, CancellationToken.None));
	}

	[TestMethod]
	public async Task ArtifactOutsideWorkspaceIsIgnoredAsync()
	{
		AssertLinux();
		await using TestContext context = new("exit 0", "-Artifact=escape:..");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		Assert.AreEqual(0, context.Rpc.CreateArtifactRequests.Count);
		Assert.IsTrue(context.Logger.Lines.Exists(line => line.Contains("is outside the workspace", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task FullLoopReportsOneStepAsync()
	{
		AssertLinux();
		await using TestContext context = new("exit 0");
		context.Rpc.BeginStepResponses.Enqueue(new RpcBeginStepResponse { Name = "Setup Build", StepId = new JobStepId(1).ToString(), LogId = "65bd0655591b5d5d7d047b00" });
		context.Rpc.BatchResponse.Arguments.Add("-Script=build.sh");

		await context.Executor.ExecuteAsync(context.Logger, CancellationToken.None);

		Assert.AreEqual(1, context.Rpc.UpdateStepRequests.Count);
		Assert.AreEqual(new JobStepId(1).ToString(), context.Rpc.UpdateStepRequests[0].StepId);
		Assert.AreEqual((int)JobStepOutcome.Success, context.Rpc.UpdateStepRequests[0].Outcome);
		Assert.AreEqual(0, context.Rpc.UpdateGraphRequests.Count);
	}

	[TestMethod]
	public async Task SetupScriptCanAddStepsAsync()
	{
		AssertLinux();
		const string Graph = """{"Groups":[{"Types":["Linux"],"Nodes":[{"Name":"Compile"}]}],"Aggregates":[{"Name":"CI","Nodes":["Compile"]}]}""";
		await using TestContext context = new($"mkdir -p \"$(dirname \"$UE_HORDE_GRAPH_UPDATE\")\"; printf '%s' '{Graph}' > \"$UE_HORDE_GRAPH_UPDATE\"");

		JobStepOutcome outcome = await context.RunAsync();

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		Assert.AreEqual(1, context.Rpc.UpdateGraphRequests.Count);
		RpcUpdateGraphRequest request = context.Rpc.UpdateGraphRequests[0];
		CollectionAssert.AreEqual(new[] { "Compile" }, request.Groups.SelectMany(x => x.Nodes).Select(x => x.Name).ToArray());
		CollectionAssert.AreEqual(new[] { "CI" }, request.Aggregates.Select(x => x.Name).ToArray());
	}

	[TestMethod]
	public async Task AddedStepRunsScriptWithItsNameAsync()
	{
		AssertLinux();
		await using TestContext context = new("printf '%s\\n' \"$UE_HORDE_STEPNAME\" > step.txt");

		JobStepOutcome outcome = await context.RunStepAsync("Compile", new Dictionary<string, string> { ["UE_HORDE_STEPNAME"] = "Compile" });

		Assert.AreEqual(JobStepOutcome.Success, outcome);
		Assert.AreEqual("Compile", (await File.ReadAllTextAsync(Path.Join(context.Materializer.SyncDir.FullName, "step.txt"))).Trim());
	}

	private static async Task<string[]> GetArtifactNamesAsync(TestContext context)
	{
		List<string> names = new();
		foreach (RpcCreateJobArtifactRequestV2 request in context.Rpc.CreateArtifactRequests)
		{
			IHashedBlobRef<DirectoryNode> root = await context.HordeClient.StorageNamespace.ReadRefAsync<DirectoryNode>(new RefName(request.Name));
			await AddFileNamesAsync(await root.ReadBlobAsync(), names);
		}
		return names.ToArray();
	}

	private static async Task AddFileNamesAsync(DirectoryNode node, List<string> names)
	{
		names.AddRange(node.Files.Select(x => x.Name));
		foreach (DirectoryEntry directory in node.Directories)
		{
			await AddFileNamesAsync(await directory.Handle.ReadBlobAsync(), names);
		}
	}

	private static string CreateOutsideDirectory()
	{
		string directory = Path.Join(Path.GetTempPath(), $"horde-script-outside-{Guid.NewGuid():N}");
		Directory.CreateDirectory(directory);
		return directory;
	}

	private static async Task WaitForFileAsync(string fileName, TimeSpan timeout)
	{
		Stopwatch stopwatch = Stopwatch.StartNew();
		while (!File.Exists(fileName) && stopwatch.Elapsed < timeout)
		{
			await Task.Delay(50);
		}
		Assert.IsTrue(File.Exists(fileName), $"Timed out waiting for {fileName}");
	}

	private static async Task WaitForProcessExitAsync(string processId, TimeSpan timeout)
	{
		Stopwatch stopwatch = Stopwatch.StartNew();
		while (IsProcessRunning(processId) && stopwatch.Elapsed < timeout)
		{
			await Task.Delay(50);
		}
		Assert.IsFalse(IsProcessRunning(processId), $"Process {processId} is still running");
	}

	private static bool IsProcessRunning(string processId)
	{
		try
		{
			// A killed process stays in /proc as a zombie until it is reaped. The state follows the ')' that ends the command name.
			string stat = File.ReadAllText(Path.Join("/proc", processId, "stat"));
			char state = stat[stat.LastIndexOf(')') + 2];
			return state != 'Z' && state != 'X';
		}
		catch (IOException)
		{
			return false;
		}
	}

	private static void AssertLinux()
	{
		if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
		{
			Assert.Inconclusive("Script executor tests require Linux.");
		}
	}

	private sealed class TestContext : IAsyncDisposable
	{
		public FakeMaterializer Materializer { get; } = new();
		public ListLogger Logger { get; } = new();
		public RecordingJobRpcClient Rpc { get; }
		public FakeHordeClient HordeClient { get; }
		public InspectableScriptExecutor Executor { get; }
		public RpcBeginBatchResponse Batch { get; }

		public TestContext(string script, params string[] arguments)
			: this(new RpcJobContainerOptions(), script, arguments)
		{
		}

		public TestContext(RpcJobContainerOptions container, string script, params string[] arguments)
		{
			File.WriteAllText(Path.Join(Materializer.SyncDir.FullName, "build.sh"), script);
			Rpc = new RecordingJobRpcClient();
			HordeClient = new FakeHordeClient(Rpc);
			// FinalizeAsync terminates every process whose image is under the working dir, so it must not be shared with other processes
			Executor = new InspectableScriptExecutor(CreateOptions(HordeClient, Materializer.SyncDir, container), Materializer, s_tracer, NullLogger.Instance);
			Batch = new RpcBeginBatchResponse { Change = 7, CommitId = new string('a', 64) };
			Batch.Arguments.Add("-Script=build.sh");
			Batch.Arguments.Add(arguments);
		}

		public Task InitializeAsync()
			=> Executor.InitializeAsync(Batch, Logger, CancellationToken.None);

		public Task<JobStepOutcome> RunAsync(CancellationToken cancellationToken = default)
			=> RunStepAsync("Setup Build", null, cancellationToken);

		public async Task<JobStepOutcome> RunStepAsync(string stepName, IReadOnlyDictionary<string, string>? envVars = null, CancellationToken cancellationToken = default)
		{
			await Executor.InitializeAsync(Batch, Logger, cancellationToken);
			return await Executor.RunAsync(new JobStepInfo(new JobStepId(1), LogId.Parse("65bd0655591b5d5d7d047b00"), stepName,
				new Dictionary<string, string>(), new Dictionary<string, string>(), envVars ?? new Dictionary<string, string>(), true,
				Array.Empty<string>(), Array.Empty<string>(), Array.Empty<string>(), new List<int>(), Array.Empty<RpcCreateGraphArtifactRequest>()), Logger, cancellationToken);
		}

		public Task FinalizeAsync()
			=> Executor.FinalizeAsync(Logger, CancellationToken.None);

		public async ValueTask DisposeAsync()
		{
			await FinalizeAsync();
			Executor.Dispose();
		}
	}

	private static JobExecutorOptions CreateOptions(IHordeClient hordeClient, DirectoryReference workingDir, RpcJobContainerOptions container)
		=> new(hordeClient, workingDir, null,
			JobId.Parse("65bd0655591b5d5d7d047b58"), new JobStepBatchId(0x1234), default, default,
			LogId.Parse("65bd0655591b5d5d7d047b00"), new RpcJobOptions { Executor = "Script", Container = container });

	private sealed class InspectableScriptExecutor : ScriptExecutor
	{
		public TimeSpan? ParsedTimeout => Timeout;

		public InspectableScriptExecutor(JobExecutorOptions options, IWorkspaceMaterializer workspace, Tracer tracer, Microsoft.Extensions.Logging.ILogger logger)
			: base(options, workspace, tracer, logger, trackStepInputs: true)
		{
		}
	}

	private sealed class RecordingMaterializerFactory : IWorkspaceMaterializerFactory
	{
		private readonly IWorkspaceMaterializer? _materializer;

		public List<(string Name, bool ForAutoSdk)> Requests { get; } = new();

		public RecordingMaterializerFactory(IWorkspaceMaterializer? materializer)
		{
			_materializer = materializer;
		}

		public Task<IWorkspaceMaterializer?> CreateMaterializerAsync(string name, RpcAgentWorkspace workspaceInfo, DirectoryReference workingDir, bool forAutoSdk = false, CancellationToken cancellationToken = default)
		{
			Requests.Add((name, forAutoSdk));
			return Task.FromResult(_materializer);
		}
	}
}
