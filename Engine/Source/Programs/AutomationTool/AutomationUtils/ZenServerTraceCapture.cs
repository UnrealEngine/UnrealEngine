// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using AutomationTool;
using EpicGames.Core;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;

namespace AutomationUtils
{
	/// <summary>Controls a local Zen server capture (Zen 5.8.25+), not the CLI process. External trace controllers must not replace the capture.</summary>
	public static class ZenServerTraceCapture
	{
		static readonly ConcurrentDictionary<FileReference, (FileReference Path, string Id)> s_sessions = new();

		sealed class Session
		{
			public string Id { get; set; }
			public string Executable { get; set; }
			public string Output { get; set; }
			public string HostUrl { get; set; }
			public string Source { get; set; }
			public int ServerPid { get; set; }
			public string ServerStart { get; set; }
			public int OwnerPid { get; set; }
			public string OwnerStart { get; set; }
			public bool Collected { get; set; }
		}

		/// <summary>Starts a capture; without a data directory, exactly one local server must be discoverable.</summary>
		/// <param name="executable">Zen CLI executable.</param>
		/// <param name="output">Destination trace artifact. Overlapping captures must use distinct output paths.</param>
		/// <param name="channels">Channels to enable; they remain enabled after capture stops.</param>
		/// <param name="dataDirectory">Optional exact server data directory, including an unregistered private server.</param>
		/// <param name="registerCleanup">Optional caller-owned fallback registration. Must honor cancellation and durably retain the session path and capture ID before returning, then call FinishAsync under the shared cleanup deadline. Without one, a capture this process does not stop stays open until the next StartAsync on the server recovers it.</param>
		/// <param name="cancellationToken">Caller cancellation. Discovery and start each allow 30 seconds; abandoned collection separately allows five minutes.</param>
		public static async Task StartAsync(FileReference executable, FileReference output, string channels,
			DirectoryReference dataDirectory = null, Func<FileReference, string, CancellationToken, Task> registerCleanup = null, CancellationToken cancellationToken = default)
		{
			if (String.IsNullOrWhiteSpace(channels))
			{
				throw new AutomationException("Zen server trace channels must not be blank");
			}
			if (!String.Equals(output.GetExtension(), ".utrace", StringComparison.OrdinalIgnoreCase))
			{
				throw new AutomationException("Zen server trace output must end in .utrace");
			}
			using CancellationTokenSource deadline = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			deadline.CancelAfter(TimeSpan.FromSeconds(30));
			CancellationToken token = deadline.Token;
			using Process owner = Process.GetCurrentProcess();
			Session session = new()
			{
				Id = Guid.NewGuid().ToString("N"),
				Executable = executable.FullName,
				Output = output.FullName,
				OwnerPid = owner.Id,
				OwnerStart = GetProcessIdentity(owner)
			};
			string statusFile = Path.Combine(Path.GetTempPath(), $"uat-zen-status-{session.Id}.cb");
			try
			{
				string[] arguments = dataDirectory == null
					? new[] { "status", "--output-path", statusFile }
					: new[] { "status", "--data-dir", dataDirectory.FullName, "--output-path", statusFile };
				await RunZenAsync(session, true, token, arguments);
				CbObject status = new(await File.ReadAllBytesAsync(statusFile, token));
				// An explicit data directory is resolved from its lock even when no global state table exists.
				if ((dataDirectory == null && status["state_error"].HasValue()) || status["lock_error"].HasValue() || status["inaccessible"].AsInt32() != 0)
				{
					throw new AutomationException("Unable to enumerate local Zen servers completely");
				}
				CbField[] instances = status["instances"].AsArray().ToArray();
				if (instances.Length != 1)
				{
					throw new AutomationException("Zen server tracing requires exactly one matching local server; found {0}", instances.Length);
				}
				CbField instance = instances[0];
				int port = instance["port"].AsInt32();
				session.ServerPid = instance["pid"].AsInt32();
				string dataDir = instance["data"].AsString();
				if (!instance["ready"].AsBool() || instance["no_network"].AsBool() || port <= 0 || port > UInt16.MaxValue || session.ServerPid <= 0 || String.IsNullOrEmpty(dataDir))
				{
					throw new AutomationException("The local Zen server must be ready and expose its port, pid and data directory for tracing");
				}
				if (dataDirectory != null && new DirectoryReference(dataDir) != dataDirectory)
				{
					throw new AutomationException("Zen status returned a different data directory than requested: {0}", dataDir);
				}
				using Process server = Process.GetProcessById(session.ServerPid);
				session.ServerStart = GetProcessIdentity(server);
				session.HostUrl = $"http://localhost:{port}";
				session.Source = Path.Combine(dataDir, "logs", $"uat-{session.Id}.utrace");
				// Zen's trace writer masks characters to ASCII and truncates paths to a 512-byte buffer, including the terminator.
				if (session.Source.Any(character => character > 0x7f))
				{
					throw new AutomationException("Zen server trace source path must contain only ASCII characters: {0}", session.Source);
				}
				if (session.Source.Length >= 512)
				{
					throw new AutomationException("Zen server trace source path must not exceed 511 ASCII bytes (found {0}): {1}", session.Source.Length, session.Source);
				}
			}
			finally
			{
				CommandUtils.DeleteFile_NoExceptions(statusFile, true);
			}

			token.ThrowIfCancellationRequested();
			deadline.CancelAfter(Timeout.InfiniteTimeSpan);
			FileReference sessionFile = new(Path.Combine(Path.GetDirectoryName(session.Source), ".uat-zen-trace.json"));
			Directory.CreateDirectory(sessionFile.Directory.FullName);
			Directory.CreateDirectory(output.Directory.FullName);
			if (!s_sessions.TryAdd(output, (sessionFile, session.Id)))
			{
				throw new AutomationException("Another capture already owns output {0}", output);
			}
			bool committed = false;
			try
			{
				using FileStream recordLock = OpenSessionLock(sessionFile);
				Session previous = ReadSession(sessionFile);
				if (previous != null)
				{
					if (IsSameProcess(previous.OwnerPid, previous.OwnerStart))
					{
						throw new AutomationException("Another live UAT capture owns the Zen server: {0}", sessionFile);
					}
					Log.Logger.LogWarning("Recovering abandoned Zen server capture: {Source}", previous.Source);
					// Large fallback leftovers get the normal collection budget, not the next start's 30 seconds.
					using CancellationTokenSource recovery = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
					recovery.CancelAfter(TimeSpan.FromMinutes(5));
					previous.Output = Path.Combine(output.Directory.FullName, "Recovered", previous.Id + ".utrace");
					WriteSession(sessionFile, previous);
					await FinishSessionAsync(sessionFile, previous, recovery.Token);
				}
				deadline.CancelAfter(TimeSpan.FromSeconds(30));
				if (registerCleanup != null)
				{
					await registerCleanup(sessionFile, session.Id, token).WaitAsync(token);
				}
				if (await IsTracingAsync(session, token))
				{
					throw new AutomationException("The Zen server is already tracing; refusing to replace an existing capture");
				}
				// Commit ownership before issuing start, including the case where its reply is lost.
				WriteSession(sessionFile, session);
				committed = true;
				Log.Logger.LogInformation("Starting Zen server capture: {Source}; channels remain enabled after stop", session.Source);
				CheckServer(session);
				await RunZenAsync(session, true, token, "trace", "start", "--hosturl", session.HostUrl, "--file", Path.GetFileName(session.Source), "--channels", channels);
				if (!await IsTracingAsync(session, token))
				{
					throw new AutomationException("Zen server tracing stopped before the workload");
				}
			}
			finally
			{
				if (!committed)
				{
					ReleaseOutput(sessionFile, session);
				}
			}
		}

