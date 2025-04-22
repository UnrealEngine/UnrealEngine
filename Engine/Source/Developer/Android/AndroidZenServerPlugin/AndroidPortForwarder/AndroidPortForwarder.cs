// Copyright Epic Games, Inc. All Rights Reserved.

namespace AndroidZenServerPlugin;

public sealed class AndroidPortForwarder : IDisposable
{
	private CancellationTokenSource? TokenSource;
	private AndroidPortForwarderAsync? ForwarderAsync;
	private Task? StartMonitorTask;

	public void StartMonitor(string ADBExecutable, uint Port)
	{
		Console.WriteLine("Forwarder start requested");

		TokenSource = new CancellationTokenSource();

		ForwarderAsync = new AndroidPortForwarderAsync();

		// We don't wait for startup to finish to avoid blocking current thread
		StartMonitorTask = ForwarderAsync.StartMonitorAsync(ADBExecutable, Port, TokenSource.Token);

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
