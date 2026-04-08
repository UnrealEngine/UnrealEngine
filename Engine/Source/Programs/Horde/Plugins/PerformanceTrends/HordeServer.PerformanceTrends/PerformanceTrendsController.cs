// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Analytics.PerformanceTrends;
using EpicGames.Horde.Telemetry;
using HordeServer.PerformanceTrends.Responses;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;

namespace HordeServer.LicenseePromotionCandidate.PerformanceTrends
{
	/// <summary>
	/// Performance Trends Controller
	/// </summary>	
	[Authorize]
	[ApiController]
	public class PerformanceTrendsController : HordeControllerBase
	{
		private readonly IPerformanceTrendsService _performanceTrendsService;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="performanceTrendsService">Performance trend service to use in the controller.</param>
		public PerformanceTrendsController(IPerformanceTrendsService performanceTrendsService)
		{
			_performanceTrendsService = performanceTrendsService;
		}

		/// <summary>
		/// Gets performance metrics.
		/// </summary>
		/// <param name="count">The number of records to obtain.</param>
		/// <param name="type">The type of summary telemetry to obtain.</param>
		/// <param name="testProject">The test project to include in the results.</param>
		/// <param name="testIdentity">The test identity for the performance telemetry to include in the results.</param>
		/// <param name="testTypes">The test types for the performance telemetry to include in the results.</param>
		/// <param name="platforms">List of platforms to filter for.</param>
		/// <param name="streams">The streams to filter for.</param>
		/// <param name="startCommitIdOrdered">The ordered commit id to start the filter range with.</param>
		/// <param name="endCommitIdOrdered">The ordered commit id to end the filter range with.</param>
		/// <param name="cancellationToken">Cancellation token.</param>
		/// <returns>A list of metric entries.</returns>
		[HttpGet]
		[Route("/api/v1/buildhealth/performancetrends/metrics")]
		[ProducesResponseType(typeof(List<PerformanceTrendTelemetry>), StatusCodes.Status200OK)]
		public async Task<IActionResult> GetPerformanceMetricsAsync([FromQuery] string type, [FromQuery] int count = 100, [FromQuery] string? testProject = null, [FromQuery] string? testIdentity = null, [FromQuery] string[]? testTypes = null, [FromQuery] string[]? platforms = null, [FromQuery] string[]? streams = null, [FromQuery] int? startCommitIdOrdered = null, [FromQuery] int? endCommitIdOrdered = null, CancellationToken cancellationToken = default)
		{
			PerformanceTrendFilter filter = new PerformanceTrendFilter() { RecordCount = count };

			if (endCommitIdOrdered != null)
			{
				filter.MaxChangelist = endCommitIdOrdered;
			}

			if (startCommitIdOrdered != null)
			{
				filter.MinChangelist = startCommitIdOrdered;
			}

			if (!String.IsNullOrEmpty(testProject))
			{
				filter.TestProject = testProject;
			}

			if (!String.IsNullOrEmpty(testIdentity))
			{
				filter.TestIdentity = testIdentity;
			}

			if (testTypes != null && testTypes.Length > 0)
			{
				filter.TestTypes = testTypes;
			}

			if (streams != null && streams.Length > 0)
			{
				filter.ComputedStreams = streams;
			}

			if (platforms != null && platforms.Length > 0)
			{
				filter.Platforms = platforms;
			}

			List<PerformanceTrendTelemetry> telemetry = await _performanceTrendsService.GetPerformanceSummaryRecordsAsync(filter, type, cancellationToken);

			return Ok(telemetry.Cast<object>().ToList());
		}

		/// <summary>
		/// Gets all the known test projects across all summary table types.
		/// </summary>
		/// <param name="excludeOrphanedSummaryTypes">Whether to exclude results that have invalid summary types (and as a result would be orphaned).</param>
		/// <param name="cancellationToken">The token to use throughout.</param>
		/// <returns>Test projects and their possible summary table types.</returns>
		[HttpGet]
		[Route("/api/v1/buildhealth/performancetrends/testprojects")]
		public async Task<List<TestProjectResponse>> GetPerformanceTestProjectsAsync([FromQuery] bool excludeOrphanedSummaryTypes = true, CancellationToken cancellationToken = default)
		{
			List<PerformanceTrendTelemetry> telemetry = await _performanceTrendsService.GetPerformanceTrendTestProjectsAsync(excludeOrphanedSummaryTypes, cancellationToken);
			List<TestProjectResponse> response = new List<TestProjectResponse>(telemetry.Count);

			for (int i = 0; i < telemetry.Count; ++i)
			{
				response.Add(TestProjectResponse.CreateTestProjectResponse(telemetry[i]));
			}

			return response;
		}

