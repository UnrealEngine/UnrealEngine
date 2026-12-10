// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Win32.SafeHandles;

namespace UnrealToolbox.Cli
{
	/// <summary>Platform backends for the argument-only terminal launch helper.</summary>
	/// <remarks>
	/// Owns one Win32 console, its native command, and the retained system PowerShell prompt.
	/// The prompt binds bare and extension-qualified command names to that executable for this session only.
	/// The Mac backend returns to the launching shell after its terminal users exit.
	/// </remarks>
	internal static partial class TerminalRunner
	{
		// The CLI project's CopyTerminalCommandHost and PublishTerminalCommandHost targets create this apphost.
		internal const string CommandHostName = "UnrealToolbox.TerminalCommand";
		const string PromptExecutableVariable = "UNREAL_TOOLBOX_TERMINAL_EXECUTABLE";
		const string PromptCommandVariable = "UNREAL_TOOLBOX_TERMINAL_COMMAND";
		const string PromptHostVariable = "UNREAL_TOOLBOX_TERMINAL_HOST";
		const string PromptOwnerVariable = "UNREAL_TOOLBOX_TERMINAL_OWNER";
		const string ForegroundOwnerOption = "--toolbox-foreground-owner";
		const string ForegroundCloseEventPrefix = "UnrealToolbox.Terminal.ForegroundClose.";
		static readonly string s_encodedPromptBootstrap = Convert.ToBase64String(Encoding.Unicode.GetBytes("""
			$toolboxExecutable = [Environment]::GetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_EXECUTABLE')
			[Environment]::SetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_EXECUTABLE', $null)
			$toolboxInvocation = [Environment]::GetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_HOST')
			[Environment]::SetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_HOST', $null)
			$toolboxOwner = [Environment]::GetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_OWNER')
			[Environment]::SetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_OWNER', $null)
			Microsoft.PowerShell.Utility\Set-Variable -Name toolboxTerminalCommandHost -Value $toolboxInvocation -Scope Global -Option Constant -ErrorAction Stop
			Microsoft.PowerShell.Utility\Set-Variable -Name toolboxTerminalPromptOwner -Value $toolboxOwner -Scope Global -Option Constant -ErrorAction Stop
			Microsoft.PowerShell.Utility\Add-Type -TypeDefinition @'
			using System;
			using System.ComponentModel;
			using System.Diagnostics;
			using System.Globalization;
			using System.Runtime.InteropServices;
			using System.Threading;
			public static class ToolboxTerminalControl
			{
			    delegate bool ControlHandler(uint type);
			    static readonly Semaphore CloseSignal = CreateCloseSignal();
			    static readonly ControlHandler Handler = OnControl;
			    [DllImport("kernel32.dll", SetLastError = true)]
			    [return: MarshalAs(UnmanagedType.Bool)]
			    static extern bool SetConsoleCtrlHandler(ControlHandler handler, [MarshalAs(UnmanagedType.Bool)] bool add);
			    public static void Register()
			    {
			        if (!SetConsoleCtrlHandler(Handler, true))
			        {
			            throw new Win32Exception(Marshal.GetLastWin32Error());
			        }
			    }
			    static bool OnControl(uint type)
			    {
			        return type == 0 && CloseSignal.WaitOne(0);
			    }
			    static Semaphore CreateCloseSignal()
			    {
			        using (Process process = Process.GetCurrentProcess())
			        {
			            string name = "UnrealToolbox.Terminal.ForegroundClose." + process.Id.ToString(CultureInfo.InvariantCulture)
			                + "." + process.StartTime.ToUniversalTime().Ticks.ToString(CultureInfo.InvariantCulture);
			            // The retained shell owns this signal until process exit, including late control events.
			            return new Semaphore(0, Int32.MaxValue, name);
			        }
			    }
			}
			'@
			[ToolboxTerminalControl]::Register()
			function global:Invoke-ToolboxTerminalCommand {
			    begin {
			$toolboxCallStack = Microsoft.PowerShell.Utility\Get-PSCallStack
			$toolboxSource = $toolboxCallStack[1].Position.StartScriptPosition.GetFullScript()
			        $toolboxLine = $MyInvocation.ScriptLineNumber
			        $toolboxColumn = $MyInvocation.OffsetInLine
			        $toolboxTokens = $null
			        $toolboxErrors = $null
			        $toolboxAst = [System.Management.Automation.Language.Parser]::ParseInput($toolboxSource, [ref]$toolboxTokens, [ref]$toolboxErrors)
			        $toolboxCall = $toolboxAst.Find({ param($node) $node -is [System.Management.Automation.Language.CommandAst] -and $node.Extent.StartLineNumber -eq $toolboxLine -and $node.Extent.StartColumnNumber -eq $toolboxColumn }, $true)
			        $toolboxArgumentIndex = 0
			        foreach ($toolboxElement in @($toolboxCall.CommandElements | Microsoft.PowerShell.Utility\Select-Object -Skip 1)) {
			            if ($toolboxElement -is [System.Management.Automation.Language.VariableExpressionAst] -and $toolboxElement.Splatted) {
					$toolboxValue = $null
					if ($toolboxElement.VariablePath.IsUnqualified) {
						for ($toolboxScope = 1; $toolboxScope -lt $toolboxCallStack.Count; $toolboxScope++) {
							$toolboxVariable = Microsoft.PowerShell.Utility\Get-Variable -Name ([System.Management.Automation.WildcardPattern]::Escape($toolboxElement.VariablePath.UserPath)) -Scope $toolboxScope -ErrorAction Ignore
							if ($null -ne $toolboxVariable) {
								$toolboxValue = $toolboxVariable.Value
								break
							}
						}
					} else {
						$toolboxValue = $ExecutionContext.SessionState.PSVariable.GetValue($toolboxElement.VariablePath.UserPath)
					}
			                if ($toolboxValue -is [Collections.IDictionary]) {
			                    # Native hashtable splats join each parameter name to its first value.
			                    for ($toolboxIndex = 0; $toolboxIndex -lt $toolboxValue.Count; $toolboxIndex++) {
			                        $toolboxValues = @($args[$toolboxArgumentIndex + 1])
			                        if ($toolboxValues.Count -gt 0) {
			                            $args[$toolboxArgumentIndex] += [string]$toolboxValues[0]
			                        }
			                        $args[$toolboxArgumentIndex + 1] = @($toolboxValues | Microsoft.PowerShell.Utility\Select-Object -Skip 1)
			                        $toolboxArgumentIndex += 2
			                    }
			                } else {
			                    $toolboxArgumentIndex += @($toolboxValue).Count
			                }
			            } else {
			                if ($toolboxElement -is [System.Management.Automation.Language.ArrayLiteralAst]) {
			                    $args[$toolboxArgumentIndex] = $args[$toolboxArgumentIndex] -join ','
			                }
			                $toolboxArgumentIndex++
			            }
			        }
			        $toolboxArguments = $args
			        $toolboxPipeline = { & $global:toolboxTerminalCommandHost --toolbox-foreground-owner $PID $global:toolboxTerminalPromptOwner -- @toolboxArguments }.GetSteppablePipeline($MyInvocation.CommandOrigin)
			        # Use the caller's engine context to retain native console streams.
			        $toolboxPipeline.Begin($MyInvocation.ExpectingInput, $ExecutionContext)
			    }
			    process { $toolboxPipeline.Process($_) }
			    end { $toolboxPipeline.End() }
			}
			$toolboxFileName = [IO.Path]::GetFileName($toolboxExecutable)
			$toolboxCommandName = [IO.Path]::GetFileNameWithoutExtension($toolboxExecutable)
			Microsoft.PowerShell.Utility\Set-Alias -Name $toolboxFileName -Value Invoke-ToolboxTerminalCommand -Scope Global -Force -ErrorAction Stop
			if (-not [String]::IsNullOrWhiteSpace($toolboxCommandName) -and $toolboxCommandName -ne 'Invoke-ToolboxTerminalCommand') {
			    Microsoft.PowerShell.Utility\Set-Alias -Name $toolboxCommandName -Value Invoke-ToolboxTerminalCommand -Scope Global -Force -ErrorAction Stop
			}
			"""));

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool FreeConsole();

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool AllocConsole();

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool SetConsoleCtrlHandler(IntPtr handler, [MarshalAs(UnmanagedType.Bool)] bool add);

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool GenerateConsoleCtrlEvent(uint controlEvent, uint processGroupId);

