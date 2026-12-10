// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using HordeCommon.Rpc.Messages;
using JobDriver.Execution;
using LoreDriver.Execution;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;

namespace LoreDriver.Tests.Execution
{
	/// <summary>
	/// Machine facts for the SWFS preflight, set per test
	/// </summary>
	internal sealed class FakeVfsHost : ILoreVfsHost
	{
		public bool IsWindowsX64 { get; set; } = true;
		public Dictionary<string, string> Environment { get; } = new Dictionary<string, string>();
		public HashSet<string> ExistingFiles { get; } = new HashSet<string>();
		public EpicVfsDriverState DriverState { get; set; } = EpicVfsDriverState.Running;
		public LoreServiceStatusResult StatusResult { get; set; } = Running("C:/Lore/lore.exe", 0);
		public int StatusQueries { get; private set; }

		public static LoreServiceStatusResult Running(string binaryPath, int mountCount, params LoreServiceMessage[] messages)
			=> new LoreServiceStatusResult(new LoreServiceStatus(true, binaryPath, 60_000, mountCount, messages), 0, false);

		public Dictionary<string, string?> Versions { get; } = new Dictionary<string, string?>();
		public string? DefaultVersion { get; set; } = "lore 0.13.1-nightly+2214_3934";

		public Task<string?> GetVersionAsync(string loreExecutable, TimeSpan timeout, CancellationToken cancellationToken)
			=> Task.FromResult(Versions.TryGetValue(loreExecutable, out string? version) ? version : DefaultVersion);

		public string? GetEnvironmentVariable(string name) => Environment.TryGetValue(name, out string? value) ? value : null;
		public bool FileExists(string path) => ExistingFiles.Contains(path);
		public EpicVfsDriverState GetDriverState() => DriverState;

		public Task<LoreServiceStatusResult> GetServiceStatusAsync(string loreExecutable, TimeSpan timeout, CancellationToken cancellationToken)
		{
			StatusQueries++;
			return Task.FromResult(StatusResult);
		}
	}

	/// <summary>
	/// Logger that keeps every line, to assert on what an operator would read
	/// </summary>
	internal sealed class LevelLogger : ILogger
	{
		public List<(LogLevel Level, string Message)> Lines { get; } = new List<(LogLevel, string)>();

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;

		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			lock (Lines)
			{
				Lines.Add((logLevel, formatter(state, exception)));
			}
		}

