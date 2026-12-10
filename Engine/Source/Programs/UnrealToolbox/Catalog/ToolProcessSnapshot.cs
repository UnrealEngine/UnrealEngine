// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Win32.SafeHandles;

namespace UnrealToolbox
{
	internal delegate IReadOnlyDictionary<string, ToolRuntimeStatus> ToolRuntimeProbe(IReadOnlyCollection<string> executablePaths, CancellationToken cancellationToken);

	/// <summary>Shares process observations between passive status displays and fresh operation checks.</summary>
	sealed class ToolProcessSnapshot
	{
		internal sealed record ProcessInfo(string? Name, string? ExecutablePath, int Id = 0, DateTime? StartedUtc = null, string? CommandLine = null, IReadOnlyList<string>? Arguments = null, string? NodeOptions = "", string? WorkingDirectory = null, string? InitialWorkingDirectory = null);

		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int sysctl(int[] name, uint nameLength, byte[]? data, ref nuint dataLength, IntPtr newData, nuint newDataLength);

		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern IntPtr realpath([MarshalAs(UnmanagedType.LPUTF8Str)] string path, [Out] byte[] resolved);

		[DllImport("ntdll.dll")]
		static extern int NtQueryInformationProcess(SafeProcessHandle process, int informationClass, [Out] IntPtr[] information, int informationLength, out int returnedLength);

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool ReadProcessMemory(SafeProcessHandle process, IntPtr address, [Out] byte[] data, nuint size, out nuint bytesRead);

		static readonly HashSet<string> s_sharedLaunchers = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
		{
			"cmd", "powershell", "pwsh", "sh", "bash", "zsh", "python", "python3", "node", "dotnet", "java", "javaw", "ruby", "env", "open", "wscript", "cscript",
		};
		// Share image classification across tools that use the same process observation.
		static readonly ConditionalWeakTable<IReadOnlyList<ProcessInfo>, ConcurrentDictionary<string, bool?>> s_nodeRuntimeImages = new ConditionalWeakTable<IReadOnlyList<ProcessInfo>, ConcurrentDictionary<string, bool?>>();
		readonly object _lockObject = new object();
		readonly Func<CancellationToken, IReadOnlyList<ProcessInfo>> _readProcesses;
		IReadOnlyList<ProcessInfo>? _processes;
		long _observedAt;

		public ToolProcessSnapshot() : this(ReadProcesses)
		{
		}

		internal ToolProcessSnapshot(Func<CancellationToken, IReadOnlyList<ProcessInfo>> readProcesses) => _readProcesses = readProcesses;

		// Preserve distinct files in case-sensitive directories. Physical aliases resolve below.
		internal static StringComparer PathComparer => StringComparer.Ordinal;
		internal static bool IsSharedLauncher(string executable) => s_sharedLaunchers.Contains(Path.GetFileNameWithoutExtension(executable)) || TerminalLaunchCommand.IsNodeRuntime(executable);

		internal static (ulong Volume, UInt128 Index) ReadFileIdentity(SafeFileHandle file)
			=> FileIdentity.Read(file);

		internal IReadOnlyList<ProcessInfo> Observe(bool requireFresh, CancellationToken cancellationToken)
		{
			lock (_lockObject)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (!requireFresh && _processes != null && Stopwatch.GetElapsedTime(_observedAt) < TimeSpan.FromSeconds(3))
				{
					return _processes;
				}
				IReadOnlyList<ProcessInfo> processes;
				try
				{
					processes = _readProcesses(cancellationToken);
				}
				catch (Exception exception) when (exception is Win32Exception or InvalidOperationException or NotSupportedException or UnauthorizedAccessException or IOException)
				{
					processes = new[] { new ProcessInfo(null, null) };
				}
				cancellationToken.ThrowIfCancellationRequested();
				_processes = processes;
				_observedAt = Stopwatch.GetTimestamp();
				return processes;
			}
		}

		public IReadOnlyDictionary<string, ToolRuntimeStatus> Read(IReadOnlyCollection<string> executablePaths, CancellationToken cancellationToken)
			=> Match(executablePaths, Observe(false, cancellationToken), OperatingSystem.IsWindows(), cancellationToken);

