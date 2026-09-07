// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

namespace UnrealToolbox.Cli
{
	/// <summary>Windows backend for the platform-neutral "terminal" launch helper.</summary>
	/// <remarks>
	/// Owns one Win32 console, its native command, and the retained system PowerShell prompt.
	/// The prompt binds bare and extension-qualified command names to that executable for this session only.
	/// Other platforms need their own terminal bootstrap and shell/signal behavior, not removal of the OS guard.
	/// </remarks>
	internal static class TerminalRunner
	{
		const string PromptExecutableVariable = "UNREAL_TOOLBOX_TERMINAL_EXECUTABLE";
		static readonly string s_encodedPromptBootstrap = Convert.ToBase64String(Encoding.Unicode.GetBytes("""
			$toolboxExecutable = [Environment]::GetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_EXECUTABLE')
			[Environment]::SetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_EXECUTABLE', $null)
			$toolboxFileName = [IO.Path]::GetFileName($toolboxExecutable)
			$toolboxCommandName = [IO.Path]::GetFileNameWithoutExtension($toolboxExecutable)
			Microsoft.PowerShell.Utility\Set-Alias -Name $toolboxFileName -Value $toolboxExecutable -Scope Global -Force -ErrorAction Stop
			if (-not [String]::IsNullOrWhiteSpace($toolboxCommandName)) {
			    Microsoft.PowerShell.Utility\Set-Alias -Name $toolboxCommandName -Value $toolboxExecutable -Scope Global -Force -ErrorAction Stop
			}
			"""));

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool FreeConsole();

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool AllocConsole();

		public static async Task<int> RunAsync(IReadOnlyList<string> arguments)
		{
			if (!OperatingSystem.IsWindows())
			{
				Console.Error.WriteLine("The terminal helper is currently available only on Windows.");
				return 1;
			}

			// A console executable inherits its parent's console when there is one. Always
			// establish our own before opening streams or registering the interrupt handler.
			FreeConsole();
			if (!AllocConsole())
			{
				throw new Win32Exception(Marshal.GetLastWin32Error(), "Unable to create the terminal console.");
			}
			Console.InputEncoding = Encoding.UTF8;
			Console.OutputEncoding = Encoding.UTF8;
			Console.SetIn(new StreamReader(Console.OpenStandardInput(), Encoding.UTF8));
			Console.SetOut(new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true });
			Console.SetError(new StreamWriter(Console.OpenStandardError(), new UTF8Encoding(false)) { AutoFlush = true });

			// Handling the event here keeps this waiter alive without setting the inherited
			// CTRL_C ignore flag. The native child still receives its own Ctrl+C event.
			ConsoleCancelEventHandler interrupt = (_, e) => e.Cancel = true;
			Console.CancelKeyPress += interrupt;
			int exitCode = 1;
			string? requestedDirectory = null;
			string? requestedExecutable = null;
			try
			{
				try
				{
					TerminalLaunchCommand command = TerminalLaunchCommand.Parse(arguments);
					requestedDirectory = command.WorkingDirectory;
					requestedExecutable = command.Executable;
					if (!Directory.Exists(command.WorkingDirectory))
					{
						throw new DirectoryNotFoundException("The requested working directory is no longer available. The command was not started.");
					}
					ProcessStartInfo startInfo = CreateChildStartInfo(command);
					using Process child = Process.Start(startInfo) ?? throw new InvalidOperationException("The command did not start.");
					await child.WaitForExitAsync();
					exitCode = child.ExitCode;
					Console.WriteLine($"\nCommand exited with code {exitCode}.");
				}
				catch (Exception exception) when (exception is ArgumentException or IOException or Win32Exception or InvalidOperationException or NotSupportedException)
				{
					// Do not echo child arguments through framework exception messages.
					Console.Error.WriteLine(exception is Win32Exception native
						? $"Command could not start (Windows error {native.NativeErrorCode}). Check the executable, directory, and command-line length."
						: exception is ArgumentException or DirectoryNotFoundException
						? exception.Message
						: "Command could not start. Check that the executable and working directory are still available.");
				}

				string promptDirectory = GetPromptDirectory(requestedDirectory);
				ProcessStartInfo promptInfo = CreatePromptStartInfo(promptDirectory, requestedExecutable);
				try
				{
					using Process prompt = Process.Start(promptInfo) ?? throw new InvalidOperationException();
					await prompt.WaitForExitAsync();
				}
				catch (Exception exception) when (exception is Win32Exception or InvalidOperationException or IOException)
				{
					Console.Error.WriteLine("Unable to start the system PowerShell prompt. Press Enter to close this terminal.");
					Console.ReadLine();
					return 1;
				}
			}
			finally
			{
				Console.CancelKeyPress -= interrupt;
			}
			return exitCode;
		}

		internal static ProcessStartInfo CreateChildStartInfo(TerminalLaunchCommand command)
		{
			command.Validate();
			ProcessStartInfo startInfo = new ProcessStartInfo(command.Executable)
			{
				UseShellExecute = false,
				WorkingDirectory = command.WorkingDirectory
			};
			foreach (string argument in command.Arguments)
			{
				startInfo.ArgumentList.Add(argument);
			}
			return startInfo;
		}

		internal static ProcessStartInfo CreatePromptStartInfo(string promptDirectory, string? executable)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"))
			{
				UseShellExecute = false,
				WorkingDirectory = promptDirectory
			};
			startInfo.ArgumentList.Add("-NoLogo");
			startInfo.ArgumentList.Add("-NoProfile");
			startInfo.Environment.Remove(PromptExecutableVariable);
			if (executable != null)
			{
				// Pass the validated path as data. Neither it nor child argv becomes shell code.
				startInfo.Environment[PromptExecutableVariable] = executable;
				startInfo.ArgumentList.Add("-NoExit");
				startInfo.ArgumentList.Add("-EncodedCommand");
				startInfo.ArgumentList.Add(s_encodedPromptBootstrap);
			}
			return startInfo;
		}

		static string GetPromptDirectory(string? requestedDirectory)
		{
			if (requestedDirectory != null && Directory.Exists(requestedDirectory))
			{
				return requestedDirectory;
			}
			string directory = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
			if (!Directory.Exists(directory))
			{
				directory = Environment.SystemDirectory;
			}
			Console.Error.WriteLine($"The prompt will use '{directory}'. No command was retried in this directory.");
			return directory;
		}
	}
}
