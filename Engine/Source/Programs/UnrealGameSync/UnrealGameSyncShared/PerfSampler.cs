// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.Versioning;
using System.Threading;
using EpicGames.Core;
using EpicGames.Perforce;

namespace UnrealGameSync
{
	/// <summary>
	/// Samples system-wide counters (network, the workspace's physical disk, CPU, and the processes most likely to compete with a sync)
	/// into the perf trace once a second. Only runs on Windows while PerfTrace is enabled; set UGS_PERF_SAMPLE=0 to turn it off.
	/// </summary>
	public static class PerfSampler
	{
		static readonly object s_lockObject = new object();
		static Thread? s_thread;

		// Processes worth watching during a sync: ourselves, the tools we spawn, and security/indexing services that inspect new files.
		static readonly string[] s_processPrefixes =
		{
			"ugs", "UnrealGameSync", "zen", "p4", "cmd", "dotnet", "System", "MsMpEng", "MpDefenderCoreService", "MsSense", "CSFalconService",
			"CSFalconContainer", "QualysAgent", "SearchIndexer", "SearchProtocolHost", "TiWorker", "Everything", "UnrealEditor", "devenv",
			"rider64", "Code", "OneDrive", "Dropbox", "SentinelAgent", "elastic-agent", "Sysmon",
		};

		/// <summary>
		/// Starts the sampler for the drive containing the given directory, if the trace is enabled and the sampler is not already running
		/// </summary>
		public static void StartIfEnabled(DirectoryReference workspaceDir)
		{
			if (!PerfTrace.IsEnabled || !OperatingSystem.IsWindows() || Environment.GetEnvironmentVariable("UGS_PERF_SAMPLE") == "0")
			{
				return;
			}

			lock (s_lockObject)
			{
				if (s_thread != null)
				{
					return;
				}

				string drive = (Path.GetPathRoot(workspaceDir.FullName) ?? String.Empty).TrimEnd('\\', '/');
				s_thread = new Thread(() =>
				{
					if (OperatingSystem.IsWindows())
					{
						Run(drive);
					}
				});
				s_thread.IsBackground = true;
				s_thread.Name = "PerfSampler";
				s_thread.Priority = ThreadPriority.AboveNormal;
				s_thread.Start();
			}
		}

		[SupportedOSPlatform("windows")]
		static PerformanceCounter? TryCreateCounter(string category, string counter, string instance)
		{
			try
			{
				PerformanceCounter result = new PerformanceCounter(category, counter, instance, true);
				result.NextValue();
				return result;
			}
			catch (Exception ex)
			{
				PerfTrace.Write("sampler_error", ("counter", $"{category}\\{counter}({instance})"), ("msg", ex.Message));
				return null;
			}
		}

