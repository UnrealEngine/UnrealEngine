// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace UnrealToolbox.Tests.LauncherChild
{
	internal static class Program
	{
		static async Task<int> Main(string[] arguments)
		{
			if (arguments.Length > 0 && arguments[0] == "--lease-host")
			{
				ProcessStartInfo command = new ProcessStartInfo(arguments[4])
				{
					UseShellExecute = false,
					CreateNoWindow = true,
					WorkingDirectory = arguments[5],
				};
				foreach (string argument in arguments.Skip(6))
				{
					command.ArgumentList.Add(argument);
				}
				command.Environment["UNREAL_TOOLBOX_DATA_DIR"] = arguments[2];
				command.Environment["UNREAL_TOOLBOX_CLI"] = arguments[1];
				using IDisposable lease = ToolLaunchLease.AcquireRead(arguments[2], arguments[3]);
				using Process helper = await ToolLaunchBroker.StartAsync(arguments[1], arguments[2], arguments[3], command);
				Console.WriteLine(helper.Id);
				await Console.In.ReadLineAsync();
				return 0;
			}
			Console.WriteLine(JsonSerializer.Serialize(new
			{
				arguments,
				directory = Environment.CurrentDirectory,
				raw = OperatingSystem.IsWindows() ? Marshal.PtrToStringUni(GetCommandLine()) : Environment.CommandLine,
				dataDir = Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_DATA_DIR"),
				cli = Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_CLI"),
				executable = Environment.ProcessPath,
			}));
			Console.Error.WriteLine("launcher-child-stderr");
			Console.WriteLine("input:" + await Console.In.ReadLineAsync());
			return 37;
		}

		[DllImport("kernel32.dll", EntryPoint = "GetCommandLineW", ExactSpelling = true)]
		static extern IntPtr GetCommandLine();
	}
}
