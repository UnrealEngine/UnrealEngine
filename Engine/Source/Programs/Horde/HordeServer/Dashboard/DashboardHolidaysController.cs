// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using HordeServer.Configuration;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.StaticFiles;
using Microsoft.Extensions.Options;

namespace HordeServer.Dashboard
{
	/// <summary>
	/// Serves the images for holiday events configured on the dashboard
	/// </summary>
	[ApiController]
	[Authorize]
	[Route("[controller]")]
	public class DashboardHolidaysController : HordeControllerBase
	{
		static readonly FileExtensionContentTypeProvider s_contentTypeProvider = new FileExtensionContentTypeProvider();

		readonly IOptionsSnapshot<GlobalConfig> _globalConfig;

		/// <summary>
		/// Constructor
		/// </summary>
		public DashboardHolidaysController(IOptionsSnapshot<GlobalConfig> globalConfig)
		{
			_globalConfig = globalConfig;
		}

		/// <summary>
		/// Get the logo image for a holiday event
		/// </summary>
		/// <param name="holidayId">Id of the holiday event</param>
		/// <param name="darkTheme">Whether to prefer the dark theme logo, if one is configured</param>
		/// <returns>The image bytes</returns>
		[HttpGet]
		[Route("/api/v1/dashboard/holidays/{holidayId}/logo")]
		public ActionResult GetHolidayLogo(string holidayId, [FromQuery] bool darkTheme = false)
		{
			DashboardHolidayConfig? holiday = FindHoliday(holidayId);
			if (holiday == null)
			{
				return NotFound("Unknown holiday");
			}

			// An unusable dark logo (no path or no data) falls back to the light logo, not to a 404
			ConfigResource? logo = darkTheme && DashboardHolidayConfig.HasImageData(holiday.LogoDarkTheme) ? holiday.LogoDarkTheme : holiday.Logo;
			return CreateImageResult(logo);
		}

		/// <summary>
		/// Get the header image for a holiday event
		/// </summary>
		/// <param name="holidayId">Id of the holiday event</param>
		/// <returns>The image bytes</returns>
		[HttpGet]
		[Route("/api/v1/dashboard/holidays/{holidayId}/header")]
		public ActionResult GetHolidayHeader(string holidayId)
		{
			DashboardHolidayConfig? holiday = FindHoliday(holidayId);
			if (holiday == null)
			{
				return NotFound("Unknown holiday");
			}

			return CreateImageResult(holiday.HeaderImage);
		}

		DashboardHolidayConfig? FindHoliday(string holidayId)
		{
			return _globalConfig.Value.Dashboard.Holidays.FirstOrDefault(x => String.Equals(x.Id, holidayId, StringComparison.OrdinalIgnoreCase));
		}

		ActionResult CreateImageResult(ConfigResource? resource)
		{
			if (!DashboardHolidayConfig.HasImageData(resource))
			{
				return NotFound("Missing holiday image data");
			}

			string? contentType;
			if (!s_contentTypeProvider.TryGetContentType(resource.Path!, out contentType))
			{
				contentType = "application/octet-stream";
			}

			// The images come from config and may be SVG, so stop the browser from sniffing a different type and
			// from running script if the URL is opened directly
			Response.Headers["X-Content-Type-Options"] = "nosniff";
			Response.Headers["Content-Security-Policy"] = "default-src 'none'; style-src 'unsafe-inline'; sandbox";

			// Images change only on a config update, so let the browser reuse them briefly; private because the endpoints require auth
			Response.Headers["Cache-Control"] = "private, max-age=300";

			return new FileContentResult(resource.Data.ToArray(), contentType);
		}
	}
}
