// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using System.IO;
using UnrealBuildTool;

namespace Gauntlet.Tests.Session
{
	[TestClass]
	[DoNotParallelize]
	public sealed class FakeTargetDeviceTests
	{
		[TestMethod]
		public void Run_InstanceRunsUntilKilledOrExited()
		{
			FakeTargetDevice Device = new FakeTargetDevice("Fake1", UnrealTargetPlatform.Win64);
			IAppInstall App = Device.CreateAppInstall(new UnrealAppConfig { Name = "Fake" });

			IAppInstance Killed = Device.Run(App);
			Assert.IsFalse(Killed.HasExited);
			Killed.Kill();
			Assert.IsTrue(Killed.HasExited);
			Assert.IsTrue(Killed.WasKilled);

			IAppInstance Exited = Device.Run(App);
			Device.Launched[1].Exit(3);
			Assert.IsTrue(Exited.HasExited);
			Assert.AreEqual(3, Exited.ExitCode);
			Assert.IsFalse(Exited.WasKilled);

			Assert.AreEqual(2, Device.Launched.Count);
		}

		[TestMethod]
		public void InstallBuild_RecordsConfig()
		{
			FakeTargetDevice Device = new FakeTargetDevice("Fake1", UnrealTargetPlatform.Win64);
			UnrealAppConfig Config = new UnrealAppConfig { Name = "Fake" };

			Device.InstallBuild(Config);

			Assert.AreEqual(1, Device.InstalledBuilds.Count);
			Assert.AreSame(Config, Device.InstalledBuilds[0]);
		}

		[TestMethod]
		public void GetPlatformDirectoryMappings_ReturnsSameMutableDictionary()
		{
			FakeTargetDevice Device = new FakeTargetDevice("Fake1", UnrealTargetPlatform.Win64);

			Device.GetPlatformDirectoryMappings()[EIntendedBaseCopyDirectory.Build] = "Foo";

			Assert.AreSame(Device.GetPlatformDirectoryMappings(), Device.GetPlatformDirectoryMappings());
			Assert.AreEqual("Foo", Device.GetPlatformDirectoryMappings()[EIntendedBaseCopyDirectory.Build]);
		}

		[TestMethod]
		public void Run_WithArtifactPath_WritesOneLog()
		{
			using FakeTempFolder Folder = new FakeTempFolder();
			FakeTargetDevice Device = new FakeTargetDevice("Fake1", UnrealTargetPlatform.Win64)
			{
				ArtifactPath = Folder.Path,
				Output = "Fake log"
			};

			IAppInstance Instance = Device.Run(Device.CreateAppInstall(new UnrealAppConfig { Name = "Fake" }));

			Assert.AreEqual(Folder.Path, Instance.ArtifactPath);
			string[] Files = Directory.GetFiles(Instance.ArtifactPath, "*", SearchOption.AllDirectories);
			Assert.AreEqual(1, Files.Length);
			Assert.AreEqual("Fake log", File.ReadAllText(Files[0]));
		}

		[TestMethod]
		public void Run_Default_HasNoArtifactPathAndWritesNothing()
		{
			FakeTargetDevice Device = new FakeTargetDevice("Fake1", UnrealTargetPlatform.Win64);
			bool bLogsExistedBefore = Directory.Exists("Logs");

			IAppInstance Instance = Device.Run(Device.CreateAppInstall(new UnrealAppConfig { Name = "Fake" }));

			Assert.AreEqual("", Instance.ArtifactPath);
			Assert.AreEqual("", Instance.StdOut);
			Assert.AreEqual(bLogsExistedBefore, Directory.Exists("Logs"));
		}

		[TestMethod]
		public void WriteOutputToFile_WithOutput_WritesFile()
		{
			using FakeTempFolder Folder = new FakeTempFolder();
			FakeTargetDevice Device = new FakeTargetDevice("Fake1", UnrealTargetPlatform.Win64) { Output = "Fake log" };
			IAppInstance Instance = Device.Run(Device.CreateAppInstall(new UnrealAppConfig { Name = "Fake" }));
			string Target = Path.Combine(Folder.Path, "Sub", "Out.log");

			Assert.IsTrue(Instance.WriteOutputToFile(Target));
			Assert.AreEqual("Fake log", File.ReadAllText(Target));
		}

		[TestMethod]
		public void WriteOutputToFile_NoOutput_ReturnsFalse()
		{
			using FakeTempFolder Folder = new FakeTempFolder();
			FakeTargetDevice Device = new FakeTargetDevice("Fake1", UnrealTargetPlatform.Win64);
			IAppInstance Instance = Device.Run(Device.CreateAppInstall(new UnrealAppConfig { Name = "Fake" }));
			string Target = Path.Combine(Folder.Path, "Sub", "Out.log");

			Assert.IsFalse(Instance.WriteOutputToFile(Target));
			Assert.IsFalse(Directory.Exists(Path.Combine(Folder.Path, "Sub")));
		}

		[TestMethod]
		public void FakeTempFolder_Dispose_RemovesFolderAndContent()
		{
			FakeTempFolder Folder = new FakeTempFolder();
			try
			{
				Assert.IsTrue(Directory.Exists(Folder.Path));
				Directory.CreateDirectory(Path.Combine(Folder.Path, "Sub"));
				File.WriteAllText(Path.Combine(Folder.Path, "Sub", "A.txt"), "A");
			}
			finally
			{
				Folder.Dispose();
			}

			Assert.IsFalse(Directory.Exists(Folder.Path));
		}
	}
}
