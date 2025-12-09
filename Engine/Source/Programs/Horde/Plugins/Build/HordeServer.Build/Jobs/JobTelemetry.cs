// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel.DataAnnotations.Schema;
using EpicGames.Analytics.Telemetry;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Telemetry;
using HordeServer.Telemetry;

namespace HordeServer.Jobs
{
	/// <summary>
	/// Record used for Job Summary telemetry. Models a <see cref="IJob"/>.
	/// </summary>
	[AnalyticsTableGen]
	[Table("ingest.horde.state_job_summary")]
	public record JobSummaryTelemetry
	{
		/// <summary>
		/// The telemetry event name.
		/// </summary>
		[Column("event_name")]
		public string EventName { get; init; }

		/// <summary>
		/// The schema version of the telemetry.
		/// </summary>
		[Column("schema_version")]
		public int SchemaVersion { get; init; }

		/// <summary>
		/// The job Id.
		/// </summary>
		[Column("job_id")]
		public JobId JobId { get; init; }

		/// <summary>
		/// The template of the job.
		/// </summary>
		[Column("template_id")]
		public TemplateId TemplateId { get; init; }

		/// <summary>
		/// The stream of the job.
		/// </summary>
		[Column("stream_id")]
		public StreamId StreamId { get; init; }

		/// <summary>
		/// The commit of the job. <see cref="IJob.CommitId"/>.
		/// </summary>
		[Column("commit_id")]
		public string CommitId { get; init; }

		/// <summary>
		/// The code commit of the job. <see cref="IJob.CodeCommitId"/>.
		/// </summary>
		[Column("code_commit_id")]
		public string CodeCommitId { get; init; }

		/// <summary>
		/// The created time of the job.
		/// </summary>
		[Column("create_time_utc")]
		public DateTime CreateTimeUtc { get; init; }

		/// <summary>
		/// The finish time of the job.
		/// </summary>
		[Column("finish_time_utc")]
		public DateTime FinishTimeUtc { get; init; }

		/// <summary>
		/// The summed duration of all steps.
		/// </summary>
		[Column("job_steps_total_time")]
		public float JobStepsTotalTime { get; init; }

