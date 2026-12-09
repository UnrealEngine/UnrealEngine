// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// UBA Cloud's loopback provider: "helpers" are UbaAgent processes on this machine that listen on free localhost
	/// ports, exactly as cloud helpers listen on their VMs. It proves the coordinator path (scaling by remote weight, the
	/// per-session crypto key, AddClient, teardown) with no cloud account, no spend and no key.
	/// </summary>
	sealed class UbaCloudLoopbackProvider : IUbaCloudProvider
	{
		readonly UbaCloudConfig _config;
		readonly ILogger _logger;
		readonly string _rootDir;
		readonly Dictionary<string, Process> _processes = [];
		int _launched;

		public UbaCloudLoopbackProvider(UbaCloudConfig config, string rootDir, ILogger logger)
		{
			_config = config;
			_rootDir = rootDir;
			_logger = logger;
		}

		/// <inheritdoc/>
		public string Name => "Loopback";

		static FileReference AgentPath() => FileReference.Combine(Unreal.EngineDirectory, "Binaries", "Win64", "UnrealBuildAccelerator", "x64", "UbaAgent.exe");

		/// <inheritdoc/>
		public Task<(bool Ok, string Reason)> InitAsync(CancellationToken cancellationToken)
		{
			if (!OperatingSystem.IsWindows())
			{
				return Task.FromResult((false, "the loopback provider runs the Win64 UbaAgent.exe"));
			}
			FileReference agent = AgentPath();
			return Task.FromResult(FileReference.Exists(agent) ? (true, "ok") : (false, $"{agent} not found"));
		}

		/// <inheritdoc/>
		public Task<int> SweepOrphansAsync(CancellationToken cancellationToken) => Task.FromResult(0); // loopback agents die with -maxidle and the session

		static int FreePort()
		{
			using TcpListener listener = new(IPAddress.Loopback, 0);
			listener.Start();
			int port = ((IPEndPoint)listener.LocalEndpoint).Port;
			listener.Stop();
			return port;
		}

		/// <inheritdoc/>
		public Task<IReadOnlyList<UbaCloudHelper>> LaunchAsync(int count, UbaCloudSecret sessionCrypto, CancellationToken cancellationToken)
		{
			List<UbaCloudHelper> result = [];
			for (int i = 0; i < count && _launched < _config.LoopbackHelpers; ++i)
			{
				int index = Interlocked.Increment(ref _launched);
				int port = FreePort();
				string dir = Path.Combine(_rootDir, $"loopback{index}");
				Directory.CreateDirectory(dir);
				ProcessStartInfo info = new(AgentPath().FullName)
				{
					UseShellExecute = false,
					CreateNoWindow = true,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
				};
				foreach (string arg in new[] { $"-listen={port}", $"-dir={dir}", $"-maxcpu={_config.LoopbackCores}", $"-name=ubacloud-loopback{index}",
					$"-maxidle={_config.MaxIdleSeconds}", "-nocloud", "-notips", "-quiet", "-nopoll", $"-listenTimeout={_config.MaxIdleSeconds}" })
				{
					info.ArgumentList.Add(arg);
				}
				if (!sessionCrypto.IsEmpty)
				{
					info.ArgumentList.Add($"-crypto={sessionCrypto.Reveal()}");
				}
				Process? process = Process.Start(info);
				if (process == null)
				{
					_logger.LogWarning("UbaCloud loopback: could not start {Agent}", info.FileName);
					break;
				}
				process.OutputDataReceived += (_, e) =>
				{
					if (e.Data != null)
					{
						_logger.LogDebug("UbaCloud loopback{Index}: {Line}", index, UbaCloudRedactor.Redact(e.Data));
					}
				};
				process.ErrorDataReceived += (_, e) =>
				{
					if (e.Data != null)
					{
						_logger.LogDebug("UbaCloud loopback{Index}: {Line}", index, UbaCloudRedactor.Redact(e.Data));
					}
				};
				process.BeginOutputReadLine();
				process.BeginErrorReadLine();
				string id = $"loopback{index}-pid{process.Id}";
				_processes[id] = process;
				result.Add(new UbaCloudHelper { Id = id, Cores = _config.LoopbackCores, Address = "127.0.0.1", Port = port, State = UbaCloudHelperState.Running, Kind = "local UbaAgent" });
			}
			return Task.FromResult<IReadOnlyList<UbaCloudHelper>>(result);
		}

		/// <inheritdoc/>
		public Task RefreshAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken)
		{
			foreach (UbaCloudHelper helper in helpers)
			{
				if (_processes.TryGetValue(helper.Id, out Process? process) && process.HasExited && helper.State != UbaCloudHelperState.Terminated)
				{
					helper.State = UbaCloudHelperState.Terminated;
					helper.EndedUtc = DateTime.UtcNow;
				}
			}
			return Task.CompletedTask;
		}

		/// <inheritdoc/>
		public Task TerminateAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken)
		{
			foreach (UbaCloudHelper helper in helpers)
			{
				if (_processes.TryGetValue(helper.Id, out Process? process))
				{
					try
					{
						if (!process.HasExited)
						{
							process.Kill(entireProcessTree: true);
						}
					}
					catch (InvalidOperationException)
					{
					}
				}
				if (helper.State != UbaCloudHelperState.Terminated)
				{
					helper.State = UbaCloudHelperState.Terminated;
					helper.EndedUtc = DateTime.UtcNow;
				}
			}
			return Task.CompletedTask;
		}

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			List<UbaCloudHelper> all = [];
			foreach (string id in _processes.Keys)
			{
				all.Add(new UbaCloudHelper { Id = id });
			}
			await TerminateAsync(all, CancellationToken.None);
			foreach (Process process in _processes.Values)
			{
				process.Dispose();
			}
			_processes.Clear();
		}
	}
}
