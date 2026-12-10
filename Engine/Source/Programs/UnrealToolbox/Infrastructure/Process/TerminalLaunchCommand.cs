// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text;
using System.Text.Json;

namespace UnrealToolbox
{
	/// <summary>The argument-only handoff shared by Windows and macOS terminal backends.</summary>
	/// <remarks>
	/// Windows executable suffix validation is backend policy. macOS uses its executable loader.
	/// Each backend owns terminal startup and input while sharing the argv, directory, and Close contract.
	/// </remarks>
	internal sealed record TerminalLaunchCommand(string Executable, string WorkingDirectory, IReadOnlyList<string> Arguments)
	{
		public string? Title { get; init; }
		public string? CodexNpmPackageRoot { get; init; }
		public string CloseKey { get; init; } = "ctrl-c";
		public string? NodeEntrypoint { get; init; }

		internal bool RequiresNodeEntrypoint
		{
			get
			{
				if (NodeEntrypoint != null)
				{
					return true;
				}
				bool? image = ReadNodeRuntimeImage(Executable);
				return image != false && (image == true || IsNodeRuntime(Executable) || GetNodeEntrypoint() != null);
			}
		}

		internal string? GetNodeEntrypoint()
		{
			if (NodeEntrypoint != null)
			{
				return NodeEntrypoint;
			}
			bool? image = ReadNodeRuntimeImage(Executable);
			if (image == false)
			{
				return null;
			}
			int main = FindNodeMainArgument(Arguments);
			if (main < 0)
			{
				return null;
			}
			string path;
			try
			{
				path = Path.GetFullPath(Arguments[main], WorkingDirectory);
			}
			catch (ArgumentException)
			{
				return null;
			}
			try
			{
				return ResolveNodeEntrypoint(path);
			}
			catch (Exception exception) when (exception is Win32Exception or NotSupportedException or UnauthorizedAccessException or IOException or JsonException or InvalidOperationException or System.Security.SecurityException)
			{
				// Keep an unreadable candidate guarded without classifying an opaque image as Node.
				return image == true || IsNodeRuntime(Executable) || File.Exists(path) || Directory.Exists(path)
					|| Path.GetExtension(path).ToUpperInvariant() is ".JS" or ".CJS" or ".MJS" or ".TS" or ".CTS" or ".MTS" ? path : null;
			}
		}

		// -1 has no main script, -2 has incomplete or unrecognized runtime options.
		internal static int FindNodeMainArgument(IReadOnlyList<string> arguments, List<string?>? preloads = null)
		{
			bool evaluatesCode = false;
			for (int index = 0; index < arguments.Count; index++)
			{
				string argument = NormalizeNodeOption(arguments[index]);
				if (argument == "--")
				{
					return !evaluatesCode && index + 1 < arguments.Count ? index + 1 : -1;
				}
				if (argument == "-")
				{
					return -2;
				}
				if (!argument.StartsWith("-", StringComparison.Ordinal))
				{
					return evaluatesCode || argument.Length == 0 ? -1 : index;
				}
				if (argument is "--require" or "-r" or "--import" or "--loader" or "--experimental-loader")
				{
					if (++index >= arguments.Count)
					{
						return -2;
					}
					preloads?.Add(arguments[index]);
				}
				else if (argument.StartsWith("--require=", StringComparison.Ordinal) || argument.StartsWith("--import=", StringComparison.Ordinal)
					|| argument.StartsWith("--loader=", StringComparison.Ordinal) || argument.StartsWith("--experimental-loader=", StringComparison.Ordinal)
					|| argument.StartsWith("-r", StringComparison.Ordinal) && argument.Length > 2)
				{
					string original = arguments[index];
					preloads?.Add(argument.StartsWith("-r", StringComparison.Ordinal) ? original[2..] : original[(original.IndexOf('=', StringComparison.Ordinal) + 1)..]);
				}
				else if (argument is "--print" or "-p")
				{
					if (index + 1 < arguments.Count && arguments[index + 1].Length > 0 && !arguments[index + 1].StartsWith("-", StringComparison.Ordinal))
					{
						index++;
						evaluatesCode = true;
						preloads?.Add(null);
					}
				}
				else if (argument is "--eval" or "-e" or "-pe")
				{
					if (++index >= arguments.Count)
					{
						return -2;
					}
					evaluatesCode = true;
					// Eval code can load a CLI without a main file or declared preload.
					preloads?.Add(null);
				}
				else if (argument.StartsWith("--eval=", StringComparison.Ordinal) || argument.StartsWith("--print=", StringComparison.Ordinal))
				{
					evaluatesCode = true;
					preloads?.Add(null);
				}
				else if (argument is "--version" or "-v" or "--help" or "-h" or "--v8-options")
				{
					return -1;
				}
				else if (argument is "--check" or "-c")
				{
					evaluatesCode = true;
				}
				else if (argument is "--conditions" or "-C" or "--title" or "--icu-data-dir" or "--openssl-config" or "--redirect-warnings"
					or "--env-file" or "--env-file-if-exists" or "--diagnostic-dir" or "--input-type" or "--inspect-port"
					or "--max-old-space-size" or "--max-semi-space-size" or "--stack-size")
				{
					if (++index >= arguments.Count)
					{
						return -2;
					}
				}
				else if (argument is "--trace-warnings" or "--trace-deprecation" or "--no-warnings" or "--enable-source-maps"
					or "--preserve-symlinks" or "--preserve-symlinks-main" or "--inspect" or "--inspect-brk" or "--inspect-wait"
					or "--use-strict" or "--experimental-strip-types" or "--experimental-transform-types" or "--experimental-vm-modules"
					or "--experimental-default-config-file"
					or "--expose-gc" or "--prof" or "--no-deprecation" or "--throw-deprecation" or "--trace-uncaught"
					|| argument.StartsWith("--", StringComparison.Ordinal) && argument.Contains('=', StringComparison.Ordinal))
				{
					continue;
				}
				else
				{
					return -2;
				}
			}
			return -1;
		}

