// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace UnrealToolbox.Tests.TerminalParent
{
	/// <summary>Disposable test parent. No code from this executable runs in the xUnit process.</summary>
	internal static class Program
	{
		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool FreeConsole();

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool AllocConsole();

		[DllImport("kernel32.dll")]
		static extern IntPtr GetConsoleWindow();

		static async Task<int> Main(string[] args)
		{
			// Keep the original redirected pipes even after changing this process's console.
			using StreamReader control = new StreamReader(Console.OpenStandardInput(), Encoding.UTF8);
			using StreamWriter report = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };
			using StreamWriter errors = new StreamWriter(Console.OpenStandardError(), new UTF8Encoding(false)) { AutoFlush = true };
			Process? helper = null;
			bool detached = false;
			int exitCode = 2;
			try
			{
				if (!OperatingSystem.IsWindows())
				{
					throw new PlatformNotSupportedException("This test parent requires Windows.");
				}
				if (args.Length < 5 || args[0] is not ("desktop" or "attached") || args[3] is not ("0" or "1") || args[4] != "--")
				{
					throw new ArgumentException("Expected console kind, helper path, evidence directory, isolation flag, --, and opaque helper arguments.");
				}
				_ = FreeConsole();
				if (args[0] == "attached" && !AllocConsole())
				{
					throw new Win32Exception(Marshal.GetLastWin32Error(), "Unable to allocate the test parent's console.");
				}
				// Match production creation flags so the helper must detach from an inherited or newly created console.
				ProcessStartInfo startInfo = new ProcessStartInfo(args[1])
				{
					UseShellExecute = false,
					WindowStyle = ProcessWindowStyle.Hidden
				};
				if (args[3] == "1")
				{
					string missingRuntime = Path.Combine(args[2], "no-global-runtime");
					startInfo.Environment["DOTNET_ROOT"] = missingRuntime;
					startInfo.Environment["DOTNET_ROOT_X64"] = missingRuntime;
					startInfo.Environment["DOTNET_ROOT_ARM64"] = missingRuntime;
					startInfo.Environment["DOTNET_MULTILEVEL_LOOKUP"] = "0";
				}
				foreach (string argument in args.Skip(5))
				{
					startInfo.ArgumentList.Add(argument);
				}
				helper = Process.Start(startInfo) ?? throw new InvalidOperationException("The helper did not start.");
				await report.WriteLineAsync(JsonSerializer.Serialize(new { ProcessId = helper.Id, ConsoleWindow = GetConsoleWindow().ToInt64() }));

				// The test must retain its own helper handle before allowing a normal parent
				// exit. EOF or an invalid acknowledgement cleans up an unclaimed helper.
				detached = await control.ReadLineAsync() == "detach";
				exitCode = detached ? 0 : 1;
			}
			catch (Exception exception)
			{
				await errors.WriteLineAsync(exception.ToString());
			}
			finally
			{
				if (helper != null)
				{
					try
					{
						if (!detached)
						{
							try
							{
								helper.Kill(entireProcessTree: true);
							}
							catch (Exception exception) when (exception is InvalidOperationException or Win32Exception)
							{
								// Exit can race termination. Only a confirmed exit below counts as cleanup.
								await errors.WriteLineAsync($"Helper termination reported an error. Waiting for exit: {exception}");
							}
							await helper.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
						}
					}
					catch (Exception exception) when (exception is InvalidOperationException or Win32Exception or AggregateException or TimeoutException)
					{
						await errors.WriteLineAsync($"Unclaimed helper cleanup failed: {exception}");
						exitCode = 2;
					}
					finally
					{
						helper.Dispose();
					}
				}
			}
			return exitCode;
		}
	}
}
