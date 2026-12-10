// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Security;
using System.Text.Json;
using EpicGames.Core;
using UnrealToolbox;

namespace UnrealToolbox.Cli
{
	static class Program
	{
		static async Task<int> Main(string[] args)
		{
			try
			{
				if (String.Equals(Path.GetFileNameWithoutExtension(Environment.ProcessPath), TerminalRunner.CommandHostName, StringComparison.OrdinalIgnoreCase))
				{
					return await TerminalRunner.RunRetainedAsync(args);
				}
				if (args.Length == 0 || IsHelp(args[0]) || (args.Length == 2 && String.Equals(args[0], "terminal-run", StringComparison.OrdinalIgnoreCase) && IsHelp(args[1])))
				{
					PrintUsage();
					return args.Length == 0 ? 1 : 0;
				}

				return args[0].ToLowerInvariant() switch
				{
					"manifest" => RunManifest(args.Skip(1).ToArray()),
					"run-local" => RunLocal(args.Skip(1).ToArray()),
					"tool" => await RunToolAsync(args.Skip(1).ToArray()),
					"terminal-run" => await TerminalRunner.RunAsync(args.Skip(1).ToArray()),
					"launch-leased" when args.Length == 2 => await ToolLaunchBroker.RunAsync(args[1]),
					"msi-owned" or "msi-admit" => UsageError("Exclusive MSI caller authorization is retired. Use standard Windows MSI servicing or a standard Toolbox package."),
					_ => UsageError($"Unknown command '{args[0]}'."),
				};
			}
			catch (Exception ex)
			{
				Console.Error.WriteLine(ex.Message);
				return 1;
			}
		}

		static int RunManifest(string[] args)
		{
			if (args.Length == 0 || IsHelp(args[0])
				|| (args.Length == 2 && IsHelp(args[1]) && args[0].ToLowerInvariant() is ("init" or "pack")))
			{
				PrintManifestUsage();
				return args.Length == 0 ? 1 : 0;
			}

			return args[0].ToLowerInvariant() switch
			{
				"schema" => RunSchema(args.Skip(1).ToArray()),
				"init" => RunInit(args.Skip(1).ToArray()),
				"pack" => RunPack(args.Skip(1).ToArray()),
				"validate" => RunValidate(args.Skip(1).ToArray()),
				"add-vsix" => RunAddVsix(args.Skip(1).ToArray()),
				"add-extension" => RunAddExtension(args.Skip(1).ToArray()),
				"add-claude-plugin" => RunAddClaudePlugin(args.Skip(1).ToArray()),
				_ => UsageError($"Unknown manifest command '{args[0]}'."),
			};
		}

		internal static async Task<int> RunToolAsync(string[] args,
			Func<ToolUpdateRequest, CancellationToken, Task<ToolUpdateResponse>>? sendAsync = null, TextWriter? output = null)
		{
			output ??= Console.Out;
			if (args.Length != 0 && args[0].ToLowerInvariant() is "resolve" or "run" or "startup")
			{
				return await ManagedToolCommands.RunAsync(args, output);
			}
			ToolUpdateRequest request;
			try
			{
				request = ParseToolUpdateRequest(args);
			}
			catch (ArgumentException exception)
			{
				return WriteToolUpdateResponse(new ToolUpdateResponse(false, "invalid_request", exception.Message), output);
			}

			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			ToolUpdateResponse response = await SendToolUpdateRequestAsync(request, sendAsync ?? ToolUpdateProtocol.SendAsync, timeout.Token);
			return WriteToolUpdateResponse(response, output);
		}

		static int WriteToolUpdateResponse(ToolUpdateResponse response, TextWriter output)
		{
			output.WriteLine(JsonSerializer.Serialize(response, ToolUpdateProtocol.JsonOptions));
			return response.Ok ? 0 : 1;
		}

