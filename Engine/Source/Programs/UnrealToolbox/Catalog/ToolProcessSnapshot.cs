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

		internal static IReadOnlyDictionary<string, ToolRuntimeStatus> Match(IReadOnlyCollection<string> executablePaths,
			IEnumerable<ProcessInfo> processes, bool isWindows, CancellationToken cancellationToken = default)
		{
			StringComparer comparer = isWindows ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
			Dictionary<string, ToolRuntimeStatus> statuses = new Dictionary<string, ToolRuntimeStatus>(comparer);
			Dictionary<string, List<string>> pathsByName = new Dictionary<string, List<string>>(comparer);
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
