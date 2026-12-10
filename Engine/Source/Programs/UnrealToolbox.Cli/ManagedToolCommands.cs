// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text;
using System.Text.Json;

namespace UnrealToolbox.Cli
{
	/// <summary>Local launch operations. Tool status and update retain their resident-host protocol.</summary>
	internal static class ManagedToolCommands
	{
		static readonly JsonSerializerOptions s_jsonOptions = new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };

		internal sealed record Command(string Operation, string ToolId, string LauncherId, string DataDir,
			string[] Arguments, string? RawArguments, bool Startup, bool? Enabled, string? ExternalTrigger);

		internal static async Task<int> RunAsync(string[] arguments, TextWriter output)
		{
			Command command = Parse(arguments);
			switch (command.Operation)
			{
				case "resolve":
					// Migration runs this while the host owns the mutation lease.
					ToolLaunchResolution resolved = ToolLaunchResolver.Resolve(command.DataDir, command.ToolId, command.LauncherId);
					output.WriteLine(JsonSerializer.Serialize(new
					{
						schema = 1,
						toolId = resolved.ToolId,
						launcherId = resolved.LauncherId,
						deploymentId = resolved.DeploymentId,
						directory = resolved.Directory,
					}, s_jsonOptions));
					return 0;
				case "startup-status":
					output.WriteLine(JsonSerializer.Serialize(ManagedToolLaunchRegistration.GetStartupStatus(command.DataDir, command.ToolId, command.LauncherId), s_jsonOptions));
					return 0;
				case "startup-set":
					output.WriteLine(JsonSerializer.Serialize(ManagedToolLaunchRegistration.SetStartup(command.DataDir, command.ToolId, command.LauncherId,
						command.Enabled!.Value, command.ExternalTrigger), s_jsonOptions));
					return 0;
				case "run":
					using (IDisposable lease = ToolLaunchLease.AcquireRead(command.DataDir, command.ToolId))
					{
						ToolLaunchResolution resolution = ToolLaunchResolver.Resolve(command.DataDir, command.ToolId, command.LauncherId);
						if (command.Startup && !ManagedToolLaunchRegistration.GetStartupStatus(command.DataDir, command.ToolId, command.LauncherId).Enabled)
						{
							return 0;
						}
						ProcessStartInfo startInfo = resolution.CreateStartInfo(Environment.CurrentDirectory, command.Arguments, command.RawArguments);
						startInfo.Environment["UNREAL_TOOLBOX_DATA_DIR"] = command.DataDir;
						if (Environment.ProcessPath is string cliPath && Path.GetFileName(cliPath).Equals("UnrealToolbox.Cli.exe", StringComparison.OrdinalIgnoreCase))
						{
							startInfo.Environment["UNREAL_TOOLBOX_CLI"] = cliPath;
						}
						// Keep the lease even when Ctrl+C reaches both processes. The child owns its
						// signal behavior and the waiter releases only after confirmed child exit.
						ConsoleCancelEventHandler interrupt = (_, eventArgs) => eventArgs.Cancel = true;
						Console.CancelKeyPress += interrupt;
						try
						{
							using Process child = Process.Start(startInfo) ?? throw new InvalidOperationException("The tool command did not start.");
							await child.WaitForExitAsync();
							return child.ExitCode;
						}
						finally
						{
							Console.CancelKeyPress -= interrupt;
						}
					}
				default:
					throw new ArgumentException("Unknown local tool command.");
			}
		}

		internal static Command Parse(IReadOnlyList<string> arguments)
		{
			if (arguments.Count == 0)
			{
				throw new ArgumentException("Expected a local tool operation.");
			}
			string operation = arguments[0].ToLowerInvariant();
			int firstIdentifier = 1;
			if (operation == "startup")
			{
				if (arguments.Count < 2 || arguments[1].ToLowerInvariant() is not ("status" or "set"))
				{
					throw new ArgumentException("Expected tool startup status or tool startup set.");
				}
				operation = "startup-" + arguments[1].ToLowerInvariant();
				firstIdentifier++;
			}
			if (operation is not ("resolve" or "run" or "startup-status" or "startup-set") || arguments.Count <= firstIdentifier + 1)
			{
				throw new ArgumentException("A local tool command requires a tool ID and launcher ID.");
			}
			string toolId = arguments[firstIdentifier];
			string launcherId = arguments[firstIdentifier + 1];
			string defaultDataDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Epic Games", "Unreal Toolbox");
			Dictionary<string, string> values = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			bool startup = false;
			string[] childArguments = Array.Empty<string>();
			for (int index = firstIdentifier + 2; index < arguments.Count; index++)
			{
				string option = arguments[index];
				if (operation == "run" && option == "--")
				{
					childArguments = arguments.Skip(index + 1).ToArray();
					break;
				}
				if (operation == "run" && option.Equals("--startup", StringComparison.OrdinalIgnoreCase))
				{
					if (startup)
					{
						throw new ArgumentException("--startup may be specified only once.");
					}
					startup = true;
					continue;
				}
				int equals = option.IndexOf('=');
				string key = equals < 0 ? option : option.Substring(0, equals);
				if (!key.Equals("--data-dir", StringComparison.OrdinalIgnoreCase)
					&& !(operation == "run" && key.Equals("--raw-arguments-base64", StringComparison.OrdinalIgnoreCase))
					&& !(operation == "startup-set" && (key.Equals("--enabled", StringComparison.OrdinalIgnoreCase) || key.Equals("--external-trigger", StringComparison.OrdinalIgnoreCase))))
				{
					throw new ArgumentException($"Unsupported local tool option '{key}'. Use -- before child arguments.");
				}
				string value;
				if (equals >= 0)
				{
					value = option.Substring(equals + 1);
				}
				else
				{
					if (++index >= arguments.Count || arguments[index].StartsWith("--", StringComparison.Ordinal))
					{
						throw new ArgumentException($"{key} requires a value.");
					}
					value = arguments[index];
				}
				if (!values.TryAdd(key, value))
				{
					throw new ArgumentException($"{key} may be specified only once.");
				}
			}
			string dataDir = values.GetValueOrDefault("--data-dir") ?? Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_DATA_DIR") ?? defaultDataDir;
			// Public path validation also rejects traversal and reserved Windows device names.
			_ = ManagedToolLaunchRegistration.GetLauncherPath(dataDir, toolId, launcherId);
			bool? enabled = null;
			if (operation == "startup-set")
			{
				if (!values.TryGetValue("--enabled", out string? enabledValue) || !Boolean.TryParse(enabledValue, out bool parsedEnabled))
				{
					throw new ArgumentException("tool startup set requires --enabled true|false.");
				}
				enabled = parsedEnabled;
			}
			string? rawArguments = null;
			if (values.TryGetValue("--raw-arguments-base64", out string? encoded))
			{
				try
				{
					rawArguments = new UTF8Encoding(false, true).GetString(Convert.FromBase64String(encoded));
				}
				catch (Exception exception) when (exception is FormatException or DecoderFallbackException)
				{
					throw new ArgumentException("--raw-arguments-base64 requires base64 encoded UTF-8 text.", exception);
				}
				if (childArguments.Length != 0 || rawArguments.Contains('\0', StringComparison.Ordinal))
				{
					throw new ArgumentException("Raw arguments cannot be combined with argv or contain a null character.");
				}
			}
			return new Command(operation, toolId, launcherId, Path.GetFullPath(dataDir), childArguments, rawArguments, startup, enabled, values.GetValueOrDefault("--external-trigger"));
		}
	}
}