		internal static ToolUpdateRequest ParseToolUpdateRequest(string[] args)
		{
			if (args.Length == 0 || args[0].ToLowerInvariant() is not ("status" or "update"))
			{
				throw new ArgumentException("Expected tool status <tool-id> or tool update <tool-id> --deployment <id> --wait-pid <pid>.");
			}
			string operation = args[0].ToLowerInvariant();
			string[] commandArgs = args.Skip(1).ToArray();
			string[] valueOptions = operation == "update" ? new[] { "--deployment", "--wait-pid" } : Array.Empty<string>();
			if (!TryValidateArguments(commandArgs, valueOptions, maximumPositionals: 1, out string? error, repeatableOptions: new[] { "--wait-pid" }))
			{
				throw new ArgumentException(error);
			}
			string? toolId = GetFirstPositional(commandArgs, valueOptions);
			if (String.IsNullOrWhiteSpace(toolId))
			{
				throw new ArgumentException("A tool command requires a tool ID.");
			}
			string? deploymentId = GetOptionValue(commandArgs, "--deployment");
			IReadOnlyList<string> processIdValues = GetOptionValues(commandArgs, "--wait-pid");
			if (operation == "update" && (String.IsNullOrWhiteSpace(deploymentId) || processIdValues.Count is 0 or > 64))
			{
				throw new ArgumentException("An update requires --deployment and 1 to 64 --wait-pid values.");
			}
			List<int> processIds = new List<int>();
			foreach (string value in processIdValues)
			{
				if (!Int32.TryParse(value, out int processId) || processId <= 0)
				{
					throw new ArgumentException("Each --wait-pid must be a positive process ID.");
				}
				processIds.Add(processId);
			}
			return new ToolUpdateRequest(operation, toolId, deploymentId, processIds.ToArray());
		}

		internal static async Task<ToolUpdateResponse> SendToolUpdateRequestAsync(ToolUpdateRequest request,
			Func<ToolUpdateRequest, CancellationToken, Task<ToolUpdateResponse>> sendAsync, CancellationToken cancellationToken)
		{
			string retryAdvice = request.Operation == "update"
				? " An update may already be queued. Check Toolbox before retrying."
				: " Check Toolbox and try again.";
			try
			{
				ToolUpdateResponse response = await sendAsync(request, cancellationToken);
				if (String.IsNullOrWhiteSpace(response.State) || String.IsNullOrWhiteSpace(response.Message)
					|| (response.Ok && (response.ToolId != request.ToolId
						|| (request.Operation == "update" && (response.State != "queued" || response.DeploymentId != request.DeploymentId)))))
				{
					throw new InvalidDataException("Toolbox did not acknowledge the requested operation.");
				}
				return response;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				return new ToolUpdateResponse(false, "timeout", "Toolbox did not respond in time." + retryAdvice, request.ToolId);
			}
			catch (PlatformNotSupportedException)
			{
				return new ToolUpdateResponse(false, "unsupported", "Tool update commands currently require Windows.", request.ToolId);
			}
			catch (Exception exception) when (exception is JsonException or InvalidDataException)
			{
				return new ToolUpdateResponse(false, "invalid_response", "Toolbox returned an invalid response." + retryAdvice, request.ToolId);
			}
			catch (UnauthorizedAccessException)
			{
				return new ToolUpdateResponse(false, "access_denied", "Access to Toolbox was denied. Run the CLI as the same user as Toolbox.", request.ToolId);
			}
			catch (SecurityException)
			{
				return new ToolUpdateResponse(false, "identity_unavailable", "The Windows user identity could not be read. Run the CLI from your signed-in Windows session.", request.ToolId);
			}
			catch (IOException)
			{
				return new ToolUpdateResponse(false, "unreachable", "The connection to Toolbox failed." + retryAdvice, request.ToolId);
			}
		}

