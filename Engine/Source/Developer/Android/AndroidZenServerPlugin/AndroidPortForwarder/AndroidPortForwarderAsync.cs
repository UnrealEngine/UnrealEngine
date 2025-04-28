// Copyright Epic Games, Inc. All Rights Reserved.

namespace AndroidZenServerPlugin;

using AdvancedSharpAdbClient;
using AdvancedSharpAdbClient.DeviceCommands;
using AdvancedSharpAdbClient.Models;

public sealed class AndroidPortForwarderAsync : IDisposable
{
	private AdbClient? Client;
	private DeviceMonitor? DeviceMonitor;

	public async Task StartMonitorAsync(string ADBExecutable, uint Port, CancellationToken CancellationToken)
	{
		try
		{
			if (string.IsNullOrEmpty(ADBExecutable))
			{
				ADBExecutable = Environment.ExpandEnvironmentVariables("%ANDROID_HOME%/platform-tools/adb" + (OperatingSystem.IsWindows() ? ".exe" : ""));
			}

			await AdbServer.Instance.StartServerAsync(ADBExecutable, false, CancellationToken);

			Console.WriteLine($"Forwarder server started at '{ADBExecutable}'");

			Client = new AdbClient();
			DeviceMonitor = new DeviceMonitor(Client.CreateAdbSocket());

			DeviceMonitor.DeviceConnected += async (_, args) =>
			{
				if (args.Device.State == DeviceState.Online)
				{
					await ForwardPortsToDeviceAsync(Client, args.Device, Port, CancellationToken);
				}
			};
			DeviceMonitor.DeviceChanged += async (_, args) =>
			{
				if (args.Device.State == DeviceState.Online)
				{
					await ForwardPortsToDeviceAsync(Client, args.Device, Port, CancellationToken);
				}
			};

			await DeviceMonitor.StartAsync(CancellationToken);

			Console.WriteLine($"Forwarder ready");
		}
		catch (System.Net.Sockets.SocketException e)
		{
			Console.WriteLine($"Forwarder failed to connect to adb due to '{e}'");
		}
		catch (FileNotFoundException e)
		{
			Console.WriteLine($"Forwarder failed to connect to adb due to '{e}'");
		}
		catch (Exception e)
		{
			Console.Error.WriteLine($"Forwarder failed to start due to '{e}'");
		}
	}

	public void Dispose()
	{
		try
		{
			DeviceMonitor?.Dispose();
		}
		catch (Exception e)
		{
			Console.Error.WriteLine($"Forwarder failed to dispose due to '{e}'");
		}
		finally
		{
			DeviceMonitor = null;
			Client = null;
		}
	}

	private static async Task ForwardPortsToDeviceAsync(IAdbClient Client, DeviceData Device, uint Port, CancellationToken CancellationToken)
	{
		try
		{
			if (await DoesDeviceNeedsZenStreamingAsync(Client, Device, CancellationToken))
			{
				string Forward = $"tcp:{Port}";
				await Client.CreateReverseForwardAsync(Device, Forward, Forward, true, CancellationToken);

				Console.WriteLine($"Android device '{Device.Serial}' '{Forward}' reverse forwarded.");
			}
			else
			{
				Console.WriteLine($"Android device '{Device.Serial}' has no zen enabled apps installed, skipping.");
			}
		}
		catch (Exception e)
		{
			Console.Error.WriteLine($"Forwarder failed to forward ports due to '{e}'");
		}
	}

	private static async Task<bool> DoesDeviceNeedsZenStreamingAsync(IAdbClient Client, DeviceData Device, CancellationToken CancellationToken)
	{
		// We quickly determinate if any apps on a device needs streaming via
		// probing for a special activity added to every app's AndroidManifest.xml that uses zen streaming.
		const string TokenActivity = "com.epicgames.unreal.Zen.StreamingEnabled";

		const string Cmd = $"pm query-activities --brief -a {TokenActivity}";

		bool bAnyActivities = false;

		await Client.ExecuteShellCommandAsync(Device, Cmd, output =>
		{
			// Output will contain "No activities found" or "%number% activities found:".
			// The strings are hardcoded in frameworks/base/services/core/java/com/android/server/pm/PackageManagerShellCommand.java, see
			// https://cs.android.com/android/platform/superproject/+/android15-qpr2-release:frameworks/base/services/core/java/com/android/server/pm/PackageManagerShellCommand.java;l=1442-1445
			if (output.Contains("activities found"))
			{
				bAnyActivities = !output.Contains("No activities found");
				return false;
			}

			return true;
		}, CancellationToken);

		return bAnyActivities;
	}
}