		internal static string NormalizeNodeOption(string argument)
		{
			if (!argument.StartsWith("--", StringComparison.Ordinal))
			{
				return argument;
			}
			int separator = argument.IndexOf('=', StringComparison.Ordinal);
			return separator < 0 ? argument.Replace('_', '-') : argument[..separator].Replace('_', '-') + argument[separator..];
		}

		internal static string ResolveNodeEntrypoint(string path, string? directory = null)
		{
			if (path.StartsWith("file:", StringComparison.OrdinalIgnoreCase) && Uri.TryCreate(path, UriKind.Absolute, out Uri? uri) && uri.IsFile)
			{
				path = uri.LocalPath;
			}
			path = directory == null ? Path.GetFullPath(path) : Path.GetFullPath(path, directory);
			string[] extensions = { ".js", ".json", ".node" };
			string? file = new[] { path }.Concat(extensions.Select(extension => path + extension)).FirstOrDefault(File.Exists);
			if (file != null)
			{
				return file;
			}
			if (!Directory.Exists(path))
			{
				throw new FileNotFoundException("The Node entrypoint could not be read.");
			}
			List<string> candidates = new List<string>();
			string package = Path.Combine(path, "package.json");
			if (File.Exists(package))
			{
				using FileStream metadata = File.OpenRead(package);
				if (metadata.Length > 1024 * 1024)
				{
					throw new InvalidDataException("The Node directory metadata is too large.");
				}
				byte[] bytes = new byte[checked((int)metadata.Length)];
				metadata.ReadExactly(bytes);
				using JsonDocument document = JsonDocument.Parse(bytes);
				if (document.RootElement.TryGetProperty("main", out JsonElement main) && main.ValueKind == JsonValueKind.String
					&& main.GetString() is string mainPath && mainPath.Length > 0)
				{
					string entrypoint = Path.GetFullPath(mainPath, path);
					candidates.Add(entrypoint);
					candidates.AddRange(extensions.Select(extension => entrypoint + extension));
					candidates.AddRange(extensions.Select(extension => Path.Combine(entrypoint, "index") + extension));
				}
			}
			candidates.AddRange(extensions.Select(extension => Path.Combine(path, "index") + extension));
			return candidates.FirstOrDefault(File.Exists) ?? throw new FileNotFoundException("The Node directory entrypoint could not be read.");
		}

		internal static bool IsNodeRuntime(string executable)
		{
			string name = Path.GetFileNameWithoutExtension(executable);
			return String.Equals(name, "node", StringComparison.OrdinalIgnoreCase) || String.Equals(name, "nodejs", StringComparison.OrdinalIgnoreCase)
				|| String.Equals(name, "node-lts", StringComparison.OrdinalIgnoreCase)
				|| name.StartsWith("node", StringComparison.OrdinalIgnoreCase) && name.Length > 4 && name.AsSpan(4).IndexOfAnyExceptInRange('0', '9') < 0;
		}

		internal static bool IsNodeRuntimeImage(string? path)
			=> ReadNodeRuntimeImage(path) == true;

