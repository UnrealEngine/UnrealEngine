// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;

namespace EpicGames.Perforce
{
	/// <summary>
	/// Opt-in performance trace used to investigate sync times. Set UGS_PERF_TRACE to a directory to enable it; every event is
	/// written as one JSON object per line, timestamped in milliseconds since the trace started so that events from every thread
	/// and the system sampler share one clock. Has no effect when the variable is not set.
	/// </summary>
	public static class PerfTrace
	{
		/// <summary>
		/// Name of the environment variable which enables the trace
		/// </summary>
		public const string EnvVarName = "UGS_PERF_TRACE";

		static readonly Lock s_lockObject = new();
		static readonly Stopwatch s_clock = Stopwatch.StartNew();
		static readonly JsonSerializerOptions s_jsonOptions = new() { WriteIndented = false };
		static StreamWriter? s_writer;
		static Timer? s_flushTimer;
		static ActivityListener? s_listener;

		/// <summary>
		/// Whether the trace is enabled
		/// </summary>
		public static bool IsEnabled => s_writer != null;

		/// <summary>
		/// Path to the trace file, if enabled
		/// </summary>
		public static string? FileName { get; private set; }

		/// <summary>
		/// Current time on the trace clock, in milliseconds
		/// </summary>
		public static double NowMs => s_clock.Elapsed.TotalMilliseconds;

		/// <summary>
		/// Starts the trace if UGS_PERF_TRACE is set. Safe to call more than once.
		/// </summary>
		public static void InitializeFromEnvironment(string appName, IEnumerable<string>? args)
		{
			string? dir = Environment.GetEnvironmentVariable(EnvVarName);
			if (String.IsNullOrEmpty(dir))
			{
				return;
			}

			lock (s_lockObject)
			{
				if (s_writer != null)
				{
					return;
				}

				Directory.CreateDirectory(dir);
				FileName = Path.Combine(dir, $"ugs-trace-{DateTime.Now:yyyyMMdd-HHmmss}-{appName}-p{Environment.ProcessId}.jsonl");
				s_writer = new StreamWriter(new FileStream(FileName, FileMode.Create, FileAccess.Write, FileShare.ReadWrite), new System.Text.UTF8Encoding(false), 1024 * 1024);
				s_flushTimer = new Timer(_ => Flush(), null, 1000, 1000);
				AppDomain.CurrentDomain.ProcessExit += (_, _) => Close();
			}

			Write("trace_start",
				("app", appName),
				("args", args == null ? null : String.Join(" ", args)),
				("utc", DateTime.UtcNow.ToString("o")),
				("machine", Environment.MachineName),
				("pid", Environment.ProcessId),
				("cpus", Environment.ProcessorCount),
				("os", Environment.OSVersion.VersionString),
				("dotnet", Environment.Version.ToString()));

			// Every Perforce command is wrapped in a span from the "Perforce" activity source; listening to it gives the managed-side
			// timing of every command without changing the call sites.
			s_listener = new ActivityListener();
			s_listener.ShouldListenTo = source => source.Name == "Perforce";
			s_listener.Sample = (ref ActivityCreationOptions<ActivityContext> options) => ActivitySamplingResult.AllDataAndRecorded;
			s_listener.ActivityStopped = OnPerforceActivityStopped;
			ActivitySource.AddActivityListener(s_listener);
		}

		static void OnPerforceActivityStopped(Activity activity)
		{
			string? args = null;
			int numFileArgs = 0;
			string? firstFileArg = null;
			object? resultCount = null;
			string? commandType = null;
			foreach (KeyValuePair<string, object?> tag in activity.TagObjects)
			{
				switch (tag.Key)
				{
					case "epic.perforce.args":
						if (tag.Value is string[] argArray)
						{
							args = String.Join(" ", argArray);
						}
						break;
					case "epic.perforce.file_args":
						if (tag.Value is string[] fileArgArray)
						{
							numFileArgs = fileArgArray.Length;
							firstFileArg = fileArgArray.FirstOrDefault();
						}
						break;
					case "epic.perforce.res.count":
						resultCount = tag.Value;
						break;
					case "epic.perforce.command_type":
						commandType = tag.Value as string;
						break;
				}
			}

			double endMs = NowMs;
			double durationMs = activity.Duration.TotalMilliseconds;
			Write("p4",
				("cmd", activity.OperationName),
				("kind", commandType),
				("start", Math.Round(endMs - durationMs, 3)),
				("ms", Math.Round(durationMs, 3)),
				("args", Truncate(args, 200)),
				("nfiles", numFileArgs),
				("file0", Truncate(firstFileArg, 200)),
				("records", resultCount));
		}

		static string? Truncate(string? text, int maxLength)
		{
			if (text == null || text.Length <= maxLength)
			{
				return text;
			}
			return String.Concat(text.AsSpan(0, maxLength), "...");
		}

