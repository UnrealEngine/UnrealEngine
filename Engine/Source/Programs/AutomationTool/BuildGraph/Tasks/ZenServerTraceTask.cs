// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Xml;
using AutomationUtils;
using EpicGames.Core;
using EpicGames.Horde.Utilities;
using UnrealBuildBase;
using UnrealBuildTool;

namespace AutomationTool.Tasks
{
	/// <summary>Parameters for starting a local Zen server capture.</summary>
	public class ZenServerTraceStartTaskParameters
	{
		/// <summary>Project used to launch and sponsor the local Zen server.</summary>
		[TaskParameter] public FileReference Project { get; set; }
		/// <summary>Destination artifact for the Zen server trace.</summary>
		[TaskParameter] public FileReference TraceFile { get; set; }
		/// <summary>Channels to enable. The Zen server leaves them enabled after capture stops.</summary>
		[TaskParameter(Optional = true)] public string Channels { get; set; } = "cpu,zenlog";
		/// <summary>Effective cook arguments, checked for unsupported Zen/configuration overrides before launch.</summary>
		[TaskParameter] public string CookArguments { get; set; }
	}

	/// <summary>Starts a Zen server capture with an OnExit fallback registered before acquiring ownership.</summary>
	[TaskElement("ZenServerTraceStart", typeof(ZenServerTraceStartTaskParameters))]
	public class ZenServerTraceStartTask : BgTaskImpl
	{
		readonly ZenServerTraceStartTaskParameters _parameters;
		/// <summary>Constructs the task with its graph parameters.</summary>
		public ZenServerTraceStartTask(ZenServerTraceStartTaskParameters parameters) { _parameters = parameters; }
		/// <inheritdoc/>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> products, Dictionary<string, HashSet<FileReference>> tags)
		{
			if (String.IsNullOrWhiteSpace(_parameters.Channels))
			{
				throw new AutomationException("Zen server trace channels must not be blank");
			}
			ValidateCookArguments(_parameters.CookArguments);
			CommandLineArguments cookArguments = new(CommandLineArguments.Split(_parameters.CookArguments ?? String.Empty));
			cookArguments.TryGetValue("-CustomConfig=", out string customConfig);
			// Read and launch with the same custom configuration as the cook, including scheduled null cooks.
			ConfigHierarchy config = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, _parameters.Project.Directory, HostPlatform.Current.HostEditorPlatform, customConfig ?? String.Empty);
			// UE defaults AutoLaunch to true. ConnectExisting (including service-only fallback) is not supported here.
			if (config.GetBool("Zen", "AutoLaunch", out bool autoLaunch) && !autoLaunch)
			{
				throw new AutomationException("Zen tracing requires AutoLaunch configuration; ConnectExisting or service-only configuration is unsupported. Disable WithCookUTRACECapture.");
			}
			ZenLaunchTask.ZenLaunch(_parameters.Project, customConfig);
			await ZenServerTraceCapture.StartAsync(ZenUtils.GetZenExeLocation("zen"), _parameters.TraceFile, _parameters.Channels, registerCleanup: ZenServerTraceCleanup.RegisterAsync);
		}
		/// <summary>Rejects cook-only service/configuration overrides that the project/custom-config Zen launch does not receive.</summary>
		public static void ValidateCookArguments(string arguments)
		{
			foreach (string argument in CommandLineArguments.Split(arguments ?? String.Empty))
			{
				// Forwarded to ZenLaunch and included in the configuration check above.
				if (argument.StartsWith("-CustomConfig=", StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}
				string name = argument.TrimStart('-', '/').Split('=', ':')[0];
				bool ordinaryZenArgument = name.Equals("zenstore", StringComparison.OrdinalIgnoreCase) || name.Equals("ZenStoreProject", StringComparison.OrdinalIgnoreCase);
				if ((!ordinaryZenArgument && name.Contains("zen", StringComparison.OrdinalIgnoreCase)) ||
					name.Contains("config", StringComparison.OrdinalIgnoreCase) || name.Contains("ini", StringComparison.OrdinalIgnoreCase))
				{
					throw new AutomationException("Zen tracing does not support cook configuration override '{0}'. Disable WithCookUTRACECapture or remove the override; tracing a different server is not allowed.", name);
				}
			}
		}
		/// <inheritdoc/>
		public override void Write(XmlWriter writer) { Write(writer, _parameters); }
		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames() { yield break; }
		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames() { yield break; }
	}

