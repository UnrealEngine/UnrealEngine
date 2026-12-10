// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace UnrealToolbox.Cli
{
	internal static partial class TerminalRunner
	{
		[SupportedOSPlatform("macos")]
		static async Task<int> RunMacAsync(IReadOnlyList<string> arguments)
		{
			TerminalLaunchCommand command = TerminalLaunchCommand.Parse(arguments);
			string terminalPath = Marshal.PtrToStringUTF8(ttyname(0)) ?? Marshal.PtrToStringUTF8(ttyname(1))
				?? throw new IOException("The command requires a controlling terminal. Open a new terminal from Toolbox.");
			using SafeFileHandle terminal = new SafeFileHandle((IntPtr)open(terminalPath, 0x01000002), true);
			if (terminal.IsInvalid || tcgetattr(terminal, out MacTerminalMode originalMode) != 0)
			{
				throw new Win32Exception(Marshal.GetLastWin32Error(), "Unable to read this terminal's modes.");
			}
			using Process helper = Process.GetCurrentProcess();
			if (!MacProcessInfo.TryRead(helper.Id, out MacProcessInfo helperIdentity)
				|| tcgetpgrp(terminal) != helperIdentity.GroupId)
			{
				throw new IOException("The terminal helper must run in the foreground. Open a new terminal from Toolbox.");
			}
			Dictionary<int, DateTime> existingUsers = ReadMacTerminalUsers(terminalPath);
			using PosixSignalRegistration interrupt = PosixSignalRegistration.Create(PosixSignal.SIGINT, context => context.Cancel = true);
			using Process child = Process.Start(CreateChildStartInfo(command)) ?? throw new InvalidOperationException("The command did not start.");
			using CancellationTokenSource session = new CancellationTokenSource();
			Task listener = IsSelectedEntrypoint(command, command)
				? ListenForMacCloseAsync(child, command.CloseKey, terminal, terminalPath, helperIdentity, session.Token) : Task.CompletedTask;
			try
			{
				await child.WaitForExitAsync().ConfigureAwait(false);
				// File references retain detached and reparented terminal users after the original child exits.
				while (ReadMacTerminalUsers(terminalPath).Any(user => !existingUsers.TryGetValue(user.Key, out DateTime started) || started != user.Value))
				{
					await Task.Delay(25).ConfigureAwait(false);
				}
			}
			finally
			{
				session.Cancel();
				await listener.ConfigureAwait(false);
			}
			// Job control can leave the departed command's group foreground. No new terminal users remain.
			ReclaimMacForeground(terminal, helperIdentity.GroupId);
			if (tcsetattr(terminal, 0, in originalMode) != 0)
			{
				throw new Win32Exception(Marshal.GetLastWin32Error(), "The terminal modes could not be restored. Open a new terminal.");
			}
			using StreamWriter output = new StreamWriter(new FileStream(terminal, FileAccess.Write), new UTF8Encoding(false)) { AutoFlush = true };
			output.Write("\u001b[?1049l\u001b[?1047l\u001b[?47l\u001b[?25h\u001b[0m\u001b[?9l\u001b[?1000l\u001b[?1002l\u001b[?1003l\u001b[?1004l\u001b[?1005l\u001b[?1006l\u001b[?1015l\u001b[?2004l\u001b[?1l\u001b>\u001b7\u001b[r\u001b8");
			output.WriteLine($"\nCommand exited with code {child.ExitCode}.");
			return child.ExitCode;
		}

		internal static string GetMacCloseKeys(string key)
			=> key switch { "ctrl-d" => "\u0004", "escape-then-ctrl-d" => "\u001b\u0004", _ => "\u0003" };

		[SupportedOSPlatform("macos")]
		static void ReclaimMacForeground(SafeFileHandle terminal, uint group)
		{
			uint blocked = 1U << 21;
			int error = pthread_sigmask(1, ref blocked, out uint original);
			if (error != 0)
			{
				throw new Win32Exception(error, "Unable to block the background terminal signal.");
			}
			try
			{
				if (tcsetpgrp(terminal, checked((int)group)) != 0)
				{
					throw new Win32Exception(Marshal.GetLastWin32Error(), "Unable to restore the foreground terminal group.");
				}
			}
			finally
			{
				error = pthread_sigmask(3, ref original, out _);
				if (error != 0)
				{
					throw new Win32Exception(error, "Unable to restore the terminal signal mask.");
				}
			}
		}

		[SupportedOSPlatform("macos")]
		static async Task ListenForMacCloseAsync(Process child, string closeKey, SafeFileHandle terminal, string terminalPath,
			MacProcessInfo helper, CancellationToken cancellationToken)
		{
			try
			{
				await TerminalCloseProtocol.ListenAsync(child, async (interrupt, token) =>
				{
					if (interrupt && closeKey != "ctrl-d-then-ctrl-c")
					{
						return false;
					}
					string key = closeKey == "ctrl-d-then-ctrl-c" ? interrupt ? "ctrl-c" : "ctrl-d" : closeKey;
					// Send one EOF per request so a second EOF cannot reach the resumed shell.
					string keys = GetMacCloseKeys(key);
					bool sent = false;
					foreach (char value in keys)
					{
						token.ThrowIfCancellationRequested();
						if (!IsMacTerminalOwned(child, terminal, terminalPath, helper) || key != "ctrl-c" && Console.IsInputRedirected)
						{
							return sent;
						}
						if (tcgetattr(terminal, out MacTerminalMode mode) != 0)
						{
							throw new Win32Exception(Marshal.GetLastWin32Error());
						}
						byte input = checked((byte)value);
						// Processed VINTR flushes the line discipline's draft. A checked SIGINT avoids that flush.
						bool signal = value == '\u0003' && (Console.IsInputRedirected || (mode.Local & 0x80) != 0 && mode.Interrupt == input);
						int result = signal ? SignalMacCommandFamily(child, terminal, terminalPath, helper) : ioctl(terminal, 0x80017472, ref input);
						if (result != 0)
						{
							throw new Win32Exception(Marshal.GetLastWin32Error());
						}
						sent = true;
						await Task.Delay(25, token).ConfigureAwait(false);
					}
					return sent;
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

		[SupportedOSPlatform("macos")]
		static int SignalMacCommandFamily(Process child, SafeFileHandle terminal, string terminalPath, MacProcessInfo helper)
		{
			if (!IsMacTerminalOwned(child, terminal, terminalPath, helper) || !MacProcessInfo.TryRead(child.Id, out MacProcessInfo command))
			{
				return -1;
			}
			List<MacProcessInfo> targets = new List<MacProcessInfo>();
			foreach ((int id, DateTime started) in ReadMacTerminalUsers(terminalPath))
			{
				if (!MacProcessInfo.TryRead(id, out MacProcessInfo target) || target.StartedUtc != started)
				{
					return -1;
				}
				if (id == helper.Id || IsMacHelperAncestor(target, helper))
				{
					continue;
				}
				if (!IsMacCommandDescendant(target, command))
				{
					return -1;
				}
				targets.Add(target);
			}
			// Capture the whole family before any interrupt can reparent its descendants.
			foreach (MacProcessInfo target in targets.OrderBy(target => target.Id == child.Id))
			{
				if (!MacProcessInfo.TryRead(checked((int)target.Id), out MacProcessInfo current) || current.StartedUtc != target.StartedUtc
					|| kill(checked((int)target.Id), 2) != 0)
				{
					return -1;
				}
			}
			return 0;
		}

		[SupportedOSPlatform("macos")]
		static bool IsMacTerminalOwned(Process child, SafeFileHandle terminal, string terminalPath, MacProcessInfo helper)
		{
			if (child.HasExited || !MacProcessInfo.TryRead(child.Id, out MacProcessInfo command)
				|| command.StartedUtc != child.StartTime.ToUniversalTime() || command.GroupId != helper.GroupId
				|| tcgetpgrp(terminal) != helper.GroupId || getpgrp() != helper.GroupId)
			{
				return false;
			}
			Dictionary<int, DateTime> users = ReadMacTerminalUsers(terminalPath);
			if (!users.TryGetValue(child.Id, out DateTime commandStarted) || commandStarted != command.StartedUtc)
			{
				return false;
			}
			foreach ((int id, DateTime started) in users)
			{
				if (!MacProcessInfo.TryRead(id, out MacProcessInfo user) || user.StartedUtc != started)
				{
					return false;
				}
				// Exempt the exact blocked owner, never a sibling that shares its ancestor.
				if (user.Id == helper.Id && user.StartedUtc == helper.StartedUtc || IsMacHelperAncestor(user, helper))
				{
					continue;
				}
				if (!IsMacCommandDescendant(user, command))
				{
					return false;
				}
			}
			return !child.HasExited;
		}

		[SupportedOSPlatform("macos")]
		static bool IsMacCommandDescendant(MacProcessInfo candidate, MacProcessInfo command)
		{
			HashSet<uint> visited = new HashSet<uint>();
			DateTime descendantStarted = DateTime.MaxValue;
			while (candidate.Id > 0 && visited.Add(candidate.Id) && candidate.StartedUtc <= descendantStarted)
			{
				if (candidate.Id == command.Id)
				{
					return candidate.StartedUtc == command.StartedUtc;
				}
				descendantStarted = candidate.StartedUtc;
				if (!MacProcessInfo.TryRead(checked((int)candidate.ParentId), out candidate))
				{
					return false;
				}
			}
			return false;
		}

		[SupportedOSPlatform("macos")]
		static bool IsMacHelperAncestor(MacProcessInfo candidate, MacProcessInfo helper)
		{
			HashSet<uint> visited = new HashSet<uint>();
			while (helper.ParentId > 0 && visited.Add(helper.ParentId) && MacProcessInfo.TryRead(checked((int)helper.ParentId), out MacProcessInfo parent)
				&& parent.StartedUtc <= helper.StartedUtc)
			{
				if (parent.Id == candidate.Id)
				{
					return parent.StartedUtc == candidate.StartedUtc;
				}
				helper = parent;
			}
			return false;
		}

		[SupportedOSPlatform("macos")]
		static Dictionary<int, DateTime> ReadMacTerminalUsers(string terminalPath)
		{
			int[] ids = new int[256];
			int bytes;
			while (true)
			{
				bytes = proc_listpidspath(1, 0, terminalPath, 0, ids, checked(ids.Length * sizeof(int)));
				if (bytes <= 0 || bytes % sizeof(int) != 0)
				{
					throw new IOException("The terminal's process ownership could not be read.");
				}
				if (bytes < ids.Length * sizeof(int))
				{
					break;
				}
				ids = new int[checked(ids.Length * 2)];
			}
			Dictionary<int, DateTime> users = new Dictionary<int, DateTime>();
			foreach (int id in ids.Take(bytes / sizeof(int)).Where(id => id > 0))
			{
				if (MacProcessInfo.TryRead(id, out MacProcessInfo information))
				{
					users[id] = information.StartedUtc;
				}
				else
				{
					try
					{
						using Process process = Process.GetProcessById(id);
						if (!process.HasExited)
						{
							throw new IOException("A terminal process could not be identified.");
						}
					}
					catch (ArgumentException)
					{
					}
				}
			}
			return users;
		}

		[StructLayout(LayoutKind.Explicit, Size = 72)]
		struct MacTerminalMode
		{
			[FieldOffset(0)] internal ulong Input;
			[FieldOffset(8)] internal ulong Output;
			[FieldOffset(16)] internal ulong Control;
			[FieldOffset(24)] internal ulong Local;
			[FieldOffset(32)] internal ulong Characters0;
			[FieldOffset(40)] internal ulong Characters1;
			[FieldOffset(48)] internal uint Characters2;
			[FieldOffset(40)] internal byte Interrupt;
			[FieldOffset(56)] internal ulong InputSpeed;
			[FieldOffset(64)] internal ulong OutputSpeed;
		}

		[DllImport("/usr/lib/libSystem.B.dylib")]
		static extern IntPtr ttyname(int descriptor);
		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int open([MarshalAs(UnmanagedType.LPUTF8Str)] string path, int flags);
		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int tcgetattr(SafeFileHandle descriptor, out MacTerminalMode mode);
		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int tcsetattr(SafeFileHandle descriptor, int action, in MacTerminalMode mode);
		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int tcgetpgrp(SafeFileHandle descriptor);
		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int tcsetpgrp(SafeFileHandle descriptor, int group);
		[DllImport("/usr/lib/libSystem.B.dylib")]
		static extern int getpgrp();
		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int ioctl(SafeFileHandle descriptor, nuint request, ref byte value);
		[DllImport("/usr/lib/libSystem.B.dylib")]
		static extern int pthread_sigmask(int how, ref uint set, out uint previous);
		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int kill(int pid, int signal);
		[DllImport("/usr/lib/libSystem.B.dylib", SetLastError = true)]
		static extern int proc_listpidspath(uint type, uint typeInfo, [MarshalAs(UnmanagedType.LPUTF8Str)] string path, uint flags, [Out] int[] buffer, int size);
	}
}
