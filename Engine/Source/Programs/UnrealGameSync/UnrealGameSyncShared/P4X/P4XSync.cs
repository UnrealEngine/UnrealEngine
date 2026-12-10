// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.P4X;

/// <summary>
/// Syncs a p4x virtual workspace with 'p4x sync &lt;changelist&gt;': the p4x service changes the tree its mount shows and sets the
/// have list, with nothing transferred for what its store has. p4x reads the client view from the p4x.clientview.txt of the
/// workspace, and runs the post-sync hooks of p4x.hooks.txt.
/// </summary>
public static class P4XSync
{
	/// <summary>
	/// How many of the last lines p4x wrote make the message of a failure
	/// </summary>
	const int MaxMessageLines = 5;

	/// <summary>
	/// Moves a virtual workspace to a changelist
	/// </summary>
	/// <param name="executable">The p4x program</param>
	/// <param name="workingDir">A folder of the workspace, which p4x takes the workspace of</param>
	/// <param name="perforceSettings">The server, user and client of the workspace, for a workspace without a P4CONFIG file</param>
	/// <param name="changeNumber">The changelist to sync to</param>
	/// <param name="progress">Takes the status of p4x</param>
	/// <param name="logger">Takes the lines p4x writes</param>
	/// <param name="cancellationToken">Ends p4x</param>
	/// <returns>Whether p4x succeeded, with its exit code and the end of its output for a failure</returns>
	public static async Task<P4XSyncResult> RunAsync(FileReference executable, DirectoryReference workingDir, IPerforceSettings perforceSettings, int changeNumber, ProgressValue progress, ILogger logger, CancellationToken cancellationToken)
	{
		// -y: p4x asks before syncing a workspace that isn't virtual, reading the answer from the console with _getch, which would
		// wait forever in a process without a visible console. The caller found a ready mount just before, so -y only matters if
		// the service unmounted the workspace in between.
		string commandLine = $"sync -y {changeNumber.ToString(CultureInfo.InvariantCulture)}";
		logger.LogInformation("Running {Executable} {CommandLine} in {Folder}", executable, commandLine, workingDir);

		// p4x takes its workspace from P4CONFIG and the environment, with no option to name it. It names the one it syncs before it
		// changes anything (ParseClient), so it is stopped there when that isn't the workspace UGS syncs: it would sync another one.
		string? expectedClient = perforceSettings.ClientName;
		if (String.IsNullOrEmpty(expectedClient))
		{
			return new P4XSyncResult(false, -1, "UGS doesn't know the Perforce client of the workspace, so it can't check which workspace p4x would sync.");
		}
		bool clientChecked = false;
		string? wrongClient = null;
		using CancellationTokenSource stopSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		void CheckClient(string text)
		{
			string? client = (clientChecked || wrongClient != null) ? null : ParseClient(text);
			if (client == null)
			{
				return;
			}
			if (String.Equals(client, expectedClient, StringComparison.OrdinalIgnoreCase))
			{
				clientChecked = true;
			}
			else
			{
				wrongClient = client;
				stopSource.Cancel();
			}
		}

		Queue<string> lastLines = new Queue<string>();
		P4XOutputParser parser = new P4XOutputParser(line =>
		{
			logger.LogInformation("p4x: {Line}", line);
			lastLines.Enqueue(line);
			if (lastLines.Count > MaxMessageLines)
			{
				lastLines.Dequeue();
			}
			CheckClient(line);
		}, status =>
		{
			CheckClient(status);
			if (wrongClient == null)
			{
				progress.Set(status);
			}
		});

		Stopwatch timer = Stopwatch.StartNew();
		int exitCode;
		using (ManagedProcessGroup processGroup = new ManagedProcessGroup())
		using (ManagedProcess process = new ManagedProcess(processGroup, executable.FullName, commandLine, workingDir.FullName, CreateEnvironment(perforceSettings), null, ProcessPriorityClass.Normal))
		{
			try
			{
				Decoder decoder = Encoding.UTF8.GetDecoder();
				byte[] buffer = new byte[16 * 1024];
				char[] chars = new char[Encoding.UTF8.GetMaxCharCount(buffer.Length)];
				for (; ; )
				{
					int numBytes = await process.ReadAsync(buffer, 0, buffer.Length, stopSource.Token);
					if (numBytes == 0)
					{
						break;
					}
					int numChars = decoder.GetChars(buffer, 0, numBytes, chars, 0);
					parser.Append(chars.AsSpan(0, numChars));
					if (wrongClient != null)
					{
						break;
					}
				}
				if (wrongClient == null)
				{
					parser.Flush();
					await process.WaitForExitAsync(stopSource.Token);
				}
			}
			catch (OperationCanceledException) when (wrongClient != null && !cancellationToken.IsCancellationRequested)
			{
			}

			if (wrongClient != null)
			{
				// Disposing the process group ends p4x
				logger.LogError("p4x was about to sync {Client} instead of {Expected}; it was stopped", wrongClient, expectedClient);
				return new P4XSyncResult(false, -1, $"p4x was about to sync {wrongClient} instead of {expectedClient}, and was stopped before it changed anything. Check the P4CONFIG of UGS's environment and of the workspace.");
			}
			exitCode = process.ExitCode;
		}

		if (!clientChecked)
		{
			logger.LogWarning("p4x didn't name the workspace it synced, so UGS couldn't check that it was {Client}", expectedClient);
		}

		logger.LogInformation("p4x exited with code {ExitCode} after {Time:N1}s", exitCode, timer.Elapsed.TotalSeconds);
		if (exitCode == 0)
		{
			return new P4XSyncResult(true, exitCode, String.Empty);
		}
		string details = (lastLines.Count > 0) ? String.Join(Environment.NewLine, lastLines) : "it wrote nothing";
		return new P4XSyncResult(false, exitCode, $"p4x couldn't sync the virtual workspace to {changeNumber} (exit code {exitCode}):{Environment.NewLine}{details}");
	}