	/// <summary>Parameters for stopping and collecting a Zen server capture.</summary>
	public class ZenServerTraceStopTaskParameters
	{
		/// <summary>Destination artifact passed to ZenServerTraceStart.</summary>
		[TaskParameter] public FileReference TraceFile { get; set; }
	}

	/// <summary>Stops and collects the owned Zen server trace; the registered OnExit command remains the failure fallback.</summary>
	[TaskElement("ZenServerTraceStop", typeof(ZenServerTraceStopTaskParameters))]
	public class ZenServerTraceStopTask : BgTaskImpl
	{
		readonly ZenServerTraceStopTaskParameters _parameters;
		/// <summary>Constructs the task with its graph parameters.</summary>
		public ZenServerTraceStopTask(ZenServerTraceStopTaskParameters parameters) { _parameters = parameters; }
		/// <inheritdoc/>
		public override Task ExecuteAsync(JobContext job, HashSet<FileReference> products, Dictionary<string, HashSet<FileReference>> tags)
		{
			return ZenServerTraceCapture.StopAsync(_parameters.TraceFile);
		}
		/// <inheritdoc/>
		public override void Write(XmlWriter writer) { Write(writer, _parameters); }
		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames() { yield break; }
		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames() { yield break; }
	}

	/// <summary>OnExit fallback for the Zen server capture; cooker traces are written directly to Horde's log directory.</summary>
	public class ZenServerTraceCleanup : BuildCommand
	{
		private static readonly SearchValues<char> s_unsupportedShellCharacters = SearchValues.Create("%!\"\r\n");

		static string ShellQuote(string value)
		{
			if (!OperatingSystem.IsWindows())
			{
				return "'" + value.Replace("'", "'\"'\"'", StringComparison.Ordinal) + "'";
			}
			if (value.AsSpan().ContainsAny(s_unsupportedShellCharacters))
			{
				throw new AutomationException("Unsupported shell characters in trace cleanup path: {0}", value);
			}
			return "\"" + value + "\"";
		}

		internal static async Task RegisterAsync(FileReference sessionFile, string captureId, CancellationToken token)
		{
			token.ThrowIfCancellationRequested();
			if (String.IsNullOrEmpty(HordeEnvVars.CleanupScriptPath))
			{
				throw new AutomationException("Trace capture requires the BuildGraph OnExit cleanup script");
			}
			string runner = FileReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles", OperatingSystem.IsWindows() ? "RunUAT.bat" : "RunUAT.sh").FullName;
			string command = (OperatingSystem.IsWindows() ? "call " : "") + ShellQuote(runner)
				+ " -NoCompile ZenServerTraceCleanup -Session=" + ShellQuote(sessionFile.FullName) + " -CaptureId=" + ShellQuote(captureId);
			// A fresh UAT clears its log directory. Never inherit the cook's log/artifact directories.
			string logs = Path.Combine(Path.GetTempPath(), "uat-trace-cleanup-" + Guid.NewGuid().ToString("N"));
			if (OperatingSystem.IsWindows())
			{
				await BgTaskImpl.AddCleanupCommandsAsync(new[] { "setlocal", "set \"uebp_LogFolder=" + logs + "\"", "set \"uebp_FinalLogFolder=" + logs + "\"", command, "if errorlevel 1 echo ERROR: Zen server trace cleanup failed; see errors above", "endlocal" });
			}
			else
			{
				await BgTaskImpl.AddCleanupCommandsAsync(new[] { "uebp_LogFolder=" + ShellQuote(logs) + " uebp_FinalLogFolder=" + ShellQuote(logs) + " " + command });
			}
		}

		/// <inheritdoc/>
		public override async Task<ExitCode> ExecuteAsync()
		{
			// Horde allows 30 seconds for OnExit, including UAT startup. Share 20 seconds across stop and copy.
			using CancellationTokenSource deadline = new(TimeSpan.FromSeconds(20));
			await ZenServerTraceCapture.FinishAsync(new FileReference(ParseRequiredStringParam("Session")), ParseRequiredStringParam("CaptureId"), deadline.Token);
			return ExitCode.Success;
		}
	}
}
