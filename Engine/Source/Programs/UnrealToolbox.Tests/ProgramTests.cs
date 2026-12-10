// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using DesktopNotifications;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Win32.SafeHandles;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public class ProgramTests
	{
		[Theory]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe" }, true)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Close" }, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Refresh" }, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Mcp" }, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-NoUpdate", "-Quiet", "-Url=unrealtoolbox://test" }, true)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "--", "-Close" }, true)]
		[InlineData("/tools/UnrealToolbox.exe", null, false)]
		[InlineData("/tools/EpicWorkbench.exe", null, false)]
		[InlineData("/tools/UnrealToolbox.TufVerifier.exe", null, false)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "/tools/UnrealToolbox.dll", "--", "unrealtoolbox://test" }, true)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "/tools/UnrealToolbox.dll", "-close" }, false)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "exec", "--runtimeconfig", "/tools/UnrealToolbox.runtimeconfig.json", "/tools/UnrealToolbox.dll", "-Refresh" }, false)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "exec", "--runtimeconfig", "/tools/UnrealToolbox.runtimeconfig.json", "/tools/UnrealToolbox.dll" }, true)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "exec", "--runtimeconfig", "/tools/UnrealToolbox.runtimeconfig.json", "/tools/EpicWorkbench.dll" }, false)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "/tools/EpicWorkbench.dll", "/tools/UnrealToolbox.dll" }, false)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "exec", "--runtimeconfig" }, false)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "exec", "--unknown", "/tools/UnrealToolbox.dll" }, false)]
		[InlineData("/tools/dotnet", null, false)]
		public void LegacyOwnerIdentityAcceptsToolboxAndRejectsWorkbenchOrUnrelatedArguments(string image, string[]? arguments, bool expected)
		{
			Assert.Equal(expected, Program.IsLegacyToolboxImage(image, arguments));
		}

		[Theory]
		[InlineData("/tools/UnrealToolbox.exe", null, false, null)]
		[InlineData("/tools/UnrealToolbox.exe", new string[0], false, null)]
		[InlineData("/tools/dotnet", null, true, null)]
		[InlineData("/tools/dotnet", null, false, false)]
		[InlineData("/tools/EpicWorkbench.exe", null, true, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Close" }, true, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Mcp" }, true, false)]
		[InlineData("/tools/dotnet", new[] { "dotnet", "/tools/EpicWorkbench.dll" }, true, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Quiet" }, true, true)]
		public void UnreadableToolboxCandidatesRemainUnverifiedWhileUnrelatedHostsAreExcluded(string image, string[]? arguments, bool ownsLegacyMutex, bool? expected)
		{
			Assert.Equal(expected, Program.GetLegacyToolboxImageIdentity(image, arguments, ownsLegacyMutex, Environment.ProcessId));
		}

		[Theory]
		[InlineData("UnrealToolbox", "EpicWorkbench", true)]
		[InlineData("EpicWorkbench", "UnrealToolbox", false)]
		public void LegacyOwnerKeepsEmptyHostOptionsWhenChoosingTheEntryAssembly(string entryAssembly, string applicationArgument, bool expected)
		{
			byte[] commandLine = Encoding.UTF8.GetBytes($"dotnet\0--additionalprobingpath\0\0/tools/{entryAssembly}.dll\0/tools/{applicationArgument}.dll\0");
			string[] arguments = Program.ParseLinuxProcessArguments(commandLine);
			Assert.Equal("", arguments[2]);
			Assert.Equal(expected, Program.IsLegacyToolboxImage("/tools/dotnet", arguments));
		}

		[Fact]
		public async Task LegacyMutexOwnerIsReadFromTheRequestedWindowsSessionAsync()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows object namespaces.");
			string name = $"Toolbox-Session-Owner-{Guid.NewGuid():N}";
			using Process current = Process.GetCurrentProcess();
			using ManualResetEventSlim owned = new ManualResetEventSlim();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			Task holder = Task.Factory.StartNew(() =>
			{
				using SingleInstanceMutex legacy = new SingleInstanceMutex(name);
				Assert.True(legacy.Wait(TimeSpan.Zero));
				owned.Set();
				release.Wait();
			}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
			try
			{
				Assert.True(owned.Wait(TimeSpan.FromSeconds(5)));
				Assert.Equal(Environment.ProcessId, SingleInstanceMutex.GetOwnerProcessIdInSession(name, current.SessionId));
				Assert.Null(SingleInstanceMutex.GetOwnerProcessIdInSession(name, current.SessionId + 1000));
			}
			finally
			{
				release.Set();
				await holder.WaitAsync(TimeSpan.FromSeconds(5));
			}
			Assert.Null(SingleInstanceMutex.GetOwnerProcessIdInSession(name, current.SessionId));
		}

		[Fact]
		public async Task LegacyProfileAdmissionUsesActualOwnershipWithoutToolboxArgumentsAsync()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows legacy mutex and account ownership.");
			string name = $"Toolbox-Profile-Owner-{Guid.NewGuid():N}";
			using Process current = Process.GetCurrentProcess();
			using ManualResetEventSlim owned = new ManualResetEventSlim();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			Task holder = Task.Factory.StartNew(() =>
			{
				using SingleInstanceMutex legacy = new SingleInstanceMutex(name);
				Assert.True(legacy.Wait(TimeSpan.Zero));
				owned.Set();
				release.Wait();
			}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
			try
			{
				Assert.True(owned.Wait(TimeSpan.FromSeconds(5)));
				int[] sessions = new[] { current.SessionId };
				Assert.False(Program.IsLegacyToolboxImage("UnrealToolbox.exe", null));
				Assert.False(Program.IsLegacyToolboxImage("EpicWorkbench.exe", new[] { "EpicWorkbench.exe" }));
				Assert.True(Program.HasOtherSessionLegacyInstance(sessions, name, owner =>
				{
					Assert.Equal(Environment.ProcessId, owner);
					return Program.IsCurrentWindowsAccount(owner);
				}));
				Assert.True(Program.HasOtherSessionLegacyInstance(sessions, name, _ => throw new UnauthorizedAccessException("The actual owner token is unreadable.")));
				Assert.False(Program.HasOtherSessionLegacyInstance(sessions, name, _ => false));
				Assert.False(Program.HasOtherSessionLegacyInstance(new[] { current.SessionId + 1000 }, name,
					_ => throw new InvalidOperationException("An unowned mutex must not query an account.")));
				using SingleInstanceMutex state = new SingleInstanceMutex(name + "-Available-State");
				using SingleInstanceMutex commands = new SingleInstanceMutex(name + "-Commands");
				using SingleInstanceMutex profile = new SingleInstanceMutex(name + "-Profile", currentSessionOnly: false);
				Assert.True(state.Wait(TimeSpan.Zero));
				int writers = 0;
				Assert.False(Program.RunApplicationLifetime(state, commands, profile,
					() => Program.HasOtherSessionLegacyInstance(sessions, name, Program.IsCurrentWindowsAccount), out bool profileAccepted,
					() => writers++, () => writers++, () => { writers++; return Task.CompletedTask; }));
				Assert.False(profileAccepted);
				Assert.Equal(0, writers);
				Assert.False(Program.TryForwardLegacyStartup(state, profileAccepted, new FileReference(Path.Combine(Path.GetTempPath(), $"Toolbox-Refused-{Guid.NewGuid():N}.sock")),
					_ => throw new InvalidOperationException("A refused profile must not inspect URL identity."), () => writers++));
				Assert.Equal(0, writers);
			}
			finally
			{
				release.Set();
				await holder.WaitAsync(TimeSpan.FromSeconds(5));
			}
			Assert.False(Program.HasOtherSessionLegacyInstance(new[] { current.SessionId }, name,
				_ => throw new InvalidOperationException("The released owner must not query an account.")));
		}

		[Fact]
		public void DeniedLegacyMutexInspectionRefusesEveryProfileWriter()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows mutex access checks.");
			string name = $"Toolbox-Denied-Legacy-{Guid.NewGuid():N}";
			using Process current = Process.GetCurrentProcess();
			using Mutex legacy = new Mutex(false, name);
			Assert.True(legacy.WaitOne(TimeSpan.Zero));
			try
			{
				Assert.Equal(Environment.ProcessId, SingleInstanceMutex.GetOwnerProcessIdInSession(name, current.SessionId));
				using SafeWaitHandle securityHandle = OpenMutex(0x40000, false, name); // WRITE_DAC.
				Assert.False(securityHandle.IsInvalid);
				DenyKernelObjectAccess(securityHandle, 1); // MUTANT_QUERY_STATE.
				Win32Exception failure = Assert.Throws<Win32Exception>(() => SingleInstanceMutex.GetOwnerProcessIdInSession(name, current.SessionId));
				Assert.Equal(5, failure.NativeErrorCode);
				using SingleInstanceMutex state = new SingleInstanceMutex(name + "-State");
				using SingleInstanceMutex commands = new SingleInstanceMutex(name + "-Commands");
				using SingleInstanceMutex profile = new SingleInstanceMutex(name + "-Profile", currentSessionOnly: false);
				int writers = 0;
				Assert.False(Program.RunApplicationLifetime(state, commands, profile,
					() => Program.HasOtherSessionLegacyInstance(new[] { current.SessionId }, name,
						_ => throw new InvalidOperationException("A failed mutex query must not become an owner PID.")), out bool profileAccepted,
					() => writers++, () => writers++, () => { writers++; return Task.CompletedTask; }));
				Assert.False(profileAccepted);
				Assert.Equal(0, writers);
			}
			finally
			{
				legacy.ReleaseMutex();
			}
		}

		[Fact]
		public void WindowsInstanceArgumentsRemainReadableWhenProcessMemoryAccessIsDenied()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows limited process queries.");
			using Process child = StartStdinBlockedProcess();
			try
			{
				using SafeProcessHandle securityHandle = OpenProcessForInspection(0x40000, false, child.Id); // WRITE_DAC.
				Assert.False(securityHandle.IsInvalid);
				DenyKernelObjectAccess(securityHandle, 0x10); // PROCESS_VM_READ.
				RunWithoutInspectionPrivileges(() =>
				{
					Assert.True(Program.IsCurrentWindowsAccount(child.Id));
					Assert.Null(ProcessUtils.GetProcessCommandLine(child.Id));
					IReadOnlyList<string>? arguments = Program.ReadProcessArguments(child.Id);
					Assert.NotNull(arguments);
					Assert.Contains("[Console]::ReadLine() | Out-Null", arguments);
				});
			}
			finally
			{
				StopStdinBlockedProcess(child);
			}
		}

		[Theory]
		[InlineData("UnrealToolbox.exe", true)]
		[InlineData("dotnet.exe", false)]
		public void CloseCollectorRetainsUnverifiedNativeToolboxWithoutIncludingUnrelatedHosts(string binaryName, bool isToolboxCandidate)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows process account access checks.");
			string root = Path.Combine(Path.GetTempPath(), $"Toolbox-Close-Inspection-{Guid.NewGuid():N}");
			string image = Path.Combine(root, binaryName);
			Directory.CreateDirectory(root);
			try
			{
				File.Copy(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "sort.exe"), image);
				using Process child = Process.Start(new ProcessStartInfo(image)
				{
					UseShellExecute = false,
					CreateNoWindow = true,
					WindowStyle = ProcessWindowStyle.Hidden,
					RedirectStandardInput = true,
					RedirectStandardOutput = true,
					RedirectStandardError = true
				}) ?? throw new InvalidOperationException("The disposable Close inspection process did not start.");
				try
				{
					_ = child.Handle; // Keep the owned child handle available for cleanup after denying new query handles.
					Assert.True(Program.IsCurrentWindowsAccount(child.Id));
					void CheckCollectedChild(bool? accepted, Func<int, bool>? accountQuery = null)
					{
						Process[] running = Program.GetOtherToolboxProcesses(out Process[] unverified, accountQuery);
						try
						{
							if (accepted == true)
							{
								Assert.Single(running, candidate => candidate.Id == child.Id);
							}
							else
							{
								Assert.DoesNotContain(running, candidate => candidate.Id == child.Id);
							}
							if (accepted == null)
							{
								Process unverifiedChild = Assert.Single(unverified, candidate => candidate.Id == child.Id);
								int signals = 0;
								Assert.False(Program.WaitForCurrentInstanceToExit($"Toolbox-Unverified-Close-{Guid.NewGuid():N}", TimeSpan.FromMilliseconds(100),
									resendClose: () => signals++, unverifiedInstances: new[] { unverifiedChild }));
								Assert.Equal(0, signals);
							}
							else
							{
								Assert.DoesNotContain(unverified, candidate => candidate.Id == child.Id);
							}
							Assert.False(child.HasExited);
						}
						finally
						{
							foreach (Process candidate in running)
							{
								candidate.Dispose();
							}
							foreach (Process candidate in unverified)
							{
								candidate.Dispose();
							}
						}
					}
					CheckCollectedChild(isToolboxCandidate);
					CheckCollectedChild(false, processId => processId != child.Id && Program.IsCurrentWindowsAccount(processId));
					CheckCollectedChild(isToolboxCandidate ? null : false, processId =>
					{
						if (processId == child.Id)
						{
							throw new Win32Exception(5);
						}
						return Program.IsCurrentWindowsAccount(processId);
					});
					using SafeProcessHandle securityHandle = OpenProcessForInspection(0x40000, false, child.Id); // WRITE_DAC.
					Assert.False(securityHandle.IsInvalid);
					DenyKernelObjectAccess(securityHandle, 0x1000); // PROCESS_QUERY_LIMITED_INFORMATION.
					RunWithoutInspectionPrivileges(() =>
					{
						Win32Exception failure = Assert.Throws<Win32Exception>(() => Program.IsCurrentWindowsAccount(child.Id));
						Assert.Equal(5, failure.NativeErrorCode);
						CheckCollectedChild(isToolboxCandidate ? null : false);
					});
				}
				finally
				{
					child.StandardInput.Close();
					if (!child.WaitForExit(5000))
					{
						child.Kill(entireProcessTree: true);
						Assert.True(child.WaitForExit(5000));
					}
				}
			}
			finally
			{
				File.Delete(image);
				Directory.Delete(root);
			}
		}

		[SupportedOSPlatform("windows")]
		static void RunWithoutInspectionPrivileges(Action action)
		{
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			Assert.True(CreateRestrictedToken(identity.AccessToken, 1, 0, nint.Zero, 0, nint.Zero, 0, nint.Zero,
				out SafeAccessTokenHandle restrictedToken)); // DISABLE_MAX_PRIVILEGE prevents bypassing the test child's DACL.
			using (restrictedToken)
			{
				WindowsIdentity.RunImpersonated(restrictedToken, action);
			}
		}

		[DllImport("advapi32.dll", SetLastError = true)]
		static extern bool CreateRestrictedToken(SafeAccessTokenHandle token, uint flags, uint disableSidCount, nint sidsToDisable,
			uint deletePrivilegeCount, nint privilegesToDelete, uint restrictSidCount, nint sidsToRestrict, out SafeAccessTokenHandle restrictedToken);

		[SupportedOSPlatform("windows")]
		static void DenyKernelObjectAccess(SafeHandle handle, uint access)
		{
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			string sid = identity.User?.Value ?? throw new InvalidOperationException("No Windows user identity.");
			Assert.True(ConvertStringSecurityDescriptorToSecurityDescriptor($"D:P(D;;0x{access:X};;;WD)(A;;GA;;;{sid})", 1, out nint descriptor, nint.Zero));
			try
			{
				Assert.True(SetKernelObjectSecurity(handle, 4, descriptor)); // DACL_SECURITY_INFORMATION.
			}
			finally
			{
				LocalFree(descriptor);
			}
		}

		[DllImport("kernel32.dll", EntryPoint = "OpenMutexW", CharSet = CharSet.Unicode, SetLastError = true)]
		static extern SafeWaitHandle OpenMutex(uint access, bool inherit, string name);

		[DllImport("kernel32.dll", EntryPoint = "OpenProcess", SetLastError = true)]
		static extern SafeProcessHandle OpenProcessForInspection(uint access, bool inherit, int processId);

		[DllImport("advapi32.dll", EntryPoint = "ConvertStringSecurityDescriptorToSecurityDescriptorW", CharSet = CharSet.Unicode, SetLastError = true)]
		static extern bool ConvertStringSecurityDescriptorToSecurityDescriptor(string descriptor, uint revision, out nint result, nint size);

		[DllImport("advapi32.dll", SetLastError = true)]
		static extern bool SetKernelObjectSecurity(SafeHandle handle, uint information, nint descriptor);

		[DllImport("kernel32.dll")]
		static extern nint LocalFree(nint memory);

		[Fact]
		public void CloseSignalTargetsTheRequestedWindowsSession()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows session event namespaces.");
			string name = $"Toolbox-Session-Close-{Guid.NewGuid():N}";
			using Process current = Process.GetCurrentProcess();
			using EventWaitHandle target = new EventWaitHandle(false, EventResetMode.AutoReset, name);
			using EventWaitHandle unrelated = new EventWaitHandle(false, EventResetMode.AutoReset, name + "-Other");
			Assert.False(Program.SignalWindowsSessionEvent(name, current.SessionId + 1000));
			Assert.False(target.WaitOne(TimeSpan.Zero));
			Assert.True(Program.SignalWindowsSessionEvent(name, current.SessionId));
			Assert.True(target.WaitOne(TimeSpan.Zero));
			Assert.False(unrelated.WaitOne(TimeSpan.Zero));
			Assert.False(target.WaitOne(TimeSpan.Zero));
		}

		[Theory]
		[InlineData("/tools/UnrealToolbox.exe", null, true)]
		[InlineData("/tools/UnrealToolbox.exe", new string[0], true)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Quiet" }, true)]
		[InlineData("/tools/dotnet", null, false)]
		[InlineData("/tools/EpicWorkbench.exe", null, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Close" }, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Refresh" }, false)]
		[InlineData("/tools/UnrealToolbox.exe", new[] { "UnrealToolbox.exe", "-Mcp" }, false)]
		public async Task LegacyForwardingRequiresTheIdentifiedOwnerAndAnAcceptedProfileAsync(string image, string[]? arguments, bool expected)
		{
			string root = Path.Combine(Path.GetTempPath(), $"Toolbox-Legacy-Forward-{Guid.NewGuid():N}");
			Directory.CreateDirectory(root);
			try
			{
				FileReference socket = Program.GetSignalSocketFile(new DirectoryReference(root), OperatingSystem.IsWindows() ? null : "/tmp");
				using InstanceSignalReceiver? receiver = OperatingSystem.IsWindows() ? null
					: new InstanceSignalReceiver(new[] { Program.CommandEventName }, isWindows: false, socket, NullLogger.Instance);
				if (receiver != null)
				{
					Assert.True(receiver.IsListening);
				}
				using ManualResetEventSlim owned = new ManualResetEventSlim();
				using ManualResetEventSlim release = new ManualResetEventSlim();
				string mutexName = $"Toolbox-Legacy-Test-{Guid.NewGuid():N}";
				Task holder = Task.Factory.StartNew(() =>
				{
					using SingleInstanceMutex legacy = new SingleInstanceMutex(mutexName);
					Assert.True(legacy.Wait(TimeSpan.Zero));
					owned.Set();
					release.Wait();
				}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
				try
				{
					Assert.True(owned.Wait(TimeSpan.FromSeconds(5)));
					using SingleInstanceMutex contender = new SingleInstanceMutex(mutexName);
					List<string> delivered = new List<string>();
					void Forward() => delivered.Add("unrealtoolbox://legacy-owner");
					Assert.False(Program.TryForwardLegacyStartup(contender, profileAccepted: false, socket,
						_ => throw new InvalidOperationException("A refused profile must not probe or write commands."), Forward));
					Assert.False(Program.TryForwardLegacyStartup(contender, profileAccepted: true, socket, owner =>
					{
						Assert.Equal(Environment.ProcessId, owner);
						return false;
					}, Forward));
					Assert.Empty(delivered);
					Assert.Equal(expected, Program.TryForwardLegacyStartup(contender, profileAccepted: true, socket, owner =>
					{
						Assert.Equal(Environment.ProcessId, owner);
						return Program.GetLegacyToolboxImageIdentity(image, arguments, ownsLegacyMutex: true, owner) == true;
					}, Forward));
					Assert.Equal(expected ? new[] { "unrealtoolbox://legacy-owner" } : Array.Empty<string>(), delivered);
				}
				finally
				{
					release.Set();
					await holder.WaitAsync(TimeSpan.FromSeconds(5));
				}
			}
			finally
			{
				Directory.Delete(root, recursive: true);
			}
		}

		[Fact]
		public async Task LegacyForwardingDoesNotTargetACloseWaiterWithUnreadableArgumentsAsync()
		{
			using Process child = StartStdinBlockedProcess();
			using ManualResetEventSlim waiting = new ManualResetEventSlim();
			string name = $"Toolbox-Close-Waiter-{Guid.NewGuid():N}";
			Task<bool> closeWaiter = Task.Factory.StartNew(() => Program.WaitForCurrentInstanceToExit(name, TimeSpan.FromSeconds(30),
				new[] { child }, resendClose: () => waiting.Set()), CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
			try
			{
				Assert.True(waiting.Wait(TimeSpan.FromSeconds(5)));
				using SingleInstanceMutex contender = new SingleInstanceMutex(name);
				AssertCurrentMutexOwner(contender, name);
				Assert.True(Program.IsWaitingForInstanceExit(Environment.ProcessId));
				FileReference socket = Program.GetSignalSocketFile(new DirectoryReference(Path.Combine(Path.GetTempPath(), $"Toolbox-Close-Waiter-{Guid.NewGuid():N}")),
					OperatingSystem.IsWindows() ? null : "/tmp");
				int forwarded = 0;
				foreach (IReadOnlyList<string>? arguments in new IReadOnlyList<string>?[] { null, Array.Empty<string>() })
				{
					Assert.False(Program.TryForwardLegacyStartup(contender, profileAccepted: true, socket, owner =>
					{
						Assert.Equal(Environment.ProcessId, owner);
						return Program.GetLegacyToolboxImageIdentity("/tools/UnrealToolbox.exe", arguments, ownsLegacyMutex: true, owner) == true;
					}, () => forwarded++));
				}
				Assert.Equal(0, forwarded);
				Assert.False(child.HasExited);
			}
			finally
			{
				StopStdinBlockedProcess(child);
				Assert.True(await closeWaiter.WaitAsync(TimeSpan.FromSeconds(5)));
			}
			using SingleInstanceMutex next = new SingleInstanceMutex(name);
			Assert.True(next.Wait(TimeSpan.Zero));
		}

		[Fact]
		public async Task CloseWaitsForAnObserverToReleaseItsMarkerAsync()
		{
			using SingleInstanceMutex marker = new SingleInstanceMutex($"{Program.CloseWaitMutexNamePrefix}{Environment.ProcessId}", currentSessionOnly: false);
			using ManualResetEventSlim started = new ManualResetEventSlim();
			Assert.True(marker.Wait(TimeSpan.Zero));
			Task<bool> close = Task.Factory.StartNew(() =>
			{
				started.Set();
				return Program.WaitForCurrentInstanceToExit($"Toolbox-Close-Probe-{Guid.NewGuid():N}", TimeSpan.FromSeconds(5));
			}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
			try
			{
				Assert.True(started.Wait(TimeSpan.FromSeconds(5)));
				Assert.False(close.Wait(TimeSpan.FromMilliseconds(100)));
			}
			finally
			{
				marker.Release();
				Assert.True(await close.WaitAsync(TimeSpan.FromSeconds(5)));
			}
		}

		[Fact]
		public void AnotherObserverDoesNotGiveTheTargetACloseRole()
		{
			using Process child = StartStdinBlockedProcess();
			string name = $"{Program.CloseWaitMutexNamePrefix}{child.Id}";
			using SingleInstanceMutex marker = new SingleInstanceMutex(name, currentSessionOnly: false);
			Assert.True(marker.Wait(TimeSpan.Zero));
			try
			{
				AssertCurrentMutexOwner(marker, name);
				Task observation = Task.Factory.StartNew(() =>
				{
					foreach (IReadOnlyList<string>? arguments in new IReadOnlyList<string>?[] { null, Array.Empty<string>() })
					{
						Assert.Null(Program.GetLegacyToolboxImageIdentity("/tools/UnrealToolbox.exe", arguments, ownsLegacyMutex: false, child.Id));
						Assert.True(Program.GetLegacyToolboxImageIdentity("/tools/UnrealToolbox.exe", arguments, ownsLegacyMutex: true, child.Id));
					}
					Assert.False(Program.IsWaitingForInstanceExit(child.Id));
				}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
				observation.WaitAsync(TimeSpan.FromSeconds(5)).GetAwaiter().GetResult();
				Assert.False(child.HasExited);
			}
			finally
			{
				marker.Release();
				StopStdinBlockedProcess(child);
			}
		}

		[Fact]
		public async Task LegacyForwardingQueuesCommandsBeforeTheUnixReceiverStartsAsync()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS() || (OperatingSystem.IsLinux() && RuntimeInformation.ProcessArchitecture == Architecture.X64), "Unix owner metadata requires macOS or Linux x64.");
			string root = Path.Combine(Path.GetTempPath(), $"Toolbox-Early-Legacy-{Guid.NewGuid():N}");
			Directory.CreateDirectory(root);
			try
			{
				FileReference socket = Program.GetSignalSocketFile(new DirectoryReference(root), "/tmp");
				FileReference commandFile = new FileReference(Path.Combine(root, "Commands.json"));
				string name = $"Toolbox-Early-Legacy-{Guid.NewGuid():N}";
				string commandMutex = name + "-Commands";
				using ManualResetEventSlim owned = new ManualResetEventSlim();
				using ManualResetEventSlim release = new ManualResetEventSlim();
				Task holder = Task.Factory.StartNew(() =>
				{
					using SingleInstanceMutex legacy = new SingleInstanceMutex(name);
					Assert.True(legacy.Wait(TimeSpan.Zero));
					owned.Set();
					release.Wait();
				}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
				try
				{
					Assert.True(owned.Wait(TimeSpan.FromSeconds(5)));
					using SingleInstanceMutex contender = new SingleInstanceMutex(name);
					AssertCurrentMutexOwner(contender, name);
					Assert.False(File.Exists(socket.FullName));
					void Forward() => CommandHelper.Enqueue(new Command { Type = CommandType.OpenUrl, Argument = "unrealtoolbox://early-legacy" }, commandFile, commandMutex);
					Assert.False(Program.TryForwardLegacyStartup(contender, profileAccepted: false, socket,
						_ => throw new InvalidOperationException("A refused profile must not inspect its owner."), Forward));
					Assert.False(Program.TryForwardLegacyStartup(contender, profileAccepted: true, socket, owner =>
					{
						Assert.Equal(Environment.ProcessId, owner);
						return Program.IsLegacyToolboxImage("EpicWorkbench", new[] { "EpicWorkbench" });
					}, Forward));
					Assert.False(File.Exists(commandFile.FullName));
					Assert.True(Program.TryForwardLegacyStartup(contender, profileAccepted: true, socket, owner =>
					{
						Assert.Equal(Environment.ProcessId, owner);
						return Program.IsLegacyToolboxImage("UnrealToolbox", new[] { "UnrealToolbox" });
					}, Forward));
					Assert.True(File.Exists(commandFile.FullName));
					Assert.False(File.Exists(socket.FullName));
					using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { Program.CommandEventName }, isWindows: false, socket, NullLogger.Instance);
					Assert.True(receiver.IsListening);
					Command delivered = Assert.Single(CommandHelper.DequeueAll(commandFile, commandMutex));
					Assert.Equal(CommandType.OpenUrl, delivered.Type);
					Assert.Equal("unrealtoolbox://early-legacy", delivered.Argument);
					Assert.Empty(CommandHelper.DequeueAll(commandFile, commandMutex));
					Assert.False(File.Exists(commandFile.FullName));
				}
				finally
				{
					release.Set();
					await holder.WaitAsync(TimeSpan.FromSeconds(5));
				}
			}
			finally
			{
				Directory.Delete(root, recursive: true);
			}
		}

		[Fact]
		public async Task LegacyOwnerExitDuringIdentityCheckDoesNotQueueCommandsAsync()
		{
			string root = Path.Combine(Path.GetTempPath(), $"Toolbox-Exiting-Legacy-{Guid.NewGuid():N}");
			Directory.CreateDirectory(root);
			try
			{
				string name = $"Toolbox-Exiting-Legacy-{Guid.NewGuid():N}";
				using ManualResetEventSlim owned = new ManualResetEventSlim();
				using ManualResetEventSlim release = new ManualResetEventSlim();
				Task holder = Task.Factory.StartNew(() =>
				{
					using SingleInstanceMutex legacy = new SingleInstanceMutex(name);
					Assert.True(legacy.Wait(TimeSpan.Zero));
					owned.Set();
					release.Wait();
				}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
				try
				{
					Assert.True(owned.Wait(TimeSpan.FromSeconds(5)));
					using SingleInstanceMutex contender = new SingleInstanceMutex(name);
					AssertCurrentMutexOwner(contender, name);
					FileReference commands = new FileReference(Path.Combine(root, "Commands.json"));
					FileReference socket = Program.GetSignalSocketFile(new DirectoryReference(root), OperatingSystem.IsWindows() ? null : "/tmp");
					Assert.False(Program.TryForwardLegacyStartup(contender, profileAccepted: true, socket, owner =>
					{
						Assert.Equal(Environment.ProcessId, owner);
						release.Set();
						holder.GetAwaiter().GetResult();
						return true;
					}, () => CommandHelper.Enqueue(new Command { Type = CommandType.OpenUrl, Argument = "unrealtoolbox://exited-owner" }, commands, name + "-Commands")));
					Assert.False(File.Exists(commands.FullName));
					Assert.True(contender.Wait(TimeSpan.Zero));
				}
				finally
				{
					release.Set();
					await holder.WaitAsync(TimeSpan.FromSeconds(5));
				}
			}
			finally
			{
				Directory.Delete(root, recursive: true);
			}
		}

		static void AssertCurrentMutexOwner(SingleInstanceMutex mutex, string name)
		{
			using StringWriter output = new StringWriter();
			using TextWriterTraceListener listener = new TextWriterTraceListener(output);
			Trace.Listeners.Add(listener);
			try
			{
				int? owner = mutex.GetOwnerProcessId();
				string diagnostics = output.ToString() + mutex.UnixOwnerReadFailure;
				if (owner != Environment.ProcessId && !OperatingSystem.IsWindows())
				{
					try
					{
						string root = SingleInstanceMutex.GetUnixMutexDirectory();
						string path = Path.Combine(root, "shm", "global", name);
						diagnostics += $"Runtime: {RuntimeInformation.FrameworkDescription}, {RuntimeInformation.ProcessArchitecture}\n"
							+ $"Sandbox group: {Environment.GetEnvironmentVariable("DOTNET_SANDBOX_APPLICATION_GROUP_ID")}\n"
							+ $"Directory: {SingleInstanceMutex.ReadUnixPathMetadata(root)}\n"
							+ $"Record: {SingleInstanceMutex.ReadUnixPathMetadata(path)}\n";
						using FileStream file = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
						byte[] bytes = new byte[64];
						int length = file.Read(bytes);
						diagnostics += $"Record length: {file.Length}, first {length} bytes: {Convert.ToHexString(bytes.AsSpan(0, length))}\n";
						if (file.Length >= bytes.Length)
						{
							using MemoryMappedFile mapping = MemoryMappedFile.CreateFromFile(file, null, 0, MemoryMappedFileAccess.Read, HandleInheritability.None, leaveOpen: true);
							using MemoryMappedViewAccessor view = mapping.CreateViewAccessor(0, bytes.Length, MemoryMappedFileAccess.Read);
							length = view.ReadArray(0, bytes, 0, bytes.Length);
							diagnostics += $"Shared first {length} bytes: {Convert.ToHexString(bytes.AsSpan(0, length))}\n";
						}
					}
					catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or Win32Exception or NotSupportedException)
					{
						diagnostics += exception.ToString();
					}
				}
				Assert.True(owner == Environment.ProcessId, $"Expected mutex owner {Environment.ProcessId}, received {owner?.ToString() ?? "null"}.\n{diagnostics}");
			}
			finally
			{
				Trace.Listeners.Remove(listener);
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task CloseSignalDismissesTheRefusalWindowWithoutClosingOtherWindowsAsync(bool signalBeforeWindowOpens)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows process-specific close signals.");
			using EventWaitHandle? earlySignal = signalBeforeWindowOpens ? Program.SignalRefusalClose(Environment.ProcessId) : null;
			using EventWaitHandle refusalClose = Program.OpenRefusalCloseSignal(Environment.ProcessId);
			using EventWaitHandle globalSignal = EventWaitHandle.OpenExisting($"Global\\{Program.GetRefusalCloseEventName(Environment.ProcessId)}");
			Window refusal = Program.CreateStartupRefusalWindow("This profile is in use.", refusalClose);
			Window unrelated = new Window();
			TaskCompletionSource closed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			refusal.Closed += (_, _) => closed.TrySetResult();
			try
			{
				refusal.Show();
				unrelated.Show();
				using EventWaitHandle? laterSignal = signalBeforeWindowOpens ? null : Program.SignalRefusalClose(Environment.ProcessId);
				await closed.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.True(unrelated.IsVisible);
			}
			finally
			{
				refusal.Close();
				unrelated.Close();
			}
		}

		[AvaloniaFact]
		public async Task UnixCloseSignalDismissesTheRefusalWindowWithoutClosingOtherWindowsAsync()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS() || (OperatingSystem.IsLinux() && RuntimeInformation.ProcessArchitecture == Architecture.X64), "Unix refusal IPC requires macOS or Linux x64.");
			Assert.False(Program.SignalRefusalCloseSocket(Environment.ProcessId));
			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { Program.CloseEventName }, isWindows: false,
				Program.GetRefusalCloseSocketFile(Environment.ProcessId, createDirectory: true), NullLogger.Instance);
			Assert.True(receiver.IsListening);
			Window refusal = Program.CreateStartupRefusalWindow("This profile is in use.", receiver[Program.CloseEventName]);
			Window unrelated = new Window();
			TaskCompletionSource closed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			refusal.Closed += (_, _) => closed.TrySetResult();
			try
			{
				refusal.Show();
				unrelated.Show();
				Assert.True(Program.SignalRefusalCloseSocket(Environment.ProcessId));
				await closed.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.True(unrelated.IsVisible);
			}
			finally
			{
				refusal.Close();
				unrelated.Close();
			}
		}

		[Fact]
		public void RefusalSocketRejectsUnsafeDirectoriesWithoutChangingThem()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS() || (OperatingSystem.IsLinux() && RuntimeInformation.ProcessArchitecture == Architecture.X64), "Unix directory metadata requires macOS or Linux x64.");
			string root = Path.Combine("/tmp", $"Toolbox-Refusal-Directory-{Guid.NewGuid():N}");
			Directory.CreateDirectory(root, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
			try
			{
				string directory = Path.Combine(root, "missing");
				Assert.Throws<IOException>(() => Program.GetRefusalCloseSocketFile(Environment.ProcessId, directory, createDirectory: false));
				Assert.False(Directory.Exists(directory));
				FileReference socket = Program.GetRefusalCloseSocketFile(Environment.ProcessId, directory, createDirectory: true);
				Assert.Equal(directory, socket.Directory.FullName);
				UnixFileMode privateMode = UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute;
				Assert.Equal(privateMode, File.GetUnixFileMode(directory));
				File.SetUnixFileMode(directory, privateMode | UnixFileMode.GroupWrite);
				Assert.Throws<IOException>(() => Program.GetRefusalCloseSocketFile(Environment.ProcessId, directory, createDirectory: true));
				Assert.Equal(privateMode | UnixFileMode.GroupWrite, File.GetUnixFileMode(directory));
				string safe = Path.Combine(root, "safe");
				Directory.CreateDirectory(safe, privateMode);
				string link = Path.Combine(root, "link");
				Directory.CreateSymbolicLink(link, safe);
				Assert.Throws<IOException>(() => Program.GetRefusalCloseSocketFile(Environment.ProcessId, link, createDirectory: true));
				Assert.Equal(safe, new DirectoryInfo(link).LinkTarget);
			}
			finally
			{
				Directory.Delete(root, recursive: true);
			}
		}

		[Fact]
		public void PublicSocketReservationDoesNotBlockThePrivateRefusalEndpoint()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS() || (OperatingSystem.IsLinux() && RuntimeInformation.ProcessArchitecture == Architecture.X64), "Unix refusal metadata requires macOS or Linux x64.");
			int processId = -Random.Shared.Next(1, Int32.MaxValue);
			string publicPath = $"/tmp/UnrealToolbox-Refusal-{Program.GetCurrentUnixUserId()}-{processId}.sock";
			using Socket reservation = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified);
			reservation.Bind(new UnixDomainSocketEndPoint(publicPath));
			try
			{
				FileReference socket = Program.GetRefusalCloseSocketFile(processId, createDirectory: true);
				Assert.NotEqual(publicPath, socket.FullName);
				Assert.True(Encoding.UTF8.GetByteCount(socket.FullName) < 100);
				using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { Program.CloseEventName }, isWindows: false, socket, NullLogger.Instance);
				Assert.True(receiver.IsListening);
				Assert.True(Program.SignalRefusalCloseSocket(processId));
				Assert.True(receiver[Program.CloseEventName].WaitOne(TimeSpan.FromSeconds(5)));
				Assert.True(File.Exists(publicPath));
			}
			finally
			{
				reservation.Dispose();
				File.Delete(publicPath);
			}
		}

		[Fact]
		public void ProfileStateMutexUsesTheGlobalUserNamespace()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows object namespaces.");
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			string name = $"Toolbox-Profile-Test-{Guid.NewGuid()}";
			using Mutex mutex = SingleInstanceMutex.OpenUserMutex(name, currentSessionOnly: false);
			nint buffer = Marshal.AllocHGlobal(16384);
			try
			{
				Assert.Equal(0, NtQueryObject(mutex.SafeWaitHandle.DangerousGetHandle(), 1, buffer, 16384, out _));
				string? objectName = Marshal.PtrToStringUni(Marshal.ReadIntPtr(buffer, IntPtr.Size), Marshal.ReadInt16(buffer) / 2);
				Assert.Equal($"\\BaseNamedObjects\\{name}-{identity.User!.Value}", objectName);
			}
			finally
			{
				Marshal.FreeHGlobal(buffer);
			}
		}

		[DllImport("ntdll.dll")]
		static extern int NtQueryObject(nint handle, int type, nint buffer, int length, out int needed);

		[Fact]
		public void ConflictingProfileObjectIsRefusedWithoutReportingAndAllowsRetry()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows object namespaces.");
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			string name = $"Toolbox-Profile-Test-{Guid.NewGuid()}";
			SentryTestScope scope = new SentryTestScope();
			try
			{
				using EventWaitHandle conflict = new EventWaitHandle(false, EventResetMode.ManualReset, $"Global\\{name}-{identity.User!.Value}");
				Assert.Null(Program.TryOpenProfileStateMutex(name));
			}
			finally
			{
				scope.Dispose();
			}
			Assert.Empty(scope.Transport.Events);
			using SingleInstanceMutex? retry = Program.TryOpenProfileStateMutex(name);
			Assert.NotNull(retry);
			Assert.True(retry.Wait(TimeSpan.Zero));
		}

		[Fact]
		public void ProfileStateExclusionOutlivesShutdownAndAllowsTheNextStartup()
		{
			string name = $"Toolbox-Profile-Test-{Guid.NewGuid()}";
			using SingleInstanceMutex owner = new SingleInstanceMutex(name, currentSessionOnly: false);
			using SingleInstanceMutex state = new SingleInstanceMutex(name + "-State");
			using SingleInstanceMutex commands = new SingleInstanceMutex(name + "-Commands");
			void CheckExclusion()
			{
				Assert.False(Task.Factory.StartNew(() =>
				{
					using SingleInstanceMutex contender = new SingleInstanceMutex(name, currentSessionOnly: false);
					return contender.Wait(TimeSpan.Zero);
				}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default).GetAwaiter().GetResult());
			}
			Assert.True(Program.RunApplicationLifetime(state, commands, owner, () => false, out bool profileAccepted, CheckExclusion, CheckExclusion, () =>
			{
				CheckExclusion();
				return Task.CompletedTask;
			}));
			Assert.True(profileAccepted);
			owner.Release();
			Assert.True(Task.Factory.StartNew(() =>
			{
				using SingleInstanceMutex next = new SingleInstanceMutex(name, currentSessionOnly: false);
				return next.Wait(TimeSpan.Zero);
			}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default).GetAwaiter().GetResult());
		}

		[Fact]
		public void ShutdownExcludesStartupCommandsUntilInstanceLocksAreReleased()
		{
			string name = $"Toolbox-Shutdown-Commands-{Guid.NewGuid()}";
			using SingleInstanceMutex commands = new SingleInstanceMutex(name);
			using SingleInstanceMutex state = new SingleInstanceMutex(name + "-State");
			Assert.True(commands.Wait(TimeSpan.Zero));
			bool OtherLaunchCanQueue() => Task.Factory.StartNew(() =>
			{
				using SingleInstanceMutex contender = new SingleInstanceMutex(name);
				return contender.Wait(TimeSpan.Zero);
			}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default).GetAwaiter().GetResult();
			Assert.True(Program.RunApplicationLifetime(state, commands, () =>
			{
				commands.Release();
				Assert.True(OtherLaunchCanQueue());
			}, () => Assert.False(OtherLaunchCanQueue()), () =>
			{
				Assert.False(OtherLaunchCanQueue());
				return Task.CompletedTask;
			}));
			Assert.False(OtherLaunchCanQueue());
			state.Release();
			commands.Release();
			Assert.True(OtherLaunchCanQueue());
		}

		[Fact]
		public void ConflictingProfileDoesNotRunApplicationOrShutdownWriters()
		{
			string name = $"Toolbox-Profile-Test-{Guid.NewGuid()}";
			using SingleInstanceMutex owner = new SingleInstanceMutex(name, currentSessionOnly: false);
			Assert.True(owner.Wait(TimeSpan.Zero));
			int writers = 0;
			bool TryStartup() => Task.Factory.StartNew(() =>
			{
				using SingleInstanceMutex contender = new SingleInstanceMutex(name, currentSessionOnly: false);
				using SingleInstanceMutex state = new SingleInstanceMutex(name + "-Available-State");
				using SingleInstanceMutex commands = new SingleInstanceMutex(name + "-Commands");
				Assert.True(state.Wait(TimeSpan.Zero));
				bool started = Program.RunApplicationLifetime(state, commands, contender, () => false, out bool profileAccepted,
					() => writers++, () => writers++, () => { writers++; return Task.CompletedTask; });
				Assert.Equal(started, profileAccepted);
				return started;
			}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default).GetAwaiter().GetResult();
			Assert.False(TryStartup());
			Assert.Equal(0, writers);
			owner.Release();
			Assert.True(TryStartup());
			Assert.Equal(3, writers);
		}

		[Fact]
		public void ProcessDiagnosticsOutliveApplicationProviderAndCleanupFailures()
		{
			SentryTestScope scope = new SentryTestScope();
			Microsoft.Extensions.DependencyInjection.ServiceCollection services = new Microsoft.Extensions.DependencyInjection.ServiceCollection();
			Microsoft.Extensions.DependencyInjection.ServiceCollectionServiceExtensions.AddSingleton(services, scope.Sentry);
			Microsoft.Extensions.DependencyInjection.ServiceProvider provider = Microsoft.Extensions.DependencyInjection.ServiceCollectionContainerBuilderExtensions.BuildServiceProvider(services);
			IOException failure = new IOException("application cleanup failed");
			bool localLogsFlushed = false;
			Exception? actual = Record.Exception(() => Program.RunApplicationLifetime(
				() => { },
				() =>
				{
					provider.Dispose();
					Assert.True(Sentry.SentrySdk.IsEnabled);
					throw failure;
				},
				() =>
				{
					localLogsFlushed = true;
					return Task.CompletedTask;
				}));
			Assert.Same(failure, actual);
			Assert.True(localLogsFlushed);
			scope.Sentry.CaptureException(failure, "application lifetime", terminating: true);
			scope.Dispose();
			Assert.Single(scope.Transport.Events);
			Assert.Contains(scope.Transport.Sessions, session => session.TryGetProperty("status", out System.Text.Json.JsonElement status) && status.GetString() == "crashed");
			Assert.False(Sentry.SentrySdk.IsEnabled);
		}

		[Fact]
		public void ShutdownFlushDoesNotRequireTheUiSynchronizationContext()
		{
			TrackingSynchronizationContext context = new TrackingSynchronizationContext();
			SynchronizationContext? previous = SynchronizationContext.Current;
			bool flushed = false;
			try
			{
				SynchronizationContext.SetSynchronizationContext(context);
				Program.RunApplicationLifetime(
					() => Assert.Same(context, SynchronizationContext.Current),
					() => Assert.Same(context, SynchronizationContext.Current),
					async () =>
					{
						await Task.Yield();
						flushed = true;
					});
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previous);
			}

			Assert.True(flushed);
			Assert.Equal(0, context.PostCount);
		}

		sealed class TrackingSynchronizationContext : SynchronizationContext
		{
			public int PostCount;

			public override void Post(SendOrPostCallback callback, object? state)
			{
				Interlocked.Increment(ref PostCount);
				// Let a regression complete instead of hanging the test process.
				ThreadPool.QueueUserWorkItem(_ => callback(state));
			}
		}

		[Theory]
		[InlineData(false, false, false)]
		[InlineData(true, false, false)]
		[InlineData(false, true, false)]
		[InlineData(false, false, true)]
		[InlineData(true, true, true)]
		public void ShutdownAttemptsEveryStageAndPreservesAllFailures(bool runFails, bool disposeFails, bool flushFails)
		{
			bool[] shouldFail = { runFails, disposeFails, flushFails };
			Exception[] failures = { new InvalidOperationException("Application failed"), new IOException("Disposal failed"), new IOException("Flush failed") };
			List<int> calls = new List<int>();
			List<Exception> expected = new List<Exception>();
			void RunStage(int index)
			{
				calls.Add(index);
				if (shouldFail[index])
				{
					expected.Add(failures[index]);
					throw failures[index];
				}
			}

			Exception? actual = Record.Exception(() => Program.RunApplicationLifetime(() => RunStage(0), () => RunStage(1), () =>
			{
				RunStage(2);
				return Task.CompletedTask;
			}));

			Assert.Equal(new[] { 0, 1, 2 }, calls);
			if (expected.Count == 0)
			{
				Assert.Null(actual);
			}
			else if (expected.Count == 1)
			{
				Assert.Same(expected[0], actual);
			}
			else
			{
				Assert.Equal(expected, Assert.IsType<AggregateException>(actual).InnerExceptions);
			}
			Assert.All(expected, failure => Assert.Contains(nameof(RunStage), failure.StackTrace, StringComparison.Ordinal));
		}

		[Theory]
		[InlineData(true, true, true)]
		[InlineData(true, false, false)]
		[InlineData(false, true, false)]
		[InlineData(false, false, false)]
		public void UpdateRestartRequiresPendingUpdateAndExplicitUserIntent(bool updatePending, bool restartRequested, bool expectedRestart)
		{
			Assert.Equal(expectedRestart, Program.ShouldRestartForUpdate(updatePending, restartRequested));
		}

		[Fact]
		public void RestartRequestIsConsumedBeforeLaterExplicitExit()
		{
			Program.ConsumeUpdateRestartRequest();
			try
			{
				Assert.True(Program.RequestUpdateRestart());
				Assert.False(Program.RequestUpdateRestart());

				Assert.True(Program.ShouldRestartForUpdate(updatePending: true, Program.ConsumeUpdateRestartRequest()));
				Assert.False(Program.ShouldRestartForUpdate(updatePending: true, Program.ConsumeUpdateRestartRequest()));

				Assert.True(Program.RequestUpdateRestart());
			}
			finally
			{
				Program.ConsumeUpdateRestartRequest();
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UnavailableUpdateAfterRestartPreparationLaunchesAFreshProcess(bool consumedByAnotherLauncher)
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			Program.ConsumeUpdateRestartRequest();
			try
			{
				SelfUpdateState state = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(state.UpdateDir.FullName);
				File.WriteAllText(Path.Combine(state.UpdateDir.FullName, "payload.txt"), "staged deployment");
				state.UpdateVersion = "staged";
				NullToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
				await using SelfUpdateService service = new SelfUpdateService(new NullHordeClientProvider(), new SelfUpdateDeploySettings(),
					NullLogger<SelfUpdateService>.Instance, telemetry, new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal"));
				Assert.True(await service.PrepareRestartAsync(state.IsUpdatePending, () => Program.RequestUpdateRestart(), CancellationToken.None));

				int updaterAttempts = 0;
				int applicationRuns = 0;
				int freshLaunches = 0;
				bool disposed = false;
				int result = Program.RunWithSelfUpdate(
					() => ++updaterAttempts > 1 && state.TryLaunchLatest(),
					() =>
					{
						Assert.Equal(1, ++applicationRuns);
						Program.RunApplicationLifetime(() => { }, () =>
						{
							disposed = true;
							if (consumedByAnotherLauncher)
							{
								Directory.Move(state.UpdateDir.FullName, state.LatestDir.FullName);
								File.WriteAllText(Path.Combine(updateRoot.FullName, "Update.json"), """{"latestVersion":"staged"}""");
							}
							else
							{
								Directory.Delete(state.UpdateDir.FullName, recursive: true);
							}
						}, () => Task.CompletedTask);
						return 0;
					},
					() => Program.ShouldRestartForUpdate(state.IsUpdatePending(), Program.ConsumeUpdateRestartRequest()),
					() =>
					{
						Assert.True(disposed);
						freshLaunches++;
						return true;
					});

				Assert.Equal(0, result);
				Assert.Equal(2, updaterAttempts);
				Assert.Equal(1, applicationRuns);
				Assert.Equal(1, freshLaunches);
				Assert.False(state.IsUpdatePending());
			}
			finally
			{
				Program.ConsumeUpdateRestartRequest();
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void SuccessfulUpdaterLaunchDoesNotLaunchAnExtraProcess(bool afterApplication)
		{
			int updaterAttempts = 0;
			int applicationRuns = 0;
			int result = Program.RunWithSelfUpdate(
				() => ++updaterAttempts == (afterApplication ? 2 : 1),
				() => { applicationRuns++; return 0; },
				() => true,
				() => throw new InvalidOperationException("A successful updater must not also launch the current application."));

			Assert.Equal(0, result);
			Assert.Equal(afterApplication ? 1 : 0, applicationRuns);
			Assert.Equal(afterApplication ? 2 : 1, updaterAttempts);
		}

		[Fact]
		public void PendingUpdateWithoutExplicitRestartPreservesApplicationExit()
		{
			int updaterAttempts = 0;
			int result = Program.RunWithSelfUpdate(
				() => { updaterAttempts++; return false; },
				() => 7,
				() => Program.ShouldRestartForUpdate(updatePending: true, restartRequested: false),
				() => throw new InvalidOperationException("An ordinary exit must not restart the application."));

			Assert.Equal(7, result);
			Assert.Equal(1, updaterAttempts);
		}

		[Fact]
		public void FailedFreshProcessRestartDoesNotReinitializeTheApplication()
		{
			int applicationRuns = 0;
			Assert.Throws<InvalidOperationException>(() => Program.RunWithSelfUpdate(
				() => false,
				() => { Assert.Equal(1, ++applicationRuns); return 0; },
				() => true,
				() => false));
			Assert.Equal(1, applicationRuns);
		}

		[Theory]
		[InlineData("Construct", false)]
		[InlineData("Construct", true)]
		[InlineData("SetVersion", false)]
		[InlineData("SetVersion", true)]
		[InlineData("Stage", false)]
		[InlineData("Stage", true)]
		[InlineData("Publish", false)]
		[InlineData("Publish", true)]
		[InlineData("Promote", false)]
		[InlineData("Promote", true)]
		public void UpdateMutexTimeoutPreservesMetadataAndPayload(string operation, bool sharedAcrossSessions)
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				string mutexName = $"UnrealToolbox-Test-{Guid.NewGuid()}";
				TimeSpan timeout = TimeSpan.FromMilliseconds(50);
				DirectoryReference baseDir = new DirectoryReference(updateRoot.FullName);
				SelfUpdateState state = new SelfUpdateState(baseDir, Array.Empty<string>(), mutexName, timeout);
				string configFile = Path.Combine(updateRoot.FullName, "Update.json");
				const string Metadata = """{"latestVersion":"current","updateVersion":"staged"}""";
				File.WriteAllText(configFile, Metadata);
				Directory.CreateDirectory(state.LatestDir.FullName);
				Directory.CreateDirectory(state.UpdateDir.FullName);
				string currentPayload = Path.Combine(state.LatestDir.FullName, "payload.txt");
				string stagedPayload = Path.Combine(state.UpdateDir.FullName, "payload.txt");
				File.WriteAllText(currentPayload, "current deployment");
				File.WriteAllText(stagedPayload, "staged deployment");
				DirectoryReference stagingDir = DirectoryReference.Combine(baseDir, "Ready");
				Directory.CreateDirectory(stagingDir.FullName);
				string replacementPayload = Path.Combine(stagingDir.FullName, "payload.txt");
				File.WriteAllText(replacementPayload, "replacement deployment");

				using SingleInstanceMutex owner = new SingleInstanceMutex(mutexName, currentSessionOnly: !sharedAcrossSessions);
				Assert.True(owner.Wait(TimeSpan.Zero));
				Task<Exception?> attempt = Task.Run(() => Record.Exception(() =>
				{
					switch (operation)
					{
						case "Construct":
							_ = new SelfUpdateState(baseDir, Array.Empty<string>(), mutexName, timeout);
							break;
						case "SetVersion":
							state.UpdateVersion = "replacement";
							break;
						case "Stage":
							state.ShouldStageUpdate("replacement", "2.0.0");
							break;
						case "Publish":
							state.TryPublishUpdate(stagingDir, "replacement", "2.0.0", CancellationToken.None);
							break;
						case "Promote":
							state.TryLaunchLatest();
							break;
						default:
							throw new ArgumentException("Unknown updater entry point.", nameof(operation));
					}
				}));
				Assert.True(attempt.Wait(TimeSpan.FromSeconds(5)));
				Assert.IsType<SelfUpdateMutexTimeoutException>(attempt.Result);
				Assert.Equal(Metadata, File.ReadAllText(configFile));
				Assert.Equal("current deployment", File.ReadAllText(currentPayload));
				Assert.Equal("staged deployment", File.ReadAllText(stagedPayload));
				Assert.Equal("replacement deployment", File.ReadAllText(replacementPayload));
				owner.Release();
				Assert.True(Task.Run(() =>
				{
					using SingleInstanceMutex next = new SingleInstanceMutex(mutexName, currentSessionOnly: false);
					return next.Wait(TimeSpan.Zero);
				}).GetAwaiter().GetResult());
			}
			finally
			{
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task StaleResidentPreservesPromotedMetadataWhenPublishingNextUpdate(bool useVersionSetter)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			Assert.False(fixture.CreateState().TryLaunchLatest());
			string promotedMetadata = File.ReadAllText(fixture.ConfigPath);
			using System.Text.Json.JsonDocument promoted = System.Text.Json.JsonDocument.Parse(promotedMetadata);
			string? launchApp = promoted.RootElement.GetProperty("launchApp").GetString();
			Assert.False(String.IsNullOrEmpty(launchApp));
			await using SelfUpdateService service = fixture.CreateService();
			if (useVersionSetter)
			{
				StagingFixture.WritePayload(resident.UpdateDir, "C");
				resident.UpdateVersion = "C";
			}
			else
			{
				await service.StageDeploymentAsync(resident, "C", "3.0.0", "1.0.0", (directory, _) =>
				{
					StagingFixture.WritePayload(directory, "C");
					return Task.CompletedTask;
				}, CancellationToken.None);
			}
			SelfUpdateState reloaded = fixture.CreateState();
			Assert.Equal("B", reloaded.LatestVersion);
			Assert.Equal("C", reloaded.UpdateVersion);
			Assert.Equal("B", StagingFixture.ReadPayload(reloaded.LatestDir));
			Assert.Equal("C", StagingFixture.ReadPayload(reloaded.UpdateDir));
			using System.Text.Json.JsonDocument published = System.Text.Json.JsonDocument.Parse(File.ReadAllText(fixture.ConfigPath));
			Assert.Equal(launchApp, published.RootElement.GetProperty("launchApp").GetString());
		}

		[Fact]
		public async Task PromotionDuringExtractionUsesOnlyTheCompletePendingPayload()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			await using SelfUpdateService service = fixture.CreateService();
			TaskCompletionSource<DirectoryReference> started = new TaskCompletionSource<DirectoryReference>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finish = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task staging = service.StageDeploymentAsync(resident, "C", "3.0.0", "1.0.0", async (directory, token) =>
			{
				StagingFixture.WritePayload(directory, "partial C");
				started.SetResult(directory);
				await finish.Task.WaitAsync(token);
				StagingFixture.WritePayload(directory, "complete C");
			}, CancellationToken.None);
			bool assertionFailed = false;
			try
			{
				DirectoryReference stagingDir = await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.NotEqual(resident.UpdateDir, stagingDir);
				Assert.Equal(fixture.Root.FullName, Path.GetDirectoryName(stagingDir.FullName));
				Assert.True(File.Exists(stagingDir.FullName + ".lock"));
				await using SelfUpdateService otherService = fixture.CreateService();
				await otherService.StageDeploymentAsync(fixture.CreateState(), "B", "2.0.0", "1.0.0", (_, _) =>
					throw new InvalidOperationException("Already pending B must not be extracted."), CancellationToken.None);
				Assert.Equal("partial C", StagingFixture.ReadPayload(stagingDir));
				Assert.True(File.Exists(stagingDir.FullName + ".lock"));
				SelfUpdateState launcher = fixture.CreateState();
				Assert.False(launcher.TryLaunchLatest());
				Assert.Equal("B", launcher.LatestVersion);
				Assert.Equal("B", StagingFixture.ReadPayload(launcher.LatestDir));
				Assert.Equal("partial C", StagingFixture.ReadPayload(stagingDir));
				Assert.False(Directory.Exists(launcher.UpdateDir.FullName));
				finish.SetResult();
				await staging.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal("complete C", StagingFixture.ReadPayload(resident.UpdateDir));
				Assert.Equal("B", fixture.CreateState().LatestVersion);
				Assert.False(Directory.Exists(stagingDir.FullName));
				Assert.False(File.Exists(stagingDir.FullName + ".lock"));
			}
			catch
			{
				assertionFailed = true;
				throw;
			}
			finally
			{
				finish.TrySetResult();
				Exception? cleanupFailure = await Record.ExceptionAsync(() => staging);
				if (!assertionFailed && cleanupFailure != null)
				{
					System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(cleanupFailure).Throw();
				}
			}
		}

		[Fact]
		public async Task RefreshedEligibilitySkipsPromotedDeploymentAndPreservesResidentRestart()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			Assert.False(fixture.CreateState().TryLaunchLatest());
			Assert.True(resident.ShouldUpdateTo("2.0.0"));
			Assert.False(resident.ShouldStageUpdate("B", "2.0.0"));
			Assert.Equal("B", resident.LatestVersion);
			Assert.Equal("B", resident.UpdateVersion);
			await using SelfUpdateService service = fixture.CreateService();
			await service.StageDeploymentAsync(resident, "B", "2.0.0", "1.0.0", (_, _) =>
				throw new InvalidOperationException("An already promoted deployment must not be extracted."), CancellationToken.None);
			Assert.Equal("B", StagingFixture.ReadPayload(resident.LatestDir));
			Assert.False(Directory.Exists(resident.UpdateDir.FullName));
			Assert.Null(fixture.CreateState().UpdateVersion);
			int restartRequests = 0;
			Assert.True(await service.PrepareRestartAsync(resident.IsUpdatePending, () => restartRequests++, CancellationToken.None));
			Assert.Equal(1, restartRequests);
			Assert.True(Program.ShouldRestartForUpdate(resident.IsUpdatePending(), restartRequested: true));
			Assert.False(resident.TryLaunchLatest());
			Assert.False(resident.IsUpdatePending());
			Assert.Null(resident.UpdateVersion);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PublicationRechecksDeploymentPublishedByAnotherResident(bool promote)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			await using SelfUpdateService service = fixture.CreateService();
			DirectoryReference? privateDirectory = null;
			await service.StageDeploymentAsync(resident, "C", "3.0.0", "1.0.0", (directory, _) =>
			{
				privateDirectory = directory;
				StagingFixture.WritePayload(directory, "losing C");
				SelfUpdateState other = fixture.CreateState();
				DirectoryReference otherDirectory = DirectoryReference.Combine(new DirectoryReference(fixture.Root.FullName), "other-publisher");
				StagingFixture.WritePayload(otherDirectory, "winning C");
				Assert.True(other.TryPublishUpdate(otherDirectory, "C", "3.0.0", CancellationToken.None));
				if (promote)
				{
					Assert.False(other.TryLaunchLatest());
				}
				return Task.CompletedTask;
			}, CancellationToken.None);
			SelfUpdateState reloaded = fixture.CreateState();
			Assert.Equal("winning C", StagingFixture.ReadPayload(promote ? reloaded.LatestDir : reloaded.UpdateDir));
			Assert.Equal("C", promote ? reloaded.LatestVersion : reloaded.UpdateVersion);
			Assert.NotNull(privateDirectory);
			Assert.False(Directory.Exists(privateDirectory.FullName));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FailedOrCanceledExtractionPreservesPendingUpdateAndCleansPrivatePayload(bool cancel)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			string originalMetadata = File.ReadAllText(fixture.ConfigPath);
			await using SelfUpdateService service = fixture.CreateService();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			DirectoryReference? privateDirectory = null;
			Exception? failure = await Record.ExceptionAsync(() => service.StageDeploymentAsync(resident, "C", "3.0.0", "1.0.0", (directory, token) =>
			{
				privateDirectory = directory;
				StagingFixture.WritePayload(directory, "partial C");
				if (cancel)
				{
					cancellation.Cancel();
					return Task.CompletedTask;
				}
				throw new IOException("Extraction failed.");
			}, cancellation.Token));
			if (cancel)
			{
				Assert.IsAssignableFrom<OperationCanceledException>(failure);
			}
			else
			{
				Assert.IsType<IOException>(failure);
			}
			Assert.Equal(originalMetadata, File.ReadAllText(fixture.ConfigPath));
			Assert.Equal("B", fixture.CreateState().UpdateVersion);
			Assert.Equal("A", StagingFixture.ReadPayload(resident.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(resident.UpdateDir));
			Assert.NotNull(privateDirectory);
			Assert.False(Directory.Exists(privateDirectory.FullName));
			Assert.False(File.Exists(privateDirectory.FullName + ".lock"));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void StagingMutexTimeoutPreservesMetadataAndBothPayloads(bool useVersionSetter)
		{
			using StagingFixture fixture = new StagingFixture();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			SelfUpdateState resident = fixture.CreateState();
			string originalMetadata = File.ReadAllText(fixture.ConfigPath);
			DirectoryReference stagingDir = DirectoryReference.Combine(new DirectoryReference(fixture.Root.FullName), "private-C");
			StagingFixture.WritePayload(stagingDir, "C");
			using SingleInstanceMutex owner = new SingleInstanceMutex(fixture.MutexName);
			Assert.True(owner.Wait(TimeSpan.Zero));
			Task<Exception?> attempt = Task.Run(() => Record.Exception(() =>
			{
				if (useVersionSetter)
				{
					resident.UpdateVersion = "C";
				}
				else
				{
					resident.TryPublishUpdate(stagingDir, "C", "3.0.0", cancellation.Token);
				}
			}));
			Assert.True(attempt.Wait(TimeSpan.FromSeconds(5)));
			Assert.IsType<SelfUpdateMutexTimeoutException>(attempt.Result);
			Assert.Equal(originalMetadata, File.ReadAllText(fixture.ConfigPath));
			Assert.Equal("A", StagingFixture.ReadPayload(resident.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(resident.UpdateDir));
			Assert.Equal("C", StagingFixture.ReadPayload(stagingDir));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void FailedPublicationRestoresPreviousPendingPayload(bool failRetirement)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			DirectoryReference stagingDir = DirectoryReference.Combine(new DirectoryReference(fixture.Root.FullName), "private-C");
			DirectoryReference retiredDir = new DirectoryReference(stagingDir.FullName + ".old");
			if (failRetirement)
			{
				StagingFixture.WritePayload(stagingDir, "C");
				StagingFixture.WritePayload(retiredDir, "unrelated obstruction");
			}

			Assert.ThrowsAny<IOException>(() => resident.TryPublishUpdate(stagingDir, "C", "3.0.0", CancellationToken.None));

			SelfUpdateState reloaded = fixture.CreateState();
			Assert.Equal("A", reloaded.LatestVersion);
			Assert.Equal("B", reloaded.UpdateVersion);
			Assert.Equal("A", StagingFixture.ReadPayload(reloaded.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(reloaded.UpdateDir));
			using System.Text.Json.JsonDocument metadata = System.Text.Json.JsonDocument.Parse(File.ReadAllText(fixture.ConfigPath));
			Assert.Equal("old-launcher", metadata.RootElement.GetProperty("launchApp").GetString());
			if (failRetirement)
			{
				Assert.Equal("C", StagingFixture.ReadPayload(stagingDir));
				Assert.Equal("unrelated obstruction", StagingFixture.ReadPayload(retiredDir));
			}
			else
			{
				Assert.False(Directory.Exists(retiredDir.FullName));
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public void FinalPublicationWriteFailureRestoresPreviousUpdateOrPreservesOriginalFailure(bool failRollback, bool failLogging)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			using FileStream lease = resident.CreateStagingLease(out DirectoryReference stagingDir);
			DirectoryReference retiredDir = new DirectoryReference(stagingDir.FullName + ".old");
			StagingFixture.WritePayload(stagingDir, "C");
			string obstruction = fixture.ConfigPath + ".incoming";
			IOException rollbackFailure = new IOException("Rollback move failed.");
			using FailingLogListener? listener = failLogging ? new FailingLogListener() : null;
			bool rollbackAttempted = false;
			Exception? failure = Record.Exception(() => resident.TryPublishUpdate(stagingDir, "C", "3.0.0", (source, target) =>
			{
				if (source == resident.UpdateDir && target == stagingDir)
				{
					rollbackAttempted = true;
					Directory.Delete(obstruction);
					if (failRollback)
					{
						throw rollbackFailure;
					}
				}
				DirectoryReference.Move(source, target);
				if (source == stagingDir && target == resident.UpdateDir)
				{
					Directory.CreateDirectory(obstruction);
				}
			}, CancellationToken.None));

			Assert.NotNull(failure);
			Assert.True(failure is IOException or UnauthorizedAccessException);
			Assert.NotSame(rollbackFailure, failure);
			Assert.Contains(obstruction, failure.Message, StringComparison.Ordinal);
			// FileTransaction can be inlined, but the original I/O frames must survive rollback.
			Assert.Contains("System.IO.", failure.StackTrace, StringComparison.Ordinal);
			Assert.True(rollbackAttempted);
			Assert.Equal("A", StagingFixture.ReadPayload(resident.LatestDir));
			if (failRollback)
			{
				lease.Dispose();
				resident.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
				Assert.Equal("B", StagingFixture.ReadPayload(retiredDir));
				Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			}
			else
			{
				SelfUpdateState reloaded = fixture.CreateState();
				Assert.Equal("A", reloaded.LatestVersion);
				Assert.Equal("B", reloaded.UpdateVersion);
				Assert.Equal("B", StagingFixture.ReadPayload(reloaded.UpdateDir));
				Assert.Equal("C", StagingFixture.ReadPayload(stagingDir));
				Assert.False(Directory.Exists(retiredDir.FullName));
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void UpdateMutexContentionLaunchesFallbackWithoutRepeatingApplication(bool duringConstruction)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			int applicationRuns = 0;
			int fallbackLaunches = 0;
			int updaterAttempts = 0;
			using SingleInstanceMutex owner = new SingleInstanceMutex(fixture.MutexName);
			Assert.True(owner.Wait(TimeSpan.Zero));
			Task<int> attempt = Task.Run(() => Program.RunWithUpdateTimeoutFallback(() =>
			{
				if (duringConstruction)
				{
					fixture.CreateState();
					throw new InvalidOperationException("Construction should time out while the update mutex is held.");
				}
				return Program.RunWithSelfUpdate(
					() => ++updaterAttempts > 1 && resident.TryLaunchLatest(),
					() => { applicationRuns++; return 0; },
					() => true,
					() => throw new InvalidOperationException("Mutex contention should use the timeout fallback."));
			}, () => { fallbackLaunches++; return true; }));
			Assert.True(attempt.Wait(TimeSpan.FromSeconds(5)));
			Assert.Equal(0, attempt.Result);
			Assert.Equal(duringConstruction ? 0 : 1, applicationRuns);
			Assert.Equal(1, fallbackLaunches);
			Assert.Equal("A", StagingFixture.ReadPayload(resident.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(resident.UpdateDir));
		}

		[Fact]
		public void UpdateTimeoutFallbackOnlyHandlesMutexTimeoutAndPreservesFailedFallbackException()
		{
			TimeoutException unrelated = new TimeoutException("Unrelated timeout.");
			Assert.Same(unrelated, Record.Exception(() => Program.RunWithUpdateTimeoutFallback(() => throw unrelated,
				() => throw new InvalidOperationException("Unrelated timeouts must not launch a fallback."))));
			SelfUpdateMutexTimeoutException contention = new SelfUpdateMutexTimeoutException();
			int attempts = 0;
			Assert.Same(contention, Record.Exception(() => Program.RunWithUpdateTimeoutFallback(() => throw contention,
				() => { attempts++; return false; })));
			Assert.Equal(1, attempts);
		}

		[Fact]
		public void LoggingIoFailureDoesNotPreventUpdateRecoveryOrReplaceItsFailure()
		{
			using FailingLogListener listener = new FailingLogListener();
			SelfUpdateMutexTimeoutException timeout = new SelfUpdateMutexTimeoutException();
			int attempts = 0;
			Assert.Equal(0, Program.RunWithUpdateTimeoutFallback(() => throw timeout, () => { attempts++; return true; }));
			Assert.Equal(1, attempts);
			Assert.Same(timeout, Record.Exception(() => Program.RunWithUpdateTimeoutFallback(() => throw timeout, () => false)));

			using StagingFixture fixture = new StagingFixture();
			FileReference currentAssembly = new FileReference(typeof(Program).Assembly.Location);
			Assert.False(SelfUpdateState.TryLaunchWithoutUpdate(new DirectoryReference(fixture.Root.FullName), currentAssembly, Array.Empty<string>(),
				(_, _) => throw new IOException("Launch failed")));
		}

		sealed class FailingLogListener : TraceListener
		{
			public FailingLogListener() => Trace.Listeners.Add(this);
			public override void Write(string? message) => throw new IOException("Disk full", unchecked((int)0x80070070));
			public override void WriteLine(string? message) => Write(message);

			protected override void Dispose(bool disposing)
			{
				if (disposing)
				{
					Trace.Listeners.Remove(this);
				}
				base.Dispose(disposing);
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public void UpdateTimeoutFallbackSelectsExternalLauncherAndPreservesArguments(bool fromLatest, bool alreadyDisabled)
		{
			DirectoryInfo root = Directory.CreateTempSubdirectory("UnrealToolbox-Fallback-");
			try
			{
				DirectoryReference baseDir = new DirectoryReference(Path.Combine(root.FullName, "update-base"));
				Directory.CreateDirectory(baseDir.FullName);
				string installedPath = Path.Combine(root.FullName, "installed.dll");
				File.WriteAllText(installedPath, "fixture");
				FileReference currentAssembly = new FileReference(fromLatest ? Path.Combine(baseDir.FullName, "Latest", "app.dll") : installedPath);
				File.WriteAllText(Path.Combine(baseDir.FullName, "Update.json"), System.Text.Json.JsonSerializer.Serialize(new { launchApp = installedPath }));
				string[] args = alreadyDisabled ? new[] { "-Settings", "-nOuPdAtE" } : new[] { "-Settings" };
				int launches = 0;
				Assert.True(SelfUpdateState.TryLaunchWithoutUpdate(baseDir, currentAssembly, args, (path, forwardedArgs) =>
				{
					launches++;
					Assert.Equal(installedPath, path);
					Assert.Equal(alreadyDisabled ? args : new[] { "-Settings", "-NoUpdate" }, forwardedArgs);
					return true;
				}));
				Assert.Equal(1, launches);
			}
			finally
			{
				root.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData("missing")]
		[InlineData("relative")]
		[InlineData("inside")]
		[InlineData("malformed")]
		[InlineData("absent")]
		public void UpdateTimeoutFallbackRejectsInvalidSavedLaunchers(string invalidKind)
		{
			DirectoryInfo root = Directory.CreateTempSubdirectory("UnrealToolbox-Fallback-");
			try
			{
				DirectoryReference baseDir = new DirectoryReference(Path.Combine(root.FullName, "update-base"));
				Directory.CreateDirectory(baseDir.FullName);
				FileReference currentAssembly = FileReference.Combine(baseDir, "Latest", "app.dll");
				string launcher = invalidKind switch
				{
					"relative" => "app.dll",
					"inside" => Path.Combine(baseDir.FullName, "resident.dll"),
					_ => Path.Combine(root.FullName, "missing.dll")
				};
				if (invalidKind == "inside")
				{
					File.WriteAllText(launcher, "fixture");
				}
				if (invalidKind != "absent")
				{
					File.WriteAllText(Path.Combine(baseDir.FullName, "Update.json"), invalidKind == "malformed" ? "{" : System.Text.Json.JsonSerializer.Serialize(new { launchApp = launcher }));
				}
				bool launched = false;
				Assert.False(SelfUpdateState.TryLaunchWithoutUpdate(baseDir, currentAssembly, Array.Empty<string>(),
					(_, _) => { launched = true; return true; }));
				Assert.False(launched);
			}
			finally
			{
				root.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData("")]
		[InlineData(".dead")]
		[InlineData(".old.dead")]
		public async Task NextUpdateCheckReclaimsAbandonedLeaseBackedPayloads(string suffix)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + suffix), "abandoned payload");
			}
			await using SelfUpdateService service = fixture.CreateService();
			await service.StageDeploymentAsync(state, "B", "2.0.0", "1.0.0", (_, _) =>
				throw new InvalidOperationException("An unchanged pending deployment must not be extracted."), CancellationToken.None);
			Assert.False(Directory.Exists(stagingDir.FullName + suffix));
			Assert.False(File.Exists(stagingDir.FullName + ".lock"));
			Assert.Equal("A", StagingFixture.ReadPayload(state.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(state.UpdateDir));
		}

		[Fact]
		public void StagingSweepPreservesRecoveryPayloadsAndUnmarkedDirectories()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + ".old"), "recovery payload");
			}
			DirectoryReference unmarked = new DirectoryReference(state.UpdateDir.FullName + $"-{Guid.NewGuid():N}");
			DirectoryReference unrelated = new DirectoryReference(state.UpdateDir.FullName + "-not-a-guid");
			StagingFixture.WritePayload(unmarked, "legacy staging");
			StagingFixture.WritePayload(new DirectoryReference(unmarked.FullName + ".dead"), "unmarked tombstone");
			StagingFixture.WritePayload(unrelated, "unrelated payload");
			File.WriteAllText(unrelated.FullName + ".lock", "unrelated marker");

			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);

			Assert.Equal("recovery payload", StagingFixture.ReadPayload(new DirectoryReference(stagingDir.FullName + ".old")));
			Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			Assert.Equal("legacy staging", StagingFixture.ReadPayload(unmarked));
			Assert.Equal("unmarked tombstone", StagingFixture.ReadPayload(new DirectoryReference(unmarked.FullName + ".dead")));
			Assert.Equal("unrelated payload", StagingFixture.ReadPayload(unrelated));
			Assert.Equal("unrelated marker", File.ReadAllText(unrelated.FullName + ".lock"));
			Assert.Equal("A", StagingFixture.ReadPayload(state.LatestDir));
			Assert.Equal("B", StagingFixture.ReadPayload(state.UpdateDir));
		}

		[Fact]
		public async Task SuccessfulPublicationRetainsCleanupMarkerUntilOldPayloadCanBeRemoved()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			await using SelfUpdateService service = fixture.CreateService();
			DirectoryReference? stagingDir = null;
			await service.StageDeploymentAsync(state, "C", "3.0.0", "1.0.0", (directory, _) =>
			{
				stagingDir = directory;
				StagingFixture.WritePayload(directory, "C");
				File.WriteAllText(directory.FullName + ".old.dead", "cleanup obstruction");
				return Task.CompletedTask;
			}, CancellationToken.None);

			Assert.NotNull(stagingDir);
			DirectoryReference retiredDir = new DirectoryReference(stagingDir.FullName + ".old");
			Assert.Equal("C", fixture.CreateState().UpdateVersion);
			Assert.Equal("C", StagingFixture.ReadPayload(state.UpdateDir));
			Assert.Equal("B", StagingFixture.ReadPayload(retiredDir));
			Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
			Assert.Equal("B", StagingFixture.ReadPayload(retiredDir));
			Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			Assert.Equal("cleanup obstruction", File.ReadAllText(stagingDir.FullName + ".old.dead"));

			File.Delete(stagingDir.FullName + ".old.dead");
			await service.StageDeploymentAsync(state, "C", "3.0.0", "1.0.0", (_, _) =>
				throw new InvalidOperationException("The committed deployment must not be extracted again."), CancellationToken.None);
			Assert.False(Directory.Exists(retiredDir.FullName));
			Assert.False(File.Exists(stagingDir.FullName + ".lock"));
			Assert.Equal("A", StagingFixture.ReadPayload(state.LatestDir));
			Assert.Equal("C", StagingFixture.ReadPayload(state.UpdateDir));
			Assert.Equal("C", fixture.CreateState().UpdateVersion);
		}

		[Theory]
		[InlineData("")]
		[InlineData("00")]
		[InlineData("02")]
		[InlineData("0100")]
		[InlineData("0101")]
		public void UnknownStagingMarkerPreservesRecoveryPayloadAndLease(string markerHex)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				lease.Write(Convert.FromHexString(markerHex));
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + ".old"), "recovery payload");
			}
			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
			Assert.Equal("recovery payload", StagingFixture.ReadPayload(new DirectoryReference(stagingDir.FullName + ".old")));
			Assert.Equal(Convert.FromHexString(markerHex), File.ReadAllBytes(stagingDir.FullName + ".lock"));
		}

		[Fact]
		public void InaccessibleStagingLeaseDoesNotPreventLaterPublishedCleanup()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Requires Windows read-only file access behavior.");
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			for (int index = 0; index < 2; index++)
			{
				using FileStream lease = state.CreateStagingLease(out DirectoryReference stagingDir);
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + ".old"), "retired payload");
				SelfUpdateState.MarkStagingPublished(lease, NullLogger<SelfUpdateService>.Instance);
			}
			List<FileReference> leaseFiles = new List<FileReference>(DirectoryReference.EnumerateFiles(new DirectoryReference(fixture.Root.FullName), "Update-*.lock"));
			Assert.Equal(2, leaseFiles.Count);
			string inaccessibleLease = leaseFiles[0].FullName;
			string laterLease = leaseFiles[1].FullName;
			string inaccessibleStaging = inaccessibleLease.Substring(0, inaccessibleLease.Length - ".lock".Length);
			string laterStaging = laterLease.Substring(0, laterLease.Length - ".lock".Length);
			File.SetAttributes(inaccessibleLease, FileAttributes.ReadOnly);
			try
			{
				Assert.Throws<UnauthorizedAccessException>(() =>
				{
					using FileStream blocked = File.Open(inaccessibleLease, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
				});
				List<FileReference> enumeration = new List<FileReference>(DirectoryReference.EnumerateFiles(new DirectoryReference(fixture.Root.FullName), "Update-*.lock"));
				Assert.Equal(inaccessibleLease, enumeration[0].FullName);
				state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
				Assert.Equal("retired payload", StagingFixture.ReadPayload(new DirectoryReference(inaccessibleStaging + ".old")));
				Assert.True(File.Exists(inaccessibleLease));
				Assert.False(Directory.Exists(laterStaging + ".old"));
				Assert.False(File.Exists(laterLease));
			}
			finally
			{
				File.SetAttributes(inaccessibleLease, FileAttributes.Normal);
			}
		}

		[Fact]
		public void StagingLeaseProtectsAttemptBeforeItsDirectoryExists()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				Assert.False(Directory.Exists(stagingDir.FullName));
				state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
				Assert.True(File.Exists(stagingDir.FullName + ".lock"));
				StagingFixture.WritePayload(stagingDir, "live extraction");
				state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
				Assert.Equal("live extraction", StagingFixture.ReadPayload(stagingDir));
			}
			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
			Assert.False(Directory.Exists(stagingDir.FullName));
			Assert.False(File.Exists(stagingDir.FullName + ".lock"));
		}

		[Theory]
		[InlineData("")]
		[InlineData(".dead")]
		[InlineData(".old.dead")]
		public void UnfinishedStagingCleanupRetainsLeaseForNextSweep(string suffix)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = fixture.CreateState();
			DirectoryReference stagingDir;
			using (FileStream lease = state.CreateStagingLease(out stagingDir))
			{
				StagingFixture.WritePayload(new DirectoryReference(stagingDir.FullName + suffix), "cleanup pending");
			}
			SelfUpdateState.DeleteStagingLeaseIfClean(stagingDir, NullLogger<SelfUpdateService>.Instance);
			Assert.True(File.Exists(stagingDir.FullName + ".lock"));
			state.CleanupAbandonedStagingDirectories(NullLogger<SelfUpdateService>.Instance, CancellationToken.None);
			Assert.False(File.Exists(stagingDir.FullName + ".lock"));
			Assert.False(Directory.Exists(stagingDir.FullName + suffix));
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public void CancellationInterruptsUpdateMutexWaitWithoutMutatingPendingDeployment(bool publish, bool sharedAcrossSessions)
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState state = new SelfUpdateState(new DirectoryReference(fixture.Root.FullName), Array.Empty<string>(),
				fixture.MutexName, TimeSpan.FromSeconds(30), currentVersion: "1.0.0");
			DirectoryReference stagingDir = DirectoryReference.Combine(new DirectoryReference(fixture.Root.FullName), "private-C");
			StagingFixture.WritePayload(stagingDir, "C");
			string originalMetadata = File.ReadAllText(fixture.ConfigPath);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			using ManualResetEventSlim attempting = new ManualResetEventSlim();
			using SingleInstanceMutex owner = new SingleInstanceMutex(fixture.MutexName, currentSessionOnly: !sharedAcrossSessions);
			Assert.True(owner.Wait(TimeSpan.Zero));
			Task<Exception?> attempt = Task.Run(() => Record.Exception(() =>
			{
				attempting.Set();
				if (publish)
				{
					state.TryPublishUpdate(stagingDir, "C", "3.0.0", cancellation.Token);
				}
				else
				{
					state.ShouldStageUpdate("C", "3.0.0", cancellation.Token);
				}
			}));
			try
			{
				Assert.True(attempting.Wait(TimeSpan.FromSeconds(5)));
				Assert.False(attempt.Wait(TimeSpan.FromMilliseconds(100)));
				cancellation.Cancel();
				Assert.True(attempt.Wait(TimeSpan.FromSeconds(3)), "Cancellation must finish while the update mutex is still held.");
				Assert.IsAssignableFrom<OperationCanceledException>(attempt.Result);
				Assert.Equal(originalMetadata, File.ReadAllText(fixture.ConfigPath));
				Assert.Equal("A", StagingFixture.ReadPayload(state.LatestDir));
				Assert.Equal("B", StagingFixture.ReadPayload(state.UpdateDir));
				Assert.Equal("C", StagingFixture.ReadPayload(stagingDir));
			}
			finally
			{
				cancellation.Cancel();
				owner.Release();
				attempt.GetAwaiter().GetResult();
			}
		}

		static SelfUpdateState CreateIsolatedUpdateState(DirectoryInfo updateRoot)
			=> new SelfUpdateState(new DirectoryReference(updateRoot.FullName), Array.Empty<string>(),
				$"UnrealToolbox-Test-{updateRoot.Name}", TimeSpan.FromSeconds(5));

		sealed class StagingFixture : IDisposable
		{
			public DirectoryInfo Root { get; } = Directory.CreateTempSubdirectory("UnrealToolbox-Staging-");
			public string MutexName { get; } = $"UnrealToolbox-Test-{Guid.NewGuid()}";
			public string ConfigPath => Path.Combine(Root.FullName, "Update.json");

			public StagingFixture()
			{
				File.WriteAllText(ConfigPath, """{"latestVersion":"A","updateVersion":"B","launchApp":"old-launcher"}""");
				SelfUpdateState state = CreateState();
				WritePayload(state.LatestDir, "A");
				WritePayload(state.UpdateDir, "B");
			}

			public SelfUpdateState CreateState()
				=> new SelfUpdateState(new DirectoryReference(Root.FullName), Array.Empty<string>(), MutexName, TimeSpan.FromMilliseconds(100), currentVersion: "1.0.0");

			public SelfUpdateService CreateService()
			{
				NullToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
				return new SelfUpdateService(new NullHordeClientProvider(), new SelfUpdateDeploySettings(), NullLogger<SelfUpdateService>.Instance,
					telemetry, new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.0.0", "internal"));
			}

			public static void WritePayload(DirectoryReference directory, string contents)
			{
				Directory.CreateDirectory(directory.FullName);
				File.WriteAllText(Path.Combine(directory.FullName, "payload.txt"), contents);
			}

			public static string ReadPayload(DirectoryReference directory) => File.ReadAllText(Path.Combine(directory.FullName, "payload.txt"));

			public void Dispose() => Root.Delete(recursive: true);
		}

		[Fact]
		public void CloseCommandDoesNotInitializeOrLaunchTheUpdater()
		{
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-Close" }, isSupported: true));
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-cLoSe" }, isSupported: true));
			Assert.True(Program.ShouldCreateSelfUpdateState(Array.Empty<string>(), isSupported: true));
		}

		// Automatic tool updates wait while this reports a staged update. A gap during the replacement would let a tool update start.
		[Fact]
		public void StagedUpdateStaysPendingWhileANewerUpdateReplacesIt()
		{
			using StagingFixture fixture = new StagingFixture();
			SelfUpdateState resident = fixture.CreateState();
			using FileStream lease = resident.CreateStagingLease(out DirectoryReference stagingDir);
			StagingFixture.WritePayload(stagingDir, "C");
			int moves = 0;
			Assert.True(resident.TryPublishUpdate(stagingDir, "C", "3.0.0", (source, target) =>
			{
				moves++;
				Assert.True(resident.IsUpdatePending());
				DirectoryReference.Move(source, target);
			}, CancellationToken.None));
			Assert.Equal(2, moves);
			Assert.True(resident.IsUpdatePending());
			Assert.Equal("C", resident.UpdateVersion);
		}

		// A copy with no self-update state, such as one started with -NoUpdate, must still see the user's staged Toolbox update.
		[Fact]
		public void NoUpdateStartStillSeesAStagedUpdate()
		{
			Assert.True(Program.ShouldReadStagedUpdate(new[] { "-NoUpdate" }, isSupported: true));
			Assert.True(Program.ShouldReadStagedUpdate(Array.Empty<string>(), isSupported: true));
			Assert.False(Program.ShouldReadStagedUpdate(new[] { "-Close" }, isSupported: true));
			Assert.False(Program.ShouldReadStagedUpdate(new[] { "-NoUpdate", "-DataDir=fixture" }, isSupported: true));
			Assert.False(Program.ShouldReadStagedUpdate(new[] { "-NoUpdate" }, isSupported: false));

			using StagingFixture fixture = new StagingFixture();
			DirectoryReference baseDir = new DirectoryReference(fixture.Root.FullName);
			Assert.True(SelfUpdateState.IsUpdateStaged(baseDir));
			File.WriteAllText(fixture.ConfigPath, """{"latestVersion":"B","launchApp":"old-launcher"}""");
			Assert.False(SelfUpdateState.IsUpdateStaged(baseDir));
			File.Delete(fixture.ConfigPath);
			Assert.False(SelfUpdateState.IsUpdateStaged(baseDir));
		}

		// A browser link must not be able to act as a command line option, even when it escapes its quotes.
		[Theory]
		[InlineData(new[] { "-quiet", "--", "unreal-toolbox://tools/example-tool?source=Horde" }, "unreal-toolbox://tools/example-tool?source=Horde")]
		[InlineData(new[] { "-quiet", "--", "unreal-toolbox://tools/example-tool", "-Close", "" }, null)]
		[InlineData(new[] { "-quiet", "--", "-Close" }, "-Close")]
		[InlineData(new[] { "-quiet", "--" }, null)]
		public void UrlHandlerArgumentsNeverBecomeOptions(string[] args, string? expectedUrl)
		{
			(string[] options, string? launchUrl) = Program.SplitLaunchArguments(args);

			Assert.Equal(new[] { "-quiet" }, options);
			Assert.Equal(expectedUrl, launchUrl);
			Assert.True(Program.ShouldCreateSelfUpdateState(options, isSupported: true));
		}

		[Fact]
		public void CommandLinesWithoutTheMarkerAreUnchanged()
		{
			string[] args = { "-Settings", "-Url=horde-artifact://example" };

			Assert.Equal((args, (string?)null), Program.SplitLaunchArguments(args));
		}

		[Fact]
		public void ProtocolCommandPutsTheUrlAloneAfterTheEndOfOptionsMarker()
		{
			string exe = @"C:\Program Files\Unreal Toolbox\UnrealToolbox.exe";
			string[] command = CommandLineArguments.Split(App.GetProtocolCommand(exe));

			Assert.Equal(exe, command[0]);
			(string[] options, string? launchUrl) = Program.SplitLaunchArguments(command[1..]);
			Assert.Equal("%1", launchUrl);
			Assert.Contains("-quiet", options);
		}

		[Fact]
		public void UpdateTimeoutFallbackKeepsNoUpdateAheadOfTheLaunchUrl()
		{
			DirectoryInfo root = Directory.CreateTempSubdirectory("UnrealToolbox-Fallback-");
			try
			{
				DirectoryReference baseDir = new DirectoryReference(Path.Combine(root.FullName, "update-base"));
				Directory.CreateDirectory(baseDir.FullName);
				string installedPath = Path.Combine(root.FullName, "installed.dll");
				File.WriteAllText(installedPath, "fixture");
				string url = "unreal-toolbox://tools/example-tool?source=Horde";
				string[]? forwarded = null;

				Assert.True(SelfUpdateState.TryLaunchWithoutUpdate(baseDir, new FileReference(installedPath), new[] { "-quiet", "--", url }, (_, args) =>
				{
					forwarded = args;
					return true;
				}));

				(string[] options, string? launchUrl) = Program.SplitLaunchArguments(forwarded!);
				Assert.Equal(url, launchUrl);
				Assert.Equal(new[] { "-quiet", "-NoUpdate" }, options);
			}
			finally
			{
				root.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void MissingStagedUpdatePreservesTheCurrentDeployment(bool failLogging)
		{
			using FailingLogListener? listener = failLogging ? new FailingLogListener() : null;
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				File.WriteAllText(Path.Combine(updateRoot.FullName, "Update.json"), """{"latestVersion":"current","updateVersion":"missing"}""");
				SelfUpdateState state = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(state.LatestDir.FullName);
				string payload = Path.Combine(state.LatestDir.FullName, "payload.txt");
				File.WriteAllText(payload, "current deployment");

				Assert.False(state.TryLaunchLatest());

				Assert.Equal("current deployment", File.ReadAllText(payload));
				Assert.Equal("current", state.LatestVersion);
				Assert.False(state.IsUpdatePending());
				SelfUpdateState reloaded = CreateIsolatedUpdateState(updateRoot);
				Assert.Equal("current", reloaded.LatestVersion);
				Assert.False(reloaded.IsUpdatePending());
			}
			finally
			{
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task LaunchersRefreshStateBeforePromotingTheSameUpdate(bool concurrently)
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				SelfUpdateState first = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(first.UpdateDir.FullName);
				File.WriteAllText(Path.Combine(first.UpdateDir.FullName, "payload.txt"), "new deployment");
				first.UpdateVersion = "new";
				SelfUpdateState second = CreateIsolatedUpdateState(updateRoot);

				if (concurrently)
				{
					bool[] launched = await Task.WhenAll(Task.Run(first.TryLaunchLatest), Task.Run(second.TryLaunchLatest));
					Assert.All(launched, result => Assert.False(result));
				}
				else
				{
					Assert.False(first.TryLaunchLatest());
					Assert.False(second.TryLaunchLatest());
				}

				Assert.Equal("new deployment", File.ReadAllText(Path.Combine(first.LatestDir.FullName, "payload.txt")));
				Assert.False(Directory.Exists(first.UpdateDir.FullName));
				Assert.Equal("new", first.LatestVersion);
				Assert.Equal("new", second.LatestVersion);
				Assert.False(first.IsUpdatePending());
				Assert.False(second.IsUpdatePending());
				SelfUpdateState reloaded = CreateIsolatedUpdateState(updateRoot);
				Assert.Equal("new", reloaded.LatestVersion);
				Assert.False(reloaded.IsUpdatePending());
			}
			finally
			{
				updateRoot.Delete(recursive: true);
			}
		}

		[Fact]
		public void DeletedUpdateMetadataDoesNotPromoteCachedState()
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				SelfUpdateState state = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(state.UpdateDir.FullName);
				string payload = Path.Combine(state.UpdateDir.FullName, "payload.txt");
				File.WriteAllText(payload, "uncommitted deployment");
				state.UpdateVersion = "stale";
				File.Delete(Path.Combine(updateRoot.FullName, "Update.json"));

				Assert.False(state.TryLaunchLatest());

				Assert.Equal("uncommitted deployment", File.ReadAllText(payload));
				Assert.False(Directory.Exists(state.LatestDir.FullName));
				Assert.False(state.IsUpdatePending());
				Assert.Null(state.LatestVersion);
			}
			finally
			{
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(null, null, false)]
		[InlineData("", null, false)]
		[InlineData("1.2.3", null, true)]
		[InlineData("1.2.3", "1.2.3", false)]
		[InlineData("1.2.4", "1.2.3", true)]
		public void UpdatePromptAppearsOnceForEachStagedVersion(string? updateVersion, string? promptedUpdateVersion, bool expectedPrompt)
		{
			HashSet<string> promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
			if (promptedUpdateVersion != null)
			{
				promptedUpdateVersions.Add(promptedUpdateVersion);
			}
			HashSet<string> promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);

			Assert.Equal(expectedPrompt, App.TryBeginUpdatePrompt(updateVersion, promptedUpdateVersions, promptingUpdateVersions));
		}

		[Fact]
		public void InFlightUpdatePromptsAreDeduplicatedAndOutOfOrderCompletionCannotRegress()
		{
			HashSet<string> promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
			HashSet<string> promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);

			Assert.True(App.TryBeginUpdatePrompt("1.2.3", promptedUpdateVersions, promptingUpdateVersions));
			Assert.False(App.TryBeginUpdatePrompt("1.2.3", promptedUpdateVersions, promptingUpdateVersions));
			Assert.True(App.TryBeginUpdatePrompt("1.2.4", promptedUpdateVersions, promptingUpdateVersions));

			App.CompleteUpdatePrompt("1.2.4", notificationShown: true, promptedUpdateVersions, promptingUpdateVersions);
			App.CompleteUpdatePrompt("1.2.3", notificationShown: true, promptedUpdateVersions, promptingUpdateVersions);

			Assert.False(App.TryBeginUpdatePrompt("1.2.4", promptedUpdateVersions, promptingUpdateVersions));
			Assert.False(App.TryBeginUpdatePrompt("1.2.3", promptedUpdateVersions, promptingUpdateVersions));
		}

		[Fact]
		public async Task StagedUpdateNotificationRestartFlowsThroughPreparationAndLaunchDecision()
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			Program.ConsumeUpdateRestartRequest();
			try
			{
				SelfUpdateState updateState = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(updateState.UpdateDir.FullName);
				File.WriteAllText(Path.Combine(updateState.UpdateDir.FullName, "Version.json"), """{"version":"1.2.4"}""");
				updateState.UpdateVersion = "deployment-1.2.4";

				NullToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
				await using SelfUpdateService updateService = new SelfUpdateService(
					new NullHordeClientProvider(),
					new SelfUpdateDeploySettings(),
					NullLogger<SelfUpdateService>.Instance,
					telemetry,
					new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal"));
				await using ToolboxNotificationManager notificationManager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
				Notification? updateNotification = null;
				Task<bool>? restartPreparation = null;

				Assert.True(await notificationManager.ShowUpdateReadyNotificationAsync(
					App.GetAppVersion(updateState.UpdateDir.FullName, null),
					() => restartPreparation = updateService.PrepareRestartAsync(updateState.IsUpdatePending, () => Program.RequestUpdateRestart(), CancellationToken.None),
					(notification, _) =>
					{
						updateNotification = notification;
						return Task.CompletedTask;
					}));
				Assert.NotNull(updateNotification);
				Assert.Equal("Version 1.2.4 is ready to install.", updateNotification.Body);
				Assert.False(Program.ConsumeUpdateRestartRequest());

				notificationManager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);

				Assert.NotNull(restartPreparation);
				Assert.True(await restartPreparation);
				Assert.True(Program.ShouldRestartForUpdate(updateState.IsUpdatePending(), Program.ConsumeUpdateRestartRequest()));
				Assert.False(Program.ShouldRestartForUpdate(updateState.IsUpdatePending(), Program.ConsumeUpdateRestartRequest()));
			}
			finally
			{
				Program.ConsumeUpdateRestartRequest();
				updateRoot.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task DeferringStagedUpdatePreservesItAcrossTheNextLaunch(bool chooseLater)
		{
			DirectoryInfo updateRoot = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			Program.ConsumeUpdateRestartRequest();
			try
			{
				SelfUpdateState updateState = CreateIsolatedUpdateState(updateRoot);
				Directory.CreateDirectory(updateState.UpdateDir.FullName);
				File.WriteAllText(Path.Combine(updateState.UpdateDir.FullName, "Version.json"), """{"version":"1.2.4"}""");
				updateState.UpdateVersion = "deployment-1.2.4";
				await using ToolboxNotificationManager notificationManager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
				Notification? updateNotification = null;

				Assert.True(await notificationManager.ShowUpdateReadyNotificationAsync(
					App.GetAppVersion(updateState.UpdateDir.FullName, null),
					() => Program.RequestUpdateRestart(),
					(notification, _) =>
					{
						updateNotification = notification;
						return Task.CompletedTask;
					}));
				Assert.NotNull(updateNotification);

				if (chooseLater)
				{
					notificationManager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateLaterActionId);
				}
				else
				{
					notificationManager.HandleUpdateNotificationDismissal(updateNotification);
				}

				Assert.False(Program.ShouldRestartForUpdate(updateState.IsUpdatePending(), Program.ConsumeUpdateRestartRequest()));
				SelfUpdateState nextLaunchState = CreateIsolatedUpdateState(updateRoot);
				Assert.True(nextLaunchState.IsUpdatePending());
				Assert.Equal("deployment-1.2.4", nextLaunchState.UpdateVersion);
				Assert.Equal("1.2.4", App.GetAppVersion(nextLaunchState.UpdateDir.FullName, null));
			}
			finally
			{
				Program.ConsumeUpdateRestartRequest();
				updateRoot.Delete(recursive: true);
			}
		}

		[Fact]
		public async Task UpdateNotificationDisplaysStagedVersionInsteadOfDeploymentId()
		{
			DirectoryInfo updateDirectory = Directory.CreateTempSubdirectory("UnrealToolbox-SelfUpdate-");
			try
			{
				File.WriteAllText(Path.Combine(updateDirectory.FullName, "Version.json"), """{"version":"1.2.4"}""");
				const string DeploymentId = "4f8a2c1e-1234-5678-9012-345678901234";
				HashSet<string> promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
				HashSet<string> promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
				await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);

				Assert.True(App.TryBeginUpdatePrompt(DeploymentId, promptedUpdateVersions, promptingUpdateVersions));
				string updateVersion = App.GetAppVersion(updateDirectory.FullName, null);
				bool notificationShown = await manager.ShowUpdateReadyNotificationAsync(
					updateVersion,
					() => { },
					(notification, _) =>
					{
						Assert.Equal("Version 1.2.4 is ready to install.", notification.Body);
						return Task.CompletedTask;
					});
				App.CompleteUpdatePrompt(DeploymentId, notificationShown, promptedUpdateVersions, promptingUpdateVersions);

				Assert.True(notificationShown);
				Assert.Contains(DeploymentId, promptedUpdateVersions);
				Assert.DoesNotContain(updateVersion, promptedUpdateVersions);
			}
			finally
			{
				updateDirectory.Delete(recursive: true);
			}
		}

		[Fact]
		public async Task NotificationShutdownWaitsForInFlightUpdatePromptAndRejectsNewPrompts()
		{
			ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			TaskCompletionSource finishNotification = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task<bool> notificationTask = manager.ShowUpdateReadyNotificationAsync(
				"1.2.4",
				() => { },
				(_, _) => finishNotification.Task);

			Task shutdownTask = manager.DisposeAsync().AsTask();
			Assert.False(shutdownTask.IsCompleted);
			Assert.False(await manager.ShowUpdateReadyNotificationAsync("1.2.5", () => { }, (_, _) => Task.CompletedTask));

			finishNotification.SetResult();
			Assert.True(await notificationTask);
			await shutdownTask;
		}

		[Fact]
		public async Task OnlyTheUpdateNotificationRestartButtonRequestsRestart()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			Notification? updateNotification = null;
			Notification unrelatedNotification = new Notification();
			int restartRequests = 0;

			bool promptShown = await manager.ShowUpdateReadyNotificationAsync(
				"1.2.3",
				() => restartRequests++,
				(notification, _) =>
				{
					updateNotification = notification;
					return Task.CompletedTask;
				});

			Assert.True(promptShown);
			Assert.NotNull(updateNotification);

			manager.HandleUpdateNotificationActivation(updateNotification, "default");
			manager.HandleUpdateNotificationActivation(unrelatedNotification, ToolboxNotificationManager.UpdateRestartActionId);
			Assert.Equal(0, restartRequests);

			manager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);
			Assert.Equal(1, restartRequests);
			manager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);
			Assert.Equal(1, restartRequests);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task DismissedUpdateNotificationsReleaseTheirRestartActions(bool chooseLater)
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			Notification? updateNotification = null;
			int restartRequests = 0;

			Assert.True(await manager.ShowUpdateReadyNotificationAsync(
				"1.2.3",
				() => restartRequests++,
				(notification, _) =>
				{
					updateNotification = notification;
					return Task.CompletedTask;
				}));
			Assert.NotNull(updateNotification);

			if (chooseLater)
			{
				manager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateLaterActionId);
			}
			else
			{
				manager.HandleUpdateNotificationDismissal(updateNotification);
			}
			manager.HandleUpdateNotificationActivation(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);

			Assert.Equal(0, restartRequests);
		}

		[Fact]
		public async Task FailedUpdateNotificationCanBeRetriedForTheSameVersion()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			HashSet<string> promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
			HashSet<string> promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
			const string UpdateVersion = "1.2.3";

			Assert.True(App.TryBeginUpdatePrompt(UpdateVersion, promptedUpdateVersions, promptingUpdateVersions));
			bool firstAttemptSucceeded = await manager.ShowUpdateReadyNotificationAsync(
				UpdateVersion,
				() => { },
				(_, _) => Task.FromException(new InvalidOperationException("Notification unavailable")));
			App.CompleteUpdatePrompt(UpdateVersion, firstAttemptSucceeded, promptedUpdateVersions, promptingUpdateVersions);

			Assert.False(firstAttemptSucceeded);
			Assert.True(App.TryBeginUpdatePrompt(UpdateVersion, promptedUpdateVersions, promptingUpdateVersions));

			bool secondAttemptSucceeded = await manager.ShowUpdateReadyNotificationAsync(
				UpdateVersion,
				() => { },
				(notification, _) =>
				{
					Assert.Equal("Update and Restart", notification.Buttons[0].Item1);
					Assert.Equal("Later", notification.Buttons[1].Item1);
					return Task.CompletedTask;
				});
			App.CompleteUpdatePrompt(UpdateVersion, secondAttemptSucceeded, promptedUpdateVersions, promptingUpdateVersions);

			Assert.True(secondAttemptSucceeded);
			Assert.False(App.TryBeginUpdatePrompt(UpdateVersion, promptedUpdateVersions, promptingUpdateVersions));
		}

		[Fact]
		public async Task FailedReplacementNotificationKeepsPreviousRestartAction()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			Notification? previousNotification = null;
			int previousRestartRequests = 0;
			int failedRestartRequests = 0;

			bool previousPromptShown = await manager.ShowUpdateReadyNotificationAsync(
				"1.2.3",
				() => previousRestartRequests++,
				(notification, _) =>
				{
					previousNotification = notification;
					return Task.CompletedTask;
				});
			bool replacementPromptShown = await manager.ShowUpdateReadyNotificationAsync(
				"1.2.4",
				() => failedRestartRequests++,
				(_, _) => Task.FromException(new InvalidOperationException("Notification unavailable")));

			Assert.True(previousPromptShown);
			Assert.False(replacementPromptShown);
			Assert.NotNull(previousNotification);

			manager.HandleUpdateNotificationActivation(previousNotification, ToolboxNotificationManager.UpdateRestartActionId);

			Assert.Equal(1, previousRestartRequests);
			Assert.Equal(0, failedRestartRequests);
		}

		[Fact]
		public async Task EarlierUpdateNotificationCanRestartAfterNewerVersionIsShown()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			Notification? previousNotification = null;
			int previousRestartRequests = 0;
			int newerRestartRequests = 0;

			Assert.True(await manager.ShowUpdateReadyNotificationAsync(
				"1.2.3",
				() => previousRestartRequests++,
				(notification, _) =>
				{
					previousNotification = notification;
					return Task.CompletedTask;
				}));
			Assert.True(await manager.ShowUpdateReadyNotificationAsync(
				"1.2.4",
				() => newerRestartRequests++,
				(_, _) => Task.CompletedTask));
			Assert.NotNull(previousNotification);

			await Task.Run(() => manager.HandleUpdateNotificationActivation(previousNotification, ToolboxNotificationManager.UpdateRestartActionId));

			Assert.Equal(1, previousRestartRequests);
			Assert.Equal(0, newerRestartRequests);
		}

		[AvaloniaFact]
		public void PendingUpdateActionSurvivesTrayMenuRebuilds()
		{
			NativeMenu menu = new NativeMenu();
			EventHandler restartRequested = (_, _) => { };

			App.AddUpdateMenuItem(menu, null, restartRequested);
			Assert.Empty(menu.Items);

			App.AddUpdateMenuItem(menu, "1.2.3", restartRequested);
			Assert.Equal("Update and Restart", Assert.IsType<NativeMenuItem>(Assert.Single(menu.Items)).Header);

			menu.Items.Clear();
			App.AddUpdateMenuItem(menu, "1.2.3", restartRequested);
			Assert.Equal("Update and Restart", Assert.IsType<NativeMenuItem>(Assert.Single(menu.Items)).Header);
		}

		[Fact]
		public void CloseWaitsForRunningInstanceToReleaseInstalledFiles()
		{
			string mutexName = $"UnrealToolbox-Test-{Guid.NewGuid()}";
			using SingleInstanceMutex runningInstance = new SingleInstanceMutex(mutexName);
			Assert.True(runningInstance.Wait(TimeSpan.Zero));

			Task<bool> closeTask = Task.Run(() => Program.WaitForCurrentInstanceToExit(mutexName, TimeSpan.FromSeconds(5)));
			try
			{
				Assert.False(closeTask.Wait(TimeSpan.FromMilliseconds(100)));

				runningInstance.Release();
				Assert.True(closeTask.Result);
			}
			finally
			{
				runningInstance.Release();
			}
		}

		[Fact]
		public void CloseResendsItsSignalUntilTheRunningInstanceExits()
		{
			string mutexName = $"UnrealToolbox-Test-{Guid.NewGuid()}";
			using SingleInstanceMutex runningInstance = new SingleInstanceMutex(mutexName);
			Assert.True(runningInstance.Wait(TimeSpan.Zero));
			using SemaphoreSlim resent = new SemaphoreSlim(0);

			Task<bool> closeTask = Task.Run(() => Program.WaitForCurrentInstanceToExit(mutexName, TimeSpan.FromSeconds(30), resendClose: () => resent.Release()));
			try
			{
				Assert.True(resent.Wait(TimeSpan.FromSeconds(10)));

				runningInstance.Release();
				Assert.True(closeTask.Result);
			}
			finally
			{
				runningInstance.Release();
			}
		}

		[Theory]
		[InlineData("dotnet", true)]
		[InlineData("DOTNET", true)]
		[InlineData("UnrealToolbox", false)]
		public void CloseOnlyMatchesRunningInstancesByNameOutsideTheSharedDotNetHost(string processName, bool shared)
		{
			Assert.Equal(shared, Program.IsSharedDotNetHost(processName));
		}

		[Fact]
		public void CloseResendsWhileAProcessIsAliveAfterTheStateMutexIsReleased()
		{
			using Process runningProcess = StartStdinBlockedProcess();
			try
			{
				string name = $"UnrealToolbox-Test-{Guid.NewGuid()}";
				using SingleInstanceMutex state = new SingleInstanceMutex(name);
				Assert.True(state.Wait(TimeSpan.Zero));
				state.Release();
				int resent = 0;
				Assert.True(Program.WaitForCurrentInstanceToExit(name, TimeSpan.FromSeconds(30), new[] { runningProcess }, () =>
				{
					resent++;
					runningProcess.StandardInput.WriteLine("close");
					runningProcess.StandardInput.Flush();
				}));
				Assert.True(resent > 0);
				Assert.True(runningProcess.HasExited);
				Assert.Equal(0, runningProcess.ExitCode);
			}
			finally
			{
				if (!runningProcess.HasExited)
				{
					runningProcess.Kill(entireProcessTree: true);
					Assert.True(runningProcess.WaitForExit(5000));
				}
			}
		}

		[Fact]
		public void CloseDoesNotCompleteWhileTheRunningProcessIsStillAlive()
		{
			using Process runningProcess = Process.GetCurrentProcess();

			bool exited = Program.WaitForCurrentInstanceToExit(
				$"UnrealToolbox-Test-{Guid.NewGuid()}",
				TimeSpan.FromMilliseconds(100),
				new[] { runningProcess });

			Assert.False(exited);
		}

		[Fact]
		public void CloseRequiresUnverifiedCandidatesToExitBeforeReportingSuccess()
		{
			using Process child = StartStdinBlockedProcess();
			try
			{
				string name = $"Toolbox-Unverified-Close-{Guid.NewGuid():N}";
				int signals = 0;
				Assert.False(Program.WaitForCurrentInstanceToExit(name, TimeSpan.FromMilliseconds(100), resendClose: () => signals++, unverifiedInstances: new[] { child }));
				Assert.Equal(0, signals);
				Assert.False(child.HasExited);
				child.StandardInput.WriteLine("close");
				child.StandardInput.Flush();
				Assert.True(child.WaitForExit(5000));
				Assert.True(Program.WaitForCurrentInstanceToExit(name, TimeSpan.FromMilliseconds(100), unverifiedInstances: new[] { child }));
			}
			finally
			{
				StopStdinBlockedProcess(child);
			}
		}

		static Process StartStdinBlockedProcess()
		{
			ProcessStartInfo start = new ProcessStartInfo(OperatingSystem.IsWindows()
				? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "WindowsPowerShell", "v1.0", "powershell.exe") : "/bin/sh")
			{
				UseShellExecute = false,
				CreateNoWindow = true,
				WindowStyle = ProcessWindowStyle.Hidden,
				RedirectStandardInput = true,
				RedirectStandardOutput = true,
				RedirectStandardError = true
			};
			if (OperatingSystem.IsWindows())
			{
				start.ArgumentList.Add("-NoProfile");
				start.ArgumentList.Add("-NonInteractive");
				start.ArgumentList.Add("-Command");
				start.ArgumentList.Add("[Console]::ReadLine() | Out-Null");
			}
			else
			{
				start.ArgumentList.Add("-c");
				start.ArgumentList.Add("read line");
			}
			return Process.Start(start) ?? throw new InvalidOperationException("The disposable inspection process did not start.");
		}

		static void StopStdinBlockedProcess(Process child)
		{
			if (!child.HasExited)
			{
				child.StandardInput.WriteLine("close");
				child.StandardInput.Flush();
				if (!child.WaitForExit(5000))
				{
					child.Kill(entireProcessTree: true);
					Assert.True(child.WaitForExit(5000));
				}
			}
		}

		[Theory]
		[InlineData(false, true)]
		[InlineData(true, false)]
		public void CloseResendsOnEveryPlatformWithoutNamedEvents(bool isWindows, bool expected)
		{
			Assert.Equal(expected, Program.ShouldResendClose(isWindows));
		}

		[Fact]
		public void SignalRuntimeDirectoryIsXdgOnLinuxAndTheUserCacheOnMac()
		{
			Assert.Equal("/run/user/1000", Program.GetSignalRuntimeDirectory(isMacOS: false, "/run/user/1000", "/var/folders/xx/yy/C/"));
			Assert.Equal("/var/folders/xx/yy/C/", Program.GetSignalRuntimeDirectory(isMacOS: true, "/run/user/1000", "/var/folders/xx/yy/C/"));
			Assert.Null(Program.GetSignalRuntimeDirectory(isMacOS: true, "/run/user/1000", null));
		}

		[Fact]
		public void DeepMacDataDirectoryUsesTheUserCacheDirectoryForItsSocket()
		{
			Assert.SkipWhen(OperatingSystem.IsWindows(), "Unix socket paths.");
			DirectoryReference deep = new DirectoryReference("/Users/user/" + new string('d', 100));

			FileReference socketFile = Program.GetSignalSocketFile(deep, Program.GetSignalRuntimeDirectory(isMacOS: true, null, "/var/folders/xx/yy/C/"));

			Assert.Equal(new DirectoryReference("/var/folders/xx/yy/C/"), socketFile.Directory);
			Assert.Equal(FileReference.Combine(deep, "Signals.sock"), Program.GetSignalSocketFile(deep, Program.GetSignalRuntimeDirectory(isMacOS: true, null, "")));
			Assert.Equal(FileReference.Combine(deep, "Signals.sock"), Program.GetSignalSocketFile(deep, Program.GetSignalRuntimeDirectory(isMacOS: true, null, "relative/C")));
		}

		[Fact]
		public void DarwinUserCacheDirectoryIsAPrivateAbsoluteDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS(), "confstr(_CS_DARWIN_USER_CACHE_DIR) is macOS only.");

			string? directory = Program.GetDarwinUserCacheDirectory();

			Assert.NotNull(directory);
			Assert.True(Path.IsPathFullyQualified(directory));
			Assert.True(Directory.Exists(directory));
			Assert.Equal(UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute, File.GetUnixFileMode(directory));
		}
	}
}
