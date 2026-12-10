// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Reflection;
using EpicGames.Core;
using HordeServer.Configuration;
using HordeServer.Dashboard;
using HordeServer.Server;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.Mvc.Infrastructure;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace HordeServer.Tests.Dashboard
{
	[TestClass]
	public class DashboardHolidaysControllerTests
	{
		static readonly byte[] s_logo = new byte[] { 1, 2, 3 };
		static readonly byte[] s_logoDark = new byte[] { 4, 5, 6 };
		static readonly byte[] s_header = new byte[] { 7, 8, 9 };
		static readonly byte[] s_plainLogo = new byte[] { 10, 11 };

		static ConfigResource MakeImage(string path, byte[] data)
			=> new ConfigResource { Path = path, Data = data };

		static DashboardHolidaysController CreateController()
		{
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Dashboard.Holidays.Add(new DashboardHolidayConfig
			{
				Id = "winter",
				Logo = MakeImage("memory:///logo.png", s_logo),
				LogoDarkTheme = MakeImage("memory:///logo-dark.png", s_logoDark),
				HeaderImage = MakeImage("memory:///header.png", s_header)
			});
			globalConfig.Dashboard.Holidays.Add(new DashboardHolidayConfig
			{
				Id = "plain",
				Logo = MakeImage("memory:///plain.png", s_plainLogo)
			});
			return CreateController(globalConfig);
		}

		static DashboardHolidaysController CreateController(GlobalConfig globalConfig)
		{
			Mock<IOptionsSnapshot<GlobalConfig>> snapshot = new Mock<IOptionsSnapshot<GlobalConfig>>();
			snapshot.Setup(x => x.Value).Returns(globalConfig);
			return new DashboardHolidaysController(snapshot.Object)
			{
				ControllerContext = new ControllerContext { HttpContext = new DefaultHttpContext() }
			};
		}

		static void AssertFile(ActionResult result, byte[] expected, string contentType)
		{
			FileContentResult file = (FileContentResult)result;
			Assert.AreEqual(contentType, file.ContentType);
			CollectionAssert.AreEqual(expected, file.FileContents);
		}

		static void AssertNotFound(ActionResult result)
		{
			Assert.AreEqual(404, ((IStatusCodeActionResult)result).StatusCode);
		}

		[TestMethod]
		public void LogoReturnsBytesWithContentTypeFromPath()
		{
			AssertFile(CreateController().GetHolidayLogo("winter"), s_logo, "image/png");
		}

		[TestMethod]
		public void LogoPrefersDarkThemeWhenConfigured()
		{
			AssertFile(CreateController().GetHolidayLogo("winter", true), s_logoDark, "image/png");
		}

		[TestMethod]
		public void LogoFallsBackToLightWhenNoDarkTheme()
		{
			AssertFile(CreateController().GetHolidayLogo("plain", true), s_plainLogo, "image/png");
		}

		[TestMethod]
		public void LogoFallsBackToLightWhenDarkThemeIsEmpty()
		{
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Dashboard.Holidays.Add(new DashboardHolidayConfig
			{
				Id = "emptydark",
				Logo = MakeImage("memory:///logo.png", s_logo),
				LogoDarkTheme = new ConfigResource { Path = "x.png", Data = Array.Empty<byte>() }
			});
			DashboardHolidaysController controller = CreateController(globalConfig);

			AssertFile(controller.GetHolidayLogo("emptydark", true), s_logo, "image/png");
		}

		[TestMethod]
		public void HeaderReturnsConfiguredBytes()
		{
			AssertFile(CreateController().GetHolidayHeader("winter"), s_header, "image/png");
		}

		static void AssertHardeningHeaders(DashboardHolidaysController controller)
		{
			IHeaderDictionary headers = controller.ControllerContext.HttpContext.Response.Headers;
			Assert.AreEqual("nosniff", headers["X-Content-Type-Options"].ToString());
			Assert.AreEqual("default-src 'none'; style-src 'unsafe-inline'; sandbox", headers["Content-Security-Policy"].ToString());
		}

		[TestMethod]
		public void LogoSetsHardeningHeaders()
		{
			DashboardHolidaysController controller = CreateController();
			AssertFile(controller.GetHolidayLogo("winter"), s_logo, "image/png");
			AssertHardeningHeaders(controller);
		}

		[TestMethod]
		public void HeaderSetsHardeningHeaders()
		{
			DashboardHolidaysController controller = CreateController();
			AssertFile(controller.GetHolidayHeader("winter"), s_header, "image/png");
			AssertHardeningHeaders(controller);
		}

		[TestMethod]
		public void NotFoundDoesNotSetHardeningHeaders()
		{
			DashboardHolidaysController controller = CreateController();
			AssertNotFound(controller.GetHolidayHeader("plain"));
			Assert.IsFalse(controller.ControllerContext.HttpContext.Response.Headers.ContainsKey("Content-Security-Policy"));
		}

		const string CacheControl = "private, max-age=300";

		[TestMethod]
		public void LogoSetsCacheHeaders()
		{
			DashboardHolidaysController controller = CreateController();
			AssertFile(controller.GetHolidayLogo("winter"), s_logo, "image/png");
			Assert.AreEqual(CacheControl, controller.ControllerContext.HttpContext.Response.Headers["Cache-Control"].ToString());
		}

		[TestMethod]
		public void HeaderSetsCacheHeaders()
		{
			DashboardHolidaysController controller = CreateController();
			AssertFile(controller.GetHolidayHeader("winter"), s_header, "image/png");
			Assert.AreEqual(CacheControl, controller.ControllerContext.HttpContext.Response.Headers["Cache-Control"].ToString());
		}

		[TestMethod]
		public void NotFoundDoesNotSetCacheHeaders()
		{
			DashboardHolidaysController controller = CreateController();
			AssertNotFound(controller.GetHolidayHeader("plain"));
			AssertNotFound(controller.GetHolidayLogo("nope"));
			Assert.IsFalse(controller.ControllerContext.HttpContext.Response.Headers.ContainsKey("Cache-Control"));
		}

		[TestMethod]
		public void SvgAndWebpResourcesReturnImageContentTypes()
		{
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Dashboard.Holidays.Add(new DashboardHolidayConfig
			{
				Id = "vector",
				Logo = MakeImage("memory:///logo.SVG", s_logo),
				HeaderImage = MakeImage("memory:///header.webp", s_header)
			});
			DashboardHolidaysController controller = CreateController(globalConfig);

			AssertFile(controller.GetHolidayLogo("vector"), s_logo, "image/svg+xml");
			AssertFile(controller.GetHolidayHeader("vector"), s_header, "image/webp");
		}

		[TestMethod]
		public void MissingImageReturnsNotFound()
		{
			AssertNotFound(CreateController().GetHolidayHeader("plain"));
		}

		[TestMethod]
		public void UnknownHolidayReturnsNotFound()
		{
			const string UnknownId = "zz-unknown-id";
			DashboardHolidaysController controller = CreateController();

			AssertNotFound(controller.GetHolidayLogo("nope"));
			AssertNotFoundMessageOmits(controller.GetHolidayLogo(UnknownId), UnknownId);
			AssertNotFoundMessageOmits(controller.GetHolidayHeader(UnknownId), UnknownId);
		}

		// NotFound(string, params object[]) wraps a LogEvent in a NotFoundObjectResult; LogEvent.Message is the text sent to the caller
		static void AssertNotFoundMessageOmits(ActionResult result, string callerInput)
		{
			AssertNotFound(result);
			NotFoundObjectResult notFound = (NotFoundObjectResult)result;
			LogEvent logEvent = (LogEvent)notFound.Value!;
			Assert.IsFalse(logEvent.Message.Contains(callerInput, StringComparison.OrdinalIgnoreCase), logEvent.Message);
		}

		[TestMethod]
		public void ClassRequiresAuthorize()
		{
			Type type = typeof(DashboardHolidaysController);
			Assert.IsTrue(type.GetCustomAttributes(typeof(AuthorizeAttribute), true).Length > 0);
			Assert.AreEqual(0, type.GetCustomAttributes(typeof(AllowAnonymousAttribute), true).Length);

			foreach (string name in new[] { nameof(DashboardHolidaysController.GetHolidayLogo), nameof(DashboardHolidaysController.GetHolidayHeader) })
			{
				MethodInfo method = type.GetMethod(name)!;
				Assert.AreEqual(0, method.GetCustomAttributes(typeof(AllowAnonymousAttribute), true).Length, name);
			}
		}
	}
}
