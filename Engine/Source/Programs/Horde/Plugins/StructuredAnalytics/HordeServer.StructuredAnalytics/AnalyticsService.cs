// Copyright Epic Games, Inc. All Rights Reserved.

using System.Data;
using System.Data.Common;
using System.Data.Odbc;
using Dapper;
using EpicGames.Analytics.Generated;
using HordeServer.Agents;
using HordeServer.Agents.Leases;
using HordeServer.Issues;
using HordeServer.Jobs;
using HordeServer.VersionControl.Perforce;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace HordeServer.Analytics
{
	/// <summary>
	/// Service responsible for obtaining analytics data.
	/// </summary>
	public sealed class AnalyticsService : AbstractAnalyticsService<StructuredAnalyticsConfig>
	{
		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="config">Configuration object that instruments the service.</param>
		/// <param name="serviceProvider">Service provider to use in obtaining token provider.</param>
		/// <param name="tableNameFormatter">The table name formatter to apply.</param>
		/// <param name="logger">Logger.</param>
		/// <remarks>TokenProvider is optional, so it must be obtained through the service provider.</remarks>
		public AnalyticsService(IOptionsMonitor<StructuredAnalyticsConfig> config, IServiceProvider serviceProvider, ITableNameFormatter tableNameFormatter, ILogger<AnalyticsService> logger) : base(config, serviceProvider, tableNameFormatter, logger)
		{
			TypeHandlers.RegisterTypeHandlers();
			ColumnHandlers.RegisterDapperColumnMapping<JobSummaryTelemetry>();
			ColumnHandlers.RegisterDapperColumnMapping<JobLabelTelemetry>();
			ColumnHandlers.RegisterDapperColumnMapping<JobLabelSummaryTelemetry>();
			ColumnHandlers.RegisterDapperColumnMapping<JobStepRefTelemetry>();
			ColumnHandlers.RegisterDapperColumnMapping<CommitTelemetry>();
			ColumnHandlers.RegisterDapperColumnMapping<IssueTelemetry>();
			ColumnHandlers.RegisterDapperColumnMapping<IssueSpanTelemetry>();
			ColumnHandlers.RegisterDapperColumnMapping<LeaseCompleteTelemetry>();
			ColumnHandlers.RegisterDapperColumnMapping<AgentTelemetry>();
		}

		#region -- Public API --

		/// <summary>
		/// Obtains the job summaries.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of job summaries.</returns>
		public async Task<List<JobSummaryTelemetry>> GetJobSummariesAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			WhereClauseResult whereClause = filter.BuildWhereClause(
				HordeServer_Jobs_JobSummaryTelemetryGen.StreamId,
				HordeServer_Jobs_JobSummaryTelemetryGen.CreateTimeUtc,
				HordeServer_Jobs_JobSummaryTelemetryGen.SchemaVersion);

			List<JobSummaryTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					string sql = $@"
						SELECT
							{HordeServer_Jobs_JobSummaryTelemetryGen.EventName},
							{HordeServer_Jobs_JobSummaryTelemetryGen.SchemaVersion},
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
							{HordeServer_Jobs_JobSummaryTelemetryGen.StepPassCount},
							{HordeServer_Jobs_JobSummaryTelemetryGen.StepTotalCount},
							{HordeServer_Jobs_JobSummaryTelemetryGen.IsPreflight}
						FROM {TableNameFormatter.FormatTableName(HordeServer_Jobs_JobSummaryTelemetryGen.SchemaName, HordeServer_Jobs_JobSummaryTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_Jobs_JobSummaryTelemetryGen.CreateTimeUtc} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<JobSummaryTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		/// <summary>
		/// Obtains the commit telemetry records.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of commit telemetry records.</returns>
		public async Task<List<CommitTelemetry>> GetCommitsAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			WhereClauseResult whereClause = filter.BuildWhereClause(
				HordeServer_VersionControl_Perforce_CommitTelemetryGen.StreamId,
				HordeServer_VersionControl_Perforce_CommitTelemetryGen.SubmittedAt,
				HordeServer_VersionControl_Perforce_CommitTelemetryGen.SchemaVersion);

			List<CommitTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					string sql = $@"
						SELECT
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.EventName},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.SchemaVersion},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.SubmittedBy},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.StreamId},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.Change},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.OriginalChange},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.SubmittedAt},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.ExternalIssueKey},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.RobomergeAuthorTag},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.RobomergeSourceTag},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.RobomergeOwnerTag},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.RobomergeBotTag},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.ReviewTag},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.PreflightTag},
							{HordeServer_VersionControl_Perforce_CommitTelemetryGen.Virtualized}
						FROM {TableNameFormatter.FormatTableName(HordeServer_VersionControl_Perforce_CommitTelemetryGen.SchemaName, HordeServer_VersionControl_Perforce_CommitTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_VersionControl_Perforce_CommitTelemetryGen.SubmittedAt} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<CommitTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		/// <summary>
		/// Obtains the issue telemetry records.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of issue telemetry records.</returns>
		public async Task<List<IssueTelemetry>> GetIssuesAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			// Issues don't have a stream_id column directly - use a date-only filter
			WhereClauseBuilder builder = new WhereClauseBuilder();
			builder.AndIfNotNull(filter.MinDate, HordeServer_Issues_IssueTelemetryGen.CreatedAt, ">=", OdbcType.DateTime);
			builder.AndIfNotNull(filter.MaxDate, HordeServer_Issues_IssueTelemetryGen.CreatedAt, "<=", OdbcType.DateTime);
			builder.AndIfNotNull(filter.MinSchemaVersion, HordeServer_Issues_IssueTelemetryGen.SchemaVersion, ">=", OdbcType.Int);
			WhereClauseResult whereClause = builder.Build();

			List<IssueTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					string sql = $@"
						SELECT
							{HordeServer_Issues_IssueTelemetryGen.EventName},
							{HordeServer_Issues_IssueTelemetryGen.SchemaVersion},
							{HordeServer_Issues_IssueTelemetryGen.Context},
							{HordeServer_Issues_IssueTelemetryGen.Id},
							{HordeServer_Issues_IssueTelemetryGen.AcknowledgedAt},
							{HordeServer_Issues_IssueTelemetryGen.CreatedAt},
							{HordeServer_Issues_IssueTelemetryGen.OwnerId},
							{HordeServer_Issues_IssueTelemetryGen.ExternalIssueKey},
							{HordeServer_Issues_IssueTelemetryGen.FixChange},
							{HordeServer_Issues_IssueTelemetryGen.FixedSystemic},
							{HordeServer_Issues_IssueTelemetryGen.RootChange},
							{HordeServer_Issues_IssueTelemetryGen.LastSeenAt},
							{HordeServer_Issues_IssueTelemetryGen.NominatedAt},
							{HordeServer_Issues_IssueTelemetryGen.NominatedById},
							{HordeServer_Issues_IssueTelemetryGen.ResolvedAt},
							{HordeServer_Issues_IssueTelemetryGen.ResolvedById},
							{HordeServer_Issues_IssueTelemetryGen.Severity},
							{HordeServer_Issues_IssueTelemetryGen.Summary},
							{HordeServer_Issues_IssueTelemetryGen.VerifiedAt},
							{HordeServer_Issues_IssueTelemetryGen.DuplicateIssueId},
							{HordeServer_Issues_IssueTelemetryGen.RootCauseOwnerId},
							{HordeServer_Issues_IssueTelemetryGen.RootCauseCategory},
							{HordeServer_Issues_IssueTelemetryGen.RootCauseSummary}
						FROM {TableNameFormatter.FormatTableName(HordeServer_Issues_IssueTelemetryGen.SchemaName, HordeServer_Issues_IssueTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_Issues_IssueTelemetryGen.CreatedAt} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<IssueTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		/// <summary>
		/// Obtains the issue span telemetry records.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of issue span telemetry records.</returns>
		public async Task<List<IssueSpanTelemetry>> GetIssueSpansAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			WhereClauseResult whereClause = filter.BuildWhereClause(
				HordeServer_Issues_IssueSpanTelemetryGen.StreamId,
				dateColumn: null,
				HordeServer_Issues_IssueSpanTelemetryGen.SchemaVersion);

			List<IssueSpanTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					string sql = $@"
						SELECT
							{HordeServer_Issues_IssueSpanTelemetryGen.EventName},
							{HordeServer_Issues_IssueSpanTelemetryGen.SchemaVersion},
							{HordeServer_Issues_IssueSpanTelemetryGen.Id},
							{HordeServer_Issues_IssueSpanTelemetryGen.IssueId},
							{HordeServer_Issues_IssueSpanTelemetryGen.Fingerprint},
							{HordeServer_Issues_IssueSpanTelemetryGen.FirstFailure},
							{HordeServer_Issues_IssueSpanTelemetryGen.LastFailure},
							{HordeServer_Issues_IssueSpanTelemetryGen.StreamId},
							{HordeServer_Issues_IssueSpanTelemetryGen.StreamName},
							{HordeServer_Issues_IssueSpanTelemetryGen.TemplateRefId}
						FROM {TableNameFormatter.FormatTableName(HordeServer_Issues_IssueSpanTelemetryGen.SchemaName, HordeServer_Issues_IssueSpanTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_Issues_IssueSpanTelemetryGen.IssueId} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<IssueSpanTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		/// <summary>
		/// Obtains the job label telemetry records.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of job label telemetry records.</returns>
		public async Task<List<JobLabelTelemetry>> GetJobLabelsAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			WhereClauseResult whereClause = filter.BuildWhereClause(
				HordeServer_Jobs_JobLabelTelemetryGen.StreamId,
				dateColumn: null,
				HordeServer_Jobs_JobLabelTelemetryGen.SchemaVersion);

			List<JobLabelTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					string sql = $@"
						SELECT
							{HordeServer_Jobs_JobLabelTelemetryGen.EventName},
							{HordeServer_Jobs_JobLabelTelemetryGen.SchemaVersion},
							{HordeServer_Jobs_JobLabelTelemetryGen.JobId},
							{HordeServer_Jobs_JobLabelTelemetryGen.GraphContentHash},
							{HordeServer_Jobs_JobLabelTelemetryGen.TemplateId},
							{HordeServer_Jobs_JobLabelTelemetryGen.StreamId},
							{HordeServer_Jobs_JobLabelTelemetryGen.CommitId},
							{HordeServer_Jobs_JobLabelTelemetryGen.Category},
							{HordeServer_Jobs_JobLabelTelemetryGen.Label},
							{HordeServer_Jobs_JobLabelTelemetryGen.Outcome},
							{HordeServer_Jobs_JobLabelTelemetryGen.State}
						FROM {TableNameFormatter.FormatTableName(HordeServer_Jobs_JobLabelTelemetryGen.SchemaName, HordeServer_Jobs_JobLabelTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_Jobs_JobLabelTelemetryGen.JobId} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<JobLabelTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		/// <summary>
		/// Obtains the job label summary telemetry records.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of job label summary telemetry records.</returns>
		public async Task<List<JobLabelSummaryTelemetry>> GetJobLabelSummariesAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			WhereClauseResult whereClause = filter.BuildWhereClause(
				HordeServer_Jobs_JobLabelSummaryTelemetryGen.StreamId,
				dateColumn: null,
				HordeServer_Jobs_JobLabelSummaryTelemetryGen.SchemaVersion);

			List<JobLabelSummaryTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					// Note: Array columns (SuccessfulLabels, WarningLabels, etc.) may require special handling
					string sql = $@"
						SELECT
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.EventName},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.SchemaVersion},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.JobId},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.GraphContentHash},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.TemplateId},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.StreamId},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.CommitId},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.SuccessfulLabels},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.WarningLabels},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.FailedLabels},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.SuccessfulCategories},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.WarningCategories},
							{HordeServer_Jobs_JobLabelSummaryTelemetryGen.FailedCategories}
						FROM {TableNameFormatter.FormatTableName(HordeServer_Jobs_JobLabelSummaryTelemetryGen.SchemaName, HordeServer_Jobs_JobLabelSummaryTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_Jobs_JobLabelSummaryTelemetryGen.JobId} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<JobLabelSummaryTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		/// <summary>
		/// Obtains the job step ref telemetry records.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of job step ref telemetry records.</returns>
		public async Task<List<JobStepRefTelemetry>> GetJobStepRefsAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			WhereClauseResult whereClause = filter.BuildWhereClause(
				HordeServer_Jobs_JobStepRefTelemetryGen.StreamId,
				HordeServer_Jobs_JobStepRefTelemetryGen.StartTime,
				HordeServer_Jobs_JobStepRefTelemetryGen.SchemaVersion);

			List<JobStepRefTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					string sql = $@"
						SELECT
							{HordeServer_Jobs_JobStepRefTelemetryGen.EventName},
							{HordeServer_Jobs_JobStepRefTelemetryGen.SchemaVersion},
							{HordeServer_Jobs_JobStepRefTelemetryGen.Id},
							{HordeServer_Jobs_JobStepRefTelemetryGen.JobId},
							{HordeServer_Jobs_JobStepRefTelemetryGen.BatchId},
							{HordeServer_Jobs_JobStepRefTelemetryGen.StepId},
							{HordeServer_Jobs_JobStepRefTelemetryGen.BatchInitTime},
							{HordeServer_Jobs_JobStepRefTelemetryGen.BatchWaitTime},
							{HordeServer_Jobs_JobStepRefTelemetryGen.Change},
							{HordeServer_Jobs_JobStepRefTelemetryGen.JobName},
							{HordeServer_Jobs_JobStepRefTelemetryGen.FinishTime},
							{HordeServer_Jobs_JobStepRefTelemetryGen.JobStartTime},
							{HordeServer_Jobs_JobStepRefTelemetryGen.StepName},
							{HordeServer_Jobs_JobStepRefTelemetryGen.State},
							{HordeServer_Jobs_JobStepRefTelemetryGen.Outcome},
							{HordeServer_Jobs_JobStepRefTelemetryGen.PoolId},
							{HordeServer_Jobs_JobStepRefTelemetryGen.StartTime},
							{HordeServer_Jobs_JobStepRefTelemetryGen.StreamId},
							{HordeServer_Jobs_JobStepRefTelemetryGen.TemplateId},
							{HordeServer_Jobs_JobStepRefTelemetryGen.AgentId},
							{HordeServer_Jobs_JobStepRefTelemetryGen.UpdateIssues},
							{HordeServer_Jobs_JobStepRefTelemetryGen.Duration},
							{HordeServer_Jobs_JobStepRefTelemetryGen.Message},
							{HordeServer_Jobs_JobStepRefTelemetryGen.MessageSeverity}
						FROM {TableNameFormatter.FormatTableName(HordeServer_Jobs_JobStepRefTelemetryGen.SchemaName, HordeServer_Jobs_JobStepRefTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_Jobs_JobStepRefTelemetryGen.StartTime} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<JobStepRefTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		/// <summary>
		/// Obtains the lease complete telemetry records.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of lease complete telemetry records.</returns>
		public async Task<List<LeaseCompleteTelemetry>> GetLeaseCompletesAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			// Leases can optionally be filtered by stream
			WhereClauseBuilder builder = new WhereClauseBuilder();
			if (filter.StreamIds != null && filter.StreamIds.Length > 0)
			{
				builder.BeginGroupAnd();
				for (int i = 0; i < filter.StreamIds.Length; ++i)
				{
					builder.Or(HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.StreamId, "=", filter.StreamIds[i].ToString(), OdbcType.VarChar);
				}
				builder.EndGroup();
			}
			builder.AndIfNotNull(filter.MinDate, HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.StartTimeUtc, ">=", OdbcType.DateTime);
			builder.AndIfNotNull(filter.MaxDate, HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.FinishTimeUtc, "<=", OdbcType.DateTime);
			builder.AndIfNotNull(filter.MinSchemaVersion, HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.SchemaVersion, ">=", OdbcType.Int);
			WhereClauseResult whereClause = builder.Build();

			List<LeaseCompleteTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					string sql = $@"
						SELECT
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.EventName},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.SchemaVersion},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.LeaseId},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.ParentId},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.Name},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.AgentId},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.SessionId},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.StreamId},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.PoolId},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.LogId},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.StartTimeUtc},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.FinishTimeUtc},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.DurationSecs},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.Outcome},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.OutcomeReason},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.SetupTimeSecs},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.TeardownTimeSecs},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.CpuCount},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.GlobalCpuUtilization},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.CpuUserTimeSecs},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.CpuSystemTimeSecs},
							{HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.CpuIdleTimeSecs}
						FROM {TableNameFormatter.FormatTableName(HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.SchemaName, HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_Agents_Leases_LeaseCompleteTelemetryGen.StartTimeUtc} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<LeaseCompleteTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		/// <summary>
		/// Obtains the agent telemetry records.
		/// </summary>
		/// <param name="filter">The filter to apply to the query.</param>
		/// <param name="cancellationToken">The cancellation token.</param>
		/// <returns>The list of agent telemetry records.</returns>
		public async Task<List<AgentTelemetry>> GetAgentTelemetryAsync(StructuredAnalyticsFilter filter, CancellationToken cancellationToken)
		{
			string? connStr = await GetConnectionStringAsync();
			if (String.IsNullOrEmpty(connStr))
			{
				Logger?.LogWarning("Unable to obtain a valid connection string for the data source connection.");
				return [];
			}

			// Agent telemetry doesn't have stream filtering - use date-only filter
			WhereClauseBuilder builder = new WhereClauseBuilder();
			builder.AndIfNotNull(filter.MinSchemaVersion, HordeServer_Agents_AgentTelemetryGen.SchemaVersion, ">=", OdbcType.Int);
			WhereClauseResult whereClause = builder.Build();

			List<AgentTelemetry> results = [];
			using (OdbcConnection dbConnection = new OdbcConnection(connStr))
			{
				await dbConnection.OpenAsync(cancellationToken);

				using (OdbcCommand cmd = dbConnection.CreateCommand())
				{
					whereClause.ApplyTo(cmd);

					string sql = $@"
						SELECT
							{HordeServer_Agents_AgentTelemetryGen.EventName},
							{HordeServer_Agents_AgentTelemetryGen.SchemaVersion},
							{HordeServer_Agents_AgentTelemetryGen.AgentId},
							{HordeServer_Agents_AgentTelemetryGen.UserCpu},
							{HordeServer_Agents_AgentTelemetryGen.IdleCpu},
							{HordeServer_Agents_AgentTelemetryGen.SystemCpu},
							{HordeServer_Agents_AgentTelemetryGen.FreeRamMb},
							{HordeServer_Agents_AgentTelemetryGen.UsedRamMb},
							{HordeServer_Agents_AgentTelemetryGen.TotalRamMb},
							{HordeServer_Agents_AgentTelemetryGen.WorkingFreeDiskMb},
							{HordeServer_Agents_AgentTelemetryGen.WorkingTotalDiskMb},
							{HordeServer_Agents_AgentTelemetryGen.SystemFreeDiskMb},
							{HordeServer_Agents_AgentTelemetryGen.SystemTotalDiskMb}
						FROM {TableNameFormatter.FormatTableName(HordeServer_Agents_AgentTelemetryGen.SchemaName, HordeServer_Agents_AgentTelemetryGen.TableName)}
						{whereClause.Clause}
						ORDER BY {HordeServer_Agents_AgentTelemetryGen.AgentId} DESC
						LIMIT {filter.RecordCount}";

#pragma warning disable CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandText = sql;
#pragma warning restore CA2100 // Review SQL queries for security vulnerabilities
					cmd.CommandType = CommandType.Text;

					using (DbDataReader reader = await cmd.ExecuteReaderAsync(cancellationToken))
					{
						results = reader.Parse<AgentTelemetry>().AsList();
						await reader.CloseAsync();
					}
				}
			}

			return results;
		}

		#endregion -- Public API --
	}
}
