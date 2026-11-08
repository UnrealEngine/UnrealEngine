// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using System.Diagnostics;
using EpicGames.Core;

namespace UnrealToolbox
{
	internal delegate IReadOnlyDictionary<string, ToolRuntimeStatus> ToolRuntimeProbe(IReadOnlyCollection<string> executablePaths, CancellationToken cancellationToken);

	/// <summary>Shares process observations between passive status displays and fresh operation checks.</summary>
	sealed class ToolProcessSnapshot
	{
		internal sealed record ProcessInfo(string? Name, string? ExecutablePath, int Id = 0, DateTime? StartedUtc = null);

		static readonly HashSet<string> s_sharedLaunchers = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
		{
			"cmd", "powershell", "pwsh", "sh", "bash", "zsh", "python", "python3", "node", "dotnet", "java", "javaw", "ruby", "env", "open", "wscript", "cscript",
		};
		readonly object _lockObject = new object();
		readonly Func<CancellationToken, IReadOnlyList<ProcessInfo>> _readProcesses;
		IReadOnlyList<ProcessInfo>? _processes;
		long _observedAt;

		public ToolProcessSnapshot() : this(ReadProcesses)
		{
		}

		internal ToolProcessSnapshot(Func<CancellationToken, IReadOnlyList<ProcessInfo>> readProcesses) => _readProcesses = readProcesses;

		internal static StringComparer PathComparer => OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
		internal static bool IsSharedLauncher(string executable) => s_sharedLaunchers.Contains(Path.GetFileNameWithoutExtension(executable));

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
			IReadOnlyList<ProcessInfo> processes, bool isWindows, IReadOnlyCollection<string> nodeRuntimePaths, CancellationToken cancellationToken = default)
		{
			IReadOnlyDictionary<string, ToolRuntimeStatus> observed = Match(executablePaths, processes, isWindows, cancellationToken);
			if (nodeRuntimePaths.Count == 0)
			{
				return observed;
			}
			StringComparer comparer = isWindows ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
			HashSet<string> names = new HashSet<string>(nodeRuntimePaths.Select(Path.GetFileNameWithoutExtension).OfType<string>(), comparer) { "node" };
			foreach (ProcessInfo process in processes)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (process.Name != null && names.Contains(Path.GetFileNameWithoutExtension(process.Name))
					|| process.ExecutablePath != null && names.Contains(Path.GetFileNameWithoutExtension(process.ExecutablePath)))
				{
					// Another Node installation can host the same npm package.
					Dictionary<string, ToolRuntimeStatus> statuses = new Dictionary<string, ToolRuntimeStatus>(observed, comparer);
					foreach (string runtime in nodeRuntimePaths)
					{
						string path = Path.GetFullPath(runtime);
						if (statuses[path] == ToolRuntimeStatus.NotRunning)
						{
							statuses[path] = ToolRuntimeStatus.Unknown;
						}
					}
					return statuses;
				}
			}
			return observed;
		}

		internal static IReadOnlyDictionary<string, ToolRuntimeStatus> Match(IReadOnlyCollection<string> executablePaths,
			IEnumerable<ProcessInfo> processes, bool isWindows, CancellationToken cancellationToken = default)
			=> Match(executablePaths, processes, isWindows,
				isWindows == OperatingSystem.IsWindows() ? ResolveExecutablePath : null, cancellationToken);

		internal static IReadOnlyDictionary<string, ToolRuntimeStatus> Match(IReadOnlyCollection<string> executablePaths,
			IEnumerable<ProcessInfo> processes, bool isWindows, Func<string, string>? resolveExecutablePath, CancellationToken cancellationToken = default)
		{
			StringComparer comparer = isWindows ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
			Dictionary<string, ToolRuntimeStatus> statuses = new Dictionary<string, ToolRuntimeStatus>(comparer);
			Dictionary<string, List<string>> pathsByName = new Dictionary<string, List<string>>(comparer);
			Dictionary<string, string?>? resolvedPaths = null;
			string? ResolvePath(string path)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (resolveExecutablePath == null)
				{
					return null;
				}
				resolvedPaths ??= new Dictionary<string, string?>(comparer);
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
							else if (comparer.Equals(resolvedProcess, resolvedTarget))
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

		static string ResolveExecutablePath(string path)
		{
			if (OperatingSystem.IsWindows())
			{
				using FileStream file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
				return WindowsFilePath.ReadFinalPath(file.SafeFileHandle, "The executable's final path could not be read.");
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
						// The Windows image query avoids enumerating modules for every process.
						path = OperatingSystem.IsWindows() ? ProcessUtils.GetProcessImageName(id) : null;
						path ??= process.MainModule?.FileName;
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
						observations.Add(new ProcessInfo(name, path, id, started));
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
