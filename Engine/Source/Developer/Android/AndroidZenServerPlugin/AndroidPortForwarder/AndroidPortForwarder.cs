// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace AndroidZenServerPlugin;

public sealed class AndroidPortForwarder : IDisposable
{
	private CancellationTokenSource? TokenSource;
	private AndroidPortForwarderAsync? ForwarderAsync;
	private Task? StartMonitorTask;

	public void StartMonitor(string ADBPath, uint? ADBServerPortOpt, uint ZenServerPort)
	{
		Console.WriteLine("Forwarder start requested");

		TokenSource = new CancellationTokenSource();

		ForwarderAsync = new AndroidPortForwarderAsync();

		// Startup runs on the thread pool: StartMonitorAsync connects to the adb server synchronously before its first await,
		// which blocks for about 2 seconds on Windows when no adb server is listening.
		AndroidPortForwarderAsync Forwarder = ForwarderAsync;
		CancellationToken Token = TokenSource.Token;
		StartMonitorTask = Task.Run(() => Forwarder.StartMonitorAsync(ADBPath, ADBServerPortOpt, ZenServerPort, Token), Token);

		Console.WriteLine($"Forwarder started");
	}

	public void Dispose()
	{
		Console.WriteLine($"Forwarder stop requested");

		TokenSource?.Cancel();

		try
		{
			StartMonitorTask?.Wait();
		}
		catch (AggregateException exception)
		{
			// ignore token cancellation
			exception.Flatten().Handle(inner => inner is OperationCanceledException);
		}

		StartMonitorTask?.Dispose();
		ForwarderAsync?.Dispose();
		TokenSource?.Dispose();

		TokenSource = null;
		ForwarderAsync = null;
		StartMonitorTask = null;

		Console.WriteLine($"Forwarder stopped");
	}
}
