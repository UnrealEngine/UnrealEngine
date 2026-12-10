// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Net.Sockets;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class InstanceSignalTests : IDisposable
	{
		static readonly TimeSpan s_signalTimeout = TimeSpan.FromSeconds(10);

		readonly DirectoryInfo _directory = Directory.CreateTempSubdirectory("UnrealToolbox-Signals-");

		FileReference SocketFile => FileReference.Combine(new DirectoryReference(_directory.FullName), "Signals.sock");

		public void Dispose()
		{
			try
			{
				_directory.Delete(recursive: true);
			}
			catch (IOException)
			{
			}
		}

		static void SkipOnWindows()
			=> Assert.SkipWhen(OperatingSystem.IsWindows(), "Linux and macOS signals use Unix domain sockets and Unix file modes.");

		// .NET deletes a socket file when the socket that bound it is disposed, so move it first to leave one behind the way a crashed instance would.
		void CreateSocketLeftByAnExitedInstance()
		{
			string boundFile = SocketFile.FullName + ".bound";
			using Socket exited = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified);
			exited.Bind(new UnixDomainSocketEndPoint(boundFile));
			File.Move(boundFile, SocketFile.FullName);
		}

		[Fact]
		public void UnixSignalReachesTheRunningInstance()
		{
			SkipOnWindows();
			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { "Command", "Tools" }, isWindows: false, SocketFile, NullLogger.Instance);
			using InstanceSignal signal = InstanceSignal.Create("Command", isWindows: false, SocketFile);

			Assert.True(receiver.IsListening);
			signal.Set();

			Assert.True(receiver["Command"].WaitOne(s_signalTimeout));
			Assert.False(receiver["Tools"].WaitOne(0));
		}

		[Theory]
		[InlineData(Program.CloseEventName)]
		[InlineData(Program.RefreshEventName)]
		[InlineData(Program.SettingsEventName)]
		[InlineData(Program.CommandEventName)]
		[InlineData(Program.ToolsEventName)]
		public void EachToolboxSignalReachesTheRunningInstance(string name)
		{
			SkipOnWindows();
			string[] names = { Program.CloseEventName, Program.RefreshEventName, Program.SettingsEventName, Program.CommandEventName, Program.ToolsEventName };
			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(names, isWindows: false, SocketFile, NullLogger.Instance);
			using InstanceSignal signal = InstanceSignal.Create(name, isWindows: false, SocketFile);

			signal.Set();

			Assert.True(receiver[name].WaitOne(s_signalTimeout));
			foreach (string other in names.Where(x => x != name))
			{
				Assert.False(receiver[other].WaitOne(0));
			}
		}

		[Fact]
		public void UnrecognizedSignalIsIgnoredAndListeningContinues()
		{
			SkipOnWindows();
			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { "Command" }, isWindows: false, SocketFile, NullLogger.Instance);

			Assert.True(InstanceSignalReceiver.TrySend(SocketFile, "Unknown"));
			Assert.True(InstanceSignalReceiver.TrySend(SocketFile, "Command"));

			Assert.True(receiver["Command"].WaitOne(s_signalTimeout));
		}

		[Fact]
		public void ClientsThatDisconnectOrStallDoNotStopListening()
		{
			SkipOnWindows();
			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { "Command" }, isWindows: false, SocketFile, NullLogger.Instance);
			UnixDomainSocketEndPoint endPoint = new UnixDomainSocketEndPoint(SocketFile.FullName);

			using (Socket silent = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified))
			{
				silent.Connect(endPoint);
			}
			using Socket stalled = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified);
			stalled.Connect(endPoint);
			stalled.Send("Comm"u8.ToArray());

			Assert.True(InstanceSignalReceiver.TrySend(SocketFile, "Command"));
			Assert.True(receiver["Command"].WaitOne(s_signalTimeout));
		}

		[Fact]
		public void StoppingWhileAClientIsConnectedReturnsPromptly()
		{
			SkipOnWindows();
			InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { "Command" }, isWindows: false, SocketFile, NullLogger.Instance);
			using Socket stalled = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified);
			stalled.Connect(new UnixDomainSocketEndPoint(SocketFile.FullName));
			stalled.Send("Comm"u8.ToArray());

			Assert.True(Task.Run(receiver.Dispose).Wait(s_signalTimeout));
		}

		[Fact]
		public void UndeliveredUnixSignalIsReplayedOnceByTheNextInstance()
		{
			SkipOnWindows();
			using InstanceSignal signal = InstanceSignal.Create("Tools", isWindows: false, SocketFile);
			// The undelivered names are process-wide, so drop any another test left.
			InstanceSignal.TakeUndelivered();

			signal.Set();

			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { "Tools", "Command" }, isWindows: false, SocketFile, NullLogger.Instance);
			receiver.Set(InstanceSignal.TakeUndelivered());
			Assert.True(receiver["Tools"].WaitOne(0));
			Assert.False(receiver["Command"].WaitOne(0));
			Assert.Empty(InstanceSignal.TakeUndelivered());
		}

		[Fact]
		public void UndeliveredSignalReachesAnInstanceThatStartsListeningLater()
		{
			SkipOnWindows();
			using InstanceSignal signal = InstanceSignal.Create("Tools", isWindows: false, SocketFile);
			InstanceSignal.TakeUndelivered();
			signal.Set();

			// The running instance holds the mutex but is still starting, so it begins listening after the signal was sent.
			Task<InstanceSignalReceiver> startingInstance = Task.Run(async () =>
			{
				await Task.Delay(TimeSpan.FromMilliseconds(500));
				return new InstanceSignalReceiver(new[] { "Tools" }, isWindows: false, SocketFile, NullLogger.Instance);
			});
			try
			{
				Assert.True(InstanceSignal.RetryUndelivered(SocketFile, s_signalTimeout));
				Assert.True(startingInstance.Result["Tools"].WaitOne(s_signalTimeout));
			}
			finally
			{
				startingInstance.Result.Dispose();
			}
		}

		[Fact]
		public void RetryingUndeliveredSignalsGivesUpAtTheTimeout()
		{
			SkipOnWindows();
			using InstanceSignal signal = InstanceSignal.Create("Tools", isWindows: false, SocketFile);
			InstanceSignal.TakeUndelivered();
			signal.Set();

			Assert.False(InstanceSignal.RetryUndelivered(SocketFile, TimeSpan.FromMilliseconds(300)));
		}

		[Fact]
		public void RefreshRetriesOnlyWhileAnotherInstanceHoldsTheMutex()
		{
			string mutexName = $"UnrealToolbox-Test-{Guid.NewGuid():N}";
			InstanceSignal.TakeUndelivered();
			Assert.False(Program.RetryUndeliveredIfAnotherInstanceRuns(mutexName, SocketFile, s_signalTimeout));

			using ManualResetEventSlim held = new ManualResetEventSlim();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			// The mutex is reentrant for its owning thread, so another thread plays the running instance.
			Thread runningInstance = new Thread(() =>
			{
				using SingleInstanceMutex mutex = new SingleInstanceMutex(mutexName);
				if (mutex.Wait(TimeSpan.Zero))
				{
					held.Set();
					release.Wait();
				}
			});
			runningInstance.Start();
			try
			{
				Assert.True(held.Wait(s_signalTimeout));
				Assert.True(Program.RetryUndeliveredIfAnotherInstanceRuns(mutexName, SocketFile, s_signalTimeout));
			}
			finally
			{
				release.Set();
				runningInstance.Join();
			}
		}

		[Fact]
		public void ReceiverIgnoresSignalsItDoesNotHandle()
		{
			string name = $"UnrealToolbox-Test-{Guid.NewGuid():N}";
			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { name }, OperatingSystem.IsWindows(), SocketFile, NullLogger.Instance);

			receiver.Set(new[] { "Unknown", name });

			Assert.True(receiver[name].WaitOne(0));
		}

		[Fact]
		public void SendingToAnInstanceThatIsNotAcceptingGivesUp()
		{
			SkipOnWindows();
			using Socket stopped = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified);
			stopped.Bind(new UnixDomainSocketEndPoint(SocketFile.FullName));
			stopped.Listen(1);

			// Fill the accept queue and keep sending, as -Close does while the instance is stopped in a debugger.
			for (int attempt = 0; attempt < 5; attempt++)
			{
				Assert.True(Task.Run(() => InstanceSignalReceiver.TrySend(SocketFile, "Close")).Wait(s_signalTimeout));
			}
		}

		[Fact]
		public void SignalWithoutARunningInstanceIsDropped()
		{
			SkipOnWindows();
			Assert.False(InstanceSignalReceiver.TrySend(SocketFile, "Command"));

			CreateSocketLeftByAnExitedInstance();
			Assert.True(File.Exists(SocketFile.FullName));
			Assert.False(InstanceSignalReceiver.TrySend(SocketFile, "Command"));
		}

		[Fact]
		public void ReceiverReplacesASocketLeftByAnExitedInstance()
		{
			SkipOnWindows();
			CreateSocketLeftByAnExitedInstance();
			Assert.True(File.Exists(SocketFile.FullName));

			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { "Command" }, isWindows: false, SocketFile, NullLogger.Instance);

			Assert.True(receiver.IsListening);
			Assert.True(InstanceSignalReceiver.TrySend(SocketFile, "Command"));
			Assert.True(receiver["Command"].WaitOne(s_signalTimeout));
		}

		[Fact]
		public void SocketIsOwnerOnlyAndRemovedWhenTheInstanceStops()
		{
			SkipOnWindows();
			InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { "Command" }, isWindows: false, SocketFile, NullLogger.Instance);

			Assert.Equal(UnixFileMode.UserRead | UnixFileMode.UserWrite, File.GetUnixFileMode(SocketFile.FullName));

			Assert.True(Task.Run(receiver.Dispose).Wait(s_signalTimeout));
			Assert.False(File.Exists(SocketFile.FullName));
			Assert.False(InstanceSignalReceiver.TrySend(SocketFile, "Command"));
		}

		[Fact]
		public void UnusableSocketPathLeavesLocalSignalsWorking()
		{
			SkipOnWindows();
			// Longer than the 108 bytes a Unix domain socket path can hold.
			DirectoryReference longDirectory = DirectoryReference.Combine(new DirectoryReference(_directory.FullName), new string('d', 120));
			FileReference socketFile = FileReference.Combine(longDirectory, "Signals.sock");

			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { "Command" }, isWindows: false, socketFile, NullLogger.Instance);

			Assert.False(receiver.IsListening);
			receiver["Command"].Set();
			Assert.True(receiver["Command"].WaitOne(0));
		}

		[Fact]
		public void SocketStaysInAShortDataDirectory()
		{
			SkipOnWindows();
			DirectoryReference dataDir = new DirectoryReference("/home/user/.local/share/Epic Games/Unreal Toolbox");

			Assert.Equal(FileReference.Combine(dataDir, "Signals.sock"), Program.GetSignalSocketFile(dataDir, "/run/user/1000"));
		}

		[Fact]
		public void SocketForADeepDataDirectoryMovesToTheRuntimeDirectory()
		{
			SkipOnWindows();
			DirectoryReference deep = new DirectoryReference("/home/user/" + new string('d', 100));
			DirectoryReference otherDeep = new DirectoryReference("/home/user/" + new string('e', 100));

			FileReference socketFile = Program.GetSignalSocketFile(deep, "/run/user/1000");

			Assert.Equal(new DirectoryReference("/run/user/1000"), socketFile.Directory);
			Assert.Equal(socketFile, Program.GetSignalSocketFile(deep, "/run/user/1000"));
			Assert.NotEqual(socketFile, Program.GetSignalSocketFile(otherDeep, "/run/user/1000"));
			Assert.Equal(FileReference.Combine(deep, "Signals.sock"), Program.GetSignalSocketFile(deep, runtimeDir: null));
		}

		[Fact]
		public void WindowsSignalUsesTheNamedEvent()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Named events are Windows only.");
			string name = $"UnrealToolbox-Test-{Guid.NewGuid():N}";
			using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { name }, isWindows: true, SocketFile, NullLogger.Instance);
			using InstanceSignal signal = InstanceSignal.Create(name, isWindows: true, SocketFile);

			signal.Set();

			Assert.True(receiver[name].WaitOne(s_signalTimeout));
		}
	}
}