		static int RunSchema(string[] args)
		{
			if (!TryValidateArguments(args, new[] { "--out", "--kind" }, maximumPositionals: 0, out string? error))
			{
				return UsageError(error!);
			}

			string? kind = GetOptionValue(args, "--kind");
			if (kind != null && kind != "managed" && kind != "tool-owned")
			{
				return UsageError("manifest schema --kind must be managed or tool-owned.");
			}
			bool toolOwned = kind == "tool-owned";
			string? outputFile = GetOptionValue(args, "--out");
			if (String.IsNullOrWhiteSpace(outputFile))
			{
				ToolManifestSchema.Write(Console.OpenStandardOutput(), toolOwned);
				Console.WriteLine();
			}
			else
			{
				ToolManifestSchema.Write(new FileReference(outputFile), toolOwned);
				Console.WriteLine($"Wrote schema: {Path.GetFullPath(outputFile)}");
			}
			return 0;
		}

		static int RunInit(string[] args)
		{
			string[] valueOptions = new[] { "--out", "--run", "--command-alias", "--start-menu-name", "--working-directory", "--argument" };
			if (!TryValidateArguments(args, valueOptions, maximumPositionals: 0, out string? error, repeatableOptions: new[] { "--argument" }))
			{
				return UsageError(error!);
			}
			string? outputDir = GetOptionValue(args, "--out");
			if (String.IsNullOrWhiteSpace(outputDir))
			{
				return UsageError("manifest init requires --out <package-dir>.");
			}

			string? executable = GetOptionValue(args, "--run");
			string? alias = GetOptionValue(args, "--command-alias");
			string? menuName = GetOptionValue(args, "--start-menu-name");
			string? workingDirectory = GetOptionValue(args, "--working-directory");
			IReadOnlyList<string> arguments = GetOptionValues(args, "--argument");
			if (executable == null && (alias != null || menuName != null || workingDirectory != null || arguments.Count != 0))
			{
				return UsageError("Launcher options require --run <relative-path>.");
			}
			FileReference manifestFile = executable == null
				? ToolManifestAuthoring.InitPackage(new DirectoryReference(outputDir))
				: ToolManifestAuthoring.InitApplicationPackage(new DirectoryReference(outputDir), executable, alias, menuName, workingDirectory, arguments);
			Console.WriteLine($"Initialized manifest: {manifestFile.FullName}");
			Console.WriteLine($"Next: UnrealToolbox.Cli manifest validate \"{manifestFile.Directory.FullName}\"");
			return 0;
		}

		static int RunPack(string[] args)
		{
			if (!TryValidateArguments(args, new[] { "--out" }, maximumPositionals: 1, out string? error))
			{
				return UsageError(error!);
			}
			string? packageDir = GetFirstPositional(args, new[] { "--out" });
			string? outputFile = GetOptionValue(args, "--out");
			if (String.IsNullOrWhiteSpace(packageDir) || String.IsNullOrWhiteSpace(outputFile))
			{
				return UsageError("manifest pack requires <package-dir> and --out <release.zip>.");
			}
			FileReference archive = new FileReference(outputFile);
			ToolManifestValidationResult result = ToolManifestAuthoring.PackPackage(new DirectoryReference(packageDir), archive);
			foreach (ToolManifestValidationIssue issue in result.Issues)
			{
				Console.WriteLine($"warning: {issue.Path}: {issue.Message}");
			}
			Console.WriteLine($"Created package: {archive.FullName}");
			Console.WriteLine("The manifest passed validation. Test the package on a clean target machine before publication.");
			return 0;
		}

