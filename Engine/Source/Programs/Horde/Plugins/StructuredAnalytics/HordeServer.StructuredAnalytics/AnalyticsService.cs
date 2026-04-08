// Copyright Epic Games, Inc. All Rights Reserved.

using System.Data.Odbc;
using Dapper;
using EpicGames.Analytics.Generated;
using HordeServer.Analytics;
using HordeServer.Jobs;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace HordeServer.LicenseePromotionCandidate.Analytics
{
	/// <summary>
	/// Service responsible for obtaining analytics data.
	/// </summary>
	public sealed class AnalyticsService : AbstractAnalyticsService<StructuredAnalyticsConfig>
	{
		private const int JOB_SUMMARIES_MAX = 1000;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="config">Configuration object that instruments the service.</param>
		/// <param name="serviceProvider">Service provider to use in obtaining token provider.</param>
		/// <param name="logger">Logger.</param>
		/// <remarks>TokenProvider is optional, so it must be obtained through the service provider.</remarks>
		public AnalyticsService(IOptionsMonitor<StructuredAnalyticsConfig> config, IServiceProvider serviceProvider, ILogger<AnalyticsService> logger) : base(config, serviceProvider, logger)
		{
			TypeHandlers.RegisterTypeHandlers();
			ColumnHandlers.RegisterDapperColumnMapping<JobSummaryTelemetry>();
		}

		#region -- Public API --

		/// <summary>
		/// Obtains the job summaries
		/// </summary>
		/// <param name="recordCount">The number of records to obtain.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of job summaries.</returns>
		public async Task<List<JobSummaryTelemetry>> GetJobSummariesAsync(int recordCount, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			int limit = Math.Clamp(recordCount, 1, JOB_SUMMARIES_MAX);
			IEnumerable<JobSummaryTelemetry> jobSummaries = new List<JobSummaryTelemetry>(limit);
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);
				string sql = $@"
					SELECT 
						{HordeServer_Jobs_JobSummaryTelemetryGen.EventName},
						{HordeServer_Jobs_JobSummaryTelemetryGen.StreamId},
						{HordeServer_Jobs_JobSummaryTelemetryGen.TemplateId},
						{HordeServer_Jobs_JobSummaryTelemetryGen.JobId},
						{HordeServer_Jobs_JobSummaryTelemetryGen.CommitId},
						{HordeServer_Jobs_JobSummaryTelemetryGen.CodeCommitId},
						{HordeServer_Jobs_JobSummaryTelemetryGen.CreateTimeUtc},
						{HordeServer_Jobs_JobSummaryTelemetryGen.FinishTimeUtc},
						{HordeServer_Jobs_JobSummaryTelemetryGen.JobWallTime},
						{HordeServer_Jobs_JobSummaryTelemetryGen.JobStepsTotalTime},
						{HordeServer_Jobs_JobSummaryTelemetryGen.PassRatio},
						{HordeServer_Jobs_JobSummaryTelemetryGen.PassWithWarningRatio},
						{HordeServer_Jobs_JobSummaryTelemetryGen.FailureRatio},
						{HordeServer_Jobs_JobSummaryTelemetryGen.WarningRatio},
						{HordeServer_Jobs_JobSummaryTelemetryGen.StepWarningCount},
						{HordeServer_Jobs_JobSummaryTelemetryGen.StepFailureCount},
						{HordeServer_Jobs_JobSummaryTelemetryGen.StepPassCount}
					FROM {HordeServer_Jobs_JobSummaryTelemetryGen.TableName}
					ORDER BY {HordeServer_Jobs_JobSummaryTelemetryGen.PassRatio} DESC
					LIMIT {limit}";

				jobSummaries = await dbConnection.QueryAsync<JobSummaryTelemetry>(new CommandDefinition(sql, cancellationToken: cancellationToken));
			}

			return jobSummaries.ToList();
		}

		#endregion -- Public API --
	}
}