		internal static IReadOnlyDictionary<string, ToolRuntimeStatus> MatchRuntime(IReadOnlyCollection<string> executablePaths,
			IReadOnlyList<ProcessInfo> processes, bool isWindows, IReadOnlyDictionary<string, string> nodeRuntimePaths, IReadOnlyList<ProcessInfo>? imageCacheOwner = null, bool includePreloads = true, CancellationToken cancellationToken = default)
		{
			if (nodeRuntimePaths.Count == 0)
			{
				return Match(executablePaths, processes, isWindows, cancellationToken);
			}
			StringComparer comparer = isWindows ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
			HashSet<string> scriptPaths = new HashSet<string>(nodeRuntimePaths.Keys, PathComparer);
			Dictionary<string, ToolRuntimeStatus> observed = new Dictionary<string, ToolRuntimeStatus>(
				Match(executablePaths.Where(path => !scriptPaths.Contains(path)).ToArray(), processes, isWindows, cancellationToken), PathComparer);
			HashSet<string> names = new HashSet<string>(nodeRuntimePaths.Values.Select(Path.GetFileNameWithoutExtension).OfType<string>(), comparer) { "node" };
			List<ProcessInfo> entrypoints = new List<ProcessInfo>();
			HashSet<string> uncertainScripts = new HashSet<string>(PathComparer);
			Dictionary<string, (ulong Volume, UInt128 Index)?> fileIdentities = new Dictionary<string, (ulong Volume, UInt128 Index)?>(PathComparer);
			(ulong Volume, UInt128 Index)? ReadObservedFileIdentity(string path)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (!fileIdentities.TryGetValue(path, out (ulong Volume, UInt128 Index)? identity))
				{
					try
					{
						using FileStream file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
						identity = ReadFileIdentity(file.SafeFileHandle);
					}
					catch (Exception exception) when (exception is Win32Exception or NotSupportedException or UnauthorizedAccessException or IOException or ArgumentException or System.Security.SecurityException)
					{
						identity = null;
					}
					cancellationToken.ThrowIfCancellationRequested();
					fileIdentities.Add(path, identity);
				}
				return identity;
			}
			foreach (ProcessInfo process in processes)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (process.Name == null && process.ExecutablePath == null)
				{
					entrypoints.Add(process);
					continue;
				}
				bool namedNode = process.Name != null && TerminalLaunchCommand.IsNodeRuntime(process.Name)
					|| process.ExecutablePath != null && TerminalLaunchCommand.IsNodeRuntime(process.ExecutablePath);
				bool? image = process.ExecutablePath != null && isWindows == OperatingSystem.IsWindows()
					? s_nodeRuntimeImages.GetValue(imageCacheOwner ?? processes, static _ => new ConcurrentDictionary<string, bool?>(PathComparer))
						.GetOrAdd(process.ExecutablePath, TerminalLaunchCommand.ReadNodeRuntimeImage) : null;
				bool nodeRuntime = image == true || namedNode && image != false;
				if (!nodeRuntime && image != false && process.ExecutablePath != null && (OperatingSystem.IsWindows() || OperatingSystem.IsMacOS()))
				{
					(ulong Volume, UInt128 Index)? identity = ReadObservedFileIdentity(process.ExecutablePath);
					nodeRuntime = identity != null && nodeRuntimePaths.Values.Any(runtime => identity == ReadObservedFileIdentity(runtime));
				}
				bool incompleteMain = false;
				void AddMatchedScript(string selected)
				{
					if (nodeRuntime && !incompleteMain)
					{
						entrypoints.Add(process with { Name = null, ExecutablePath = selected });
					}
					else
					{
						uncertainScripts.Add(selected);
					}
				}
				if (nodeRuntime || image == null)
				{
					IReadOnlyList<string>? arguments = ReadProcessArguments(process);
					string? nodeOptions = !includePreloads ? String.Empty : process.NodeOptions;
					if (nodeOptions == null)
					{
						nodeOptions = ReadProcessNodeOptions(process, out _);
					}
					IReadOnlyList<string>? options = nodeOptions == null ? null : SplitNodeOptions(nodeOptions);
					List<string?> scripts = new List<string?>();
					if (options == null)
					{
						scripts.Add(null);
					}
					else
					{
						for (int index = 0; index < options.Count; index++)
						{
							string option = TerminalLaunchCommand.NormalizeNodeOption(options[index]);
							if (option is "--require" or "-r" or "--import" or "--loader" or "--experimental-loader")
							{
								scripts.Add(++index < options.Count ? options[index] : null);
							}
							else if (option.StartsWith("--require=", StringComparison.Ordinal) || option.StartsWith("--import=", StringComparison.Ordinal)
								|| option.StartsWith("--loader=", StringComparison.Ordinal) || option.StartsWith("--experimental-loader=", StringComparison.Ordinal))
							{
								scripts.Add(option[(option.IndexOf('=', StringComparison.Ordinal) + 1)..]);
							}
							else if (option.StartsWith("-r", StringComparison.Ordinal) && option.Length > 2)
							{
								scripts.Add(option[2..]);
							}
						}
					}
					string[]? commandArguments = arguments?.Skip(1).ToArray();
					int main = commandArguments == null ? -2 : TerminalLaunchCommand.FindNodeMainArgument(commandArguments, includePreloads ? scripts : null);
					incompleteMain = main == -2;
					if (main >= 0)
					{
						scripts.Add(commandArguments![main]);
					}
					else if (main == -2)
					{
						scripts.Add(null);
						if (commandArguments != null)
						{
							// Keep candidates as uncertain evidence when an option's arity is unknown.
							scripts.AddRange(commandArguments.Where(argument => !argument.StartsWith("-", StringComparison.Ordinal)));
						}
					}
					foreach (string? script in scripts)
					{
						string? entrypoint = script;
						if (entrypoint?.StartsWith("node:", StringComparison.Ordinal) == true)
						{
							continue;
						}
						if (entrypoint != null && entrypoint.StartsWith("file:", StringComparison.OrdinalIgnoreCase)
							&& Uri.TryCreate(entrypoint, UriKind.Absolute, out Uri? uri) && uri.IsFile)
						{
							entrypoint = uri.LocalPath;
						}
						if (entrypoint != null && !Path.IsPathFullyQualified(entrypoint))
						{
							try
							{
								// A later process.chdir cannot establish the directory that loaded a relative main.
								entrypoint = process.InitialWorkingDirectory != null ? Path.GetFullPath(entrypoint, process.InitialWorkingDirectory) : null;
							}
							catch (ArgumentException)
							{
								entrypoint = null;
							}
						}
						if (entrypoint != null && isWindows == OperatingSystem.IsWindows())
						{
							try
							{
								entrypoint = TerminalLaunchCommand.ResolveNodeEntrypoint(entrypoint);
								// Resolve before basename matching so differently named symlinks retain their identity.
								entrypoint = ResolveExecutablePath(entrypoint);
								if (OperatingSystem.IsWindows() || OperatingSystem.IsMacOS())
								{
									(ulong Volume, UInt128 Index)? identity = ReadObservedFileIdentity(entrypoint);
									foreach (string selected in scriptPaths)
									{
										(ulong Volume, UInt128 Index)? selectedIdentity = ReadObservedFileIdentity(selected);
										if (identity != null && identity == selectedIdentity)
										{
											AddMatchedScript(selected);
										}
										else if (nodeRuntime && (identity == null || selectedIdentity == null))
										{
											uncertainScripts.Add(selected);
										}
									}
								}
							}
							catch (Exception exception) when (exception is Win32Exception or NotSupportedException or UnauthorizedAccessException or IOException or InvalidDataException or ArgumentException or JsonException or InvalidOperationException or System.Security.SecurityException)
							{
								entrypoint = null;
							}
						}
						if (nodeRuntime && !incompleteMain)
						{
							entrypoints.Add(process with { Name = null, ExecutablePath = entrypoint });
						}
						else if (nodeRuntime && entrypoint == null)
						{
							uncertainScripts.UnionWith(scriptPaths);
						}
						else if (entrypoint != null)
						{
							foreach (string selected in scriptPaths)
							{
								try
								{
									if (PathComparer.Equals(entrypoint, ResolveExecutablePath(selected)))
									{
										AddMatchedScript(selected);
									}
								}
								catch (Exception exception) when (exception is Win32Exception or InvalidOperationException or NotSupportedException or UnauthorizedAccessException or IOException or ArgumentException or System.Security.SecurityException)
								{
									uncertainScripts.Add(selected);
								}
							}
						}
						else if (image == null && script != null && (names.Contains(Path.GetFileNameWithoutExtension(process.Name ?? process.ExecutablePath ?? String.Empty))
							|| Path.GetExtension(script).ToUpperInvariant() is ".JS" or ".CJS" or ".MJS" or ".TS" or ".CTS" or ".MTS"))
						{
							// An opaque runtime with a relative script supplies no proof that the selected application is absent.
							uncertainScripts.UnionWith(scriptPaths);
						}
						else if (image == null && script != null && !Path.IsPathFullyQualified(script))
						{
							string candidate = Path.GetFileName(Path.TrimEndingDirectorySeparator(script));
							foreach (string selected in scriptPaths)
							{
								for (string? ancestor = selected; ancestor != null; ancestor = Path.GetDirectoryName(ancestor))
								{
									if (comparer.Equals(candidate, Path.GetFileName(ancestor))
										|| ancestor == selected && comparer.Equals(candidate, Path.GetFileNameWithoutExtension(selected)))
									{
										uncertainScripts.Add(selected);
										break;
									}
								}
							}
						}
					}
				}
			}
			foreach ((string path, ToolRuntimeStatus status) in Match(scriptPaths, entrypoints, isWindows, cancellationToken))
			{
				observed[path] = status == ToolRuntimeStatus.NotRunning && uncertainScripts.Contains(path) ? ToolRuntimeStatus.Unknown : status;
			}
			return observed;
		}

		internal static IReadOnlyList<string>? ReadProcessArguments(ProcessInfo observed)
		{
			if (observed.Arguments != null)
			{
				return observed.Arguments;
			}
			if (observed.CommandLine != null)
			{
				return CommandLineArguments.Split(observed.CommandLine);
			}
			if (observed.Id <= 0 || observed.StartedUtc == null)
			{
				return null;
			}
			try
			{
				using Process process = Process.GetProcessById(observed.Id);
				if (process.HasExited || process.StartTime.ToUniversalTime() != observed.StartedUtc)
				{
					return null;
				}
				return OperatingSystem.IsWindows() && ProcessUtils.GetProcessCommandLine(process.SafeHandle) is string commandLine
					? CommandLineArguments.Split(commandLine) : OperatingSystem.IsMacOS() ? ReadMacProcessArguments(observed.Id, out _) : null;
			}
			catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or NotSupportedException or UnauthorizedAccessException or IOException)
			{
				return null;
			}
		}

		// shortcut: CLIs loaded only through stdin or erased NODE_OPTIONS lose attribution, add persistent attribution if this must block updates.
		internal static string? ReadProcessWorkingDirectory(ProcessInfo observed)
		{
			if (observed.WorkingDirectory != null)
			{
				return observed.WorkingDirectory;
			}
			_ = ReadProcessNodeOptions(observed, out string? directory);
			return directory;
		}

		static string? ReadProcessNodeOptions(ProcessInfo observed, out string? workingDirectory)
		{
			workingDirectory = null;
			if (observed.Id <= 0 || observed.StartedUtc == null)
			{
				return null;
			}
			try
			{
				using Process process = Process.GetProcessById(observed.Id);
				if (process.HasExited || process.StartTime.ToUniversalTime() != observed.StartedUtc)
				{
					return null;
				}
				string? options = null;
				if (OperatingSystem.IsWindows())
				{
					options = ReadWindowsNodeOptions(process, out workingDirectory);
				}
				else if (OperatingSystem.IsMacOS())
				{
					workingDirectory = MacProcessInfo.ReadWorkingDirectory(observed.Id);
					options = ReadMacProcessArguments(observed.Id, out string? macOptions) != null ? macOptions : null;
				}
				if (process.HasExited)
				{
					workingDirectory = null;
					return null;
				}
				return options;
			}
			catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or NotSupportedException or UnauthorizedAccessException or IOException)
			{
				workingDirectory = null;
				return null;
			}
		}

		[SupportedOSPlatform("windows")]
		static string? ReadWindowsNodeOptions(Process process, out string? workingDirectory)
		{
			workingDirectory = null;
			IntPtr[] basic = new IntPtr[6];
			if (NtQueryInformationProcess(process.SafeHandle, 0, basic, basic.Length * IntPtr.Size, out _) != 0)
			{
				return null;
			}
			IntPtr peb = basic[1];
			int pointerSize = IntPtr.Size;
			if (pointerSize == 8)
			{
				IntPtr[] wow64 = new IntPtr[1];
				if (NtQueryInformationProcess(process.SafeHandle, 26, wow64, IntPtr.Size, out _) != 0)
				{
					return null;
				}
				if (wow64[0] != IntPtr.Zero)
				{
					peb = wow64[0];
					pointerSize = 4;
				}
			}
			IntPtr? ReadValue(IntPtr address)
			{
				byte[] data = new byte[pointerSize];
				if (!ReadProcessMemory(process.SafeHandle, address, data, (nuint)data.Length, out nuint read) || read != (nuint)data.Length)
				{
					return null;
				}
				return pointerSize == 8 ? new IntPtr(BinaryPrimitives.ReadInt64LittleEndian(data)) : new IntPtr(BinaryPrimitives.ReadUInt32LittleEndian(data));
			}
			// PEB and RTL_USER_PROCESS_PARAMETERS use the target process's pointer width.
			IntPtr? parameters = peb == IntPtr.Zero ? null : ReadValue(peb + (pointerSize == 8 ? 0x20 : 0x10));
			if (parameters == null || parameters == IntPtr.Zero)
			{
				return null;
			}
			byte[] currentDirectory = new byte[pointerSize == 8 ? 16 : 8];
			if (ReadProcessMemory(process.SafeHandle, parameters.Value + (pointerSize == 8 ? 0x38 : 0x24), currentDirectory, (nuint)currentDirectory.Length, out nuint directoryRead)
				&& directoryRead == (nuint)currentDirectory.Length)
			{
				ushort directoryLength = BinaryPrimitives.ReadUInt16LittleEndian(currentDirectory);
				IntPtr buffer = pointerSize == 8 ? new IntPtr(BinaryPrimitives.ReadInt64LittleEndian(currentDirectory.AsSpan(8)))
					: new IntPtr(BinaryPrimitives.ReadUInt32LittleEndian(currentDirectory.AsSpan(4)));
				byte[] path = new byte[directoryLength];
				if (buffer != IntPtr.Zero && directoryLength > 0 && (directoryLength & 1) == 0
					&& directoryLength <= BinaryPrimitives.ReadUInt16LittleEndian(currentDirectory.AsSpan(2))
					&& ReadProcessMemory(process.SafeHandle, buffer, path, (nuint)path.Length, out directoryRead) && directoryRead == (nuint)path.Length)
				{
					string directory = Encoding.Unicode.GetString(path);
					workingDirectory = Path.IsPathFullyQualified(directory) && !directory.Contains('\0', StringComparison.Ordinal) ? directory : null;
				}
			}
			IntPtr? environment = ReadValue(parameters.Value + (pointerSize == 8 ? 0x80 : 0x48));
			IntPtr? length = ReadValue(parameters.Value + (pointerSize == 8 ? 0x3f0 : 0x290));
			if (environment == null || environment == IntPtr.Zero || length == null)
			{
				return null;
			}
			long size = length.Value.ToInt64();
			if (size <= 0 || size > 2 * 1024 * 1024 || (size & 1) != 0)
			{
				return null;
			}
			byte[] block = new byte[(int)size];
			if (!ReadProcessMemory(process.SafeHandle, environment.Value, block, (nuint)block.Length, out nuint bytesRead) || bytesRead != (nuint)block.Length)
			{
				return null;
			}
			string text = Encoding.Unicode.GetString(block);
			int end = text.IndexOf("\0\0", StringComparison.Ordinal);
			if (end < 0)
			{
				return null;
			}
			return text[..end].Split('\0').FirstOrDefault(entry => entry.StartsWith("NODE_OPTIONS=", StringComparison.OrdinalIgnoreCase))?[13..] ?? String.Empty;
		}

		// Match Node's double-quote and escape rules for NODE_OPTIONS.
		static IReadOnlyList<string>? SplitNodeOptions(string options)
		{
			List<string> arguments = new List<string>();
			StringBuilder argument = new StringBuilder();
			bool quoted = false;
			for (int index = 0; index < options.Length; index++)
			{
				char value = options[index];
				if (value == '\\' && quoted)
				{
					if (++index == options.Length)
					{
						return null;
					}
					value = options[index];
				}
				else if (value == '"')
				{
					quoted = !quoted;
					continue;
				}
				else if (value == ' ' && !quoted)
				{
					if (argument.Length > 0)
					{
						arguments.Add(argument.ToString());
						argument.Clear();
					}
					continue;
				}
				argument.Append(value);
			}
			if (argument.Length > 0)
			{
				arguments.Add(argument.ToString());
			}
			return quoted ? null : arguments;
		}

		internal static IReadOnlyDictionary<string, ToolRuntimeStatus> Match(IReadOnlyCollection<string> executablePaths,
			IEnumerable<ProcessInfo> processes, bool isWindows, CancellationToken cancellationToken = default)
			=> Match(executablePaths, processes, isWindows,
				isWindows == OperatingSystem.IsWindows() ? ResolveExecutablePath : null, cancellationToken);

		internal static IReadOnlyDictionary<string, ToolRuntimeStatus> Match(IReadOnlyCollection<string> executablePaths,
			IEnumerable<ProcessInfo> processes, bool isWindows, Func<string, string>? resolveExecutablePath, CancellationToken cancellationToken = default)
		{
			StringComparer comparer = isWindows ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
			Dictionary<string, ToolRuntimeStatus> statuses = new Dictionary<string, ToolRuntimeStatus>(PathComparer);
			Dictionary<string, List<string>> pathsByName = new Dictionary<string, List<string>>(comparer);
			Dictionary<string, string?>? resolvedPaths = null;
			string? ResolvePath(string path)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (resolveExecutablePath == null)
				{
					return null;
				}
				resolvedPaths ??= new Dictionary<string, string?>(PathComparer);
				if (!resolvedPaths.TryGetValue(path, out string? resolved))
				{
					try
					{
						resolved = Path.GetFullPath(resolveExecutablePath(path));
					}
					catch (Exception exception) when (exception is Win32Exception or InvalidOperationException or NotSupportedException or UnauthorizedAccessException or IOException or ArgumentException or System.Security.SecurityException)
					{
						resolved = null;
					}
					cancellationToken.ThrowIfCancellationRequested();
					resolvedPaths.Add(path, resolved);
				}
				return resolved;
			}
			foreach (string executablePath in executablePaths)
			{
				string path = Path.GetFullPath(executablePath);
				statuses[path] = ToolRuntimeStatus.NotRunning;
				string name = isWindows ? Path.GetFileNameWithoutExtension(path) : Path.GetFileName(path);
				if (!pathsByName.TryGetValue(name, out List<string>? paths))
				{
					paths = new List<string>();
					pathsByName.Add(name, paths);
				}
				paths.Add(path);
				string? resolved = ResolvePath(path);
				if (resolveExecutablePath != null && resolved == null)
				{
					statuses[path] = ToolRuntimeStatus.Unknown;
				}
				if (resolved != null)
				{
					string resolvedName = isWindows ? Path.GetFileNameWithoutExtension(resolved) : Path.GetFileName(resolved);
					if (!comparer.Equals(name, resolvedName))
					{
						if (!pathsByName.TryGetValue(resolvedName, out List<string>? aliases))
						{
							aliases = new List<string>();
							pathsByName.Add(resolvedName, aliases);
						}
						aliases.Add(path);
					}
				}
			}
			HashSet<string> unknownNames = new HashSet<string>(comparer);
			bool incomplete = false;
			foreach (ProcessInfo process in processes)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (process.ExecutablePath != null)
				{
					string path = Path.GetFullPath(process.ExecutablePath);
					if (statuses.ContainsKey(path))
					{
						statuses[path] = ToolRuntimeStatus.Running;
					}
					string name = isWindows ? Path.GetFileNameWithoutExtension(path) : Path.GetFileName(path);
					if (resolveExecutablePath != null && pathsByName.TryGetValue(name, out List<string>? possiblePaths))
					{
						foreach (string possiblePath in possiblePaths)
						{
							if (statuses[possiblePath] == ToolRuntimeStatus.Running)
							{
								continue;
							}
							// Image queries can return a physical path while the registered launcher uses an ancestor junction.
							string? resolvedProcess = ResolvePath(path);
							string? resolvedTarget = ResolvePath(possiblePath);
							if (resolvedProcess == null || resolvedTarget == null)
							{
								statuses[possiblePath] = ToolRuntimeStatus.Unknown;
							}
							else if (String.Equals(resolvedProcess, resolvedTarget, StringComparison.Ordinal))
							{
								statuses[possiblePath] = ToolRuntimeStatus.Running;
							}
						}
					}
				}
				else if (process.Name == null)
				{
					incomplete = true;
				}
				else if (pathsByName.ContainsKey(process.Name))
				{
					unknownNames.Add(process.Name);
				}
			}
			foreach ((string name, List<string> paths) in pathsByName)
			{
				if (incomplete || unknownNames.Contains(name))
				{
					foreach (string path in paths)
					{
						if (statuses[path] != ToolRuntimeStatus.Running)
						{
							statuses[path] = ToolRuntimeStatus.Unknown;
						}
					}
				}
			}
			return statuses;
		}

		internal static string ResolveExecutablePath(string path)
		{
			if (OperatingSystem.IsWindows())
			{
				using FileStream file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
				return WindowsFilePath.ReadFinalPath(file.SafeFileHandle, "The executable's final path could not be read.");
			}
			if (OperatingSystem.IsMacOS())
			{
				// Darwin realpath uses filesystem names and retains the volume's case behavior.
				byte[] resolved = new byte[32768];
				if (realpath(path, resolved) != IntPtr.Zero)
				{
					return Encoding.UTF8.GetString(resolved, 0, Array.IndexOf(resolved, (byte)0));
				}
				int error = Marshal.GetLastWin32Error();
				const int ENOENT = 2;
				if (error != ENOENT)
				{
					throw new IOException("The executable's final path could not be read.", new Win32Exception(error));
				}
				// realpath refuses a missing file. The link walk below resolves it, so an absent executable reads as not running.
			}
			string root = Path.GetPathRoot(path)!;
			string current = root;
			Queue<string> pending = new Queue<string>(path[root.Length..].Split('/', StringSplitOptions.RemoveEmptyEntries));
			int links = 0;
			while (pending.TryDequeue(out string? component))
			{
				if (component == ".")
				{
					continue;
				}
				if (component == "..")
				{
					current = Path.GetDirectoryName(current) ?? root;
					continue;
				}
				string candidate = Path.Combine(current, component);
				string? target = new FileInfo(candidate).LinkTarget;
				if (target == null)
				{
					current = candidate;
					continue;
				}
				if (++links > 64)
				{
					throw new IOException("The executable has a symbolic-link loop or excessive link depth.");
				}
				if (Path.IsPathFullyQualified(target))
				{
					current = Path.GetPathRoot(target)!;
					target = target[current.Length..];
				}
				pending = new Queue<string>(target.Split('/', StringSplitOptions.RemoveEmptyEntries).Concat(pending));
			}
			return current;
		}

		internal static string? ReadExecutablePath(Process process)
		{
			string? path = OperatingSystem.IsWindows() ? ProcessUtils.GetProcessImageName(process.Id) : null;
			// The loader keeps the launch path even when a running image is renamed to another .exe.
			try
			{
				return process.MainModule?.FileName ?? path;
			}
			catch (Exception exception) when (path != null && exception is Win32Exception or NotSupportedException or UnauthorizedAccessException)
			{
				// Keep the readable image path when module inspection is unavailable.
				return path;
			}
		}

		[SupportedOSPlatform("macos")]
		internal static string[]? ReadMacProcessArguments(int id, out string? nodeOptions)
		{
			nodeOptions = null;
			int[] name = { 1, 49, id }; // CTL_KERN, KERN_PROCARGS2, pid.
			nuint length = 0;
			if (sysctl(name, 3, null, ref length, IntPtr.Zero, 0) != 0 || length < sizeof(int) || length > Int32.MaxValue)
			{
				return null;
			}
			byte[] data = new byte[(int)length];
			return sysctl(name, 3, data, ref length, IntPtr.Zero, 0) == 0
				? ParseMacProcessArguments(data.AsSpan(0, (int)length), out nodeOptions) : null;
		}

		internal static string[]? ParseMacProcessArguments(ReadOnlySpan<byte> data)
			=> ParseMacProcessArguments(data, out _);

		internal static string[]? ParseMacProcessArguments(ReadOnlySpan<byte> data, out string? nodeOptions)
		{
			nodeOptions = null;
			if (data.Length < sizeof(int))
			{
				return null;
			}
			int count = BinaryPrimitives.ReadInt32LittleEndian(data);
			int position = sizeof(int);
			int executableEnd = data[position..].IndexOf((byte)0);
			if (count <= 0 || count > data.Length || executableEnd < 0)
			{
				return null;
			}
			position += executableEnd + 1;
			while (position < data.Length && data[position] == 0)
			{
				position++;
			}
			string[] arguments = new string[count];
			for (int index = 0; index < count; index++)
			{
				int end = data[position..].IndexOf((byte)0);
				if (end < 0)
				{
					return null;
				}
				arguments[index] = Encoding.UTF8.GetString(data.Slice(position, end));
				position += end + 1;
			}
			nodeOptions = String.Empty;
			while (position < data.Length)
			{
				int end = data[position..].IndexOf((byte)0);
				if (end < 0)
				{
					nodeOptions = null;
					break;
				}
				string entry = Encoding.UTF8.GetString(data.Slice(position, end));
				position += end + 1;
				if (entry.StartsWith("NODE_OPTIONS=", StringComparison.Ordinal))
				{
					nodeOptions = entry[13..];
					break;
				}
			}
			return arguments;
		}

		static IReadOnlyList<ProcessInfo> ReadProcesses(CancellationToken cancellationToken)
		{
			Process[] processes = Process.GetProcesses();
			List<ProcessInfo> observations = new List<ProcessInfo>(processes.Length);
			try
			{
				foreach (Process process in processes)
				{
					cancellationToken.ThrowIfCancellationRequested();
					string? name = null;
					string? path = null;
					DateTime? started = null;
					int id = 0;
					bool exited = false;
					try
					{
						id = process.Id;
						name = process.ProcessName;
						// Keep the loader's launch identity, with the image query as an inaccessible-module fallback.
						path = ReadExecutablePath(process);
						if (path != null)
						{
							started = process.StartTime.ToUniversalTime();
						}
					}
					catch (InvalidOperationException)
					{
						exited = true;
					}
					catch (Exception exception) when (exception is Win32Exception or NotSupportedException or UnauthorizedAccessException)
					{
						// An inaccessible candidate remains unknown rather than looking stopped.
					}
					if (!exited)
					{
						string? commandLine = OperatingSystem.IsWindows() && name != null && TerminalLaunchCommand.IsNodeRuntime(name)
							? ProcessUtils.GetProcessCommandLine(id) : null;
						string? nodeOptions = null;
						IReadOnlyList<string>? arguments = OperatingSystem.IsMacOS() && name != null && TerminalLaunchCommand.IsNodeRuntime(name)
							? ReadMacProcessArguments(id, out nodeOptions) : null;
						observations.Add(new ProcessInfo(name, path, id, started, commandLine, arguments, nodeOptions));
					}
				}
			}
			finally
			{
				foreach (Process process in processes)
				{
					process.Dispose();
				}
			}
			return observations;
		}
	}
}