		/// <summary>Stops and collects a capture started in this process, with a five-minute deadline.</summary>
		public static async Task StopAsync(FileReference output)
		{
			if (!s_sessions.TryGetValue(output, out (FileReference Path, string Id) session))
			{
				throw new AutomationException("No ZenServerTraceStart for artifact {0} in this UAT process", output);
			}
			// Normal collection can take longer than Horde's short OnExit fallback.
			using CancellationTokenSource deadline = new(TimeSpan.FromMinutes(5));
			await FinishAsync(session.Path, session.Id, deadline.Token);
		}

		/// <summary>Finishes only the matching durable capture under the caller's deadline. Local collection retains the source and a manifest until explicitly retired after artifact delivery. Retained-manifest replay copies to Recovered/&lt;capture-id&gt;-&lt;replay-id&gt;.utrace beside the original output.</summary>
		public static async Task FinishAsync(FileReference sessionFile, string captureId, CancellationToken token)
		{
			if (!FileReference.Exists(sessionFile))
			{
				return;
			}
			using FileStream recordLock = OpenSessionLock(sessionFile);
			Session session = ReadSession(sessionFile);
			// A delayed OnExit must never stop a newer capture using the same server.
			if (session == null || session.Id != captureId)
			{
				return;
			}
			await FinishSessionAsync(sessionFile, session, token);
		}