		[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
		struct ConsoleKeyEvent
		{
			public int KeyDown;
			public ushort RepeatCount;
			public ushort VirtualKey;
			public ushort ScanCode;
			public char Character;
			public uint ControlKeyState;
		}

		[StructLayout(LayoutKind.Explicit, CharSet = CharSet.Unicode)]
		struct ConsoleInputRecord
		{
			[FieldOffset(0)] public ushort EventType;
			[FieldOffset(4)] public ConsoleKeyEvent Key;
		}

		[DllImport("kernel32.dll", EntryPoint = "CreateFileW", CharSet = CharSet.Unicode, SetLastError = true)]
		static extern SafeFileHandle OpenConsole(string name, uint access, uint share, IntPtr security, uint creation, uint flags, IntPtr template);

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool GetConsoleMode(SafeFileHandle console, out uint mode);

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool SetConsoleMode(SafeFileHandle console, uint mode);

		[DllImport("kernel32.dll", EntryPoint = "WriteConsoleInputW", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool WriteConsoleInput(SafeFileHandle input, ConsoleInputRecord[] records, uint count, out uint written);

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool GetNumberOfConsoleInputEvents(SafeFileHandle input, out uint count);

		[DllImport("kernel32.dll", EntryPoint = "ReadConsoleInputW", CharSet = CharSet.Unicode, SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool ReadConsoleInput(SafeFileHandle input, [Out] ConsoleInputRecord[] records, uint count, out uint read);

		[DllImport("kernel32.dll")]
		static extern uint GetCurrentThreadId();

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern SafeWaitHandle OpenThread(uint access, [MarshalAs(UnmanagedType.Bool)] bool inherit, uint threadId);

		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool CancelSynchronousIo(SafeWaitHandle thread);

		[DllImport("kernel32.dll", EntryPoint = "PeekConsoleInputW", CharSet = CharSet.Unicode, SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool PeekConsoleInput(SafeFileHandle input, [Out] ConsoleInputRecord[] records, uint count, out uint read);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern uint GetConsoleProcessList([Out] uint[] processes, uint count);

		public static Task<int> RunAsync(IReadOnlyList<string> arguments) => RunAsync(arguments, false);

		internal static Task<int> RunRetainedAsync(IReadOnlyList<string> arguments)
		{
			if (arguments.Count > 0 && arguments[0] == ForegroundOwnerOption)
			{
				if (arguments.Count < 4 || arguments[3] != "--" || !Int32.TryParse(arguments[1], out int foregroundId) || foregroundId <= 0)
				{
					throw new ArgumentException("The foreground terminal context is invalid. Open a new terminal from Toolbox.");
				}
				return RunAsync(arguments.Skip(4).ToArray(), true, foregroundId, arguments[2]);
			}
			return RunAsync(arguments, true);
		}

		static async Task<int> RunAsync(IReadOnlyList<string> arguments, bool retainedCommand, int foregroundId = 0, string? promptOwner = null)
		{
			if (OperatingSystem.IsMacOS() && !retainedCommand)
			{
				return await RunMacAsync(arguments).ConfigureAwait(false);
			}
			if (!OperatingSystem.IsWindows())
			{
				Console.Error.WriteLine("This terminal helper mode requires Windows or macOS.");
				return 1;
			}

			// The initial launch owns a new console. The foreground wrapper reuses the retained console.
			if (!retainedCommand)
			{
				FreeConsole();
				if (!AllocConsole())
				{
					throw new Win32Exception(Marshal.GetLastWin32Error(), "Unable to create the terminal console.");
				}
			}
			TerminalLaunchCommand? selectedCommand = retainedCommand
				? JsonSerializer.Deserialize<TerminalLaunchCommand>(Environment.GetEnvironmentVariable(PromptCommandVariable)
					?? throw new ArgumentException("The terminal command is unavailable. Open a new terminal from Toolbox.")) : null;
			selectedCommand?.Validate();
			if (retainedCommand && selectedCommand == null)
			{
				throw new ArgumentException("The terminal command is unavailable. Open a new terminal from Toolbox.");
			}
			using Process waiter = Process.GetCurrentProcess();
			(Process? foregroundProcess, Process? promptProcess) = retainedCommand ? OpenForegroundOwners(waiter, foregroundId, promptOwner) : (null, null);
			using Process? foregroundWaiter = foregroundProcess;
			using Process? promptWaiter = promptProcess;
			Process[] waiters = foregroundWaiter != null && promptWaiter != null ? new[] { waiter, foregroundWaiter, promptWaiter } : new[] { waiter };
			if (retainedCommand && (waiters.Length == 1 || !IsConsoleOwned(waiters)))
			{
				// Unwrapped or unattached calls preserve their caller's streams and console state.
				using Process child = Process.Start(CreateChildStartInfo(selectedCommand! with { WorkingDirectory = Environment.CurrentDirectory, Arguments = arguments }))
					?? throw new InvalidOperationException("The command did not start.");
				await child.WaitForExitAsync();
				return child.ExitCode;
			}
			Encoding? originalInputEncoding = retainedCommand ? Console.InputEncoding : null;
			Encoding? originalOutputEncoding = retainedCommand ? Console.OutputEncoding : null;
			Console.InputEncoding = Encoding.UTF8;
			Console.OutputEncoding = Encoding.UTF8;
			Console.SetIn(new StreamReader(Console.OpenStandardInput(), Encoding.UTF8));
			Console.SetOut(new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true });
			Console.SetError(new StreamWriter(Console.OpenStandardError(), new UTF8Encoding(false)) { AutoFlush = true });
			using SafeFileHandle input = OpenConsole("CONIN$", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
			using SafeFileHandle output = OpenConsole("CONOUT$", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
			if (input.IsInvalid || output.IsInvalid || !GetConsoleMode(input, out uint inputMode) || !GetConsoleMode(output, out uint outputMode))
			{
				throw new Win32Exception(Marshal.GetLastWin32Error(), "Unable to read this terminal's console modes.");
			}
			using StreamWriter terminalOutput = new StreamWriter(new FileStream(output, FileAccess.Write), new UTF8Encoding(false)) { AutoFlush = true };

			// A process that ignores Ctrl+C passes that state to its child processes. Clear it here
			// so that this terminal and its command do not depend on what started Toolbox.
			SetConsoleCtrlHandler(IntPtr.Zero, false);

			// Handling the event here keeps this waiter alive without setting the inherited
			// CTRL_C ignore flag. The native child still receives its own Ctrl+C event.
			ConsoleCancelEventHandler interrupt = (_, e) => e.Cancel = true;
			Console.CancelKeyPress += interrupt;
			string? originalTitle = retainedCommand ? Console.Title : null;
			int exitCode = 1;
			bool commandExited = false;
			string? requestedDirectory = null;
			string? requestedExecutable = null;
			string? requestedCodexNpmPackageRoot = null;
			string? title = null;
			TerminalLaunchCommand? requestedCommand = null;
			ConsoleInputRecord[]? pendingInput = null;
			try
			{
				try
				{
					TerminalLaunchCommand command = selectedCommand == null ? TerminalLaunchCommand.Parse(arguments)
						: selectedCommand with { WorkingDirectory = Environment.CurrentDirectory, Arguments = arguments };
					requestedCommand = command;
					requestedDirectory = command.WorkingDirectory;
					requestedExecutable = command.Executable;
					requestedCodexNpmPackageRoot = command.CodexNpmPackageRoot;
					title = command.Title ?? Path.GetFileNameWithoutExtension(command.Executable);
					Console.Title = title;
					if (!Directory.Exists(command.WorkingDirectory))
					{
						throw new DirectoryNotFoundException("The requested working directory is no longer available. The command was not started.");
					}
					ProcessStartInfo startInfo = CreateChildStartInfo(command);
					bool enableClose = IsSelectedEntrypoint(selectedCommand ?? command, command);
					using Process child = Process.Start(startInfo) ?? throw new InvalidOperationException("The command did not start.");
					using CancellationTokenSource session = new CancellationTokenSource();
					object shortcutLock = new object();
					Task closeListener = enableClose
						? ListenForCloseAsync(child, command.CloseKey, waiters, shortcutLock, session.Token) : Task.CompletedTask;
					try
					{
						await child.WaitForExitAsync();
						await WaitForConsoleDescendantsAsync(child);
						lock (shortcutLock)
						{
							// Capture at exit so a later ownership wait cannot discard new prompt input.
							pendingInput = CaptureConsoleInput(input);
						}
					}
					finally
					{
						session.Cancel();
						await closeListener;
					}
					exitCode = child.ExitCode;
					commandExited = true;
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

				if (!commandExited)
				{
					pendingInput = CaptureConsoleInput(input);
				}
				bool ownsConsole = await WaitForConsoleOwnershipAsync(waiters);
				if (!ownsConsole)
				{
					Console.Error.WriteLine("Another process still uses this terminal. Its input and modes were left unchanged.");
					return 1;
				}
				pendingInput ??= CaptureConsoleInput(input);
				if (ownsConsole && (pendingInput == null || !RestoreConsole(input, inputMode, output, outputMode, terminalOutput, commandExited && exitCode != 0, pendingInput)))
				{
					Console.Error.WriteLine("The terminal input could not be reset. Press Enter to close this terminal, then open a new one.");
					Console.ReadLine();
					return 1;
				}
				if (commandExited)
				{
					terminalOutput.WriteLine($"\nCommand exited with code {exitCode}.");
				}
				if (retainedCommand)
				{
					return exitCode;
				}
				string promptDirectory = GetPromptDirectory(requestedDirectory);
				if (ownsConsole)
				{
					Console.Title = title == null ? "PowerShell" : title + " - PowerShell";
				}
				ProcessStartInfo promptInfo = CreatePromptStartInfo(promptDirectory, requestedExecutable, requestedCodexNpmPackageRoot, requestedCommand);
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
				bool ownsConsole = retainedCommand && IsConsoleOwned(waiters);
				if (ownsConsole && originalInputEncoding != null && originalOutputEncoding != null)
				{
					Console.InputEncoding = originalInputEncoding;
					Console.OutputEncoding = originalOutputEncoding;
				}
				if (ownsConsole && originalTitle != null)
				{
					Console.Title = originalTitle;
				}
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
			bool? nodeImage = TerminalLaunchCommand.ReadNodeRuntimeImage(command.Executable);
			int main = command.NodeEntrypoint != null || nodeImage == true || nodeImage != false && TerminalLaunchCommand.IsNodeRuntime(command.Executable)
				? TerminalLaunchCommand.FindNodeMainArgument(command.Arguments) : -1;
			for (int index = 0; index < command.Arguments.Count; index++)
			{
				// Keep the loaded main independent of a later process.chdir.
				startInfo.ArgumentList.Add(index == main ? TerminalLaunchCommand.ResolveNodeEntrypoint(command.Arguments[index], command.WorkingDirectory) : command.Arguments[index]);
			}
			PrepareInteractiveEnvironment(startInfo);
			startInfo.Environment.Remove(PromptCommandVariable);
			if (command.CodexNpmPackageRoot != null)
			{
				foreach (string name in new[] { "CODEX_MANAGED_BY_BUN", "CODEX_MANAGED_BY_PNPM", "CODEX_MANAGED_BY_VITE_PLUS" })
				{
					startInfo.Environment.Remove(name);
				}
				startInfo.Environment["CODEX_MANAGED_BY_NPM"] = "1";
				startInfo.Environment["CODEX_MANAGED_PACKAGE_ROOT"] = command.CodexNpmPackageRoot;
			}
			return startInfo;
		}

		internal static ProcessStartInfo CreatePromptStartInfo(string promptDirectory, string? executable, string? codexNpmPackageRoot = null, TerminalLaunchCommand? command = null)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"))
			{
				UseShellExecute = false,
				WorkingDirectory = promptDirectory
			};
			startInfo.ArgumentList.Add("-NoLogo");
			startInfo.ArgumentList.Add("-NoProfile");
			PrepareInteractiveEnvironment(startInfo);
			startInfo.Environment.Remove(PromptExecutableVariable);
			startInfo.Environment.Remove(PromptCommandVariable);
			startInfo.Environment.Remove(PromptHostVariable);
			startInfo.Environment.Remove(PromptOwnerVariable);
			if (executable != null)
			{
				// Pass the validated path as data. Neither it nor child argv becomes shell code.
				startInfo.Environment[PromptExecutableVariable] = executable;
				TerminalLaunchCommand promptCommand = command
					?? new TerminalLaunchCommand(executable, promptDirectory, Array.Empty<string>()) { CodexNpmPackageRoot = codexNpmPackageRoot };
				// Saved Node argv identifies Close ownership while retained calls keep their native argv.
				string? entrypoint = promptCommand.GetNodeEntrypoint();
				promptCommand = promptCommand with
				{
					NodeEntrypoint = entrypoint,
					Arguments = entrypoint == null ? Array.Empty<string>() : new[] { entrypoint },
				};
				startInfo.Environment[PromptCommandVariable] = JsonSerializer.Serialize(promptCommand);
				// The CLI build and publish targets copy its apphost so aliases retain native argument transport.
				startInfo.Environment[PromptHostVariable] = Path.Combine(AppContext.BaseDirectory, CommandHostName + ".exe");
				using Process owner = Process.GetCurrentProcess();
				startInfo.Environment[PromptOwnerVariable] = $"{owner.Id}:{owner.StartTime.ToUniversalTime().Ticks}";
				startInfo.ArgumentList.Add("-NoExit");
				startInfo.ArgumentList.Add("-EncodedCommand");
				startInfo.ArgumentList.Add(s_encodedPromptBootstrap);
			}
			return startInfo;
		}

		internal static void PrepareInteractiveEnvironment(ProcessStartInfo startInfo)
		{
			if (startInfo.Environment.TryGetValue("TERM", out string? terminal) && String.Equals(terminal, "dumb", StringComparison.OrdinalIgnoreCase))
			{
				startInfo.Environment.Remove("TERM");
			}
		}

		static bool RestoreConsole(SafeFileHandle input, uint inputMode, SafeFileHandle output, uint outputMode, TextWriter terminalOutput, bool moveToBottom, ConsoleInputRecord[] pendingInput)
		{
			// Compare the captured input before screen and mode changes can rewrite queued events.
			if (!DiscardConsoleInput(input, pendingInput) || !SetConsoleMode(output, outputMode | 4))
			{
				return false;
			}
			// Save the cursor before leaving the alternate screen to preserve launch errors in the normal screen.
			terminalOutput.Write("\u001b7\u001b[?1049l\u001b[?1000l\u001b[?1002l\u001b[?1003l\u001b[?1004l\u001b[?1006l\u001b[?2004l\u001b[r\u001b8\u001b[?25h\u001b[0m");
			if (moveToBottom)
			{
				// Keep the exit notice below a failed or terminated command's abandoned screen.
				terminalOutput.Write("\u001b[999;1H");
			}
			return SetConsoleMode(output, outputMode) && SetConsoleMode(input, inputMode);
		}

		static ConsoleInputRecord[]? CaptureConsoleInput(SafeFileHandle input)
		{
			if (!GetNumberOfConsoleInputEvents(input, out uint count) || count > Int32.MaxValue)
			{
				return null;
			}
			ConsoleInputRecord[] records = new ConsoleInputRecord[(int)count];
			if (count == 0)
			{
				return records;
			}
			return PeekConsoleInput(input, records, count, out uint read) && read <= count ? records.AsSpan(0, (int)read).ToArray() : null;
		}

		static bool DiscardConsoleInput(SafeFileHandle input, ConsoleInputRecord[] pending)
		{
			if (pending.Length == 0)
			{
				return true;
			}
			ConsoleInputRecord[] current = new ConsoleInputRecord[pending.Length];
			if (!PeekConsoleInput(input, current, (uint)current.Length, out uint available))
			{
				return false;
			}
			if (available == 0)
			{
				return true;
			}
			// Match the unconsumed suffix in linear time, including repeated keyboard events.
			int[] prefix = new int[(int)available];
			for (int index = 1, matched = 0; index < prefix.Length; index++)
			{
				while (matched > 0 && !current[index].Equals(current[matched]))
				{
					matched = prefix[matched - 1];
				}
				if (current[index].Equals(current[matched]))
				{
					matched++;
				}
				prefix[index] = matched;
			}
			int remaining = 0;
			foreach (ConsoleInputRecord record in pending)
			{
				while (remaining > 0 && (remaining == prefix.Length || !record.Equals(current[remaining])))
				{
					remaining = prefix[remaining - 1];
				}
				if (record.Equals(current[remaining]))
				{
					remaining++;
				}
			}
			if (remaining == 0)
			{
				return true;
			}
			ConsoleInputRecord[] records = new ConsoleInputRecord[128];
			while (remaining > 0)
			{
				uint requested = (uint)Math.Min(remaining, records.Length);
				if (!ReadConsoleInputWithoutWaiting(input, records, requested, out uint read) || read > requested)
				{
					return false;
				}
				if (read == 0)
				{
					return true;
				}
				remaining -= (int)read;
			}
			return true;
		}

		static bool ReadConsoleInputWithoutWaiting(SafeFileHandle input, ConsoleInputRecord[] records, uint count, out uint read)
		{
			read = 0;
			if (!GetNumberOfConsoleInputEvents(input, out uint available))
			{
				return false;
			}
			if (available == 0)
			{
				return true;
			}
			using SafeWaitHandle reader = OpenThread(1, false, GetCurrentThreadId());
			if (reader.IsInvalid)
			{
				return false;
			}
			using ManualResetEventSlim finished = new ManualResetEventSlim();
			// A competing reader can drain the buffer after the count. Cancel only this thread's pending read.
			Thread cancellation = new Thread(() =>
			{
				while (!finished.Wait(25))
				{
					CancelSynchronousIo(reader);
				}
			}) { IsBackground = true };
			cancellation.Start();
			try
			{
				return ReadConsoleInput(input, records, count, out read) || Marshal.GetLastWin32Error() == 995;
			}
			finally
			{
				finished.Set();
				cancellation.Join();
			}
		}

		[SupportedOSPlatform("windows")]
		internal static (Process? Foreground, Process? PromptOwner) OpenForegroundOwners(Process host, int foregroundId, string? promptOwner,
			Func<Process, Process?>? readParent = null)
		{
			Process? foreground = null;
			Process? owner = null;
			try
			{
				readParent ??= ProcessUtils.GetParentProcess;
				if (foregroundId > 0)
				{
					foreground = readParent(host);
					if (foreground?.Id == foregroundId && foreground.StartTime.ToUniversalTime() <= host.StartTime.ToUniversalTime())
					{
						owner = readParent(foreground);
						if (owner != null && owner.StartTime.ToUniversalTime() <= foreground.StartTime.ToUniversalTime()
							&& $"{owner.Id}:{owner.StartTime.ToUniversalTime().Ticks}" == promptOwner)
						{
							(Process?, Process?) result = (foreground, owner);
							foreground = null;
							owner = null;
							return result;
						}
					}
				}
			}
			catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or NotSupportedException)
			{
				// An unverifiable caller cannot grant ownership of its shared console.
			}
			finally
			{
				foreground?.Dispose();
				owner?.Dispose();
			}
			return (null, null);
		}

		[SupportedOSPlatform("windows")]
		static uint ReadConsoleProcessList(ref uint[] processes)
		{
			uint count = GetConsoleProcessList(processes, (uint)processes.Length);
			while (count > processes.Length && count <= Int32.MaxValue)
			{
				processes = new uint[(int)count];
				count = GetConsoleProcessList(processes, (uint)processes.Length);
			}
			return count;
		}

		[SupportedOSPlatform("windows")]
		static bool IsConsoleOwned(IReadOnlyList<Process> waiters)
		{
			uint[] processes = new uint[256];
			uint count = ReadConsoleProcessList(ref processes);
			return count > 0 && count <= processes.Length
				&& processes.Take((int)count).All(id => waiters.Any(waiter => waiter.Id == id && !waiter.HasExited));
		}

		[SupportedOSPlatform("windows")]
		static async Task WaitForConsoleDescendantsAsync(Process child)
		{
			uint[] processes = new uint[256];
			while (true)
			{
				uint count = ReadConsoleProcessList(ref processes);
				if (count > 0 && count <= processes.Length && !processes.Take((int)count).Any(id => id != child.Id && IsCommandDescendant((int)id, child) != false))
				{
					return;
				}
				await Task.Delay(25);
			}
		}

		[SupportedOSPlatform("windows")]
		internal static async Task<bool> WaitForConsoleOwnershipAsync(IReadOnlyList<Process> waiters)
		{
			Stopwatch waiting = Stopwatch.StartNew();
			while (waiting.Elapsed < TimeSpan.FromSeconds(2))
			{
				if (IsConsoleOwned(waiters))
				{
					return true;
				}
				await Task.Delay(25);
			}
			return false;
		}

		internal static bool IsSelectedEntrypoint(TerminalLaunchCommand selected, TerminalLaunchCommand command)
		{
			if (!selected.RequiresNodeEntrypoint)
			{
				return true;
			}
			try
			{
				string? expected = selected.GetNodeEntrypoint();
				int main = TerminalLaunchCommand.FindNodeMainArgument(command.Arguments);
				return expected != null && main >= 0
					&& ResolveEntrypoint(expected, selected.WorkingDirectory) == ResolveEntrypoint(command.Arguments[main], command.WorkingDirectory);
			}
			catch (Exception exception) when (exception is ArgumentException or NotSupportedException or IOException or UnauthorizedAccessException or Win32Exception or JsonException or InvalidOperationException)
			{
				return false;
			}
		}

		static (ulong Volume, UInt128 Index) ResolveEntrypoint(string path, string directory)
		{
			using FileStream file = new FileStream(TerminalLaunchCommand.ResolveNodeEntrypoint(path, directory), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
			return FileIdentity.Read(file.SafeFileHandle);
		}

		[SupportedOSPlatform("windows")]
		static async Task ListenForCloseAsync(Process child, string closeKey, IReadOnlyList<Process> waiters, object shortcutLock, CancellationToken cancellationToken)
		{
			try
			{
				await TerminalCloseProtocol.ListenAsync(child, (interrupt, token) =>
				{
					lock (shortcutLock)
					{
						token.ThrowIfCancellationRequested();
						if (interrupt && closeKey != "ctrl-d-then-ctrl-c")
						{
							return Task.FromResult(false);
						}
						string key = closeKey == "ctrl-d-then-ctrl-c" ? interrupt ? "ctrl-c" : "ctrl-d" : closeKey;
						return Task.FromResult(WriteExitShortcut(child, key, waiters));
					}
				}, cancellationToken).ConfigureAwait(false);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidOperationException or Win32Exception)
			{
				Console.Error.WriteLine("Toolbox could not enable Close for this terminal. Close the app in this terminal.");
			}
		}

		[SupportedOSPlatform("windows")]
		internal static bool? IsCommandDescendant(int id, Process child, Func<int, (DateTime StartedUtc, int ParentId)>? readProcess = null)
		{
			HashSet<int> visited = new HashSet<int>();
			try
			{
				DateTime commandStartedUtc = child.StartTime.ToUniversalTime();
				DateTime descendantStartedUtc = DateTime.MaxValue;
				readProcess ??= static processId =>
				{
					using Process process = Process.GetProcessById(processId);
					return (process.StartTime.ToUniversalTime(), ProcessUtils.GetParentProcessId(process.SafeHandle));
				};
				while (id > 0 && visited.Add(id))
				{
					(DateTime startedUtc, int parentId) = readProcess(id);
					if (startedUtc < commandStartedUtc || startedUtc > descendantStartedUtc)
					{
						return false;
					}
					descendantStartedUtc = startedUtc;
					id = parentId;
					if (id <= 0)
					{
						return null;
					}
					if (id == child.Id)
					{
						return true;
					}
				}
			}
			catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or NotSupportedException)
			{
				// Wait for an orphaned or unidentified console member without granting it another command's shortcut.
				return null;
			}
			return false;
		}

		[SupportedOSPlatform("windows")]
		static bool WriteExitShortcut(Process child, string closeKey, IReadOnlyList<Process> waiters)
		{
			if ((closeKey is "ctrl-d" or "escape-then-ctrl-d") && Console.IsInputRedirected)
			{
				// Console EOF keys cannot reach a pipeline's input stream.
				return false;
			}
			// Console input and Ctrl+C are shared, so only the command family and its blocked owners may be attached.
			uint[] processes = new uint[256];
			uint count = ReadConsoleProcessList(ref processes);
			if (child.HasExited || count == 0 || count > processes.Length || !processes.Take((int)count).Contains((uint)child.Id))
			{
				return false;
			}
			if (processes.Take((int)count).Any(id => id != child.Id && !waiters.Any(waiter => waiter.Id == id && !waiter.HasExited)
				&& IsCommandDescendant((int)id, child) != true))
			{
				return false;
			}
			using SafeFileHandle input = OpenConsole("CONIN$", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
			if (input.IsInvalid || !GetConsoleMode(input, out uint inputMode))
			{
				throw new Win32Exception(Marshal.GetLastWin32Error(), "Unable to open this terminal's input.");
			}
			// Escape skips Codex hook review without trusting hooks before Ctrl+D requests exit.
			string keys = closeKey switch
			{
				"ctrl-d" => "\u0004\u0004",
				"escape-then-ctrl-d" => "\u001b\u0004\u0004",
				_ => "\u0003",
			};
			bool controlEvent = (inputMode & 1) != 0 && closeKey == "ctrl-c";
			if (!controlEvent && closeKey == "ctrl-c" && Console.IsInputRedirected)
			{
				// Raw console key records cannot reach a redirected input stream.
				return false;
			}
			if (controlEvent)
			{
				// shortcut: Win32 Ctrl+C remains a broadcast after this check, replace it when a supported targeted transport exists.
				Semaphore? callerClose = null;
				try
				{
					if (waiters.Count > 1)
					{
						Process foreground = waiters[1];
						callerClose = Semaphore.OpenExisting(ForegroundCloseEventPrefix + foreground.Id.ToString(System.Globalization.CultureInfo.InvariantCulture)
							+ "." + foreground.StartTime.ToUniversalTime().Ticks.ToString(System.Globalization.CultureInfo.InvariantCulture));
					}
				}
				catch (Exception exception) when (exception is WaitHandleCannotBeOpenedException or UnauthorizedAccessException)
				{
					return false;
				}
				using (callerClose)
				{
					// Suppress only this requested Close in PowerShell. Physical Ctrl+C keeps its shell behavior.
					callerClose?.Release();
					if (!GenerateConsoleCtrlEvent(0, 0))
					{
						callerClose?.WaitOne(0);
						throw new Win32Exception(Marshal.GetLastWin32Error(), "The terminal close interrupt could not be generated.");
					}
				}
				return true;
			}
			ConsoleInputRecord[] records = new ConsoleInputRecord[keys.Length * 2];
			for (int index = 0; index < records.Length; index++)
			{
				char key = keys[index / 2];
				records[index] = new ConsoleInputRecord
				{
					EventType = 1,
					Key = new ConsoleKeyEvent
					{
						KeyDown = index % 2 == 0 ? 1 : 0,
						RepeatCount = 1,
						VirtualKey = (ushort)(key == '\u001b' ? 0x1B : key == '\u0004' ? 0x44 : 0x43),
						Character = key,
						ControlKeyState = key == '\u001b' ? 0u : 8u,
					},
				};
			}
			if (!WriteConsoleInput(input, records, (uint)records.Length, out uint written) || written != records.Length)
			{
				throw new Win32Exception(Marshal.GetLastWin32Error(), "The terminal close shortcut could not be written.");
			}
			return true;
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
