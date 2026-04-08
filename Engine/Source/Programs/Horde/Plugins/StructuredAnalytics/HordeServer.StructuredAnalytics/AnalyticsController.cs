// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Jobs;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;

namespace HordeServer.LicenseePromotionCandidate.Analytics
{
	/// <summary>
	/// Analytics Controller
	/// </summary>	
	[Authorize]
	[ApiController]
	public class AnalyticsController : HordeControllerBase
	{
		private readonly AnalyticsService _analyticsService;
		
		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="analyticsService">Analytics service to use in the controller.</param>
		public AnalyticsController(AnalyticsService analyticsService)
		{
			_analyticsService = analyticsService;
		}

		/// <summary>
		/// Gets the job summaries.
		/// </summary>
		/// <param name="count">The number of job summaries to retrieve.</param>
		/// <param name="cancellationToken">Cancellation token.</param>
		/// <returns>A list of job summaries.</returns>
		[HttpGet]
		[Route("/api/v1/buildhealth/analytics/jobsummary")]
		public async Task<ActionResult<List<JobSummaryTelemetry>>> GetJobSummariesAsync([FromQuery] int count = 100, CancellationToken cancellationToken = default)
		{
			return await _analyticsService.GetJobSummariesAsync(count, cancellationToken);
		}
	}
}