		static FileStream OpenSessionLock(FileReference path)
		{
			// Keep this inode on Linux. Only the separate JSON metadata is replaced or removed.
			try
			{
				return new FileStream(path.FullName + ".lock", FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
			}
			catch (IOException ex)
			{
				throw new AutomationException(ex, "Cannot lock Zen server capture session {0}; another UAT may be using it", path);
			}
		}

		static Session ReadSession(FileReference path)
		{
			if (!FileReference.Exists(path))
			{
				return null;
			}
			try
			{
				Session session = JsonSerializer.Deserialize<Session>(File.ReadAllBytes(path.FullName));
				if (session == null || !Guid.TryParseExact(session.Id, "N", out _) ||
					String.IsNullOrWhiteSpace(session.Executable) || String.IsNullOrWhiteSpace(session.HostUrl) ||
					String.IsNullOrWhiteSpace(session.Source) || !Path.IsPathFullyQualified(session.Source) ||
					String.IsNullOrWhiteSpace(session.Output) || !Path.IsPathFullyQualified(session.Output) ||
					session.ServerPid <= 0 || session.OwnerPid <= 0 ||
					String.IsNullOrWhiteSpace(session.ServerStart) || String.IsNullOrWhiteSpace(session.OwnerStart))
				{
					throw new JsonException("Incomplete capture ownership metadata");
				}
				return session;
			}
			catch (JsonException ex)
			{
				string quarantine = path.FullName + ".corrupt-" + Guid.NewGuid().ToString("N");
				File.Move(path.FullName, quarantine);
				// Ownership is unknown. Preserve evidence and never issue a stop based on this record.
				Log.Logger.LogWarning(ex, "Quarantined invalid Zen capture metadata at {Path}; no server was controlled", quarantine);
				return null;
			}
		}

		static void WriteSession(FileReference path, Session session)
		{
			string temporary = path.FullName + ".tmp-" + session.Id;
			try
			{
				using (FileStream file = new(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
				{
					JsonSerializer.Serialize(file, session);
					file.Flush(true);
				}
				File.Move(temporary, path.FullName, true);
			}
			finally
			{
				CommandUtils.DeleteFile_NoExceptions(temporary, true);
			}
		}

		static void ReleaseOutput(FileReference path, Session session)
		{
			s_sessions.TryRemove(new KeyValuePair<FileReference, (FileReference Path, string Id)>(new FileReference(session.Output), (path, session.Id)));
		}

		static async Task FinishSessionAsync(FileReference sessionFile, Session session, CancellationToken token)
		{
			try
			{
				while (!session.Collected && IsSameProcess(session.ServerPid, session.ServerStart))
				{
					try
					{
						if (!await IsTracingAsync(session, token))
						{
							break;
						}
						CheckServer(session);
						// A pending close can reject stop; reconcile with status under the same deadline.
						await RunZenAsync(session, false, token, "trace", "stop", "--hosturl", session.HostUrl);
					}
					catch (AutomationException) when (!IsSameProcess(session.ServerPid, session.ServerStart))
					{
						break;
					}
					await Task.Delay(100, token);
				}
				if (!session.Collected && !IsSameProcess(session.ServerPid, session.ServerStart))
				{
					Log.Logger.LogWarning("Original Zen server exited before cleanup; capture may be incomplete: {Source}", session.Source);
				}
				token.ThrowIfCancellationRequested();
				// Collected captures no longer own Output; a later cook may already have reused it. Each replay also preserves earlier recovery copies.
				string output = session.Collected
					? Path.Combine(Path.GetDirectoryName(session.Output), "Recovered", $"{session.Id}-{Guid.NewGuid():N}.utrace")
					: session.Output;
				FileStream source = OpenTraceSource(session.Source);
				if (source == null)
				{
					// The file is absent now and the writer is stopped/gone; release ownership without guessing why.
					Log.Logger.LogWarning("Zen server trace file is absent at collection: {Source}", session.Source);
					File.Delete(sessionFile.FullName);
					ReleaseOutput(sessionFile, session);
					return;
				}
				using (source)
				{
					Directory.CreateDirectory(Path.GetDirectoryName(output));
					using FileStream destination = new(output, session.Collected ? FileMode.CreateNew : FileMode.Create, FileAccess.Write, FileShare.Read, 81920, FileOptions.Asynchronous);
					// Copy even malformed/partial traces to the artifact directory; this is not an upload acknowledgement.
					await source.CopyToAsync(destination, token);
					await destination.FlushAsync(token);
				}
				Log.Logger.LogInformation("Collected Zen server trace: {Output}", output);
				// Horde can skip upload on cancellation and clear its step logs. Keep durable evidence until explicitly retired.
				session.Collected = true;
				WriteSession(sessionFile, session);
				string retainedRecord = session.Source + ".json";
				if (!String.Equals(sessionFile.FullName, retainedRecord, StringComparison.Ordinal))
				{
					File.Move(sessionFile.FullName, retainedRecord, true);
				}
				ReleaseOutput(sessionFile, session);
				Log.Logger.LogInformation("Retained Zen trace source {Source} and manifest {Manifest}; retire only after artifact delivery", session.Source, retainedRecord);
			}
			catch (Exception ex)
			{
				throw new AutomationException(ex, "Zen server capture cleanup failed; retained session {0} and source {1}", sessionFile.FullName, session.Source);
			}
		}

		static FileStream OpenTraceSource(string path)
		{
			try
			{
				return new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.None, 81920, FileOptions.Asynchronous);
			}
			catch (FileNotFoundException)
			{
				return null;
			}
		}

		static string GetProcessIdentity(Process process)
		{
			if (OperatingSystem.IsLinux())
			{
				string stat = File.ReadAllText($"/proc/{process.Id}/stat");
				// comm is parenthesized and can contain spaces or closing parentheses.
				string[] fields = stat.Substring(stat.LastIndexOf(')') + 2).Split(' ', StringSplitOptions.RemoveEmptyEntries);
				return fields[19]; // field 22: monotonic starttime in clock ticks since boot
			}
			return process.StartTime.ToUniversalTime().Ticks.ToString(System.Globalization.CultureInfo.InvariantCulture);
		}

		static bool IsSameProcess(int pid, string identity)
		{
			try
			{
				using Process process = Process.GetProcessById(pid);
				return !process.HasExited && GetProcessIdentity(process) == identity;
			}
			catch (ArgumentException)
			{
				return false;
			}
			catch (InvalidOperationException)
			{
				return false;
			}
			catch (FileNotFoundException)
			{
				return false;
			}
			catch (DirectoryNotFoundException)
			{
				return false;
			}
			// Other identity/access errors must propagate, not be treated as proof of exit.
		}

		static void CheckServer(Session session)
		{
			if (!IsSameProcess(session.ServerPid, session.ServerStart))
			{
				throw new AutomationException("The Zen server process exited or changed during capture; refusing to control a replacement server");
			}
		}

		static async Task<bool> IsTracingAsync(Session session, CancellationToken token)
		{
			CheckServer(session);
			string state = (await RunZenAsync(session, true, token, "trace", "status", "--hosturl", session.HostUrl)).Trim();
			return state switch
			{
				"OK: enabled" => true,
				"OK: disabled" => false,
				_ => throw new AutomationException("Unexpected Zen server trace status: {0}", state)
			};
		}

		static async Task<string> RunZenAsync(Session session, bool requireSuccess, CancellationToken token, params string[] arguments)
		{
			token.ThrowIfCancellationRequested();
			string commandLine = CommandLineArguments.Join(["--no-log-file", "--no-sentry", "--enable-execution-history=false", .. arguments]);
			using ManagedProcessGroup group = new();
			using ManagedProcess process = new(group, session.Executable, commandLine, null, null, Array.Empty<byte>(), ProcessPriorityClass.Normal);
			using MemoryStream output = new();
			await process.CopyToAsync(output, token);
			await process.WaitForExitAsync(token);
			string reply = Encoding.UTF8.GetString(output.ToArray());
			if (requireSuccess && process.ExitCode != 0)
			{
				throw new AutomationException("Zen CLI command failed (exit {0}): {1}", process.ExitCode, reply);
			}
			return reply;
		}
	}
}