		static int RunValidate(string[] args)
		{
			if (!TryValidateArguments(args, new[] { "--kind" }, maximumPositionals: 1, out string? error))
			{
				return UsageError(error!);
			}

			string? kind = GetOptionValue(args, "--kind");
			if (kind != null && kind != "managed" && kind != "tool-owned")
			{
				return UsageError("manifest validate --kind must be managed or tool-owned.");
			}
			string? input = GetFirstPositional(args, new[] { "--kind" });
			if (String.IsNullOrWhiteSpace(input))
			{
				return UsageError("manifest validate requires a Toolbox.json file or package directory.");
			}

			FileReference manifestFile = ResolveManifestFile(input);
			DirectoryReference packageDir = manifestFile.Directory ?? throw new InvalidDataException($"Tool manifest file has no package directory: {manifestFile.FullName}");
			ToolManifestValidationResult result = kind == "tool-owned"
				? ToolManifestValidator.ValidateToolOwnedDescriptor(ToolManifestJson.LoadToolOwnedDescriptor(manifestFile))
				: ToolManifestValidator.Validate(ToolManifestJson.Load(manifestFile), packageDir);

			foreach (ToolManifestValidationIssue issue in result.Issues)
			{
				string label = issue.Severity == ToolManifestValidationSeverity.Error ? "error" : "warning";
				Console.WriteLine($"{label}: {issue.Path}: {issue.Message}");
			}

			if (result.Issues.Count == 0)
			{
				Console.WriteLine($"Manifest is valid: {manifestFile.FullName}");
			}
			return result.IsValid ? 0 : 1;
		}

		static int RunAddVsix(string[] args)
		{
			if (!TryValidateArguments(args, new[] { "--out" }, maximumPositionals: 1, out string? error))
			{
				return UsageError(error!);
			}

			string? vsix = GetFirstPositional(args, new[] { "--out" });
			string? outputDir = GetOptionValue(args, "--out");
			if (String.IsNullOrWhiteSpace(vsix))
			{
				return UsageError("manifest add-vsix requires a .vsix file.");
			}
			if (String.IsNullOrWhiteSpace(outputDir))
			{
				return UsageError("manifest add-vsix requires --out <package-dir>.");
			}

			VsixExtensionMetadata metadata = VsixManifestImporter.Import(new FileReference(vsix), new DirectoryReference(outputDir));
			Console.WriteLine($"Added VS Code extension: {metadata.ExtensionId} {metadata.Version}");
			Console.WriteLine($"Updated manifest: {ToolManifestJson.GetManifestFile(new DirectoryReference(outputDir)).FullName}");
			return 0;
		}

		static int RunAddExtension(string[] args)
		{
			if (!TryValidateArguments(args, new[] { "--out", "--host", "--kind", "--id", "--display-name", "--description", "--icon", "--policy", "--management", "--version", "--profile", "--param", "--source-path", "--setup-url", "--support-url" }, maximumPositionals: 0, out string? error, repeatableOptions: new[] { "--param" }))
			{
				return UsageError(error!);
			}

			string? outputDir = GetOptionValue(args, "--out");
			string? host = GetOptionValue(args, "--host");
			string? kind = GetOptionValue(args, "--kind");
			string? id = GetOptionValue(args, "--id");
			if (String.IsNullOrWhiteSpace(outputDir))
			{
				return UsageError("manifest add-extension requires --out <package-dir>.");
			}
			if (String.IsNullOrWhiteSpace(host))
			{
				return UsageError("manifest add-extension requires --host <host>.");
			}
			if (String.IsNullOrWhiteSpace(kind))
			{
				return UsageError("manifest add-extension requires --kind <kind>.");
			}
			if (String.IsNullOrWhiteSpace(id))
			{
				return UsageError("manifest add-extension requires --id <id>.");
			}

			string? policy = GetOptionValue(args, "--policy");
			string? management = GetOptionValue(args, "--management");
			ToolExtensionConfig extension = new ToolExtensionConfig
			{
				Host = host!,
				Kind = kind!,
				Id = id!,
				DisplayName = GetOptionValue(args, "--display-name"),
				Description = GetOptionValue(args, "--description"),
				Icon = GetOptionValue(args, "--icon"),
				Policy = policy ?? "optional",
				Management = management ?? "informational",
				Version = GetOptionValue(args, "--version"),
				Profile = GetOptionValue(args, "--profile"),
				Parameters = ParseParameters(args),
				SourcePath = GetOptionValue(args, "--source-path"),
				SetupUrl = GetOptionValue(args, "--setup-url"),
				SupportUrl = GetOptionValue(args, "--support-url"),
			};

			ToolManifestAuthoring.AddOrUpdateExtension(new DirectoryReference(outputDir), extension, policy != null, management != null);
			Console.WriteLine($"Added extension: {extension.Host}/{extension.Kind}/{extension.Id}");
			Console.WriteLine($"Updated manifest: {ToolManifestJson.GetManifestFile(new DirectoryReference(outputDir)).FullName}");
			return 0;
		}

