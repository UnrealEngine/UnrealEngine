// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Streams;

namespace HordeServer.Jobs
{
	/// <summary>
	/// Record used for Job Summary telemetry. Models a <see cref="IJob"/>.
	/// </summary>
	public record JobSummaryTelemetry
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
		/// The code commit of the job. <see cref="IJob.CodeCommitId"/>.
		/// </summary>
		public string CodeCommitId { get; init; }

		/// <summary>
		/// The created time of the job.
		/// </summary>
		public DateTime CreateTimeUtc { get; init; }

		/// <summary>
		/// The finish time of the job.
		/// </summary>
		public DateTime FinishTimeUtc { get; init; }

		/// <summary>
		/// The summed duration of all steps.
		/// </summary>
		public float JobStepsTotalTime { get; init; }

		/// <summary>
		/// The wall time of the job, in seconds.
		/// </summary>
		public float JobWallTime { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.PassRatio"/>.
		/// </summary>
		public float PassRatio { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.PassWithWarningRatio"/>.
		/// </summary>
		public float PassWithWarningRatio { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.WarningRatio"/>.
		/// </summary>
		public float WarningRatio { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.FailureRatio"/>.
		/// </summary>
		public float FailureRatio { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.StepPassCount"/>.
		/// </summary>
		public int StepPassCount { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.StepWarningCount"/>.
		/// </summary>
		public int StepWarningCount { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.StepFailureCount"/>.
		/// </summary>
		public int StepFailureCount { get; init; }

		/// <summary>
		/// <see cref="JobStepsCompletionInfo.StepTotalCount"/>.
		/// </summary>
		public int StepTotalCount { get; init; }

		/// <summary>
		/// Default event name for the JobSummaryTelemetry.
		/// </summary>
		public const string DefaultEventName = "State.JobSummary";

		/// <summary>
		/// Current schema version.
		/// </summary>
		public static readonly int CurrentSchemaVersion = 1;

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

			SuccessfulLabels = [.. responses.Where(r => r.State == LabelState.Complete && r.Outcome == LabelOutcome.Success && r.DashboardName != null).Select(r => CreateFullyQualifiedLabel(r))];
			WarningLabels = [.. responses.Where(r => r.State == LabelState.Complete && r.Outcome == LabelOutcome.Warnings && r.DashboardName != null).Select(r => CreateFullyQualifiedLabel(r))];
			FailedLabels = [.. responses.Where(r => r.State == LabelState.Complete && r.Outcome == LabelOutcome.Failure && r.DashboardName != null).Select(r => CreateFullyQualifiedLabel(r))];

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
	}
}