		/// <summary>
		/// The wall time of the job, in seconds.
		/// </summary>
		[Column("job_wall_time")]
		public float JobWallTime { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.PassRatio"/>.
		/// </summary>
		[Column("pass_ratio")]
		public float PassRatio { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.PassWithWarningRatio"/>.
		/// </summary>
		[Column("pass_with_warning_ratio")]
		public float PassWithWarningRatio { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.WarningRatio"/>.
		/// </summary>
		[Column("warning_ratio")]
		public float WarningRatio { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.FailureRatio"/>.
		/// </summary>
		[Column("failure_ratio")]
		public float FailureRatio { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.StepPassCount"/>.
		/// </summary>
		[Column("step_pass_count")]
		public int StepPassCount { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.StepWarningCount"/>.
		/// </summary>
		[Column("step_warning_count")]
		public int StepWarningCount { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.StepFailureCount"/>.
		/// </summary>
		[Column("step_failure_count")]
		public int StepFailureCount { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.StepTotalCount"/>.
		/// </summary>
		[Column("step_total_count")]
		public int StepTotalCount { get; init; }

		/// <summary>
		/// Whether the job was a preflight or not.
		/// </summary>
		[Column("is_preflight")]
		public bool IsPreflight { get; init; }

		/// <summary>
		/// Default event name for the JobSummaryTelemetry.
		/// </summary>
		public const string DefaultEventName = "State.JobSummary";

		/// <summary>
		/// Current schema version.
		/// </summary>
		public static readonly int CurrentSchemaVersion = 2;

		/// <summary>
		/// Constructs a JobSummary Telemetry event.
		/// </summary>
		/// <param name="job">The job to base this telemetry event on.</param>
		/// <param name="finishTimeUtc">The completion time of this job.</param>
		public JobSummaryTelemetry(IJob job, DateTime finishTimeUtc)
		{
			EventName = DefaultEventName;
			SchemaVersion = CurrentSchemaVersion;
			JobId = job.Id;
			TemplateId = job.TemplateId;
			StreamId = job.StreamId;
			CommitId = job.CommitId?.Name ?? "0";
			CodeCommitId = job.CodeCommitId?.Name ?? "0";
			CreateTimeUtc = job.CreateTimeUtc;
			FinishTimeUtc = finishTimeUtc;
			JobWallTime = (float)(FinishTimeUtc - CreateTimeUtc).TotalSeconds;
			IsPreflight = job.PreflightCommitId != null;

			JobStepsCompletionInfo jobStepsCompletionInfo = job.GetStepCompletionInfo();

			StepTotalCount = jobStepsCompletionInfo.StepTotalCount;
			StepPassCount = jobStepsCompletionInfo.StepPassCount;
			StepWarningCount = jobStepsCompletionInfo.StepWarningCount;
			StepFailureCount = jobStepsCompletionInfo.StepFailureCount;
			JobStepsTotalTime = jobStepsCompletionInfo.JobStepsTotalTime;
			PassRatio = jobStepsCompletionInfo.PassRatio;
			PassWithWarningRatio = jobStepsCompletionInfo.PassWithWarningRatio;
			WarningRatio = jobStepsCompletionInfo.WarningRatio;
			FailureRatio = jobStepsCompletionInfo.FailureRatio;
		}

		/// <summary>
		/// Default constructor for an empty telemetry object,
		/// </summary>
		/// <remarks>This constructor is effectively reserved for ORM mapping.</remarks>
		public JobSummaryTelemetry()
		{
			EventName = DefaultEventName;
			SchemaVersion = CurrentSchemaVersion;
			CodeCommitId = String.Empty;
			JobId = JobId.Empty;
			TemplateId = new TemplateId(String.Empty);
			StreamId = new StreamId(String.Empty);
			CommitId = String.Empty;
			CodeCommitId = String.Empty;
			CreateTimeUtc = DateTime.UtcNow;
			FinishTimeUtc = DateTime.UtcNow;
			JobWallTime = 0;
			IsPreflight = false;
			StepTotalCount = 0;
			StepPassCount = 0;
			StepWarningCount= 0;
			StepFailureCount = 0;
			JobStepsTotalTime = 0;
			PassRatio = 0;
			PassWithWarningRatio = 0;
			WarningRatio = 0;
			FailureRatio = 0;
		}
	}

	/// <summary>
	/// Helpers associated with producing <see cref="JobLabelTelemetry"/> and <see cref="JobLabelSummaryTelemetry"/>.
	/// </summary>
	public static class JobLabelTelemetryHelpers
	{
		/// <summary>
		/// Delimiter used in separating the Label Category and the Label Name.
		/// </summary>
		public const string FullyQualifiedLabelDelimiter = "-";

		/// <summary>
		/// Creates a fully qualified label name.
		/// </summary>
		/// <param name="response">The label response to convert to a fully qualified label name.</param>
		/// <returns>The fully qualified label name.</returns>
		/// <remarks>If there is no valid category, the label name will simply be the <see cref="GetLabelStateResponse.DashboardName"/>. If no valid dashboard name, the function will return <see cref="String.Empty"/>.</remarks>
		public static string CreateFullyQualifiedLabel(GetLabelStateResponse response)
		{
			return CreateFullyQualifiedLabel(response.DashboardCategory, response.DashboardName);
		}

		/// <summary>
		/// Creates a fully qualified label name.
		/// </summary>
		/// <param name="dashboardCategory">The category of the label.</param>
		/// <param name="dashboardName">The name of the label.</param>
		/// <returns>The fully qualified label name.</returns>
		/// <remarks>If there is no valid category, the label name will simply be the <see cref="GetLabelStateResponse.DashboardName"/>. If no valid dashboard name, the function will return <see cref="String.Empty"/>.</remarks>
		public static string CreateFullyQualifiedLabel(string? dashboardCategory, string? dashboardName)
		{
			return (dashboardCategory != null && dashboardName != null) ? $"{dashboardCategory}{FullyQualifiedLabelDelimiter}{dashboardName}" : (dashboardName != null ? dashboardName : String.Empty);
		}

		/// <summary>
		/// Creates a list of job label telemetry events for a given job and graph.
		/// </summary>
		/// <param name="job">The job to base the job label telemetry events on.</param>
		/// <param name="graph">The graph to base the job label telemetry events on.</param>
		/// <returns>A list of resulting job label telemetry events.</returns>
		public static IList<JobLabelTelemetry> CreateJobLabelTelemetryEvents(IJob job, IGraph graph)
		{
			List<GetLabelStateResponse> responses = [];
			job.GetLabelStateResponses(graph, responses);

			IList<JobLabelTelemetry> telemetryEntries = new List<JobLabelTelemetry>(responses.Count);

			for (int i = 0; i < responses.Count; ++i)
			{
				GetLabelStateResponse response = responses[i];
				telemetryEntries.Add(new JobLabelTelemetry(job, graph, response.DashboardCategory, response.DashboardName, response.Outcome, response.State));
			}

			return telemetryEntries;
		}

		/// <summary>
		/// Emits all job label telemetry for a given job and graph.
		/// </summary>
		/// <param name="telemetryWriter">The telemetry writer interface to use for emission.</param>
		/// <param name="telemetryStoreId">The telemetry store to use for emission.</param>
		/// <param name="job">The job to base the job label telemetry events on.</param>
		/// <param name="graph">The graph to base the job label telemetry events on.</param>
		public static void EmitJobLabelTelemetry(ITelemetryWriter telemetryWriter, TelemetryStoreId telemetryStoreId, IJob job, IGraph graph)
		{
			telemetryWriter.WriteEvent(telemetryStoreId, new JobLabelSummaryTelemetry(job, graph));
			IList<JobLabelTelemetry> jobLabelTelemetries = CreateJobLabelTelemetryEvents(job, graph);

			for (int i = 0; i < jobLabelTelemetries.Count; ++i)
			{
				telemetryWriter.WriteEvent(telemetryStoreId, jobLabelTelemetries[i]);
			}
		}
	}

	/// <summary>
	/// Record used for Job Label Summary telemetry. Models a <see cref="IJob"/> and <see cref="IGraph"/>.
	/// </summary>
	public record JobLabelSummaryTelemetry
	{
		/// <summary>
		/// The telemetry event name.
		/// </summary>
		public string EventName { get; init; }

		/// <summary>
		/// The schema version of the telemetry.
		/// </summary>
		public int SchemaVersion { get; init; }

		/// <summary>
		/// The job Id.
		/// </summary>
		public JobId JobId { get; init; }

		/// <summary>
		/// The graph content hash.
		/// </summary>
		public string GraphContentHash { get; init; }

		/// <summary>
		/// The template of the job.
		/// </summary>
		public TemplateId TemplateId { get; init; }

		/// <summary>
		/// The stream of the job.
		/// </summary>
		public StreamId StreamId { get; init; }

		/// <summary>
		/// The commit of the job. <see cref="IJob.CommitId"/>.
		/// </summary>
		public string CommitId { get; init; }

		/// <summary>
		/// Array representing all labels that were successful in the job.
		/// </summary>
		public string?[] SuccessfulLabels { get; init; }

		/// <summary>
		/// Array representing all labels that were warnings in the job.
		/// </summary>
		public string?[] WarningLabels { get; init; }

		/// <summary>
		/// Array representing all labels that were failures in the job.
		/// </summary>
		public string?[] FailedLabels { get; init; }

		/// <summary>
		/// Array representing all categories that were successful in the job.
		/// </summary>
		public string?[] SuccessfulCategories { get; init; }

		/// <summary>
		/// Array representing all categories that were warnings in the job.
		/// </summary>
		public string?[] WarningCategories { get; init; }

		/// <summary>
		/// Array representing all categories that were failures in the job.
		/// </summary>
		public string?[] FailedCategories { get; init; }

		/// <summary>
		/// Default event name for the JobLabelSummaryTelemetry.
		/// </summary>
		public const string DefaultEventName = "State.JobLabelSummary";

		/// <summary>
		/// Current schema version.
		/// </summary>
		public static readonly int CurrentSchemaVersion = 1;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="job">The job to base the telemetry on.</param>
		/// <param name="graph">The graph to base the telemetry on.</param>
		public JobLabelSummaryTelemetry(IJob job, IGraph graph)
		{
			EventName = DefaultEventName;
			SchemaVersion = CurrentSchemaVersion;
			SuccessfulLabels = [];
			WarningLabels = [];
			FailedLabels = [];
			EventName = DefaultEventName;
			JobId = job.Id;
			GraphContentHash = graph.Id.ToString();
			TemplateId = job.TemplateId;
			StreamId = job.StreamId;
			CommitId = job.CommitId?.Name ?? "0";

			List<GetLabelStateResponse> responses = [];
			job.GetLabelStateResponses(graph, responses);

			SuccessfulLabels = [.. responses.Where(r => r.State == LabelState.Complete && r.Outcome == LabelOutcome.Success && r.DashboardName != null).Select(r => JobLabelTelemetryHelpers.CreateFullyQualifiedLabel(r))];
			WarningLabels = [.. responses.Where(r => r.State == LabelState.Complete && r.Outcome == LabelOutcome.Warnings && r.DashboardName != null).Select(r => JobLabelTelemetryHelpers.CreateFullyQualifiedLabel(r))];
			FailedLabels = [.. responses.Where(r => r.State == LabelState.Complete && r.Outcome == LabelOutcome.Failure && r.DashboardName != null).Select(r => JobLabelTelemetryHelpers.CreateFullyQualifiedLabel(r))];

			Dictionary<string, LabelOutcome> categoryToOutcome = [];

			for (int i = 0; i < responses.Count; ++i)
			{
				GetLabelStateResponse response = responses[i];
				if (response.DashboardCategory == null || response.Outcome == null || response.State != LabelState.Complete)
				{
					continue;
				}

				if (!categoryToOutcome.ContainsKey(response.DashboardCategory))
				{
					categoryToOutcome.Add(response.DashboardCategory, response.Outcome.Value);
				}
				else
				{
					if (categoryToOutcome[response.DashboardCategory] > response.Outcome.Value)
					{
						categoryToOutcome[response.DashboardCategory] = response.Outcome.Value;
					}
				}
			}

			List<KeyValuePair<string, LabelOutcome>> flattenedCategoryList = categoryToOutcome.ToList();

			SuccessfulCategories = [.. flattenedCategoryList.Where(r => r.Value == LabelOutcome.Success).Select(r => r.Key)];
			WarningCategories = [.. flattenedCategoryList.Where(r => r.Value == LabelOutcome.Warnings).Select(r => r.Key)];
			FailedCategories = [.. flattenedCategoryList.Where(r => r.Value == LabelOutcome.Failure).Select(r => r.Key)];
		}
	}

	/// <summary>
	/// Record used for Job Label telemetry. Models a <see cref="IJob"/> and <see cref="IGraph"/>.
	/// </summary>
	public record JobLabelTelemetry
	{
		/// <summary>
		/// The telemetry event name.
		/// </summary>
		public string EventName { get; init; }

		/// <summary>
		/// The schema version of the telemetry.
		/// </summary>
		public int SchemaVersion { get; init; }

		/// <summary>
		/// The job Id.
		/// </summary>
		public JobId JobId { get; init; }

		/// <summary>
		/// The graph content hash.
		/// </summary>
		public string GraphContentHash { get; init; }

		/// <summary>
		/// The template of the job.
		/// </summary>
		public TemplateId TemplateId { get; init; }

		/// <summary>
		/// The stream of the job.
		/// </summary>
		public StreamId StreamId { get; init; }

		/// <summary>
		/// The commit of the job. <see cref="IJob.CommitId"/>.
		/// </summary>
		public string CommitId { get; init; }

		/// <summary>
		/// The category of the label.
		/// </summary>
		public string? Category { get; init; }

		/// <summary>
		/// The label.
		/// </summary>
		public string? Label { get; init; }

		/// <summary>
		/// The outcome of the label.
		/// </summary>
		public LabelOutcome? Outcome { get; init; }

		/// <summary>
		/// The state of the label.
		/// </summary>
		public LabelState? State { get; init; }

		/// <summary>
		/// Default event name for the JobLabelTelemetry.
		/// </summary>
		public const string DefaultEventName = "State.JobLabel";

		/// <summary>
		/// Current schema version.
		/// </summary>
		public static readonly int CurrentSchemaVersion = 1;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="job">The job to base the job label telemetry events on.</param>
		/// <param name="graph">The graph to base the job label telemetry events on.</param>
		/// <param name="category">The category of the label.</param>
		/// <param name="name">The name of the label.</param>
		/// <param name="outcome">The outcome of the label.</param>
		/// <param name="state">The state of the label.</param>
		public JobLabelTelemetry(IJob job, IGraph graph, string? category, string? name, LabelOutcome? outcome, LabelState? state)
		{
			EventName = DefaultEventName;
			SchemaVersion = CurrentSchemaVersion;
			GraphContentHash = graph.Id.ToString();
			StreamId = job.StreamId;
			TemplateId = job.TemplateId;
			JobId = job.Id;
			CommitId = job.CommitId?.Name ?? "0";
			Category = category;
			Label = name;
			Outcome = outcome;
			State = state;
		}
	}
}