		static int RunAddClaudePlugin(string[] args)
		{
			if (!TryValidateArguments(args, new[] { "--id", "--out", "--display-name", "--description", "--version", "--policy", "--marketplace", "--marketplace-url", "--scope" }, maximumPositionals: 1, out string? error))
			{
				return UsageError(error!);
			}

			string? optionPluginId = GetOptionValue(args, "--id");
			string? positionalPluginId = GetFirstPositional(args, new[] { "--id", "--out", "--display-name", "--description", "--version", "--policy", "--marketplace", "--marketplace-url", "--scope" });
			if (optionPluginId != null && positionalPluginId != null)
			{
				return UsageError("manifest add-claude-plugin accepts either a positional plugin id or --id, not both.");
			}
			string? pluginId = optionPluginId ?? positionalPluginId;
			string? outputDir = GetOptionValue(args, "--out");
			string? scope = GetOptionValue(args, "--scope");
			if (String.IsNullOrWhiteSpace(pluginId))
			{
				return UsageError("manifest add-claude-plugin requires a plugin id.");
			}
			if (String.IsNullOrWhiteSpace(outputDir))
			{
				return UsageError("manifest add-claude-plugin requires --out <package-dir>.");
			}
			if (!String.IsNullOrWhiteSpace(scope) && !scope.Equals("user", StringComparison.OrdinalIgnoreCase))
			{
				return UsageError("manifest add-claude-plugin currently supports only --scope user.");
			}

			ToolExtensionConfig extension = ToolManifestAuthoring.AddOrUpdateClaudePlugin(
				new DirectoryReference(outputDir),
				pluginId!,
				GetOptionValue(args, "--display-name"),
				GetOptionValue(args, "--description"),
				GetOptionValue(args, "--version"),
				GetOptionValue(args, "--policy") ?? "recommended",
				GetOptionValue(args, "--marketplace"),
				GetOptionValue(args, "--marketplace-url"),
				scope);

			Console.WriteLine($"Added Claude Code plugin: {extension.Id}");
			Console.WriteLine($"Updated manifest: {ToolManifestJson.GetManifestFile(new DirectoryReference(outputDir)).FullName}");
			return 0;
		}

		static int RunLocal(string[] args)
		{
			if (!TryValidateArguments(args, new[] { "--toolbox" }, maximumPositionals: 1, out string? error))
			{
				return UsageError(error!);
			}

			string? packageDir = GetFirstPositional(args, new[] { "--toolbox" });
			string? toolboxExe = GetOptionValue(args, "--toolbox") ?? Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_EXE");
			if (String.IsNullOrWhiteSpace(packageDir))
			{
				return UsageError("run-local requires a package directory.");
			}

			string fullPackageDir = Path.GetFullPath(packageDir);
			if (!Directory.Exists(fullPackageDir))
			{
				throw new DirectoryNotFoundException($"Tool package directory does not exist: {fullPackageDir}");
			}
			FileReference manifestFile = ToolManifestJson.GetManifestFile(new DirectoryReference(fullPackageDir));
			if (!FileReference.Exists(manifestFile))
			{
				throw new FileNotFoundException($"Tool package manifest does not exist: {manifestFile.FullName}", manifestFile.FullName);
			}

			string toolboxFileName = ResolveToolboxExecutable(toolboxExe);
			ProcessStartInfo startInfo = new ProcessStartInfo(toolboxFileName)
			{
				UseShellExecute = false,
			};
			startInfo.ArgumentList.Add("-NoUpdate");
			startInfo.ArgumentList.Add($"-LocalTool={fullPackageDir}");
			startInfo.ArgumentList.Add("-ShowTools");
			using Process? process = Process.Start(startInfo);
			if (process == null)
			{
				Console.Error.WriteLine($"Failed to start Toolbox: {toolboxFileName}");
				return 1;
			}
			Console.WriteLine($"Started Toolbox with local package: {fullPackageDir}");
			return 0;
		}