		[SupportedOSPlatform("windows")]
		static void Run(string drive)
		{
			try
			{
				List<(string Name, PerformanceCounter Counter)> counters = new List<(string, PerformanceCounter)>();
				void Add(string name, string category, string counterName, string instance)
				{
					PerformanceCounter? counter = TryCreateCounter(category, counterName, instance);
					if (counter != null)
					{
						counters.Add((name, counter));
					}
				}

				Add("cpu_pct", "Processor", "% Processor Time", "_Total");
				Add("cpu_priv_pct", "Processor", "% Privileged Time", "_Total");
				Add("mem_avail_mb", "Memory", "Available MBytes", "");
				Add("tcp_retrans_s", "TCPv4", "Segments Retransmitted/sec", "");
				Add("tcp_recv_seg_s", "TCPv4", "Segments Received/sec", "");

				// PhysicalDisk instances are named like "2 E:"
				string? diskInstance = new PerformanceCounterCategory("PhysicalDisk").GetInstanceNames().FirstOrDefault(x => x.Split(' ').Skip(1).Any(y => y.Equals(drive, StringComparison.OrdinalIgnoreCase)));
				if (diskInstance != null)
				{
					Add("disk_wr_Bps", "PhysicalDisk", "Disk Write Bytes/sec", diskInstance);
					Add("disk_rd_Bps", "PhysicalDisk", "Disk Read Bytes/sec", diskInstance);
					Add("disk_wr_iops", "PhysicalDisk", "Disk Writes/sec", diskInstance);
					Add("disk_rd_iops", "PhysicalDisk", "Disk Reads/sec", diskInstance);
					Add("disk_qlen", "PhysicalDisk", "Avg. Disk Queue Length", diskInstance);
					Add("disk_idle_pct", "PhysicalDisk", "% Idle Time", diskInstance);
					Add("disk_s_per_wr", "PhysicalDisk", "Avg. Disk sec/Write", diskInstance);
				}

				foreach (string nic in new PerformanceCounterCategory("Network Interface").GetInstanceNames())
				{
					Add($"nic_rx_Bps:{nic}", "Network Interface", "Bytes Received/sec", nic);
					Add($"nic_tx_Bps:{nic}", "Network Interface", "Bytes Sent/sec", nic);
				}

				PerfTrace.Write("sampler_start", ("drive", drive), ("disk", diskInstance), ("counters", counters.Select(x => x.Name).ToList()));

				using Process self = Process.GetCurrentProcess();
				TimeSpan lastUser = self.UserProcessorTime;
				TimeSpan lastKernel = self.PrivilegedProcessorTime;
				Stopwatch interval = Stopwatch.StartNew();
				// Reading the whole Process category once per sample is far cheaper than one counter per process instance, which can take
				// longer than the sample interval on a busy machine
				PerformanceCounterCategory processCategory = new PerformanceCounterCategory("Process");
				Dictionary<string, CounterSample> lastProcessSamples = new Dictionary<string, CounterSample>(StringComparer.OrdinalIgnoreCase);

				for (; ; )
				{
					Thread.Sleep(1000);
					Stopwatch sampleTimer = Stopwatch.StartNew();

					List<(string, object?)> fields = new List<(string, object?)>();
					foreach ((string name, PerformanceCounter counter) in counters)
					{
						float value;
						try
						{
							value = counter.NextValue();
						}
						catch
						{
							continue;
						}
						if (name.StartsWith("nic_", StringComparison.Ordinal) && value < 1024.0f)
						{
							continue;
						}
						fields.Add((name, Math.Round(value, 4)));
					}

					Dictionary<string, double> processCpu = new Dictionary<string, double>();
					try
					{
						InstanceDataCollection cpuData = processCategory.ReadCategory()["% Processor Time"];
						Dictionary<string, CounterSample> newProcessSamples = new Dictionary<string, CounterSample>(StringComparer.OrdinalIgnoreCase);
						foreach (InstanceData instance in cpuData.Values)
						{
							string name = instance.InstanceName;
							if (!s_processPrefixes.Any(p => name.StartsWith(p, StringComparison.OrdinalIgnoreCase)))
							{
								continue;
							}

							CounterSample sample = instance.Sample;
							newProcessSamples[name] = sample;
							if (lastProcessSamples.TryGetValue(name, out CounterSample lastSample))
							{
								float value = CounterSampleCalculator.ComputeCounterValue(lastSample, sample);
								if (value >= 1.0f)
								{
									processCpu[name] = Math.Round(value, 1);
								}
							}
						}
						lastProcessSamples = newProcessSamples;
					}
					catch
					{
					}
					fields.Add(("proc_cpu_pct", processCpu));

					self.Refresh();
					TimeSpan user = self.UserProcessorTime;
					TimeSpan kernel = self.PrivilegedProcessorTime;
					double elapsedMs = interval.Elapsed.TotalMilliseconds;
					interval.Restart();
					fields.Add(("self_user_pct", Math.Round((user - lastUser).TotalMilliseconds * 100.0 / elapsedMs, 1)));
					fields.Add(("self_kernel_pct", Math.Round((kernel - lastKernel).TotalMilliseconds * 100.0 / elapsedMs, 1)));
					fields.Add(("self_threads", self.Threads.Count));
					fields.Add(("self_ws_mb", self.WorkingSet64 / (1024 * 1024)));
					lastUser = user;
					lastKernel = kernel;
					fields.Add(("sample_ms", Math.Round(sampleTimer.Elapsed.TotalMilliseconds, 1)));

					PerfTrace.Write("sample", fields.ToArray());
				}
			}
			catch (Exception ex)
			{
				PerfTrace.Write("sampler_error", ("msg", ex.ToString()));
			}
		}
	}
}