		internal static bool? ClassifyRuntimeImageName(string identity)
		{
			string name = identity.StartsWith("com.apple.", StringComparison.Ordinal) ? identity[10..] : identity;
			if (IsNodeRuntime(name) || identity == "org.nodejs.node")
			{
				return true;
			}
			// Unrecognized metadata names can belong to a vendor's Node build.
			return Path.GetFileNameWithoutExtension(Path.GetFileNameWithoutExtension(name)).ToUpperInvariant() switch
			{
				"CMD" or "POWERSHELL" or "PWSH" or "DOTNET" or "PYTHON" or "PYTHON3" or "JAVA" or "JAVAW" or "RUBY" or "WSCRIPT" or "CSCRIPT" or "FINDSTR" or "WHERE"
					or "CAT" or "ENV" or "SH" or "BASH" or "ZSH" => false,
				_ => null,
			};
		}

		internal static bool? ReadNodeRuntimeImage(string? path)
		{
			if (path == null || !OperatingSystem.IsWindows() && !OperatingSystem.IsMacOS())
			{
				return null;
			}
			if (OperatingSystem.IsMacOS())
			{
				return ReadMacNodeRuntimeImage(path);
			}
			try
			{
				// Renamed Windows runtimes retain their original filename in the version resource.
				FileVersionInfo version = FileVersionInfo.GetVersionInfo(path);
				return version.ProductName == "Node.js" || version.FileDescription == "Node.js JavaScript Runtime"
					? true : ClassifyRuntimeImageName(version.OriginalFilename ?? String.Empty);
			}
			catch (Exception exception) when (exception is Win32Exception or IOException or UnauthorizedAccessException or ArgumentException or System.Security.SecurityException)
			{
				return null;
			}
		}

		[SupportedOSPlatform("macos")]
		static bool? ReadMacNodeRuntimeImage(string path)
		{
			IntPtr url = IntPtr.Zero;
			IntPtr code = IntPtr.Zero;
			IntPtr information = IntPtr.Zero;
			IntPtr key = IntPtr.Zero;
			try
			{
				byte[] bytes = Encoding.UTF8.GetBytes(path);
				url = CFURLCreateFromFileSystemRepresentation(IntPtr.Zero, bytes, bytes.Length, false);
				if (url == IntPtr.Zero || SecStaticCodeCreateWithPath(url, 0, out code) != 0 || SecCodeCopySigningInformation(code, 0, out information) != 0)
				{
					return null;
				}
				key = CFStringCreateWithCString(IntPtr.Zero, "identifier", 0x08000100);
				IntPtr identifier = CFDictionaryGetValue(information, key);
				byte[] name = new byte[1024];
				if (identifier == IntPtr.Zero || !CFStringGetCString(identifier, name, name.Length, 0x08000100))
				{
					return null;
				}
				// Signed renamed Node binaries retain the CodeDirectory identifier. Unsigned images remain unknown.
				string value = Encoding.UTF8.GetString(name.AsSpan(0, Array.IndexOf(name, (byte)0)));
				return ClassifyRuntimeImageName(value);
			}
			finally
			{
				foreach (IntPtr value in new[] { key, information, code, url })
				{
					if (value != IntPtr.Zero)
					{
						CFRelease(value);
					}
				}
			}
		}

		[DllImport("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")]
		static extern IntPtr CFURLCreateFromFileSystemRepresentation(IntPtr allocator, byte[] path, nint length, [MarshalAs(UnmanagedType.I1)] bool isDirectory);
		[DllImport("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")]
		static extern IntPtr CFStringCreateWithCString(IntPtr allocator, [MarshalAs(UnmanagedType.LPUTF8Str)] string value, uint encoding);
		[DllImport("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")]
		static extern IntPtr CFDictionaryGetValue(IntPtr dictionary, IntPtr key);
		[DllImport("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")]
		[return: MarshalAs(UnmanagedType.I1)]
		static extern bool CFStringGetCString(IntPtr value, [Out] byte[] buffer, nint size, uint encoding);
		[DllImport("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")]
		static extern void CFRelease(IntPtr value);
		[DllImport("/System/Library/Frameworks/Security.framework/Security")]
		static extern int SecStaticCodeCreateWithPath(IntPtr path, uint flags, out IntPtr code);
		[DllImport("/System/Library/Frameworks/Security.framework/Security")]
		static extern int SecCodeCopySigningInformation(IntPtr code, uint flags, out IntPtr information);