		/// <summary>
		/// Gets the distinct platforms given the filter parameters.
		/// </summary>
		/// <param name="metricSummaryType">The summary metricSummaryType to obtain distinct platforms for.</param>
		/// <param name="testProject">The test project to filter for.</param>
		/// <param name="testIdentity">The test identity to filter for.</param>
		/// <param name="testTypes">The test types to filter for.</param>
		/// <param name="streams">The streams to filter for.</param>
		/// <param name="cancellationToken">The cancellation token to use throughout.</param>
		/// <returns>A list of all the distinct platforms for a summary metricSummaryType, given the filter criteria.</returns>
		[HttpGet]
		[Route("/api/v1/buildhealth/performancetrends/platforms")]
		public async Task<ActionResult<List<TestProjectPlatformResponse>>> GetPlatformsAsync([FromQuery] string metricSummaryType, [FromQuery] string? testProject = null, [FromQuery] string? testIdentity = null, [FromQuery] string[]? testTypes = null, [FromQuery] string[]? streams = null, CancellationToken cancellationToken = default)
		{
			if (String.IsNullOrEmpty(metricSummaryType))
			{
				return BadRequest("Insufficient required parameters: metricSummaryType");
			}

			PerformanceTrendFilter filter = new PerformanceTrendFilter();

			filter.SummaryName = metricSummaryType;

			if (!String.IsNullOrEmpty(testProject))
			{
				filter.TestProject = testProject;
			}

			if (!String.IsNullOrEmpty(testIdentity))
			{
				filter.TestIdentity = testIdentity;
			}

			if (testTypes != null && testTypes.Length > 0)
			{
				filter.TestTypes = testTypes;
			}

			if (streams != null && streams.Length > 0)
			{
				filter.ComputedStreams = streams;
			}

			List<PerformanceTrendTelemetry> distinctPlatforms = await _performanceTrendsService.GetPerformanceSummaryPlatformsAsync(filter, cancellationToken);

			// Group platforms by stream and test type to return compressed responses
			List<TestProjectPlatformResponse> groupedByStreamAndTestType = distinctPlatforms
				.GroupBy(p => new { p.ComputedStream, p.GauntletSubTest })
				.Select(g => new TestProjectPlatformResponse(
					filter.SummaryName,
					filter.TestProject,
					filter.TestIdentity,
					g.Key.GauntletSubTest,
					g.Key.ComputedStream,
					g.Select(p => p.Platform).Where(p => p != null).Cast<string>().ToArray()))
				.ToList();

			return groupedByStreamAndTestType;
		}

		/// <summary>
		/// Gets the distinct commits given the filter parameters.
		/// </summary>
		/// <param name="metricSummaryType">The summary metricSummaryType to obtain distinct commits for.</param>
		/// <param name="testProject">The test project to filter for.</param>
		/// <param name="testIdentity">The test identity to filter for.</param>
		/// <param name="testTypes">The test types to filter for.</param>
		/// <param name="streams">The streams to filter for.</param>
		/// <param name="platforms">The platforms to filter for.</param>
		/// <param name="cancellationToken">The cancellation token to use throughout.</param>
		/// <returns>An ascending ordered list of all the distinct commits for a summary metricSummaryType, given the filter criteria and where the commit id is not <see cref="HordeContextTelemetryRecord.InvalidCommitId"/>.</returns>
		[HttpGet]
		[Route("/api/v1/buildhealth/performancetrends/commits")]
		public async Task<ActionResult<List<TestProjectCommitResponse>>> GetCommitsAsync([FromQuery] string metricSummaryType, [FromQuery] string? testProject = null, [FromQuery] string? testIdentity = null, [FromQuery] string[]? testTypes = null, [FromQuery] string[]? streams = null, [FromQuery] string[]? platforms = null, CancellationToken cancellationToken = default)
		{
			if (String.IsNullOrEmpty(metricSummaryType))
			{
				return BadRequest("Insufficient required parameters: metricSummaryType");
			}

			PerformanceTrendFilter filter = new PerformanceTrendFilter();

			filter.SummaryName = metricSummaryType;

			if (!String.IsNullOrEmpty(testProject))
			{
				filter.TestProject = testProject;
			}

			if (!String.IsNullOrEmpty(testIdentity))
			{
				filter.TestIdentity = testIdentity;
			}

			if (testTypes != null && testTypes.Length > 0)
			{
				filter.TestTypes = testTypes;
			}

			if (streams != null && streams.Length > 0)
			{
				filter.ComputedStreams = streams;
			}

			if (platforms != null && platforms.Length > 0)
			{
				filter.Platforms = platforms;
			}

			List<PerformanceTrendTelemetry> distinctCommits = await _performanceTrendsService.GetPerformanceSummaryCommitsAsync(filter, cancellationToken);

			// Group commits by stream and test type to return compressed responses
			List<TestProjectCommitResponse> groupedByStreamAndTestType = distinctCommits
				.GroupBy(c => new { c.ComputedStream, c.GauntletSubTest })
				.Select(g => new TestProjectCommitResponse(
					filter.SummaryName,
					filter.TestProject,
					filter.TestIdentity,
					g.Key.GauntletSubTest,
					g.Key.ComputedStream,
					g.Select(c => c.CommitIdOrdered ?? HordeContextTelemetryRecord.InvalidCommitId).Where(c => c != HordeContextTelemetryRecord.InvalidCommitId).OrderBy(id => id).ToArray()))
				.ToList();

			return groupedByStreamAndTestType;
		}

		/// <summary>
		/// Gets the types of performance trends available.
		/// </summary>
		/// <returns>A list of all the performance trend types that this server supports.</returns>
		[HttpGet]
		[Route("/api/v1/buildhealth/performancetrends/types")]
		public ActionResult<List<string>> GetPerformanceTrendTypes()
		{
			return _performanceTrendsService.GetPerformanceTrendTypes();
		}
	}
}