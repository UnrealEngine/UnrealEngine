// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.Framework.Devices;

/// <summary>Tests which device definitions the device pool returns</summary>
[TestClass]
[DoNotParallelize]
public sealed class DevicePoolTests
{
	/// <summary>A factory that creates a fake desktop device named after the reference it is given</summary>
	private sealed class FakeDeviceFactory : IDeviceFactory
	{
		/// <inheritdoc/>
		public bool CanSupportPlatform(UnrealTargetPlatform? Platform) => true;

		/// <inheritdoc/>
		public ITargetDevice CreateDevice(string InRef, string InLocalCache, string? InParam = null) => new FakeTargetDevice(InRef, UnrealTargetPlatform.Win64);
	}

	/// <summary>A reservation service that holds the devices a test gives it and takes them back when they are released</summary>
	private sealed class FakeReservationService : IDeviceReservationService
	{
		/// <inheritdoc/>
		public List<ITargetDevice> ReservedDevices { get; } = [];

		/// <inheritdoc/>
		public bool CanSupportDeviceConstraint(UnrealDeviceTargetConstraint Constraint) => false;

		/// <inheritdoc/>
		public bool ReserveDevicesFromService(IEnumerable<UnrealDeviceTargetConstraint> RequestedDevices, IDeviceReservationService.Options? Options) => false;

		/// <inheritdoc/>
		public void ReleaseDevices(IEnumerable<ITargetDevice> Devices, IDeviceReservationService.Options? Options)
		{
			foreach (ITargetDevice Device in Devices)
			{
				ReservedDevices.Remove(Device);
			}
		}

		/// <inheritdoc/>
		public void ReportDeviceError(string DeviceName, string ErrorMessage)
		{
		}

		/// <inheritdoc/>
		public void Dispose()
		{
		}
	}

	/// <summary>The command line of the process, put back after the test</summary>
	private readonly Params OriginalParams = Globals.Params;

	/// <summary>The folder the pool keeps its device caches in</summary>
	private readonly DirectoryInfo CacheFolder = Directory.CreateTempSubdirectory("DevicePoolTests");

	/// <summary>Starts a pool of its own that caches under a temp folder and reads no command line arguments</summary>
	[TestInitialize]
	public void CreatePool()
	{
		Globals.Params = new Params(InArgs: []);
		DevicePool.Instance.SetLocalOptions(CacheFolder.FullName);
	}

	/// <summary>Shuts the pool down, because it is a process-wide singleton, and removes the cache folder</summary>
	[TestCleanup]
	public void ShutDownPool()
	{
		DevicePool.Shutdown();
		Globals.Params = OriginalParams;
		CacheFolder.Delete(recursive: true);
	}

	/// <summary>Creates a device in the pool from a definition</summary>
	/// <param name="Definition">The definition to create the device from</param>
	/// <returns>The device the pool created</returns>
	private static ITargetDevice CreateDevice(DeviceDefinition Definition)
	{
		ITargetDevice? Device = DevicePool.Instance.CreateAndRegisterDeviceFromDefinition(
			Definition,
			new UnrealDeviceTargetConstraint(UnrealTargetPlatform.Win64),
			Factory: new FakeDeviceFactory());

		Assert.IsNotNull(Device);
		return Device;
	}

	[TestMethod]
	public void FindDeviceDefinition_DeviceCreatedFromDefinition_ReturnsTheDefinition()
	{
		DeviceDefinition Definition = new() { Name = "SomeDevice", Platform = UnrealTargetPlatform.Win64 };
		ITargetDevice Device = CreateDevice(Definition);

		DeviceDefinition? Found = DevicePool.Instance.FindDeviceDefinition(Device);

		Assert.AreSame(Definition, Found);
	}

	[TestMethod]
	public void FindDeviceDefinition_DeviceOnlyRegistered_ReturnsNull()
	{
		FakeTargetDevice Device = new("SomeDevice", UnrealTargetPlatform.Win64);
		DevicePool.Instance.RegisterDevice(Device);

		DeviceDefinition? Found = DevicePool.Instance.FindDeviceDefinition(Device);

		Assert.IsNull(Found);
	}

	[TestMethod]
	public void FindDeviceDefinition_ServiceDeviceReleased_ReturnsNull()
	{
		FakeReservationService Service = new();
		DevicePool.Instance.AddReservationService(Service);
		DeviceDefinition Definition = new() { Name = "SomeDevice", Platform = UnrealTargetPlatform.Win64 };
		ITargetDevice Device = CreateDevice(Definition);
		Service.ReservedDevices.Add(Device);
		DevicePool.Instance.ReleaseDevices([Device]);

		DeviceDefinition? Found = DevicePool.Instance.FindDeviceDefinition(Device);

		Assert.IsNull(Found);
	}

	[TestMethod]
	public void FindDeviceDefinition_LocalDeviceReleased_ReturnsTheDefinition()
	{
		DeviceDefinition Definition = new() { Name = "SomeDevice", Platform = UnrealTargetPlatform.Win64 };
		ITargetDevice Device = CreateDevice(Definition);
		DevicePool.Instance.ReleaseDevices([Device]);

		DeviceDefinition? Found = DevicePool.Instance.FindDeviceDefinition(Device);

		Assert.AreSame(Definition, Found);
	}

	[TestMethod]
	public void FindDeviceDefinition_PoolShutDown_ReturnsNull()
	{
		DeviceDefinition Definition = new() { Name = "SomeDevice", Platform = UnrealTargetPlatform.Win64 };
		ITargetDevice Device = CreateDevice(Definition);
		DevicePool Pool = DevicePool.Instance;
		DevicePool.Shutdown();

		DeviceDefinition? Found = Pool.FindDeviceDefinition(Device);

		Assert.IsNull(Found);
	}
}
