// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet.SelfTest;
using Gauntlet.Tests.BuildSource;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.Session
{
	[TestClass]
	[DoNotParallelize]
	public sealed class UnrealSessionFakeDeviceTests
	{
		BuildTestEnvironment Environment = null!;
		FakeTargetDevice ClientDevice = null!;
		FakeTargetDevice ServerDevice = null!;
		UnrealSession Session = null!;
		UnrealSessionRole ClientRole = null!;
		UnrealSessionRole ServerRole = null!;

		[TestInitialize]
		public void Setup()
		{
			Environment = new BuildTestEnvironment();
			ClientDevice = new FakeTargetDevice("FakeClient", UnrealTargetPlatform.Win64);
			ServerDevice = new FakeTargetDevice("FakeServer", UnrealTargetPlatform.Win64);
			DevicePool.Instance.RegisterDevice(ClientDevice, new UnrealDeviceTargetConstraint(UnrealTargetPlatform.Win64));
			DevicePool.Instance.RegisterDevice(ServerDevice, new UnrealDeviceTargetConstraint(UnrealTargetPlatform.Win64));

			UnrealBuildSource Source = FakeBuildSource.Create(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile,
				BuildTestEnvironment.UnrealPath,
				new FakeBuild(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, UnrealTargetRole.Client),
				new FakeBuild(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, UnrealTargetRole.Server));

			ClientRole = new UnrealSessionRole(UnrealTargetRole.Client, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development)
			{
				Constraint = new UnrealDeviceTargetConstraint(UnrealTargetPlatform.Win64)
			};
			ServerRole = new UnrealSessionRole(UnrealTargetRole.Server, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development)
			{
				Constraint = new UnrealDeviceTargetConstraint(UnrealTargetPlatform.Win64)
			};
			Session = new UnrealSession(Source, new[] { ClientRole, ServerRole });
		}

		[TestCleanup]
		public void Cleanup()
		{
			DevicePool.Shutdown();
			Environment.Dispose();
		}

		[TestMethod]
		public void LaunchSession_TwoRolesOnFakeDevices_RunThenShutDown()
		{
			UnrealSessionInstance? Instance = Session.LaunchSession();

			Assert.IsNotNull(Instance);
			Assert.IsTrue(Instance.ClientsRunning);
			Assert.IsTrue(Instance.ServerRunning);
			Assert.AreEqual(1, ClientDevice.InstalledBuilds.Count);
			Assert.AreEqual(1, ServerDevice.InstalledBuilds.Count);
			Assert.AreEqual(1, ClientDevice.Launched.Count);
			Assert.AreEqual(1, ServerDevice.Launched.Count);
			Assert.AreSame(ClientDevice, Session.RolesToDevices[ClientRole]);
			Assert.AreSame(ServerDevice, Session.RolesToDevices[ServerRole]);

			FakeAppInstance ClientApp = ClientDevice.Launched[0];
			FakeAppInstance ServerApp = ServerDevice.Launched[0];
			Session.ShutdownSession(true);

			Assert.IsTrue(ClientApp.HasExited && ClientApp.WasKilled);
			Assert.IsTrue(ServerApp.HasExited && ServerApp.WasKilled);
		}

		[TestMethod]
		public void LaunchSession_ClientExits_ClientsRunningIsFalse()
		{
			UnrealSessionInstance? Instance = Session.LaunchSession();

			Assert.IsNotNull(Instance);
			((FakeAppInstance)Instance.ClientApps[0]).Exit(0);

			Assert.IsFalse(Instance.ClientsRunning);
			Assert.IsTrue(Instance.ServerRunning);
			Session.ShutdownSession(true);
		}
	}
}