		static FileReference ResolveManifestFile(string input)
		{
			string fullPath = Path.GetFullPath(input);
			if (Directory.Exists(fullPath))
			{
				return ToolManifestJson.GetManifestFile(new DirectoryReference(fullPath));
			}
			return new FileReference(fullPath);
		}

		internal static string ResolveToolboxExecutable(string? configuredPath, string? cliDirectory = null)
		{
			if (!String.IsNullOrWhiteSpace(configuredPath))
			{
				string fullConfiguredPath = Path.GetFullPath(configuredPath);
				if (!File.Exists(fullConfiguredPath))
				{
					throw new FileNotFoundException($"Configured Toolbox executable does not exist: {fullConfiguredPath}", fullConfiguredPath);
				}
				return fullConfiguredPath;
			}

			cliDirectory ??= AppContext.BaseDirectory;
			string defaultToolboxFileName = OperatingSystem.IsWindows() ? "UnrealToolbox.exe" : "UnrealToolbox";
			string localExecutable = Path.Combine(cliDirectory, defaultToolboxFileName);
			if (File.Exists(localExecutable))
			{
				return localExecutable;
			}

			if (String.Equals(Path.GetFileName(Path.TrimEndingDirectorySeparator(cliDirectory)), "cli", StringComparison.OrdinalIgnoreCase))
			{
				string bundledExecutable = Path.GetFullPath(Path.Combine(cliDirectory, "..", defaultToolboxFileName));
				if (File.Exists(bundledExecutable))
				{
					return bundledExecutable;
				}
			}

			throw new FileNotFoundException($"Toolbox executable was not found for CLI directory {cliDirectory}. Pass --toolbox or set UNREAL_TOOLBOX_EXE.", localExecutable);
		}

		static string? GetFirstValue(string[] args)
		{
			foreach (string arg in args)
			{
				if (!arg.StartsWith("-", StringComparison.Ordinal))
				{
					return arg;
				}
			}
			return null;
		}

		static string? GetFirstPositional(string[] args, IReadOnlyCollection<string> valueOptions)
		{
			for (int idx = 0; idx < args.Length; idx++)
			{
				string arg = args[idx];
				if (valueOptions.Any(x => arg.Equals(x, StringComparison.OrdinalIgnoreCase)))
				{
					idx++;
					continue;
				}
				if (valueOptions.Any(x => arg.StartsWith(x + "=", StringComparison.OrdinalIgnoreCase)))
				{
					continue;
				}
				if (!arg.StartsWith("-", StringComparison.Ordinal))
				{
					return arg;
				}
			}
			return null;
		}

