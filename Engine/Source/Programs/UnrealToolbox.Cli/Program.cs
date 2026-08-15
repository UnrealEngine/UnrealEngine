// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using EpicGames.Core;
using UnrealToolbox;

namespace UnrealToolbox.Cli
{
	static class Program
	{
		static int Main(string[] args)
		{
			try
			{
				if (args.Length == 0 || IsHelp(args[0]))
				{
					PrintUsage();
					return args.Length == 0 ? 1 : 0;
				}

				return args[0].ToLowerInvariant() switch
				{
					"manifest" => RunManifest(args.Skip(1).ToArray()),
					"run-local" => RunLocal(args.Skip(1).ToArray()),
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
			if (args.Length == 0 || IsHelp(args[0]))
			{
				PrintManifestUsage();
				return args.Length == 0 ? 1 : 0;
			}

			return args[0].ToLowerInvariant() switch
			{
				"schema" => RunSchema(args.Skip(1).ToArray()),
				"init" => RunInit(args.Skip(1).ToArray()),
				"validate" => RunValidate(args.Skip(1).ToArray()),
				"add-vsix" => RunAddVsix(args.Skip(1).ToArray()),
				"add-extension" => RunAddExtension(args.Skip(1).ToArray()),
				"add-claude-plugin" => RunAddClaudePlugin(args.Skip(1).ToArray()),
				_ => UsageError($"Unknown manifest command '{args[0]}'."),
			};
		}

		static int RunSchema(string[] args)
		{
			if (!TryValidateArguments(args, new[] { "--out" }, maximumPositionals: 0, out string? error))
			{
				return UsageError(error!);
			}

			string? outputFile = GetOptionValue(args, "--out");
			if (String.IsNullOrWhiteSpace(outputFile))
			{
				ToolManifestSchema.Write(Console.OpenStandardOutput());
				Console.WriteLine();
			}
			else
			{
				ToolManifestSchema.Write(new FileReference(outputFile));
				Console.WriteLine($"Wrote schema: {Path.GetFullPath(outputFile)}");
			}
			return 0;
		}

		static int RunInit(string[] args)
		{
			string? outputDir = null;
			for (int idx = 0; idx < args.Length; idx++)
			{
				string arg = args[idx];
				if (arg.Equals("--out", StringComparison.OrdinalIgnoreCase))
				{
					if (outputDir != null)
					{
						return UsageError("manifest init accepts --out only once.");
					}
					outputDir = GetRequiredOptionValue(args, idx, "--out");
					idx++;
					continue;
				}

				const string OutputPrefix = "--out=";
				if (arg.StartsWith(OutputPrefix, StringComparison.OrdinalIgnoreCase))
				{
					if (outputDir != null)
					{
						return UsageError("manifest init accepts --out only once.");
					}
					outputDir = arg.Substring(OutputPrefix.Length);
					continue;
				}

				return UsageError($"manifest init does not support argument '{arg}'.");
			}
			if (String.IsNullOrWhiteSpace(outputDir))
			{
				return UsageError("manifest init requires --out <package-dir>.");
			}

			FileReference manifestFile = ToolManifestAuthoring.InitPackage(new DirectoryReference(outputDir));
			Console.WriteLine($"Initialized manifest: {manifestFile.FullName}");
			return 0;
		}

		static int RunValidate(string[] args)
		{
			if (!TryValidateArguments(args, Array.Empty<string>(), maximumPositionals: 1, out string? error))
			{
				return UsageError(error!);
			}

			string? input = GetFirstValue(args);
			if (String.IsNullOrWhiteSpace(input))
			{
				return UsageError("manifest validate requires a Toolbox.json file or package directory.");
			}

			FileReference manifestFile = ResolveManifestFile(input);
			DirectoryReference packageDir = manifestFile.Directory ?? throw new InvalidDataException($"Tool manifest file has no package directory: {manifestFile.FullName}");
			ToolConfig config = ToolManifestJson.Load(manifestFile);
			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir);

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

		static string ResolveToolboxExecutable(string? configuredPath)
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

			string defaultToolboxFileName = OperatingSystem.IsWindows() ? "UnrealToolbox.exe" : "UnrealToolbox";
			string localExecutable = Path.Combine(AppContext.BaseDirectory, defaultToolboxFileName);
			if (File.Exists(localExecutable))
			{
				return localExecutable;
			}

			throw new FileNotFoundException($"Toolbox executable was not found next to the CLI: {localExecutable}. Pass --toolbox or set UNREAL_TOOLBOX_EXE.", localExecutable);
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
			Console.WriteLine("  UnrealToolbox.Cli manifest schema [--out <file>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest init --out <package-dir>");
			Console.WriteLine("  UnrealToolbox.Cli manifest validate <Toolbox.json|package-dir>");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-vsix <file.vsix> --out <package-dir>");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-extension --out <package-dir> --host <host> --kind <kind> --id <id>");
			Console.WriteLine("    [--display-name <name>] [--description <text>] [--icon <relative-path>] [--policy <policy>] [--management <management>]");
			Console.WriteLine("    [--version <version>] [--profile <profile>] [--param <key=value>] [--source-path <relative-path>] [--setup-url <url>] [--support-url <url>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-claude-plugin [<plugin-id>|--id <plugin-id>] --out <package-dir>");
			Console.WriteLine("    [--display-name <name>] [--description <text>] [--version <version>] [--policy <policy>] [--marketplace <name>] [--marketplace-url <url>] [--scope <user>]");
			Console.WriteLine("  UnrealToolbox.Cli run-local <package-dir> [--toolbox <path-to-UnrealToolbox>]");
			Console.WriteLine("    Set UNREAL_TOOLBOX_EXE to omit --toolbox.");
			Console.WriteLine("  Use --option=<value> when an option value begins with '-'.");
		}

		static void PrintManifestUsage()
		{
			Console.WriteLine("Usage:");
			Console.WriteLine("  UnrealToolbox.Cli manifest schema [--out <file>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest init --out <package-dir>");
			Console.WriteLine("  UnrealToolbox.Cli manifest validate <Toolbox.json|package-dir>");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-vsix <file.vsix> --out <package-dir>");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-extension --out <package-dir> --host <host> --kind <kind> --id <id>");
			Console.WriteLine("    [--display-name <name>] [--description <text>] [--icon <relative-path>] [--policy <policy>] [--management <management>]");
			Console.WriteLine("    [--version <version>] [--profile <profile>] [--param <key=value>] [--source-path <relative-path>] [--setup-url <url>] [--support-url <url>]");
			Console.WriteLine("  UnrealToolbox.Cli manifest add-claude-plugin [<plugin-id>|--id <plugin-id>] --out <package-dir>");
			Console.WriteLine("    [--display-name <name>] [--description <text>] [--version <version>] [--policy <policy>] [--marketplace <name>] [--marketplace-url <url>] [--scope <user>]");
			Console.WriteLine("  Use --option=<value> when an option value begins with '-'.");
		}
	}
}
