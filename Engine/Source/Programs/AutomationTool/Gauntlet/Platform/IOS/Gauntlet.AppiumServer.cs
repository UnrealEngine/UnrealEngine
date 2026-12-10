// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Sockets;
using System.Threading;
using System.Threading.Tasks;
using AutomationTool;

namespace Gauntlet;

/// <summary>
/// An Appium server on a free loopback port, running until disposed. Runs Appium's main.js under the node found in
/// <c>NODE_BINARY_PATH</c> or on PATH.
/// </summary>
internal sealed class AppiumServer : IDisposable
{
	/// <summary>
	/// Starts Appium's main.js under node with extra environment variables, and waits for it to report ready.
	/// </summary>
	/// <param name="appiumJs">Path to main.js, or null to use <c>APPIUM_BINARY_PATH</c> or the global npm install</param>
	/// <param name="environment">Variables to set for the server</param>
	public AppiumServer(string? appiumJs, IReadOnlyDictionary<string, string> environment)
	{
		string nodePath = FindNode();
		appiumJs ??= FindAppiumJs();
		int port = FindFreePort();
		Url = new Uri($"http://127.0.0.1:{port}/");

		ProcessStartInfo startInfo = new(nodePath)
		{
			ArgumentList =
			{
				appiumJs,
				"--port",
				port.ToString(),
				"--address",
				"127.0.0.1",
			},
			CreateNoWindow = true,
			RedirectStandardOutput = true,
			RedirectStandardError = true,
			UseShellExecute = false,
		};
		foreach ((string name, string value) in environment)
		{
			startInfo.Environment[name] = value;
		}
		_process = Process.Start(startInfo) ?? throw new AutomationException("Unable to start {0}", nodePath);
		_process.OutputDataReceived += (sender, args) => KeepOutput(args.Data);
		_process.ErrorDataReceived += (sender, args) => KeepOutput(args.Data);
		_process.BeginOutputReadLine();
		_process.BeginErrorReadLine();

		using HttpClient client = new() { BaseAddress = Url, Timeout = s_startTimeout };
		Stopwatch timer = Stopwatch.StartNew();
		while (!IsReady(client))
		{
			if (_process.HasExited || timer.Elapsed > s_startTimeout)
			{
				string reason = _process.HasExited ? $"exited with code {_process.ExitCode}" : $"did not report ready within {s_startTimeout.TotalSeconds}s";
				Dispose();
				throw new AutomationException("Appium server at {0} {1}. Last output:\n{2}", Url, reason, GetOutput());
			}
			Thread.Sleep(250);
		}
	}

	public Uri Url { get; }

	/// <summary>
	/// Stops the server. Only node itself is killed, not any process Appium started.
	/// </summary>
	public void Dispose()
	{
		try
		{
			if (!_process.HasExited)
			{
				_process.Kill();
				_process.WaitForExit();
			}
		}
		catch (InvalidOperationException)
		{
			// It has already exited.
		}
		_process.Dispose();
	}

	private const int OutputLines = 50;

	private static readonly TimeSpan s_startTimeout = TimeSpan.FromMinutes(2);

	private readonly Process _process;

	// Only the last lines are kept, since the server logs for as long as the session runs.
	private readonly Queue<string> _output = new();

	private static int FindFreePort()
	{
		using TcpListener listener = new(IPAddress.Loopback, 0);
		listener.Start();
		return ((IPEndPoint)listener.LocalEndpoint).Port;
	}

	private static bool IsReady(HttpClient client)
	{
		try
		{
			using HttpRequestMessage request = new(HttpMethod.Get, "status");
			using HttpResponseMessage response = client.Send(request);
			return response.IsSuccessStatusCode;
		}
		catch (Exception ex) when (ex is HttpRequestException || ex is TaskCanceledException)
		{
			return false;
		}
	}

	private static string FindNode()
	{
		string? fromEnvironment = Environment.GetEnvironmentVariable("NODE_BINARY_PATH");
		if (!String.IsNullOrEmpty(fromEnvironment))
		{
			return File.Exists(fromEnvironment) ? fromEnvironment : throw new AutomationException("NODE_BINARY_PATH is {0}, which doesn't exist", fromEnvironment);
		}
		string name = OperatingSystem.IsWindows() ? "node.exe" : "node";
		IEnumerable<string> directories = (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator);
		if (!OperatingSystem.IsWindows())
		{
			directories = directories.Append("/usr/local/bin");
		}
		return directories.Select(directory => Path.Combine(directory, name)).FirstOrDefault(File.Exists)
			?? throw new AutomationException("node isn't on PATH; install Node.js or set NODE_BINARY_PATH");
	}

	private static string FindAppiumJs()
	{
		string? fromEnvironment = Environment.GetEnvironmentVariable("APPIUM_BINARY_PATH");
		if (!String.IsNullOrEmpty(fromEnvironment))
		{
			return fromEnvironment;
		}
		ProcessStartInfo startInfo = OperatingSystem.IsWindows() ? new("cmd.exe", "/C npm root -g") : new("/bin/bash", "-c \"echo $(npm root -g);\"");
		startInfo.UseShellExecute = false;
		startInfo.RedirectStandardOutput = true;
		using Process npm = Process.Start(startInfo) ?? throw new AutomationException("Unable to run npm to find the global npm root");
		string? npmRoot = npm.StandardOutput.ReadToEnd().Split('\n', StringSplitOptions.RemoveEmptyEntries).LastOrDefault()?.Trim();
		npm.WaitForExit();
		string? mainJs = npmRoot == null ? null : Path.Combine(npmRoot, "appium", "build", "lib", "main.js");
		return mainJs != null && File.Exists(mainJs) ? mainJs
			: throw new AutomationException("Appium isn't in the global npm root ({0}); install it with 'npm install -g appium' or set AppiumLocation", npmRoot ?? "unknown");
	}

	private void KeepOutput(string? line)
	{
		if (line == null)
		{
			return;
		}
		lock (_output)
		{
			_output.Enqueue(line);
			while (_output.Count > OutputLines)
			{
				_output.Dequeue();
			}
		}
	}

	private string GetOutput()
	{
		lock (_output)
		{
			return String.Join("\n", _output);
		}
	}
}