	/// <summary>
	/// The workspace p4x says it syncs, in what it writes before it changes anything. An ordinary workspace is synced by p4x
	/// itself, which first writes "Syncing &lt;client&gt;@&lt;changelist&gt;...". A virtual workspace is synced by the p4x service,
	/// which writes "The client view of &lt;client&gt; changed" when the view changed, and always shows the status "Checking the
	/// files changed in &lt;client&gt;..." before it moves the workspace.
	/// </summary>
	/// <param name="text">A line or a status p4x wrote</param>
	/// <returns>The client, or null when the text doesn't name the workspace</returns>
	public static string? ParseClient(string text)
	{
		const string SyncingPrefix = "Syncing ";
		if (text.StartsWith(SyncingPrefix, StringComparison.Ordinal) && text.EndsWith("...", StringComparison.Ordinal))
		{
			int atIdx = text.LastIndexOf('@');
			if (atIdx <= SyncingPrefix.Length)
			{
				return null;
			}
			ReadOnlySpan<char> change = text.AsSpan(atIdx + 1, text.Length - atIdx - 1 - 3);
			return (!change.IsEmpty && Int64.TryParse(change, NumberStyles.None, CultureInfo.InvariantCulture, out _)) ? text.Substring(SyncingPrefix.Length, atIdx - SyncingPrefix.Length) : null;
		}

		const string ViewPrefix = "The client view of ";
		const string ViewSuffix = " changed";
		if (text.StartsWith(ViewPrefix, StringComparison.Ordinal) && text.EndsWith(ViewSuffix, StringComparison.Ordinal) && text.Length > ViewPrefix.Length + ViewSuffix.Length)
		{
			return text.Substring(ViewPrefix.Length, text.Length - ViewPrefix.Length - ViewSuffix.Length);
		}

		// The status may be followed by its progress
		const string CheckingPrefix = "Checking the files changed in ";
		if (text.StartsWith(CheckingPrefix, StringComparison.Ordinal))
		{
			int endIdx = text.IndexOf("...", CheckingPrefix.Length, StringComparison.Ordinal);
			return (endIdx > CheckingPrefix.Length) ? text.Substring(CheckingPrefix.Length, endIdx - CheckingPrefix.Length) : null;
		}
		return null;
	}

	/// <summary>
	/// The environment of p4x: UGS's own, with the server, user and client of the workspace. P4CONFIG is left out: a P4CONFIG
	/// that is a full path names one file for every folder, which would have p4x sync the workspace of that file. A P4CONFIG
	/// file at the root of the workspace, found through the P4CONFIG name Perforce keeps in the registry, still takes precedence
	/// as it does for p4.
	/// </summary>
	/// <param name="perforceSettings">The settings of the workspace</param>
	/// <returns>The environment variables</returns>
	static Dictionary<string, string> CreateEnvironment(IPerforceSettings perforceSettings)
	{
		Dictionary<string, string> environment = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
		foreach (DictionaryEntry entry in Environment.GetEnvironmentVariables())
		{
			if (entry.Key is string key && entry.Value is string value)
			{
				environment[key] = value;
			}
		}
		environment.Remove("P4CONFIG");
		SetIfNotEmpty(environment, "P4PORT", perforceSettings.ServerAndPort);
		SetIfNotEmpty(environment, "P4USER", perforceSettings.UserName);
		SetIfNotEmpty(environment, "P4CLIENT", perforceSettings.ClientName);
		return environment;
	}

	/// <summary>
	/// Sets an environment variable to a value that isn't empty
	/// </summary>
	/// <param name="environment">The environment</param>
	/// <param name="name">The name of the variable</param>
	/// <param name="value">The value, ignored when null or empty</param>
	static void SetIfNotEmpty(Dictionary<string, string> environment, string name, string? value)
	{
		if (!String.IsNullOrEmpty(value))
		{
			environment[name] = value;
		}
	}
}
