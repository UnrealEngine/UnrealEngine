// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Reflection;
using EpicGames.Horde.Dashboard;
using HordeServer.Accounts;
using HordeServer.Configuration;
using HordeServer.Dashboard;
using HordeServer.Plugins;
using HordeServer.Server;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace HordeServer.Tests.Dashboard
{
	[TestClass]
	public class DashboardHolidayResponseTests
	{
		static ConfigResource MakeImage(byte marker)
			=> new ConfigResource { Path = "memory:///secret.png", Data = new byte[] { 0x89, 0x50, 0x4E, 0x47, marker } };

		static DashboardHolidayConfig LoadHoliday(DashboardHolidayConfig holiday)
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(holiday);
			config.PostLoad();
			return holiday;
		}

		[TestMethod]
		public void HolidayResponseCarriesMetadataAndImageFlags()
		{
			DashboardHolidayConfig logoOnly = LoadHoliday(new DashboardHolidayConfig { Id = "winter", Name = "Winter", Start = "12-20", End = "01-02", Logo = MakeImage(1) });
			GetDashboardHolidayResponse response = DashboardController.CreateHolidayResponse(logoOnly);
			Assert.AreEqual("winter", response.Id);
			Assert.AreEqual("Winter", response.Name);
			Assert.AreEqual("12-20", response.Start);
			Assert.AreEqual("01-02", response.End);
			Assert.IsTrue(response.HasLogo);
			Assert.IsFalse(response.HasHeaderImage);

			DashboardHolidayConfig headerOnly = LoadHoliday(new DashboardHolidayConfig { Id = "launch", Name = "Launch", Start = "2026-03-01", End = "2026-03-05", HeaderImage = MakeImage(2) });
			response = DashboardController.CreateHolidayResponse(headerOnly);
			Assert.AreEqual("launch", response.Id);
			Assert.AreEqual("2026-03-01", response.Start);
			Assert.AreEqual("2026-03-05", response.End);
			Assert.IsFalse(response.HasLogo);
			Assert.IsTrue(response.HasHeaderImage);

			DashboardHolidayConfig emptyData = new DashboardHolidayConfig { Id = "empty", Logo = new ConfigResource { Path = "memory:///x.png" } };
			Assert.IsFalse(DashboardController.CreateHolidayResponse(emptyData).HasLogo);
		}

		[TestMethod]
		public void HolidayResponseTreatsPathlessResourceAsAbsent()
		{
			// The image endpoint answers 404 when Path is null, so the flags must not advertise these images
			ConfigResource pathless = new ConfigResource { Path = null, Data = new byte[] { 0x89, 0x50, 0x4E, 0x47, 1 } };
			DashboardHolidayConfig holiday = new DashboardHolidayConfig { Id = "pathless", Logo = pathless, HeaderImage = pathless };
			GetDashboardHolidayResponse response = DashboardController.CreateHolidayResponse(holiday);
			Assert.IsFalse(response.HasLogo);
			Assert.IsFalse(response.HasHeaderImage);
		}

		[TestMethod]
		public void HolidayResponseExposesNoResourceData()
		{
			foreach (PropertyInfo property in typeof(GetDashboardHolidayResponse).GetProperties(BindingFlags.Public | BindingFlags.Instance))
			{
				Assert.AreNotEqual(typeof(ConfigResource), property.PropertyType, property.Name);
				Assert.AreNotEqual(typeof(byte[]), property.PropertyType, property.Name);
				Assert.AreNotEqual(typeof(ReadOnlyMemory<byte>), property.PropertyType, property.Name);
				Assert.IsFalse(property.Name.EndsWith("Path", StringComparison.Ordinal), property.Name);
			}
		}

		[TestMethod]
		public void ConfigEndpointListsHolidaysInConfigOrder()
		{
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(new BuildConfig());
			foreach (string id in new[] { "winter", "launch", "anniversary" })
			{
				globalConfig.Dashboard.Holidays.Add(new DashboardHolidayConfig { Id = id, Name = id, Logo = MakeImage(1) });
			}

			Mock<IOptionsSnapshot<GlobalConfig>> snapshot = new Mock<IOptionsSnapshot<GlobalConfig>>();
			snapshot.Setup(x => x.Value).Returns(globalConfig);
			Mock<IOptionsMonitor<ServerSettings>> settings = new Mock<IOptionsMonitor<ServerSettings>>();
			settings.Setup(x => x.CurrentValue).Returns(new ServerSettings());

			using DashboardController controller = new DashboardController(Mock.Of<IDashboardPreviewCollection>(), Mock.Of<IAccountCollection>(), Array.Empty<IPluginResponseFilter>(), settings.Object, snapshot.Object);
			GetDashboardConfigResponse response = controller.GetDashbordConfig().Value!;

			CollectionAssert.AreEqual(new[] { "winter", "launch", "anniversary" }, response.Holidays.Select(x => x.Id).ToArray());
		}

		[TestMethod]
		public void ConfigResponseDefaultsToNoHolidays()
		{
			GetDashboardConfigResponse response = new GetDashboardConfigResponse();
			Assert.IsNotNull(response.Holidays);
			Assert.AreEqual(0, response.Holidays.Count);
		}
	}
}