		/// <summary>
		/// Writes an event to the trace
		/// </summary>
		public static void Write(string eventName, params (string Key, object? Value)[] fields)
		{
			StreamWriter? writer = s_writer;
			if (writer == null)
			{
				return;
			}

			Dictionary<string, object?> values = new(fields.Length + 3);
			values["t"] = Math.Round(NowMs, 3);
			values["ev"] = eventName;
			values["tid"] = Environment.CurrentManagedThreadId;
			foreach ((string key, object? value) in fields)
			{
				if (value != null)
				{
					values[key] = value;
				}
			}

			string line;
			try
			{
				line = JsonSerializer.Serialize(values, s_jsonOptions);
			}
			catch (Exception ex)
			{
				line = JsonSerializer.Serialize(new Dictionary<string, object?> { ["t"] = values["t"], ["ev"] = "trace_error", ["msg"] = ex.Message, ["for"] = eventName });
			}

			lock (s_lockObject)
			{
				s_writer?.WriteLine(line);
			}
		}

		/// <summary>
		/// Starts a timed phase. Disposing the returned scope writes a "phase" event with the duration and any values attached through Set().
		/// </summary>
		public static PerfTraceScope Phase(string name, params (string Key, object? Value)[] fields)
		{
			return new PerfTraceScope(name, fields);
		}

		internal static TimeSpan GetProcessCpuTime()
		{
			try
			{
				using Process process = Process.GetCurrentProcess();
				return process.TotalProcessorTime;
			}
			catch
			{
				return TimeSpan.Zero;
			}
		}

		/// <summary>
		/// Flushes buffered events to disk
		/// </summary>
		public static void Flush()
		{
			lock (s_lockObject)
			{
				try
				{
					s_writer?.Flush();
				}
				catch
				{
				}
			}
		}

		/// <summary>
		/// Writes the final process statistics and closes the trace
		/// </summary>
		public static void Close()
		{
			if (!IsEnabled)
			{
				return;
			}

			try
			{
				using Process process = Process.GetCurrentProcess();
				Write("trace_end",
					("user_cpu_ms", Math.Round(process.UserProcessorTime.TotalMilliseconds, 1)),
					("kernel_cpu_ms", Math.Round(process.PrivilegedProcessorTime.TotalMilliseconds, 1)),
					("peak_ws_mb", process.PeakWorkingSet64 / (1024 * 1024)),
					("gc0", GC.CollectionCount(0)),
					("gc1", GC.CollectionCount(1)),
					("gc2", GC.CollectionCount(2)),
					("gc_pause_ms", Math.Round(GC.GetTotalPauseDuration().TotalMilliseconds, 1)),
					("alloc_mb", GC.GetTotalAllocatedBytes() / (1024 * 1024)));
			}
			catch
			{
			}

			lock (s_lockObject)
			{
				s_flushTimer?.Dispose();
				s_flushTimer = null;
				s_writer?.Flush();
				s_writer?.Dispose();
				s_writer = null;
			}
		}
	}

	/// <summary>
	/// Timed region of the trace (see <see cref="PerfTrace.Phase"/>)
	/// </summary>
	public sealed class PerfTraceScope : IDisposable
	{
		readonly string _name;
		readonly double _startMs;
		readonly TimeSpan _startCpu;
		readonly List<(string Key, object? Value)> _fields;
		bool _disposed;

		internal PerfTraceScope(string name, (string Key, object? Value)[] fields)
		{
			_name = name;
			_fields = [.. fields];
			_startMs = PerfTrace.NowMs;
			_startCpu = PerfTrace.IsEnabled ? PerfTrace.GetProcessCpuTime() : TimeSpan.Zero;
			if (PerfTrace.IsEnabled)
			{
				PerfTrace.Write("phase_begin", ("name", name));
			}
		}

		/// <summary>
		/// Elapsed time since the phase started
		/// </summary>
		public double ElapsedMs => PerfTrace.NowMs - _startMs;

		/// <summary>
		/// Attaches a value to the phase event
		/// </summary>
		public void Set(string key, object? value)
		{
			_fields.RemoveAll(x => x.Key == key);
			_fields.Add((key, value));
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			if (_disposed)
			{
				return;
			}
			_disposed = true;

			if (PerfTrace.IsEnabled)
			{
				double endMs = PerfTrace.NowMs;
				(string, object?)[] fields =
				[
					("name", _name),
					("start", Math.Round(_startMs, 3)),
					("ms", Math.Round(endMs - _startMs, 3)),
					("cpu_ms", Math.Round((PerfTrace.GetProcessCpuTime() - _startCpu).TotalMilliseconds, 1)),
					.. _fields,
				];
				PerfTrace.Write("phase", fields);
			}
		}
	}
}