		static IReadOnlyList<string> GetOptionValues(string[] args, string optionName)
		{
			List<string> values = new List<string>();
			for (int idx = 0; idx < args.Length; idx++)
			{
				if (args[idx].Equals(optionName, StringComparison.OrdinalIgnoreCase))
				{
					values.Add(GetRequiredOptionValue(args, idx, optionName));
				}
				string prefix = optionName + "=";
				if (args[idx].StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
				{
					values.Add(args[idx].Substring(prefix.Length));
				}
			}
			return values;
		}

		static Dictionary<string, string>? ParseParameters(string[] args)
		{
			Dictionary<string, string>? parameters = null;
			HashSet<string>? parameterKeys = null;
			foreach (string value in GetOptionValues(args, "--param"))
			{
				int separatorIdx = value.IndexOf('=');
				if (separatorIdx <= 0)
				{
					throw new ArgumentException("--param values must be key=value.");
				}

				string key = value.Substring(0, separatorIdx);
				parameterKeys ??= new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				if (!parameterKeys.Add(key))
				{
					throw new ArgumentException("--param keys must be unique without regard to case.");
				}

				parameters ??= new Dictionary<string, string>();
				parameters.Add(key, value.Substring(separatorIdx + 1));
			}
			return parameters;
		}

		static string? GetOptionValue(string[] args, string optionName)
		{
			for (int idx = 0; idx < args.Length; idx++)
			{
				if (args[idx].Equals(optionName, StringComparison.OrdinalIgnoreCase))
				{
					return GetRequiredOptionValue(args, idx, optionName);
				}
				string prefix = optionName + "=";
				if (args[idx].StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
				{
					return args[idx].Substring(prefix.Length);
				}
			}
			return null;
		}

		static bool TryValidateArguments(string[] args, IReadOnlyCollection<string> valueOptions, int maximumPositionals, out string? error, IReadOnlyCollection<string>? repeatableOptions = null)
		{
			int positionalCount = 0;
			HashSet<string> specifiedOptions = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			for (int idx = 0; idx < args.Length; idx++)
			{
				string arg = args[idx];
				if (!arg.StartsWith("-", StringComparison.Ordinal))
				{
					positionalCount++;
					continue;
				}

				int equalsIdx = arg.IndexOf('=');
				string optionName = equalsIdx >= 0 ? arg.Substring(0, equalsIdx) : arg;
				if (!valueOptions.Contains(optionName, StringComparer.OrdinalIgnoreCase))
				{
					error = $"Unknown option '{optionName}'.";
					return false;
				}
				bool isRepeatable = repeatableOptions != null && repeatableOptions.Contains(optionName, StringComparer.OrdinalIgnoreCase);
				if (!isRepeatable && !specifiedOptions.Add(optionName))
				{
					error = $"{optionName} may only be specified once.";
					return false;
				}
				if (equalsIdx >= 0)
				{
					if (equalsIdx == arg.Length - 1)
					{
						error = $"{optionName} requires a value.";
						return false;
					}
				}
				else
				{
					if (idx + 1 >= args.Length || args[idx + 1].StartsWith("-", StringComparison.Ordinal))
					{
						error = $"{optionName} requires a value.";
						return false;
					}
					idx++;
				}
			}

			if (positionalCount > maximumPositionals)
			{
				error = "Too many positional arguments were provided.";
				return false;
			}

			error = null;
			return true;
		}

		static string GetRequiredOptionValue(string[] args, int optionIndex, string optionName)
		{
			if (optionIndex + 1 >= args.Length || args[optionIndex + 1].StartsWith("-", StringComparison.Ordinal))
			{
				throw new ArgumentException($"{optionName} requires a value.");
			}
			return args[optionIndex + 1];
		}

		static bool IsHelp(string arg)
			=> arg.Equals("-h", StringComparison.OrdinalIgnoreCase)
				|| arg.Equals("--help", StringComparison.OrdinalIgnoreCase)
				|| arg.Equals("help", StringComparison.OrdinalIgnoreCase);

		static int UsageError(string message)
		{
			Console.Error.WriteLine(message);
			Console.Error.WriteLine();
			PrintUsage();
			return 1;
		}

		static void PrintUsage()
		{
			Console.WriteLine("Usage:");
			Console.WriteLine("  UnrealToolbox.Cli tool status <tool-id>");
			Console.WriteLine("  UnrealToolbox.Cli tool update <tool-id> --deployment <id> --wait-pid <pid> [--wait-pid <pid> ...]");
			Console.WriteLine("    Windows only. Toolbox must be running. JSON output. Queued does not mean installed.");
			Console.WriteLine("  UnrealToolbox.Cli tool resolve <tool-id> <launcher-id> [--data-dir <folder>]");
			Console.WriteLine("  UnrealToolbox.Cli tool run <tool-id> <launcher-id> [--data-dir <folder>] [--startup] [--raw-arguments-base64 <UTF8Base64>] -- [arguments...]");
			Console.WriteLine("    Runs locally without requiring Toolbox to be open. Preserves caller streams and returns the child exit code.");
			Console.WriteLine("  UnrealToolbox.Cli tool startup status <tool-id> <launcher-id> [--data-dir <folder>]");
			Console.WriteLine("  UnrealToolbox.Cli tool startup set <tool-id> <launcher-id> --enabled true|false [--external-trigger <Startup-file>] [--data-dir <folder>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest schema [--kind managed|tool-owned] [--out <file>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest init --out <package-dir> [--run <relative-path>]");
			Console.WriteLine("    [--command-alias <name>] [--start-menu-name <name>] [--working-directory <relative-path>] [--argument <value> ...]");
			Console.WriteLine("  UnrealToolbox.Cli manifest pack <package-dir> --out <release.zip>");
			Console.WriteLine("  UnrealToolbox.Cli manifest validate <manifest-file|package-dir> [--kind managed|tool-owned]");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-vsix <file.vsix> --out <package-dir>");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-extension --out <package-dir> --host <host> --kind <kind> --id <id>");
			Console.WriteLine("    [--display-name <name>] [--description <text>] [--icon <relative-path>] [--policy <policy>] [--management <management>]");
			Console.WriteLine("    [--version <version>] [--profile <profile>] [--param <key=value>] [--source-path <relative-path>] [--setup-url <url>] [--support-url <url>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-claude-plugin [<plugin-id>|--id <plugin-id>] --out <package-dir>");
			Console.WriteLine("    [--display-name <name>] [--description <text>] [--version <version>] [--policy <policy>] [--marketplace <name>] [--marketplace-url <url>] [--scope <user>]");
			Console.WriteLine("  UnrealToolbox.Cli terminal-run --executable <absolute-exe> --working-directory <absolute-folder> [--title <name>] [--codex-npm-root <absolute-folder>] [--close-key ctrl-c|ctrl-d|ctrl-d-then-ctrl-c|escape-then-ctrl-d] -- [arguments...]");
			Console.WriteLine("    Windows native executables only. Opens an independent console and retains a PowerShell prompt.");
			Console.WriteLine("  UnrealToolbox.Cli run-local <package-dir> [--toolbox <path-to-UnrealToolbox>]");
			Console.WriteLine("    Set UNREAL_TOOLBOX_EXE to omit --toolbox.");
			Console.WriteLine("  Use --option=<value> when an option value begins with '-'.");
		}

		static void PrintManifestUsage()
		{
			Console.WriteLine("Usage:");
			Console.WriteLine("  UnrealToolbox.Cli manifest schema [--kind managed|tool-owned] [--out <file>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest init --out <package-dir> [--run <relative-path>]");
			Console.WriteLine("    [--command-alias <name>] [--start-menu-name <name>] [--working-directory <relative-path>] [--argument <value> ...]");
			Console.WriteLine("  UnrealToolbox.Cli manifest pack <package-dir> --out <release.zip>");
			Console.WriteLine("  UnrealToolbox.Cli manifest validate <manifest-file|package-dir> [--kind managed|tool-owned]");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-vsix <file.vsix> --out <package-dir>");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-extension --out <package-dir> --host <host> --kind <kind> --id <id>");
			Console.WriteLine("    [--display-name <name>] [--description <text>] [--icon <relative-path>] [--policy <policy>] [--management <management>]");
			Console.WriteLine("    [--version <version>] [--profile <profile>] [--param <key=value>] [--source-path <relative-path>] [--setup-url <url>] [--support-url <url>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-claude-plugin [<plugin-id>|--id <plugin-id>] --out <package-dir>");
			Console.WriteLine("    [--display-name <name>] [--description <text>] [--version <version>] [--policy <policy>] [--marketplace <name>] [--marketplace-url <url>] [--scope <user>]");
			Console.WriteLine("  Use --option=<value> when an option value begins with '-'.");
			Console.WriteLine("  Publisher guide (source): UnrealToolbox-Docs/TOOL_PUBLISHING.md");
		}
	}
}