		public bool Contains(LogLevel level, string text) => Lines.Any(x => x.Level == level && x.Message.Contains(text, StringComparison.Ordinal));
	}

	[TestClass]
	public class LoreVfsPreflightTests
	{
		const string ServiceBinary = "C:/Lore/lore.exe";

		static (LoreVfsPreflight Preflight, FakeVfsHost Host) Create()
		{
			FakeVfsHost host = new FakeVfsHost();
			host.ExistingFiles.Add(ServiceBinary);
			return (new LoreVfsPreflight(host), host);
		}

		static Task<LoreVfsDecision> EvaluateAsync(LoreVfsPreflight preflight, string? value)
			=> preflight.EvaluateAsync(value, "staged-lore", NullLogger.Instance, CancellationToken.None);

		#region Parsing

		[TestMethod]
		[DataRow(null, LoreVfsMode.None)]
		[DataRow("", LoreVfsMode.None)]
		[DataRow("none", LoreVfsMode.None)]
		[DataRow("NONE", LoreVfsMode.None)]
		[DataRow("swfs", LoreVfsMode.Swfs)]
		[DataRow(" SWFS ", LoreVfsMode.Swfs)]
		public void TryParseMode_AcceptsSupportedValues(string? value, LoreVfsMode expected)
		{
			Assert.IsTrue(LoreVfsPreflight.TryParseMode(value, out LoreVfsMode mode));
			Assert.AreEqual(expected, mode);
		}

		[TestMethod]
		[DataRow("default")]
		[DataRow("fuse")]
		[DataRow("swfs-readonly")]
		public void TryParseMode_RejectsOtherValues(string value)
		{
			// "default" is FUSE on Linux and a plain clone on macOS, so it never means SWFS on a mixed pool
			Assert.IsFalse(LoreVfsPreflight.TryParseMode(value, out LoreVfsMode mode));
			Assert.AreEqual(LoreVfsMode.None, mode);
		}

		[TestMethod]
		[DataRow("0", true)]
		[DataRow("false", true)]
		[DataRow("No", true)]
		[DataRow(" OFF ", true)]
		[DataRow("1", false)]
		[DataRow("true", false)]
		[DataRow("", false)]
		[DataRow(null, false)]
		public void IsOff_MatchesLoreSwitchWords(string? value, bool expected)
		{
			Assert.AreEqual(expected, LoreVfsPreflight.IsOff(value));
		}

		[TestMethod]
		public void ParseServiceStatus_NotRunning()
		{
			// Verbatim output of 'lore service status --json' (0.13.1-nightly) with no service running
			string[] lines =
			[
				"{\"tagName\":\"serviceStatus\",\"data\":{\"running\":0,\"binaryPath\":\"\",\"uptimeMs\":0,\"connectionCount\":0,\"swfsMountCount\":0}}",
				"{\"tagName\":\"complete\",\"data\":{\"status\":0,\"error\":{\"errorCode\":0,\"message\":\"\",\"traceLocations\":[]}}}",
			];

			LoreServiceStatus? status = LoreVfsPreflight.ParseServiceStatus(lines);

			Assert.IsNotNull(status);
			Assert.IsFalse(status.Running);
			Assert.AreEqual(0, status.MountCount);
		}

		[TestMethod]
		public void ParseServiceStatus_RunningWithMessagesAndNoise()
		{
			string[] lines =
			[
				"some plain text the CLI printed",
				"{\"tagName\":\"serviceStatus\",\"data\":{\"running\":1,\"binaryPath\":\"C:\\\\Lore\\\\lore.exe\",\"uptimeMs\":1234,\"connectionCount\":2,\"swfsMountCount\":3}}",
				"{\"tagName\":\"serviceMessage\",\"data\":{\"level\":\"error\",\"message\":\"SWFS served a read it could not complete as zeros\"}}",
				"{\"tagName\":\"serviceMessage\",\"data\":{\"level\":\"info\",\"message\":\"mounted\"}}",
				"{not json",
			];

			LoreServiceStatus? status = LoreVfsPreflight.ParseServiceStatus(lines);

			Assert.IsNotNull(status);
			Assert.IsTrue(status.Running);
			Assert.AreEqual(@"C:\Lore\lore.exe", status.BinaryPath);
			Assert.AreEqual(1234, status.UptimeMs);
			Assert.AreEqual(3, status.MountCount);
			Assert.AreEqual(2, status.Messages.Count);
			Assert.IsTrue(status.Messages[0].IsProblem);
			Assert.IsFalse(status.Messages[1].IsProblem);
		}

		[TestMethod]
		public void ParseServiceStatus_NoStatusEvent_ReturnsNull()
		{
			string[] lines =
			[
				"{\"tagName\":\"complete\",\"data\":{\"status\":32}}",
				"garbage",
				"{\"tagName\":\"serviceStatus\",\"data\":\"unexpected shape\"}",
			];

			Assert.IsNull(LoreVfsPreflight.ParseServiceStatus(lines));
		}

		#endregion

		#region Decision table

		[TestMethod]
		public async Task Evaluate_NotRequested_ChecksNothingAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();

			LoreVfsDecision decision = await EvaluateAsync(preflight, null);

			Assert.AreEqual(LoreVfsReason.NotRequested, decision.Reason);
			Assert.AreEqual(LoreVfsMode.None, decision.Effective);
			Assert.IsFalse(decision.IsFallback);
			Assert.IsTrue(decision.IsExpected);
			Assert.AreEqual(0, host.StatusQueries);
		}

		[TestMethod]
		public async Task Evaluate_UnknownValue_FallsBackWithWarningAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();

			LoreVfsDecision decision = await EvaluateAsync(preflight, "default");

			Assert.AreEqual(LoreVfsReason.UnknownValue, decision.Reason);
			Assert.AreEqual(LoreVfsMode.None, decision.Effective);
			Assert.IsFalse(decision.IsExpected);
			Assert.IsNotNull(decision.Remediation);
			Assert.AreEqual(0, host.StatusQueries);
		}

		[TestMethod]
		public async Task Evaluate_AgentOptOut_WinsOverWorkspaceAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.Environment[LoreVfsPreflight.OptOutEnvVar] = "0";

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.DisabledOnAgent, decision.Reason);
			Assert.IsTrue(decision.IsFallback);
			Assert.IsTrue(decision.IsExpected);
			Assert.AreEqual(0, host.StatusQueries);
		}

		[TestMethod]
		public async Task Evaluate_NonWindows_IsExpectedFallbackAsync()
		{
			// A mixed pool shares one workspace type; mac and Linux agents must not warn on every job
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.IsWindowsX64 = false;

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.UnsupportedPlatform, decision.Reason);
			Assert.AreEqual(LoreVfsMode.None, decision.Effective);
			Assert.IsTrue(decision.IsExpected);
		}

		[TestMethod]
		public async Task Evaluate_DriverNotInstalled_IsExpectedFallbackAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.DriverState = EpicVfsDriverState.NotInstalled;

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.DriverNotInstalled, decision.Reason);
			Assert.IsTrue(decision.IsExpected);
			Assert.AreEqual(0, host.StatusQueries);
		}

		[TestMethod]
		public async Task Evaluate_DriverStopped_WarnsBeforeTheServiceIsAskedAsync()
		{
			// A mount without a running driver hangs instead of failing, so nothing may reach the service
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.DriverState = EpicVfsDriverState.Stopped;

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.DriverNotRunning, decision.Reason);
			Assert.IsFalse(decision.IsExpected);
			StringAssert.Contains(decision.Remediation, "sc start epicvfs", StringComparison.Ordinal);
			Assert.AreEqual(0, host.StatusQueries);
		}

		[TestMethod]
		public async Task Evaluate_ServiceTimedOut_IsUnresponsiveAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.StatusResult = new LoreServiceStatusResult(null, -1, true);

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.ServiceUnresponsive, decision.Reason);
			Assert.IsFalse(decision.IsExpected);
		}

		[TestMethod]
		public async Task Evaluate_StatusUnreadable_FallsBackAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.StatusResult = new LoreServiceStatusResult(null, 2, false);

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.ServiceStatusUnreadable, decision.Reason);
			StringAssert.Contains(decision.Detail, "exit code 2", StringComparison.Ordinal);
		}

		[TestMethod]
		public async Task Evaluate_ServiceNotRunning_FallsBackAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.StatusResult = new LoreServiceStatusResult(new LoreServiceStatus(false, null, 0, 0, []), 0, false);

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.ServiceNotRunning, decision.Reason);
			Assert.IsFalse(decision.IsExpected);
			StringAssert.Contains(decision.Remediation, "never starts it", StringComparison.Ordinal);
		}

		[TestMethod]
		public async Task Evaluate_ServiceBinaryGone_FallsBackAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.StatusResult = FakeVfsHost.Running("C:/Gone/lore.exe", 0);

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.ServiceBinaryMissing, decision.Reason);
		}

		[TestMethod]
		public async Task Evaluate_AllChecksPass_UsesTheServiceBinaryAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.StatusResult = FakeVfsHost.Running(ServiceBinary, 2);

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.Enabled, decision.Reason);
			Assert.AreEqual(LoreVfsMode.Swfs, decision.Effective);
			Assert.AreEqual(ServiceBinary, decision.ServiceBinaryPath);
			Assert.AreEqual(2, decision.MountCount);
			Assert.IsFalse(decision.IsFallback);
		}

		[TestMethod]
		public async Task Evaluate_ServiceOnAnotherLoreBuild_FallsBackAsync()
		{
			// The service protocol has no handshake: client and service must be the same build
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.StatusResult = FakeVfsHost.Running(ServiceBinary, 0);
			host.Versions[ServiceBinary] = "lore 0.13.0-nightly+2190_3901";

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.VersionMismatch, decision.Reason);
			Assert.AreEqual(LoreVfsMode.None, decision.Effective);
			Assert.IsNull(decision.ServiceBinaryPath, "Nothing is relayed to a service of another build");
			Assert.IsFalse(decision.IsExpected);
			StringAssert.Contains(decision.Detail, "0.13.0-nightly+2190_3901", StringComparison.Ordinal);
		}

		[TestMethod]
		public async Task Evaluate_VersionUnreadable_FallsBackAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.Versions[ServiceBinary] = null;

			LoreVfsDecision decision = await EvaluateAsync(preflight, "swfs");

			Assert.AreEqual(LoreVfsReason.VersionMismatch, decision.Reason);
		}

		[TestMethod]
		public async Task Evaluate_ServiceMessagesReachTheLogAsync()
		{
			(LoreVfsPreflight preflight, FakeVfsHost host) = Create();
			host.StatusResult = FakeVfsHost.Running(ServiceBinary, 0, new LoreServiceMessage("error", "read failed"), new LoreServiceMessage("info", "mounted"));
			LevelLogger logger = new LevelLogger();

			await preflight.EvaluateAsync("swfs", "staged-lore", logger, CancellationToken.None);

			// Reading status drains the service's buffer, so this is the only place they surface
			Assert.IsTrue(logger.Contains(LogLevel.Warning, "read failed"));
			Assert.IsTrue(logger.Contains(LogLevel.Information, "mounted"));
		}

		#endregion
	}

	[TestClass]
	public class LoreMaterializerVfsTests
	{
		private static readonly TracerProvider s_tracerProvider = OpenTelemetry.Sdk.CreateTracerProviderBuilder().Build();
		private static readonly Tracer s_tracer = s_tracerProvider.GetTracer("LoreDriver.Tests");

		static string CreateTempDir()
		{
			string dir = Path.Combine(Path.GetTempPath(), "LoreVfsTests_" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(dir);
			return dir;
		}

		static void DeleteTempDir(string dir)
		{
			if (Directory.Exists(dir))
			{
				Directory.Delete(dir, recursive: true);
			}
		}

		/// <summary>
		/// A stand-in Lore CLI that fails every command it is given with exit code 3
		/// </summary>
		static string CreateFailingCli(string dir)
		{
			string path = Path.Combine(dir, "fake-lore");
			File.WriteAllText(path, "#!/bin/sh\nexit 3\n");
			if (!OperatingSystem.IsWindows())
			{
				File.SetUnixFileMode(path, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
			}
			return path;
		}

		/// <summary>
		/// A stand-in Lore CLI that carries out the commands the driver runs: clone creates the target
		/// directory (with a .lore directory for a files-on-disk clone), 'instance delete' removes the
		/// directory named by --repository, and status succeeds where a .lore directory exists
		/// </summary>
		/// <param name="dir">Directory to write the script into</param>
		/// <param name="name">Script file name</param>
		/// <param name="failServiceLogin">Fail login when it relays to the service</param>
		/// <param name="instanceDeleteExitCode">When set, 'instance delete' exits with this code and removes nothing</param>
		static string CreateWorkingCli(string dir, string name = "working-lore", bool failServiceLogin = false, int? instanceDeleteExitCode = null)
		{
			string path = Path.Combine(dir, name);
			string script = "#!/bin/sh\n"
				+ "case \" $* \" in\n"
				+ "  *\" --version \"*) echo 'lore 0.0.0-stand-in'; exit 0 ;;\n"
				+ "  *\" login \"*) " + (failServiceLogin ? "[ \"$LORE_USE_SERVICE\" = 1 ] && exit 1; " : "")
					// Through the service the token must arrive in LORE_TOKEN, never as an argument
					+ "if [ \"$LORE_USE_SERVICE\" = 1 ]; then [ -n \"$LORE_TOKEN\" ] || exit 6; case \" $* \" in *\" --token \"*) exit 7 ;; esac; fi; exit 0 ;;\n"
				+ "  *\" instance delete \"*) " + (instanceDeleteExitCode is int deleteExitCode ? $"exit {deleteExitCode} ;;\n" : "while [ $# -gt 0 ]; do [ \"$1\" = --repository ] && rm -rf \"$2\"; shift; done; exit 0 ;;\n")
				+ "  *\" clone \"*) case \" $* \" in *\" --vfs swfs \"*) mkdir -p \"$4\" && echo mounted > \"$4/file.txt\" ;; *) mkdir -p \"$4/.lore\" ;; esac; exit 0 ;;\n"
				+ "  *\" status \"*) [ -d .lore ] && exit 0; exit 89 ;;\n"
				+ "  *) exit 0 ;;\n"
				+ "esac\n";
			File.WriteAllText(path, script);
			if (!OperatingSystem.IsWindows())
			{
				File.SetUnixFileMode(path, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
			}
			return path;
		}

		static LoreMaterializer CreateMaterializer(string dirPath, string identifier, string? vfs, string? loreExecutablePath, ILogger logger, LoreVfsPreflight preflight, bool withCredentials = false)
		{
			RpcAgentWorkspace workspace = new RpcAgentWorkspace { Identifier = identifier, Stream = "/Test/Main", RevisionHash = "main@1" };
			if (withCredentials)
			{
				workspace.ServerAndPort = "https://lore.example.com:443";
				workspace.Ticket = "test-api-key";
			}
			LoreMaterializerOptions options = new LoreMaterializerOptions(dirPath, workspace, loreExecutablePath: loreExecutablePath, repository: "Repo") with { Vfs = vfs };
			return new LoreMaterializer(options, s_tracer, logger, preflight);
		}

		[TestMethod]
		public void FromMethodString_ReadsVfs()
		{
			RpcAgentWorkspace workspace = new RpcAgentWorkspace { Method = "name=Lore&vfs=swfs&useSharedStore=true" };

			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			Assert.AreEqual("swfs", options.Vfs);
			Assert.IsTrue(options.UseSharedStore);
		}

		[TestMethod]
		public void FromMethodString_NoVfs_LeavesItUnset()
		{
			RpcAgentWorkspace workspace = new RpcAgentWorkspace { Method = "name=Lore&repository=Repo" };

			Assert.IsNull(LoreMaterializerOptions.FromMethodString("/test", workspace).Vfs);
		}

		[TestMethod]
		public void CliEnvironment_PinsRelayingAndKeepsTheRest()
		{
			// A non-null environment replaces the child's whole block, so the rest must be carried over
			Dictionary<string, string> swfs = LoreMaterializer.GetCliEnvironment(new LoreMaterializer.LoreCli("lore", UseService: true));
			Dictionary<string, string> plain = LoreMaterializer.GetCliEnvironment(new LoreMaterializer.LoreCli("lore", UseService: false));

			Assert.AreEqual("1", swfs["LORE_USE_SERVICE"]);
			Assert.AreEqual("0", plain["LORE_USE_SERVICE"]);
			Assert.IsTrue(plain.ContainsKey("PATH") || plain.ContainsKey("Path"), "The driver's own environment must be kept");
		}

		[TestMethod]
		public void SyncDir_DefaultsToTheFilesOnDiskDirectory()
		{
			using LoreMaterializer materializer = CreateMaterializer("/test", "ws", "swfs", null, NullLogger.Instance, new LoreVfsPreflight(new FakeVfsHost()));

			Assert.AreEqual(LoreMaterializer.PlainSyncDirName, materializer.SyncDir.GetDirectoryName());
			Assert.AreEqual(LoreVfsMode.None, materializer.Mode);
		}

		[TestMethod]
		public void RecordsSwfsInstance_ReadsTheMarkerQuietly()
		{
			string dir = CreateTempDir();
			try
			{
				DirectoryReference metadataDir = new DirectoryReference(dir);
				string stateFile = Path.Combine(dir, "State.json");

				Assert.IsFalse(LoreMaterializer.RecordsSwfsInstance(metadataDir), "No state file");

				// State written by a driver without SWFS support has no marker
				File.WriteAllText(stateFile, "{\"Version\":4,\"Status\":0,\"Identifier\":\"ws\",\"Stream\":\"/Test/Main\",\"Changelist\":1,\"ShelvedChangelist\":0,\"DirtyFiles\":[],\"ViewHash\":\"\"}");
				Assert.IsFalse(LoreMaterializer.RecordsSwfsInstance(metadataDir), "Older state");

				File.WriteAllText(stateFile, "{\"Version\":4,\"Status\":1,\"SwfsInstance\":true}");
				Assert.IsTrue(LoreMaterializer.RecordsSwfsInstance(metadataDir), "Marker set");

				File.WriteAllText(stateFile, "not json at all");
				Assert.IsFalse(LoreMaterializer.RecordsSwfsInstance(metadataDir), "Unreadable state, such as another materializer's");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_NonWindows_FallsBackWithoutTouchingSwfsAsync()
		{
			string dir = CreateTempDir();
			try
			{
				FakeVfsHost host = new FakeVfsHost { IsWindowsX64 = false };
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", Path.Combine(dir, "no-such-lore"), logger, new LoreVfsPreflight(host));

				// Without a usable CLI the files-on-disk clone cannot start, after the decision is made and logged
				await Assert.ThrowsAsync<System.ComponentModel.Win32Exception>(() => materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None));

				Assert.AreEqual(LoreVfsMode.None, materializer.Mode);
				Assert.AreEqual(LoreMaterializer.PlainSyncDirName, materializer.SyncDir.GetDirectoryName());
				Assert.IsTrue(logger.Contains(LogLevel.Information, "reason=UnsupportedPlatform"), "Expected outcome logs at Information");
				Assert.IsFalse(logger.Lines.Any(x => x.Level == LogLevel.Warning && x.Message.Contains("Lore VFS:", StringComparison.Ordinal)), "No warning for an expected outcome");
				Assert.AreEqual(0, host.StatusQueries);
				Assert.IsFalse(Directory.Exists(Path.Combine(dir, "ws", LoreMaterializer.VfsSyncDirName)));
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_WorkspaceWithView_FallsBackWithoutAskingTheServiceAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				string cli = CreateWorkingCli(dir);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, 0) };
				host.ExistingFiles.Add(cli);
				LevelLogger logger = new LevelLogger();
				RpcAgentWorkspace workspace = new RpcAgentWorkspace { Identifier = "ws", Stream = "/Test/Main", RevisionHash = "main@1" };
				workspace.View.Add("Engine/Platforms/...");
				LoreMaterializerOptions options = new LoreMaterializerOptions(dir, workspace, loreExecutablePath: cli, repository: "Repo") with { Vfs = "swfs" };
				using LoreMaterializer materializer = new LoreMaterializer(options, s_tracer, logger, new LoreVfsPreflight(host));

				await materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None);

				Assert.AreEqual(LoreVfsMode.None, materializer.Mode);
				Assert.IsTrue(logger.Contains(LogLevel.Information, "reason=ViewNotSupported"), "Expected for a workspace type with a view, so Information");
				Assert.AreEqual(0, host.StatusQueries, "Decided before any service query");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_MountLimitReached_FallsBackToFilesOnDiskAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				string cli = CreateFailingCli(dir);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, LoreVfsPreflight.MountLimit) };
				host.ExistingFiles.Add(cli);
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, new LoreVfsPreflight(host));

				// The files-on-disk clone fails too (the stand-in CLI fails everything), which is what surfaces here
				WorkspaceMaterializationException ex = await Assert.ThrowsExactlyAsync<WorkspaceMaterializationException>(() => materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None));
				StringAssert.Contains(ex.Message, "Lore clone failed with exit code 3", StringComparison.Ordinal);

				Assert.IsTrue(logger.Contains(LogLevel.Warning, "reason=MountLimitReached"), "Fallback logs at Warning with its reason");
				Assert.AreEqual(LoreVfsMode.None, materializer.Mode);
				Assert.IsFalse(logger.Lines.Any(x => x.Message.Contains("--vfs swfs", StringComparison.Ordinal)), "No SWFS clone is attempted past the mount limit");
				LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(CancellationToken.None);
				Assert.IsNull(state?.SwfsInstance, "No instance was created, so none is recorded");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_SwfsCloneFails_FallsBackInTheSameLeaseAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				string cli = CreateFailingCli(dir);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, 0) };
				host.ExistingFiles.Add(cli);
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, new LoreVfsPreflight(host));

				await Assert.ThrowsExactlyAsync<WorkspaceMaterializationException>(() => materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None));

				Assert.IsTrue(logger.Lines.Any(x => x.Message.Contains("--vfs swfs", StringComparison.Ordinal) && x.Message.Contains("through the Lore service", StringComparison.Ordinal)), "The SWFS clone ran through the service");
				Assert.IsTrue(logger.Contains(LogLevel.Warning, "reason=CloneFailed (exit code 3)"), "Clone failure falls back with its reason");
				Assert.AreEqual(1, logger.Lines.Count(x => x.Message.StartsWith("Lore VFS:", StringComparison.Ordinal)), "One decision line per sync");
				Assert.IsTrue(logger.Lines.Any(x => x.Message.Contains("repository clone", StringComparison.Ordinal) && !x.Message.Contains("--vfs", StringComparison.Ordinal)), "Then a files-on-disk clone in the same lease");
				Assert.AreEqual(LoreVfsMode.None, materializer.Mode);

				LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(CancellationToken.None);
				Assert.IsNull(state?.SwfsInstance, "The failed clone created nothing, so nothing stays recorded");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_StaleInstanceWithoutService_IsKeptAndReportedAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				// A workspace that dropped vfs=swfs while its SWFS instance is still recorded
				string metadataDir = Path.Combine(dir, "ws");
				string vfsDir = Path.Combine(metadataDir, LoreMaterializer.VfsSyncDirName);
				Directory.CreateDirectory(vfsDir);
				await File.WriteAllTextAsync(Path.Combine(vfsDir, "file.txt"), "mounted content");
				await File.WriteAllTextAsync(Path.Combine(metadataDir, "State.json"), "{\"Version\":4,\"Status\":0,\"Identifier\":\"ws\",\"Stream\":\"/Test/Main\",\"Changelist\":1,\"ShelvedChangelist\":0,\"DirtyFiles\":[],\"ViewHash\":\"\",\"SwfsInstance\":true}");

				string cli = CreateFailingCli(dir);
				FakeVfsHost host = new FakeVfsHost { StatusResult = new LoreServiceStatusResult(new LoreServiceStatus(false, null, 0, 0, []), 0, false) };
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", null, cli, logger, new LoreVfsPreflight(host));

				await Assert.ThrowsExactlyAsync<WorkspaceMaterializationException>(() => materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None));

				Assert.IsTrue(logger.Contains(LogLevel.Warning, "still holds an SWFS instance"), "The stranded instance is reported");
				Assert.IsTrue(File.Exists(Path.Combine(vfsDir, "file.txt")), "The SWFS directory is never deleted from disk");
				LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(CancellationToken.None);
				Assert.AreEqual(true, state?.SwfsInstance, "The marker survives so a later lease can release it");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		[DataRow("C:/Plain/Path", "C:/Plain/Path")]
		[DataRow("D:\\Lore Store", "\"D:\\Lore Store\"")]
		[DataRow("D:\\Lore Store\\", "\"D:\\Lore Store\\\\\"")]
		[DataRow("D:\\Lore Store\\\\", "\"D:\\Lore Store\\\\\\\\\"")]
		[DataRow("", "\"\"")]
		public void QuoteArgument_KeepsTrailingBackslashOutsideTheQuote(string argument, string expected)
		{
			// A trailing backslash inside quotes would escape the closing quote and swallow the next argument
			Assert.AreEqual(expected, LoreMaterializer.QuoteArgument(argument));
		}

		[TestMethod]
		public void RelayEnvironment_NamesAServiceThatCannotStart()
		{
			// A relayed command whose service is gone starts one from the named executable, inside this
			// process's job object; naming one that does not exist makes it fail instead
			Dictionary<string, string> environment = LoreMaterializer.GetCliEnvironment(new LoreMaterializer.LoreCli("lore", UseService: true));

			Assert.AreEqual("1", environment["LORE_USE_SERVICE"]);
			Assert.IsFalse(String.IsNullOrWhiteSpace(environment["LORE_SERVICE_EXECUTABLE"]), "A blank value defers to the config, which may name a real executable");
			Assert.IsFalse(File.Exists(environment["LORE_SERVICE_EXECUTABLE"]));
			Assert.IsFalse(LoreMaterializer.GetCliEnvironment(new LoreMaterializer.LoreCli("lore", UseService: false)).ContainsKey("LORE_SERVICE_EXECUTABLE"));
		}

		[TestMethod]
		public async Task Lifecycle_AcrossLeasesAndModesAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				string cli = CreateWorkingCli(dir);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, 0) };
				host.ExistingFiles.Add(cli);
				LoreVfsPreflight preflight = new LoreVfsPreflight(host);
				string metadataDir = Path.Combine(dir, "ws");
				string vfsDir = Path.Combine(metadataDir, LoreMaterializer.VfsSyncDirName);
				string plainDir = Path.Combine(metadataDir, LoreMaterializer.PlainSyncDirName);
				string guardFile = Path.Combine(metadataDir, IOrphanedWorkspaceHandler.GuardFileName);

				// Lease 1: SWFS
				LevelLogger logger = new LevelLogger();
				using (LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, preflight))
				{
					await materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None);

					Assert.AreEqual(LoreVfsMode.Swfs, materializer.Mode);
					Assert.AreEqual(vfsDir, materializer.SyncDir.FullName);
					Assert.AreEqual("swfs", materializer.EnvironmentVariables["LORE_VFS"], "Job steps are told the workspace is an SWFS mount");
					Assert.IsFalse(materializer.EnvironmentVariables.ContainsKey("LORE_USE_SERVICE"), "Steps are not made to relay every lore command");
					Assert.IsTrue(logger.Contains(LogLevel.Information, "reason=Enabled"));
					Assert.AreEqual(1, logger.Lines.Count(x => x.Message.StartsWith("Lore VFS:", StringComparison.Ordinal)), "One decision line per sync");

					LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(CancellationToken.None);
					Assert.AreEqual(LoreMaterializer.TransactionStatus.Clean, state?.Status);
					Assert.AreEqual(true, state?.SwfsInstance);
					Assert.AreEqual("swfs", state?.Vfs);
					Assert.IsTrue(File.Exists(guardFile), "The guard file protects the instance whichever driver conforms");
				}

				// Lease 2: SWFS again replaces the instance
				logger = new LevelLogger();
				using (LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, preflight))
				{
					await materializer.SyncAsync(2, 0, new SyncOptions(), CancellationToken.None);
					Assert.IsTrue(logger.Contains(LogLevel.Information, "Released SWFS instance"), "The previous instance is released first");
					Assert.IsTrue(logger.Contains(LogLevel.Information, "Created SWFS instance"));
				}

				// Lease 3: the workspace type drops vfs; the instance is released through the service
				logger = new LevelLogger();
				using (LoreMaterializer materializer = CreateMaterializer(dir, "ws", null, cli, logger, preflight))
				{
					await materializer.SyncAsync(3, 0, new SyncOptions(), CancellationToken.None);

					Assert.AreEqual(LoreVfsMode.None, materializer.Mode);
					Assert.AreEqual(plainDir, materializer.SyncDir.FullName);
					Assert.IsFalse(Directory.Exists(vfsDir), "Released, not left behind");
					Assert.IsFalse(File.Exists(guardFile));
					Assert.IsFalse(materializer.EnvironmentVariables.ContainsKey("LORE_VFS"));

					LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(CancellationToken.None);
					Assert.IsNull(state?.SwfsInstance);
					Assert.IsNull(state?.Vfs);
					Assert.IsFalse((await File.ReadAllTextAsync(Path.Combine(metadataDir, "State.json"))).Contains("Swfs", StringComparison.Ordinal), "State with no SWFS instance keeps the shape older drivers wrote");
				}

				// Lease 4: SWFS again; the files-on-disk workspace is removed to reclaim disk
				using (LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, new LevelLogger(), preflight))
				{
					await materializer.SyncAsync(4, 0, new SyncOptions(), CancellationToken.None);
					Assert.AreEqual(LoreVfsMode.Swfs, materializer.Mode);
					Assert.IsFalse(Directory.Exists(plainDir));
				}

				// Lease 5: the agent opts out; a files-on-disk directory that survived is not trusted after an SWFS sync
				Directory.CreateDirectory(Path.Combine(plainDir, ".lore"));
				host.Environment[LoreVfsPreflight.OptOutEnvVar] = "0";
				logger = new LevelLogger();
				using (LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, preflight))
				{
					await materializer.SyncAsync(5, 0, new SyncOptions(), CancellationToken.None);
					Assert.IsTrue(logger.Contains(LogLevel.Information, "Previous sync went through swfs"), "Forces a clean clone");
					Assert.IsFalse(logger.Contains(LogLevel.Information, "Using incremental sync"));
					Assert.IsTrue(logger.Contains(LogLevel.Information, "reason=DisabledOnAgent"));
				}
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_ServiceLoginFails_FallsBackInsteadOfFailingAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				string cli = CreateWorkingCli(dir, failServiceLogin: true);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, 0) };
				host.ExistingFiles.Add(cli);
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, new LoreVfsPreflight(host), withCredentials: true);

				await materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None);

				Assert.AreEqual(LoreVfsMode.None, materializer.Mode);
				Assert.IsTrue(logger.Contains(LogLevel.Warning, "reason=LoginFailed"));
				Assert.IsFalse(logger.Lines.Any(x => x.Message.Contains("test-api-key", StringComparison.Ordinal)), "The API key never reaches the log");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_ServiceBinaryVanishes_FallsBackInsteadOfFailingAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				// The preflight saw the service executable; it is gone by the time the clone runs
				string cli = CreateWorkingCli(dir);
				string vanished = Path.Combine(dir, "vanished-lore");
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(vanished, 0) };
				host.ExistingFiles.Add(vanished);
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, new LoreVfsPreflight(host));

				await materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None);

				Assert.AreEqual(LoreVfsMode.None, materializer.Mode);
				Assert.IsTrue(logger.Contains(LogLevel.Warning, "reason=CloneFailed"));
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_EmptySwfsDirectoryAfterFailedRelease_IsClearedAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				// An instance Lore deregistered and unmounted, then failed to finish deleting: an empty
				// mount point that 'instance delete' no longer recognizes
				string metadataDir = Path.Combine(dir, "ws");
				Directory.CreateDirectory(Path.Combine(metadataDir, LoreMaterializer.VfsSyncDirName));
				await File.WriteAllTextAsync(Path.Combine(metadataDir, "State.json"), "{\"Version\":4,\"Status\":0,\"Identifier\":\"ws\",\"Stream\":\"/Test/Main\",\"Changelist\":1,\"ShelvedChangelist\":0,\"DirtyFiles\":[],\"ViewHash\":\"\",\"SwfsInstance\":true}");

				string cli = CreateWorkingCli(dir, instanceDeleteExitCode: LoreMaterializer.RepositoryNotFoundExitCode);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, 1) };
				host.ExistingFiles.Add(cli);
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, new LoreVfsPreflight(host));

				await materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None);

				Assert.AreEqual(LoreVfsMode.Swfs, materializer.Mode, "Not stuck falling back on every lease");
				Assert.IsTrue(logger.Contains(LogLevel.Warning, "found no instance there"));
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_EmptySwfsDirectoryLoreStillKnows_KeepsTheRecordAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				// A service whose mount manager failed to start keeps serving with nothing mounted: every
				// SWFS directory is empty, yet Lore still holds the instance and refuses to delete it
				string metadataDir = Path.Combine(dir, "ws");
				string vfsDir = Path.Combine(metadataDir, LoreMaterializer.VfsSyncDirName);
				Directory.CreateDirectory(vfsDir);
				await File.WriteAllTextAsync(Path.Combine(metadataDir, "State.json"), "{\"Version\":4,\"Status\":0,\"Identifier\":\"ws\",\"Stream\":\"/Test/Main\",\"Changelist\":1,\"ShelvedChangelist\":0,\"DirtyFiles\":[],\"ViewHash\":\"\",\"SwfsInstance\":true}");

				string cli = CreateWorkingCli(dir, instanceDeleteExitCode: 255);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, 0) };
				host.ExistingFiles.Add(cli);
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, new LoreVfsPreflight(host));

				await materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None);

				Assert.AreEqual(LoreVfsMode.None, materializer.Mode);
				Assert.IsTrue(logger.Contains(LogLevel.Warning, "reason=TeardownFailed"));
				Assert.IsTrue(Directory.Exists(vfsDir), "Not removed: a registered instance may sit behind it");
				Assert.IsTrue(File.Exists(Path.Combine(metadataDir, IOrphanedWorkspaceHandler.GuardFileName)), "Still guarded");
				LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(CancellationToken.None);
				Assert.AreEqual(true, state?.SwfsInstance, "Still recorded, so a later lease can release it");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_StateLostWithSwfsDirectory_WritesTheGuardFileAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				// No state at all, but an SWFS directory with content: it may be a live mount, and a conform
				// run by another driver must not delete it
				string metadataDir = Path.Combine(dir, "ws");
				string vfsDir = Path.Combine(metadataDir, LoreMaterializer.VfsSyncDirName);
				Directory.CreateDirectory(vfsDir);
				await File.WriteAllTextAsync(Path.Combine(vfsDir, "file.txt"), "mounted content");

				string cli = CreateWorkingCli(dir);
				FakeVfsHost host = new FakeVfsHost { StatusResult = new LoreServiceStatusResult(new LoreServiceStatus(false, null, 0, 0, []), 0, false) };
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", null, cli, new LevelLogger(), new LoreVfsPreflight(host));

				await materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None);

				Assert.IsTrue(File.Exists(Path.Combine(metadataDir, IOrphanedWorkspaceHandler.GuardFileName)), "The guard file matches the record");
				Assert.IsTrue(File.Exists(Path.Combine(vfsDir, "file.txt")), "Never deleted from disk");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task Sync_WithCredentials_LogsInThroughTheServiceWithLoreTokenAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				// The stand-in fails a relayed login that lacks LORE_TOKEN or carries --token
				string cli = CreateWorkingCli(dir);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, 0) };
				host.ExistingFiles.Add(cli);
				LevelLogger logger = new LevelLogger();
				using LoreMaterializer materializer = CreateMaterializer(dir, "ws", "swfs", cli, logger, new LoreVfsPreflight(host), withCredentials: true);

				await materializer.SyncAsync(1, 0, new SyncOptions(), CancellationToken.None);

				Assert.AreEqual(LoreVfsMode.Swfs, materializer.Mode, "The relayed login succeeded");
				Assert.IsFalse(logger.Lines.Any(x => x.Message.Contains("test-api-key", StringComparison.Ordinal)), "The API key never reaches the log");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task ReleaseOrphaned_ReleasesThroughTheServiceAsync()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Uses a POSIX shell script as the stand-in Lore CLI");
			}

			string dir = CreateTempDir();
			try
			{
				string cli = CreateWorkingCli(dir);
				FakeVfsHost host = new FakeVfsHost { StatusResult = FakeVfsHost.Running(cli, 1) };
				host.ExistingFiles.Add(cli);

				DirectoryReference metadataDir = new DirectoryReference(Path.Combine(dir, "Orphan"));
				string vfsDir = Path.Combine(metadataDir.FullName, LoreMaterializer.VfsSyncDirName);
				Directory.CreateDirectory(vfsDir);
				await File.WriteAllTextAsync(Path.Combine(vfsDir, "file.txt"), "mounted content");
				await File.WriteAllTextAsync(Path.Combine(metadataDir.FullName, IOrphanedWorkspaceHandler.GuardFileName), "guard");

				OrphanedDirectoryAction action = await LoreMaterializer.ReleaseOrphanedWorkspaceAsync(metadataDir, s_tracer, new LevelLogger(), new LoreVfsPreflight(host), CancellationToken.None);

				Assert.AreEqual(OrphanedDirectoryAction.Released, action);
				Assert.IsFalse(Directory.Exists(vfsDir), "Released through 'instance delete', so conform may delete the rest");
				Assert.IsFalse(File.Exists(Path.Combine(metadataDir.FullName, IOrphanedWorkspaceHandler.GuardFileName)));
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}

		[TestMethod]
		public async Task ReleaseOrphaned_ClassifiesDirectoriesAsync()
		{
			string dir = CreateTempDir();
			try
			{
				FakeVfsHost host = new FakeVfsHost { StatusResult = new LoreServiceStatusResult(new LoreServiceStatus(false, null, 0, 0, []), 0, false) };
				LoreVfsPreflight preflight = new LoreVfsPreflight(host);

				DirectoryReference plain = new DirectoryReference(Path.Combine(dir, "Plain"));
				DirectoryReference.CreateDirectory(plain);
				await File.WriteAllTextAsync(Path.Combine(plain.FullName, "State.json"), "{\"Version\":4,\"Status\":0}");

				DirectoryReference swfs = new DirectoryReference(Path.Combine(dir, "Swfs"));
				DirectoryReference.CreateDirectory(swfs);
				await File.WriteAllTextAsync(Path.Combine(swfs.FullName, "State.json"), "{\"Version\":4,\"Status\":0,\"SwfsInstance\":true}");

				LevelLogger logger = new LevelLogger();
				Assert.AreEqual(OrphanedDirectoryAction.NotHandled, await LoreMaterializer.ReleaseOrphanedWorkspaceAsync(plain, s_tracer, logger, preflight, CancellationToken.None));
				Assert.AreEqual(0, host.StatusQueries, "Directories without an instance never reach the service");

				// Not releasable: guarded, so conform keeps the SWFS directory and reclaims the rest
				Assert.AreEqual(OrphanedDirectoryAction.NotHandled, await LoreMaterializer.ReleaseOrphanedWorkspaceAsync(swfs, s_tracer, logger, preflight, CancellationToken.None));
				Assert.IsTrue(File.Exists(Path.Combine(swfs.FullName, IOrphanedWorkspaceHandler.GuardFileName)));
				Assert.IsTrue(logger.Contains(LogLevel.Warning, "Cannot release the SWFS instance"), "The reason is reported");
			}
			finally
			{
				DeleteTempDir(dir);
			}
		}
	}
}
