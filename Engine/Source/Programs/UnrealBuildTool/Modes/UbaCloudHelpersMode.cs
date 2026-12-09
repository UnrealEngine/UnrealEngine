// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// UBA Cloud helpers for another UBA host: the editor's UbaController starts
	/// `RunUBT.bat -Mode=UbaCloudHelpers [-Section=Uba.Provider.Cloud] [-Project=&lt;uproject&gt;] [-UBACloudProvider=...]` with
	/// pipes, so the cloud code exists once (in UBT) for builds and for shader compiles. Protocol, one line each:
	///   host to UBT (stdin): `crypto &lt;32 hex&gt;` first (the host's session key: never on a command line), then
	///   `target &lt;cores&gt;` whenever the host's remote demand changes, and `quit` (or end of input) to stop;
	///   UBT to host (stdout): `helper &lt;ip&gt; &lt;port&gt;` when a helper's agent can be added (the host calls AddClient with its key;
	///   repeated until the host confirms), `status &lt;text&gt;`, `error &lt;text&gt;`, `done`;
	///   host to UBT (R5): `added &lt;ip&gt; &lt;port&gt;` once its AddClient succeeded (only then is the helper connected, and its cores
	///   come off the demand); a helper never confirmed within the connect attempts is terminated.
	/// Every helper is terminated when the input ends, whatever the host did.
	/// </summary>
	internal sealed class UbaCloudHelpersMode : IToolMode<UbaCloudHelpersMode>
	{
		public static string Name => "UbaCloudHelpers";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig;

		[CommandLine("-Section=")] public string Section = UbaCloudConfig.ProviderPrefix;
		[CommandLine("-Project=")] public FileReference? Project = null;

		static readonly Regex s_crypto = new("^crypto ([0-9a-f]{32})$", RegexOptions.CultureInvariant);

		/// <summary>Serializes the protocol lines written to stdout by the scheduler and the mode.</summary>
		static readonly Lock s_outputLock = new();

		sealed class HostScheduler : IUbaAgentCoordinatorScheduler
		{
			readonly TextWriter _out;
			public volatile int Target;
			public volatile bool Stopped;
			public HostScheduler(TextWriter output) => _out = output;
			public bool IsEmpty => Stopped || Target <= 0;
			public void GetProcessWeightThatCanRunRemotelyNow(out double totalWeight, out double crossArchitecture, out double crossPlatform)
			{
				totalWeight = Target;
				crossArchitecture = 0;
				crossPlatform = 0;
			}
			public bool AddClient(string ip, int port, string crypto = "")
			{
				lock (s_outputLock)
				{
					_out.WriteLine($"helper {ip} {port}");
					_out.Flush();
				}
				return false; // R5: connected only once the host answers `added <ip> <port>` (UBAAgentCoordinatorCloud.HostAdded)
			}
			public bool DisableRemoteExecutionOnAgent(string agentName) => false;
		}

		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);
			TextWriter output = new StreamWriter(Console.OpenStandardOutput()) { AutoFlush = true, NewLine = "\n" };
			void Say(string line)
			{
				lock (s_outputLock)
				{
					output.WriteLine(UbaCloudRedactor.Redact(line));
				}
			}

			string? first = await Console.In.ReadLineAsync();
			Match m = s_crypto.Match(first?.Trim() ?? String.Empty);
			if (!m.Success)
			{
				Say("error the first input line must be `crypto <32 hex>`");
				return 2;
			}
			UbaCloudSecret crypto = new(m.Groups[1].Value);

			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, Project?.Directory, BuildHostPlatform.Current.Platform);
			UbaCloudConfig config = UbaCloudConfig.Load(ini, Section, arguments);
			arguments.CheckAllArgumentsUsed(logger);
			UnrealBuildAcceleratorConfig ubaConfig = new();
			XmlConfig.ApplyTo(ubaConfig);
			if (!config.Enabled || config.MaxHelpers <= 0)
			{
				Say($"error [{Section}] is disabled");
				return 2;
			}

			using CancellationTokenSource cts = new();
			UBAAgentCoordinatorCloud coordinator = UBAAgentCoordinatorCloud.CreateForHost(logger, ubaConfig, config, crypto);
			bool initialized = false;
			await coordinator.InitCoreAsync(ok => initialized = ok, (row, column, text, type, link) =>
			{
				if (column == 6)
				{
					Say($"status {text}");
				}
			}, cts.Token);
			if (!initialized)
			{
				Say($"error {coordinator.Refusal}");
				await coordinator.CloseAsync();
				return 2;
			}
			HostScheduler scheduler = new(output);
			coordinator.Start(scheduler, _ => true);
			Say($"status ready ({config.Provider})");
			try
			{
				for (; ; )
				{
					string? line = await Console.In.ReadLineAsync(cts.Token);
					if (line == null || line.Trim() == "quit")
					{
						break;
					}
					string[] words = line.Trim().Split(' ', StringSplitOptions.RemoveEmptyEntries);
					if (words.Length == 2 && words[0] == "target" && Int32.TryParse(words[1], out int cores))
					{
						scheduler.Target = Math.Max(0, cores);
					}
					else if (words.Length == 3 && words[0] == "added" && Int32.TryParse(words[2], out int addedPort))
					{
						coordinator.HostAdded(words[1], addedPort);
					}
				}
			}
			finally
			{
				scheduler.Stopped = true;
				coordinator.Stop();
				await coordinator.CloseAsync();
				Say("done");
			}
			return 0;
		}
	}
}