		public static TerminalLaunchCommand Parse(IReadOnlyList<string> arguments)
		{
			int separator = 0;
			while (separator < arguments.Count && arguments[separator] != "--")
			{
				separator += 2;
			}
			if (separator < 4 || separator >= arguments.Count)
			{
				throw new ArgumentException("Expected --executable <path> --working-directory <path> -- <arguments>.");
			}
			string? executable = null;
			string? directory = null;
			string? title = null;
			string? package = null;
			string? closeKey = null;
			string? nodeEntrypoint = null;
			for (int index = 0; index < separator; index += 2)
			{
				switch (arguments[index])
				{
					case "--executable" when executable == null:
						executable = arguments[index + 1];
						break;
					case "--working-directory" when directory == null:
						directory = arguments[index + 1];
						break;
					case "--title" when title == null:
						title = arguments[index + 1];
						break;
					case "--codex-npm-root" when package == null:
						package = arguments[index + 1];
						break;
					case "--close-key" when closeKey == null:
						closeKey = arguments[index + 1];
						break;
					case "--node-entrypoint" when nodeEntrypoint == null:
						nodeEntrypoint = arguments[index + 1];
						break;
					default:
						throw new ArgumentException("Unknown or repeated terminal helper option.");
				}
			}
			TerminalLaunchCommand command = new TerminalLaunchCommand(executable ?? String.Empty, directory ?? String.Empty, arguments.Skip(separator + 1).ToArray())
			{
				Title = title,
				CodexNpmPackageRoot = package,
				CloseKey = closeKey ?? "ctrl-c",
				NodeEntrypoint = nodeEntrypoint,
			};
			command.Validate();
			bool? image = ReadNodeRuntimeImage(command.Executable);
			return command with { NodeEntrypoint = command.NodeEntrypoint ?? (image == true || image != false && IsNodeRuntime(command.Executable) ? command.GetNodeEntrypoint() : null) };
		}

		public void Validate()
		{
			if (NodeEntrypoint != null && (NodeEntrypoint.Contains('\0', StringComparison.Ordinal) || !Path.IsPathFullyQualified(NodeEntrypoint)))
			{
				throw new ArgumentException("The Node entrypoint must be a fully qualified path without NUL characters.");
			}
			if (CloseKey is not ("ctrl-c" or "ctrl-d" or "ctrl-d-then-ctrl-c" or "escape-then-ctrl-d"))
			{
				throw new ArgumentException("The terminal close key must be ctrl-c, ctrl-d, ctrl-d-then-ctrl-c or escape-then-ctrl-d.");
			}
			if (Title != null && (String.IsNullOrWhiteSpace(Title) || Title.Length > 256 || Title.Any(Char.IsControl)))
			{
				throw new ArgumentException("The terminal title must be a short single-line name.");
			}
			if (CodexNpmPackageRoot != null && (CodexNpmPackageRoot.Contains('\0', StringComparison.Ordinal) || !Path.IsPathFullyQualified(CodexNpmPackageRoot)))
			{
				throw new ArgumentException("The Codex npm package directory must be a fully qualified path without NUL characters.");
			}
			if (String.IsNullOrEmpty(Executable) || Executable.Contains('\0', StringComparison.Ordinal) || !Path.IsPathFullyQualified(Executable))
			{
				throw new ArgumentException("The terminal executable must be a fully qualified path without NUL characters.");
			}
			if (!OperatingSystem.IsMacOS() && !IsNativeExecutable(Executable))
			{
				throw new ArgumentException("Run in terminal currently supports native .exe and .com executables, not scripts or batch launchers.");
			}
			if (String.IsNullOrEmpty(WorkingDirectory) || WorkingDirectory.Contains('\0', StringComparison.Ordinal) || !Path.IsPathFullyQualified(WorkingDirectory))
			{
				throw new ArgumentException("The terminal working directory must be a fully qualified path without NUL characters.");
			}
			if (Arguments == null || Arguments.Any(argument => argument == null || argument.Contains('\0', StringComparison.Ordinal)))
			{
				throw new ArgumentException("Terminal arguments cannot contain null entries or NUL characters.");
			}
		}

		public static bool IsNativeExecutable(string executable)
			=> String.Equals(Path.GetExtension(executable), ".exe", StringComparison.OrdinalIgnoreCase)
				|| String.Equals(Path.GetExtension(executable), ".com", StringComparison.OrdinalIgnoreCase);

		public IReadOnlyList<string> ToHelperArguments()
		{
			Validate();
			List<string> arguments = new List<string> { "terminal-run", "--executable", Executable, "--working-directory", WorkingDirectory };
			if (Title != null)
			{
				arguments.AddRange(new[] { "--title", Title });
			}
			if (CodexNpmPackageRoot != null)
			{
				arguments.AddRange(new[] { "--codex-npm-root", CodexNpmPackageRoot });
			}
			if (CloseKey != "ctrl-c")
			{
				arguments.AddRange(new[] { "--close-key", CloseKey });
			}
			if (NodeEntrypoint != null)
			{
				arguments.AddRange(new[] { "--node-entrypoint", NodeEntrypoint });
			}
			arguments.Add("--");
			return arguments.Concat(Arguments).ToArray();
		}
	}
}
