// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Logs;
using EpicGames.Slack;
using EpicGames.Slack.Blocks;
using EpicGames.Slack.Elements;
using HordeServer.Agents;
using HordeServer.Configuration;
using HordeServer.Devices;
using HordeServer.Issues;
using HordeServer.Logs;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Users;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using MongoDB.Bson;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;

namespace HordeServer.Notifications.Sinks
{
	/// <summary>
	/// Maintains a connection to Slack, in order to receive socket-mode notifications of user interactions
	/// </summary>
	public sealed class ExperimentalSlackNotificationSink : INotificationSink, IDisposable
	{
		/// <summary>
		/// MongoDB document for job notifications
		/// </summary>
		class JobNotificationStateDocument
		{
			[BsonId]
			public ObjectId Id { get; set; }

			[BsonElement("jid")]
			public JobId JobId { get; set; }

			[BsonElement("tid")]
			public TemplateId TemplateId { get; set; }

			[BsonElement("rcp")]
			public string Recipient { get; set; } = String.Empty;

			[BsonElement("ch")]
			public string Channel { get; set; } = String.Empty;

			[BsonElement("ts")]
			public string Ts { get; set; } = String.Empty;

			[BsonIgnore]
			public SlackMessageId MessageId => new SlackMessageId(Channel, null, Ts);
		}

		/// <summary>
		/// MongoDB document for job step notifications
		/// </summary>
		class JobStepNotificationStateDocument
		{
			[BsonId]
			public ObjectId Id { get; set; }

			[BsonElement("jid")]
			public JobId JobId { get; set; }

			[BsonElement("tid")]
			public TemplateId TemplateId { get; set; }

			[BsonElement("rcp")]
			public string Recipient { get; set; } = String.Empty;

			[BsonElement("sid")]
			public JobStepId JobStepId { get; set; }

			[BsonElement("grp")]
			public string Group { get; set; } = String.Empty;

			[BsonElement("plt")]
			public string TargetPlatform { get; set; } = String.Empty;

			[BsonElement("bdg")]
			public string Badge { get; set; } = String.Empty;

			[BsonElement("ch")]
			public string Channel { get; set; } = String.Empty;

			[BsonElement("tts")]
			public string? ThreadTs { get; set; }

			[BsonElement("ts")]
			public string Ts { get; set; } = String.Empty;

			[BsonIgnore]
			public SlackMessageId MessageId => new SlackMessageId(Channel, ThreadTs, Ts);
		}

		/// <summary>
		/// Structure for generic use of log reporting
		/// </summary>
		/// <remarks>Cancellation of jobs and job steps may not always include log information. In these cases we want to still provide a message to the user for the reason.</remarks>
		struct LogData
		{
			public LogEventSeverity Severity { get; }
			public string Message { get; }
			public LogId? LogId { get; } = null;
			public LogData(LogEventSeverity severity, string message, LogId? logId = null)
			{
				Severity = severity;
				Message = message;
				LogId = logId;
			}
		}

		readonly IOptionsMonitor<BuildConfig> _buildConfig;
		readonly IOptionsMonitor<ExperimentalConfig> _experimentalConfig;
		readonly IMongoCollection<JobNotificationStateDocument> _jobNotificationStates;
		readonly IMongoCollection<JobStepNotificationStateDocument> _jobStepNotificationStates;
		readonly IUserCollection _userCollection;
		readonly IServerInfo _serverInfo;
		readonly ILogger _logger;

		readonly HttpClient _httpClient;
		readonly SlackClient _slackClient;

		/// <summary>
		/// Slack emoji used to emphasize state
		/// </summary>
		const string PendingBadge = ":large_blue_square:";
		const string WarningBadge = ":large_yellow_square:";
		const string FailureBadge = ":large_red_square:";
		const string SkippedBadge = ":black_square:";
		const string PassingBadge = ":large_green_square:";

		/// <summary>
		/// Slack emoji used to emphasize an aborted job
		/// </summary>
		const string AlertBadge = ":rotating_light:";

		/// <summary>
		/// Limit of logs to be provided in a Slack notification
		/// </summary>
		const int MaxEventMessages = 5;

		/// <summary>
		/// Length limit for log event to avoid character limit from Slack
		/// </summary>
		const int MaxLogEventLength = 2000;

		/// <summary>
		/// Block limit per Slack Context before an exception is thrown
		/// </summary>
		/// <remarks>See https://api.slack.com/reference/block-kit/blocks#context for detailed information</remarks>
		const int MaxSlackBlocks = 10;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="mongoService">MongoDB service</param>
		/// <param name="buildServerConfig">Options from the build plugin's server config</param>
		/// <param name="buildConfig">Monitored options from the build plugin's global config</param>
		/// <param name="experimentalConfig">Monitored options from the experimental plugin's global config</param>
		/// <param name="userCollection">Collection of users</param>
		/// <param name="serverInfo">Information of the current server instance</param>
		/// <param name="logger">Logger for output</param>
		public ExperimentalSlackNotificationSink(IMongoService mongoService,
			IOptions<BuildServerConfig> buildServerConfig,
			IOptionsMonitor<BuildConfig> buildConfig,
			IOptionsMonitor<ExperimentalConfig> experimentalConfig,
			IUserCollection userCollection,
			IServerInfo serverInfo,
			ILogger<ExperimentalSlackNotificationSink> logger)
		{
			_buildConfig = buildConfig;
			_experimentalConfig = experimentalConfig;
			_jobNotificationStates = mongoService.GetCollection<JobNotificationStateDocument>("SlackExperimentalJob", keys => keys.Ascending(x => x.JobId).Ascending(x => x.TemplateId).Ascending(x => x.Recipient), unique: true);
			_jobStepNotificationStates = mongoService.GetCollection<JobStepNotificationStateDocument>("SlackExperimentalJobStep", keys => keys.Ascending(x => x.JobId).Ascending(x => x.TemplateId).Ascending(x => x.Recipient).Ascending(x => x.Group).Ascending(x => x.JobStepId), unique: true);
			_userCollection = userCollection;
			_serverInfo = serverInfo;
			_logger = logger;

			_httpClient = new HttpClient();
			_httpClient.DefaultRequestHeaders.Add("Authorization", $"Bearer {buildServerConfig.Value.SlackToken ?? ""}");
			_slackClient = new SlackClient(_httpClient, _logger);
		}

		/// <inheritdoc/>
		public void Dispose()
			=> _httpClient.Dispose();

		#region INotificationSink Methods

		/// <inheritdoc/>
		public Task NotifyConfigUpdateAsync(ConfigUpdateInfo info, CancellationToken cancellationToken)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public Task NotifyConfigUpdateFailureAsync(string errorMessage, string fileName, int? change = null, IUser? author = null, string? description = null, CancellationToken cancellationToken = default)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public Task NotifyDeviceServiceAsync(string message, IDevice? device = null, IDevicePool? pool = null, StreamConfig? streamConfig = null, IJob? job = null, IJobStep? step = null, INode? node = null, IUser? user = null, CancellationToken cancellationToken = default)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public Task NotifyIssueUpdatedAsync(IIssue issue, CancellationToken cancellationToken)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public async Task NotifyJobCompleteAsync(IJob job, IGraph graph, LabelOutcome outcome, CancellationToken cancellationToken)
		{
			// Only handle the job complete notification if the job was canceled
			// Otherwise we will leave it to the steps to handle when all notifications have been sent out to avoid conditions where the job complete notification gets received before the job step complete notification
			if (job.AbortedByUserId is null)
			{
				return;
			}

			// Send the updated summary after the steps has been updated
			List<JobNotificationStateDocument>? jobNotificationStates = await GetJobNotificationStatesAsync(job.Id, cancellationToken);
			if (jobNotificationStates is null)
			{
				_logger.LogInformation("No job notifications found for job id '{JobId}'.", job.Id);
				return;
			}

			string hordeJobURL = new Uri(_serverInfo.DashboardUrl, $"job/{job.Id}").ToString();

			string branch = "Unknown Branch";
			if (_buildConfig.CurrentValue.TryGetStream(job.StreamId, out StreamConfig? config))
			{
				branch = config.Name;
			}

			string abortedByUserName = "Unknown User";
			IUser? user = await _userCollection.GetUserAsync(job.AbortedByUserId.Value, cancellationToken);
			if (user is not null)
			{
				abortedByUserName = user.Name;
			}

			foreach (JobNotificationStateDocument jobNotificationState in jobNotificationStates)
			{
				// Update our steps to reflect the canceled job
				_ = await UpdatePendingJobStepNotificationsAsync(job, jobNotificationState, cancellationToken);

				await SendSlackSummaryMessageAsync(job, branch, hordeJobURL, jobNotificationState.Recipient, abortedByUserName, cancellationToken);

				// No further notifications will be sent out and can be cleaned up
				_ = await DeleteJobStepNotificationStatesAsync(jobNotificationState.JobId, jobNotificationState.TemplateId, jobNotificationState.Recipient, cancellationToken);
				_ = await DeleteJobNotificationStatesAsync(jobNotificationState.JobId, jobNotificationState.TemplateId, jobNotificationState.Recipient, cancellationToken);
			}
		}

		/// <inheritdoc/>
		public Task NotifyJobCompleteAsync(IUser user, IJob job, IGraph graph, LabelOutcome outcome, CancellationToken cancellationToken)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public Task NotifyJobScheduledAsync(List<JobScheduledNotification> notifications, CancellationToken cancellationToken)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public async Task NotifyJobStepAbortedAsync(IEnumerable<IUser>? usersToNotify, IJob job, IJobStepBatch batch, IJobStep step, INode node, List<ILogEventData> jobStepEventData, CancellationToken cancellationToken)
		{
			List<LogData> logEvents = new List<LogData>();
			string cancellationDetails = "Step was canceled.";
			if (step.AbortedByUserId is not null)
			{
				IUser? user = await _userCollection.GetUserAsync(step.AbortedByUserId.Value, cancellationToken);
				if (user is not null)
				{
					cancellationDetails = $"Step was canceled by {user.Name}.";
				}
			}

			if (!String.IsNullOrEmpty(step.CancellationReason))
			{
				cancellationDetails += $" Reason for cancellation: '{step.CancellationReason}'.";
			}
			logEvents.Add(new LogData(LogEventSeverity.Error, cancellationDetails));

			await ProcessJobStepCompleteNotificationAsync(job, step, logEvents, cancellationToken);
		}

		/// <inheritdoc/>
		public async Task NotifyJobStepCompleteAsync(IEnumerable<IUser>? usersToNotify, IJob job, IJobStepBatch batch, IJobStep step, INode node, List<ILogEventData> jobStepEventData, CancellationToken cancellationToken)
		{
			// Currently we only want to notify from the plugin's configuration which would not have this set
			if (usersToNotify is not null)
			{
				return;
			}

			List<LogData> logEvents = ExtractLogInformation(step, jobStepEventData);
			await ProcessJobStepCompleteNotificationAsync(job, step, logEvents, cancellationToken);
		}

		/// <inheritdoc/>
		public Task NotifyLabelCompleteAsync(IUser user, IJob job, ILabel label, int labelIdx, LabelOutcome outcome, List<(string, JobStepOutcome, Uri)> stepData, CancellationToken cancellationToken)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public Task SendAgentReportAsync(AgentReport report, CancellationToken cancellationToken)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public Task SendDeviceIssueReportAsync(DeviceIssueReport report, CancellationToken cancellationToken)
			=> Task.CompletedTask;

		/// <inheritdoc/>
		public Task SendIssueReportAsync(IssueReportGroup report, CancellationToken cancellationToken)
			=> Task.CompletedTask;

		#endregion INotificationSink Methods

		#region Job Processing

		/// <summary>
		/// Search the job for steps to be included in the notifications based on the experimental plugin's global config
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="config">Configuration to fetch notification information</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		async Task ProcessJobAsync(IJob job, JobNotificationConfig config, CancellationToken cancellationToken = default)
		{
			// Populate our job information needed for the notification
			try
			{
				foreach (IJobStepBatch batch in job.Batches)
				{
					foreach (IJobStep step in batch.Steps)
					{
						if (config.GetStepDetails(step.Name, out string? group, out string? platform) && !String.IsNullOrEmpty(group) && !String.IsNullOrEmpty(platform))
						{
							string badge = GetBadgeForStep(step);
							foreach (string recipient in config.Channels)
							{
								await AddOrUpdateJobStepNotificationStateAsync(job.Id, job.TemplateId, recipient, step.Id, group, platform, badge, null, cancellationToken);
							}
						}
					}
				}
			}
			catch (Exception ex)
			{
				_logger.LogInformation(ex, "Failed to extract step details for '{Job}' in stream '{StreamId}' and for template '{TemplateId}' ({Error})", job.Id, job.StreamId, job.TemplateId, ex.Message);
			}
		}

		/// <summary>
		/// Prepares a job summary and job step thread to be sent to Slack based on the experimental plugin's global configuration
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="step">Information about the step</param>
		/// <param name="jobStepEventData">List of the step's logged events</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		async Task ProcessJobStepCompleteNotificationAsync(IJob job, IJobStep step, List<LogData> jobStepEventData, CancellationToken cancellationToken = default)
		{
			ExperimentalConfig currentExperimentalConfig = _experimentalConfig.CurrentValue;

			HashSet<JobNotificationConfig>? jobNotificationConfigs;
			if (!currentExperimentalConfig.TryGetJobNofications(job.StreamId, job.TemplateId, out jobNotificationConfigs))
			{
				_logger.LogInformation("No config found for '{JobName}' in stream '{StreamId}' and for template '{TemplateId}'", job.Name, job.StreamId, job.TemplateId);
				return;
			}

			string hordeJobURL = new Uri(_serverInfo.DashboardUrl, $"job/{job.Id}").ToString();

			string branch = "Unknown Branch";
			if (_buildConfig.CurrentValue.TryGetStream(job.StreamId, out StreamConfig? streamConfig))
			{
				branch = streamConfig.Name;
			}

			// Check if the step completed was used to generate the details of the job so that the initial notification can be sent out
			if (step.Name == IJob.SetupNodeName)
			{
				// Check if the Setup step failed to notify that the job can't be executed
				bool wasSetupSuccess = (step.Outcome == JobStepOutcome.Success || step.Outcome == JobStepOutcome.Warnings);
				if (!wasSetupSuccess)
				{
					await SendSetupFailedSlackMessageAsync(job, step, branch, jobStepEventData, jobNotificationConfigs, cancellationToken);
					return;
				}

				foreach (JobNotificationConfig config in jobNotificationConfigs)
				{
					await ProcessJobAsync(job, config, cancellationToken);
					foreach (string recipient in config.Channels)
					{
						await SendSlackSummaryMessageAsync(job, branch, hordeJobURL, recipient, null, cancellationToken);
					}
				}
				return;
			}

			// Send a message for our current step
			bool needsSummaryUpdate = await UpdateAndSendSlackNotificationsForStepAsync(job.Id, step, jobStepEventData, null, cancellationToken);

			// Fetch all dependent steps if there was an error and send notifications with this step as the cause for the dependent steps being skipped
			if (step.Outcome != JobStepOutcome.Success && step.Outcome != JobStepOutcome.Warnings)
			{
				HashSet<JobStepId>? dependentSteps = await FindDependentJobStepIdsAsync(job, step.Id, cancellationToken);
				if (dependentSteps is not null)
				{
					foreach (JobStepId stepId in dependentSteps)
					{
						// Send a message for our dependent step
						if (job.TryGetStep(stepId, out IJobStep? dependentStep))
						{
							needsSummaryUpdate |= await UpdateAndSendSlackNotificationsForStepAsync(job.Id, dependentStep, jobStepEventData, step, cancellationToken);
						}
					}
				}
			}

			// Check if the job is marked as being completed and cleanup any steps that we fell out of sync with
			List<JobNotificationStateDocument>? jobNotificationStates = await GetJobNotificationStatesAsync(job.Id, cancellationToken);
			if (jobNotificationStates is not null && job.GetState() == JobState.Complete)
			{
				foreach (JobNotificationStateDocument jobNotificationState in jobNotificationStates)
				{
					needsSummaryUpdate |= await UpdatePendingJobStepNotificationsAsync(job, jobNotificationState, cancellationToken);
				}
			}

			// Check to see if any of our steps were updated which requires the Slack summary to be updated
			if (!needsSummaryUpdate)
			{
				return;
			}

			// Send the updated summary after the steps has been updated
			if (jobNotificationStates is null)
			{
				_logger.LogInformation("No job notifications found for job id '{JobId}' even though job step '{StepId}' was updated.", job.Id, step.Id);
				return;
			}

			foreach (JobNotificationStateDocument jobNotificationState in jobNotificationStates)
			{
				await SendSlackSummaryMessageAsync(job, branch, hordeJobURL, jobNotificationState.Recipient, null, cancellationToken);

				// Check to see if all notifications for this job were sent to then delete all documents related to this job as no other notifications will be sent
				await TryNotificationCleanupAsync(jobNotificationState, cancellationToken);
			}
		}

		/// <summary>
		/// Finds all dependent steps of the <see cref="JobStepNotificationStateDocument"/>
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="underlyingStepId">Identifier of the possible job step dependency</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		async Task<HashSet<JobStepId>?> FindDependentJobStepIdsAsync(IJob job, JobStepId underlyingStepId, CancellationToken cancellationToken = default)
		{
			// Fetch all of our job steps sending notifications
			FilterDefinition<JobStepNotificationStateDocument> filter = Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobId, job.Id);
			List<JobStepNotificationStateDocument>? jobStepNotificationStateDocuments = await GetJobStepNotificationStatesAsync(filter, cancellationToken);
			if (jobStepNotificationStateDocuments is null)
			{
				return null;
			}

			HashSet<JobStepId> dependencyJobStepNotifications = new HashSet<JobStepId>();
			HashSet<JobStepId> cachedSteps = new HashSet<JobStepId>();
			foreach (JobStepNotificationStateDocument jobStepNotificationState in jobStepNotificationStateDocuments)
			{
				if (cachedSteps.Contains(jobStepNotificationState.JobStepId))
				{
					continue;
				}
				cachedSteps.Add(jobStepNotificationState.JobStepId);

				List<JobStepId> dependencySteps = new List<JobStepId>()
				{
					jobStepNotificationState.JobStepId
				};

				HashSet<JobStepId> visitedDependencySteps = new HashSet<JobStepId>()
				{
					jobStepNotificationState.JobStepId
				};

				bool isMatchingDependency = false;
				while (dependencySteps.Count > 0 && !isMatchingDependency)
				{
					JobStepId jobStepId = dependencySteps[0];
					dependencySteps.RemoveAt(0);

					IJobStep? currentStep;
					if (!job.TryGetStep(jobStepId, out currentStep))
					{
						continue;
					}

					// Iterate through all of the step's dependencies
					// Add the step Id of the notification state if the dependencies match
					foreach (JobStepId dependencyStepId in currentStep.InputDependencies)
					{
						if (underlyingStepId == dependencyStepId)
						{
							isMatchingDependency = true;
							dependencyJobStepNotifications.Add(jobStepNotificationState.JobStepId);
							break;
						}
						else if (!visitedDependencySteps.Contains(dependencyStepId))
						{
							dependencySteps.Add(dependencyStepId);
							visitedDependencySteps.Add(dependencyStepId);
						}
					}

					// Check to see if we already found a potential match before continuing searching through dependencies
					if (isMatchingDependency)
					{
						continue;
					}

					foreach (JobStepId dependencyStepId in currentStep.OrderDependencies)
					{
						if (underlyingStepId == dependencyStepId)
						{
							isMatchingDependency = true;
							dependencyJobStepNotifications.Add(jobStepNotificationState.JobStepId);
							break;
						}
						else if (!visitedDependencySteps.Contains(dependencyStepId))
						{
							dependencySteps.Add(dependencyStepId);
							visitedDependencySteps.Add(dependencyStepId);
						}
					}
				}
			}

			return dependencyJobStepNotifications;
		}

		/// <summary>
		/// Syncs up the job information with our current recorded steps
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="jobNotificationState">Job Notification State to check against</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		async Task<bool> UpdatePendingJobStepNotificationsAsync(IJob job, JobNotificationStateDocument jobNotificationState, CancellationToken cancellationToken = default)
		{
			bool wasUpdated = false;
			// Fetch all of our job steps that are still pending to determine if we still have notifications to send
			FilterDefinition<JobStepNotificationStateDocument> filter = Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobId, jobNotificationState.JobId) &
																			Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.TemplateId, jobNotificationState.TemplateId) &
																			Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.Recipient, jobNotificationState.Recipient) &
																			Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.Badge, PendingBadge);

			List<JobStepNotificationStateDocument>? jobStepNotificationStates = await GetJobStepNotificationStatesAsync(filter, cancellationToken);
			if (jobStepNotificationStates is null)
			{
				return false;
			}

			foreach (JobStepNotificationStateDocument jobStepNotificationState in jobStepNotificationStates)
			{
				IJobStep? step = null;
				if (!job.TryGetStep(jobStepNotificationState.JobStepId, out step))
				{
					continue;
				}

				string badge = GetBadgeForStep(step);
				if (badge != jobStepNotificationState.Badge)
				{
					_ = await AddOrUpdateJobStepNotificationStateAsync(jobStepNotificationState.JobId, jobStepNotificationState.TemplateId, jobStepNotificationState.Recipient, jobStepNotificationState.JobStepId,
																		jobStepNotificationState.Group, jobStepNotificationState.TargetPlatform, badge, null, cancellationToken);
					wasUpdated = true;
				}
			}

			return wasUpdated;
		}

		/// <summary>
		/// Clean up notification states once all notifications have been sent
		/// </summary>
		/// <param name="jobNotificationState">Job Notification State to check against</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		async Task TryNotificationCleanupAsync(JobNotificationStateDocument jobNotificationState, CancellationToken cancellationToken = default)
		{
			// Fetch all of our job steps that are still pending to determine if we still have notifications to send
			FilterDefinition<JobStepNotificationStateDocument> filter = Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobId, jobNotificationState.JobId) &
																			Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.TemplateId, jobNotificationState.TemplateId) &
																			Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.Recipient, jobNotificationState.Recipient) &
																			Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.Badge, PendingBadge);

			List<JobStepNotificationStateDocument>? jobStepNotificationStates = await GetJobStepNotificationStatesAsync(filter, cancellationToken);
			if (jobStepNotificationStates is null)
			{
				_ = await DeleteJobStepNotificationStatesAsync(jobNotificationState.JobId, jobNotificationState.TemplateId, jobNotificationState.Recipient, cancellationToken);
				_ = await DeleteJobNotificationStatesAsync(jobNotificationState.JobId, jobNotificationState.TemplateId, jobNotificationState.Recipient, cancellationToken);
			}
		}

		/// <summary>
		/// Determines the badge based on the job step's state and outcome
		/// </summary>
		/// <param name="step">Information about the step</param>
		/// <returns>String representation of the badge</returns>
		static string GetBadgeForStep(IJobStep step)
		{
			// Check the state
			switch (step.State)
			{
				case JobStepState.Waiting:
				case JobStepState.Ready:
				case JobStepState.Running:
					{
						// Step is either queued or currently being executed
						return PendingBadge;
					}
				case JobStepState.Skipped:
					{
						return SkippedBadge;
					}
				case JobStepState.Aborted:
					{
						// Treat aborted as failure conditions
						return FailureBadge;
					}
				case JobStepState.Completed:
					{
						// Continue to check the outcome of the job
						break;
					}
				default:
					{
						// Log an error "Job Step in an Unspecified State"
						return String.Empty;
					}
			}

			// Check the outcome
			switch (step.Outcome)
			{
				case JobStepOutcome.Failure:
					{
						return FailureBadge;
					}
				case JobStepOutcome.Warnings:
					{
						return WarningBadge;
					}
				case JobStepOutcome.Success:
					{
						return PassingBadge;
					}
				default:
					{
						// Log an error "Job Step in an Unspecified Outcome"
						return String.Empty;
					}
			}
		}

		/// <summary>
		/// Parses list of <see cref="ILogEventData"/> into the generic <see cref="LogData"/> structure
		/// </summary>
		/// <param name="step">Information about the step</param>
		/// <param name="jobStepEventData">List of the step's logged events</param>
		/// <returns>List of parsed logged events to be consumed by the Slack notifications</returns>
		static List<LogData> ExtractLogInformation(IJobStep step, List<ILogEventData> jobStepEventData)
		{
			List<LogData> logData = new List<LogData>();
			foreach (ILogEventData eventData in jobStepEventData)
			{
				logData.Add(new LogData(eventData.Severity, eventData.Message, step.LogId));
			}
			return logData;
		}

		#endregion Job Processing

		#region MongoDB

		/// <summary>
		/// Add or update the <see cref="JobNotificationStateDocument"/> to the collection
		/// </summary>
		/// <param name="jobId">Identifier of the job</param>
		/// <param name="templateId">Identifier of the stream's template</param>
		/// <param name="recipient">Identifier of the channel or user in Slack or user's email address</param>
		/// <param name="messageId">Slack message identifer of the sent notification</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>A tuple of the <see cref="JobNotificationStateDocument"/> and a bool used to determine if the record is considered to be new</returns>
		async Task<(JobNotificationStateDocument, bool)> AddOrUpdateJobNotificationStateAsync(JobId jobId, TemplateId templateId, string recipient, SlackMessageId messageId, CancellationToken cancellationToken = default)
		{
			ObjectId newId = ObjectId.GenerateNewId();

			FilterDefinition<JobNotificationStateDocument> filter = Builders<JobNotificationStateDocument>.Filter.Eq(x => x.JobId, jobId) &
																		Builders<JobNotificationStateDocument>.Filter.Eq(x => x.TemplateId, templateId) &
																		Builders<JobNotificationStateDocument>.Filter.Eq(x => x.Recipient, recipient);
			UpdateDefinition<JobNotificationStateDocument> update = Builders<JobNotificationStateDocument>.Update.SetOnInsert(x => x.Id, newId).Set(x => x.Channel, messageId.Channel).Set(x => x.Ts, messageId.Ts);

			JobNotificationStateDocument state = await _jobNotificationStates.FindOneAndUpdateAsync(filter, update, new FindOneAndUpdateOptions<JobNotificationStateDocument> { IsUpsert = true, ReturnDocument = ReturnDocument.After }, cancellationToken);
			if (state.Id == newId)
			{
				_logger.LogInformation("Posted message {StateId} (jobId: {JobId}, templateId: {TemplateId}, recipient: {Recipient}, messageId: {MessageId})", state.Id, state.JobId, state.TemplateId, state.Recipient, state.MessageId);
			}
			else
			{
				_logger.LogInformation("Updated message {StateId} (jobId: {JobId}, templateId: {TemplateId}, recipient: {Recipient}, messageId: {MessageId})", state.Id, state.JobId, state.TemplateId, state.Recipient, state.MessageId);
			}

			return (state, state.Id == newId);
		}

		/// <summary>
		/// Fetches a list of <see cref="JobNotificationStateDocument"/>
		/// </summary>
		/// <param name="jobId">Identifier of the job</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>A list of <see cref="JobNotificationStateDocument"/> if records were found, otherwise returns null for error checking</returns>
		async Task<List<JobNotificationStateDocument>?> GetJobNotificationStatesAsync(JobId jobId, CancellationToken cancellationToken = default)
		{
			FilterDefinition<JobNotificationStateDocument> filter = Builders<JobNotificationStateDocument>.Filter.Eq(x => x.JobId, jobId);
			List<JobNotificationStateDocument> states = await _jobNotificationStates.Find(filter).ToListAsync(cancellationToken);
			if (states.Count == 0)
			{
				return null;
			}

			return states;
		}

		/// <summary>
		/// Fetches a single entity of <see cref="JobNotificationStateDocument"/>
		/// </summary>
		/// <param name="jobId">Identifier of the job</param>
		/// <param name="templateId">Identifier of the stream's template</param>
		/// <param name="recipient">Identifier of the channel or user in Slack or user's email address</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>A <see cref="JobNotificationStateDocument"/> if records were found, otherwise returns null for error checking</returns>
		/// <remarks>Only a single <see cref="JobNotificationStateDocument"/> should exist for the aggregate of the job identifier, template identifier, and recipient should ever exist. Will report an error if another record had been found.</remarks>
		async Task<JobNotificationStateDocument?> GetJobNotificationStateAsync(JobId jobId, TemplateId templateId, string recipient, CancellationToken cancellationToken = default)
		{
			FilterDefinition<JobNotificationStateDocument> filter = Builders<JobNotificationStateDocument>.Filter.Eq(x => x.JobId, jobId) &
																		Builders<JobNotificationStateDocument>.Filter.Eq(x => x.TemplateId, templateId) &
																		Builders<JobNotificationStateDocument>.Filter.Eq(x => x.Recipient, recipient);
			List<JobNotificationStateDocument> states = await _jobNotificationStates.Find(filter).ToListAsync(cancellationToken);
			if (states.Count == 0)
			{
				return null;
			}

			if (states.Count != 1)
			{
				// Log error that multiple were found and could cause issues
				_logger.LogInformation("Found {Count} records when fetching for {JobId}:{TemplateId}:{Recipient}. Using first record which could cause issues.", states.Count, jobId, templateId, recipient);
			}

			return states[0];
		}

		/// <summary>
		/// Deletes <see cref="JobNotificationStateDocument"/> from the collection
		/// </summary>
		/// <param name="jobId">Identifier of the job</param>
		/// <param name="templateId">Identifier of the stream's template</param>
		/// <param name="recipient">Identifier of the channel or user in Slack or user's email address</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>True if records were deleted, otherwise false</returns>
		async Task<bool> DeleteJobNotificationStatesAsync(JobId jobId, TemplateId templateId, string recipient, CancellationToken cancellationToken = default)
		{
			FilterDefinition<JobNotificationStateDocument> filter = Builders<JobNotificationStateDocument>.Filter.Eq(x => x.JobId, jobId) &
																		Builders<JobNotificationStateDocument>.Filter.Eq(x => x.TemplateId, templateId) &
																		Builders<JobNotificationStateDocument>.Filter.Eq(x => x.Recipient, recipient);
			DeleteResult result = await _jobNotificationStates.DeleteManyAsync(filter, cancellationToken);

			_logger.LogInformation("Removed {MessageCount} JobNotificationState(s) for jobId: {JobId}, templateId: {TemplateId}, and recipient: {Recipient}", result.DeletedCount, jobId, templateId, recipient);

			return result.DeletedCount > 0;
		}

		/// <summary>
		/// Add or update the <see cref="JobStepNotificationStateDocument"/> to the collection
		/// </summary>
		/// <param name="jobId">Identifier of the job</param>
		/// <param name="templateId">Identifier of the stream's template</param>
		/// <param name="recipient">Identifier of the channel or user in Slack or user's email address</param>
		/// <param name="stepId">Identifier of the job step</param>
		/// <param name="group">Group associated with the notification</param>
		/// <param name="platform">Target platform associated with the notification</param>
		/// <param name="badge">Slack emoji associated with the notification</param>
		/// <param name="messageId">Optional Slack message identifer if the notification has been sent out</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>A tuple of the <see cref="JobStepNotificationStateDocument"/> and a bool used to determine if the record is considered to be new</returns>
		async Task<(JobStepNotificationStateDocument, bool)> AddOrUpdateJobStepNotificationStateAsync(JobId jobId, TemplateId templateId, string recipient, JobStepId stepId, string group, string platform, string badge, SlackMessageId? messageId, CancellationToken cancellationToken = default)
		{
			ObjectId newId = ObjectId.GenerateNewId();

			FilterDefinition<JobStepNotificationStateDocument> filter = Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobId, jobId) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.TemplateId, templateId) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.Recipient, recipient) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobStepId, stepId) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.Group, group) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.TargetPlatform, platform);
			UpdateDefinition<JobStepNotificationStateDocument> update = Builders<JobStepNotificationStateDocument>.Update.SetOnInsert(x => x.Id, newId).Set(x => x.Badge, badge);

			if (messageId is not null)
			{
				update = update.Set(x => x.Channel, messageId.Channel).Set(x => x.ThreadTs, messageId.ThreadTs).Set(x => x.Ts, messageId.Ts);
			}

			JobStepNotificationStateDocument state = await _jobStepNotificationStates.FindOneAndUpdateAsync(filter, update, new FindOneAndUpdateOptions<JobStepNotificationStateDocument> { IsUpsert = true, ReturnDocument = ReturnDocument.After }, cancellationToken);
			if (state.Id == newId)
			{
				_logger.LogInformation("Posted message {StateId} (jobId: {JobId}, templateId: {TemplateId}, recipient: {Recipient}, jobStepId: {JobStepId}, group: {Group}, platform: {Platform}, badge: {Badge}, messageId: {MessageId})", state.Id, state.JobId, state.TemplateId, state.Recipient, state.JobStepId, state.Group, state.TargetPlatform, state.Badge, state.MessageId);
			}
			else
			{
				_logger.LogInformation("Updated message {StateId} (jobId: {JobId}, templateId: {TemplateId}, recipient: {Recipient}, jobStepId: {JobStepId}, group: {Group}, platform: {Platform}, badge: {Badge}, messageId: {MessageId})", state.Id, state.JobId, state.TemplateId, state.Recipient, state.JobStepId, state.Group, state.TargetPlatform, state.Badge, state.MessageId);
			}

			return (state, state.Id == newId);
		}

		/// <summary>
		/// Fetches a list of <see cref="JobStepNotificationStateDocument"/>
		/// </summary>
		/// <param name="filter">Filter used to query against the collection</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>A list of <see cref="JobStepNotificationStateDocument"/> if records were found, otherwise returns null for error checking</returns>
		async Task<List<JobStepNotificationStateDocument>?> GetJobStepNotificationStatesAsync(FilterDefinition<JobStepNotificationStateDocument> filter, CancellationToken cancellationToken = default)
		{
			List<JobStepNotificationStateDocument> states = await _jobStepNotificationStates.Find(filter).SortBy(x => x.JobId).SortBy(x => x.TemplateId).SortBy(x => x.Recipient).SortBy(x => x.Group).ToListAsync(cancellationToken);
			if (states.Count == 0)
			{
				return null;
			}

			return states;
		}

		/// <summary>
		/// Deletes <see cref="JobStepNotificationStateDocument"/> from the collection
		/// </summary>
		/// <param name="jobId">Identifier of the job</param>
		/// <param name="templateId">Identifier of the stream's template</param>
		/// <param name="recipient">Identifier of the channel or user in Slack or user's email address</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>True if records were deleted, otherwise false</returns>
		async Task<bool> DeleteJobStepNotificationStatesAsync(JobId jobId, TemplateId templateId, string recipient, CancellationToken cancellationToken = default)
		{
			FilterDefinition<JobStepNotificationStateDocument> filter = Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobId, jobId) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.TemplateId, templateId) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.Recipient, recipient);
			DeleteResult result = await _jobStepNotificationStates.DeleteManyAsync(filter, cancellationToken);

			_logger.LogInformation("Removed {MessageCount} JobStepNotificationState(s) for jobId: {JobId}, templateId: {TemplateId}, and recipient: {Recipient}", result.DeletedCount, jobId, templateId, recipient);

			return result.DeletedCount > 0;
		}

		#endregion MongoDB

		#region Slack

		/// <summary>
		/// Create the job's summary message
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="branch">Name of the branch from the stream</param>
		/// <param name="hordeJobURL">URL of the job in Horde</param>
		/// <param name="recipient">Identifier of the channel or user in Slack or user's email address</param>
		/// <param name="abortedByUserName">Optional username provided when cancelling a job</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Generated <see cref="SlackMessage"/> if successful, otherwise returns null</returns>
		async Task<SlackMessage?> GenerateSlackSummaryMessageAsync(IJob job, string branch, string hordeJobURL, string recipient, string? abortedByUserName = null, CancellationToken cancellationToken = default)
		{
			// Fetch all of our job steps needed to send out the summary
			FilterDefinition<JobStepNotificationStateDocument> filter = Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobId, job.Id) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.TemplateId, job.TemplateId) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.Recipient, recipient);
			List<JobStepNotificationStateDocument>? jobStepNotificationStateDocuments = await GetJobStepNotificationStatesAsync(filter, cancellationToken);
			if (jobStepNotificationStateDocuments is null)
			{
				return null;
			}

			return CreateSlackSummaryNotification(job, branch, hordeJobURL, jobStepNotificationStateDocuments, abortedByUserName);
		}

		/// <summary>
		/// Send a notification on a job setup failure
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="step">Information about the step</param>
		/// <param name="branch">Name of the branch from the stream</param>
		/// <param name="jobStepEventData">List of the step's logged events</param>
		/// <param name="jobNotificationConfigs">Collection of configurations tied to this job</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		async Task SendSetupFailedSlackMessageAsync(IJob job, IJobStep step, string branch, List<LogData> jobStepEventData, HashSet<JobNotificationConfig> jobNotificationConfigs, CancellationToken cancellationToken = default)
		{
			SlackMessage message = new SlackMessage();

			string jobUrlLink = new Uri($"{_serverInfo.DashboardUrl}job/{job.Id}").ToString();
			string jobStepLink = new Uri($"{jobUrlLink}?step={step.Id}").ToString();

			// Create our notification text
			string notificationText = GenerateSlackMessageTitle(job, branch);
			message.Text = $"{notificationText} Details...";

			// Create a Block for the Slack Title
			string messageTitle = GenerateSlackMessageTitle(job, branch, jobUrlLink);
			ContextBlock jobContext = new ContextBlock();
			jobContext.Elements.Add(new TextObject(messageTitle));
			message.Blocks.Add(jobContext);

			ContextBlock infoBlock = new ContextBlock();
			infoBlock.Elements.Add(new TextObject($"<{jobStepLink}|*{step.Name}*> encountered errors"));
			message.Blocks.Add(infoBlock);

			AddLogDataContext(message, jobStepEventData, step.LogId);

			foreach (JobNotificationConfig config in jobNotificationConfigs)
			{
				foreach (string recipient in config.Channels)
				{
					// This is our first time sending the summary grid, add both the job and the job steps to the collection
					string channel = recipient;
					SlackUser? userInfo = await _slackClient.FindUserByEmailAsync(recipient, cancellationToken);
					if (userInfo is not null && userInfo.Id is not null)
					{
						channel = userInfo.Id;
					}

					try
					{
						_ = await _slackClient.PostMessageAsync(channel, message, cancellationToken);
					}
					catch (Exception ex)
					{
						_logger.LogInformation(ex, "Failed to send Slack setup failure message for job '{JobId}' and the template '{Template}' ({Error})", job.Id, job.TemplateId, ex.Message);
					}
				}
			}

			_logger.LogInformation("Finished sending failing setup notification for job '{JobId}'", job.Id);
		}

		/// <summary>
		/// Sends a Slack notification for the specified job
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="branch">Name of the branch from the stream</param>
		/// <param name="hordeJobURL">Optional URL of the job in Horde</param>
		/// <param name="recipient">Identifier of the channel or user in Slack or user's email address</param>
		/// <param name="abortedByUserName">Optional username provided when cancelling a job</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>True if a notification needed to be sent, otherwise returns false</returns>
		async Task SendSlackSummaryMessageAsync(IJob job, string branch, string hordeJobURL, string recipient, string? abortedByUserName = null, CancellationToken cancellationToken = default)
		{
			SlackMessage? message = await GenerateSlackSummaryMessageAsync(job, branch, hordeJobURL, recipient, abortedByUserName, cancellationToken);
			if (message is null)
			{
				_logger.LogInformation("Unable to generate Job summary notification for job '{JobId}' and the template '{TemplateId}'", job.Id, job.TemplateId);
				return;
			}

			JobNotificationStateDocument? jobNotificationState = await GetJobNotificationStateAsync(job.Id, job.TemplateId, recipient, cancellationToken);
			if (jobNotificationState is not null)
			{
				try
				{
					_ = _slackClient.UpdateMessageAsync(jobNotificationState.MessageId, message, cancellationToken);
				}
				catch (Exception ex)
				{
					_logger.LogInformation(ex, "Failed to update Slack summary message for job '{JobId}' and the template '{Template}' ({Error})", jobNotificationState.JobId, jobNotificationState.TemplateId, ex.Message);
				}
			}
			else
			{
				// This is our first time sending the summary grid, add both the job and the job steps to the collection
				string channel = recipient;
				SlackUser? userInfo = await _slackClient.FindUserByEmailAsync(recipient, cancellationToken);
				if (userInfo is not null && userInfo.Id is not null)
				{
					channel = userInfo.Id;
				}

				try
				{
					SlackMessageId messageId = await _slackClient.PostMessageAsync(channel, message, cancellationToken);
					_ = await AddOrUpdateJobNotificationStateAsync(job.Id, job.TemplateId, recipient, messageId, cancellationToken);
				}
				catch (Exception ex)
				{
					_logger.LogInformation(ex, "Failed to send Slack summary message for job '{JobId}' and the template '{Template}' ({Error})", job.Id, job.TemplateId, ex.Message);
				}
			}
		}

		/// <summary>
		/// Sends a Slack notification to a new or existing thread
		/// </summary>
		/// <param name="jobMessageId"><see cref="SlackMessageId"/> of the summary message</param>
		/// <param name="jobStepNotificationState">Information about the job step's notification state</param>
		/// <param name="threadMessage"><see cref="SlackMessage"/> to be sent</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>The <see cref="SlackMessageId"/> of either the newly sent notification or from the <see cref="JobStepNotificationStateDocument"/></returns>
		async Task<SlackMessageId?> SendSlackThreadMessageAsync(SlackMessageId jobMessageId, JobStepNotificationStateDocument jobStepNotificationState, SlackMessage threadMessage, CancellationToken cancellationToken = default)
		{
			// Check to see if a message has already been sent out to avoid sending duplicate notifications
			if (!String.IsNullOrEmpty(jobStepNotificationState.MessageId.ThreadTs))
			{
				return jobStepNotificationState.MessageId;
			}

			try
			{
				SlackMessageId threadMessageId = await _slackClient.PostMessageToThreadAsync(jobMessageId, threadMessage, cancellationToken);

				_logger.LogInformation("Finished sending notification for job step '{JobStepId}' with Job Id '{JobId}' for template '{Template}'", jobStepNotificationState.JobStepId, jobStepNotificationState.JobId, jobStepNotificationState.TemplateId);
				return threadMessageId;
			}
			catch (Exception ex)
			{
				_logger.LogInformation(ex, "Failed to send Slack message for job step '{JobStepId}' with Job Id '{JobId}' for template '{Template}' ({Error})", jobStepNotificationState.JobStepId, jobStepNotificationState.JobId, jobStepNotificationState.TemplateId, ex.Message);
			}

			return null;
		}

		/// <summary>
		/// Sends a Slack notification for the specified job step
		/// </summary>
		/// <param name="jobId">Identifier of the job</param>
		/// <param name="step">Information about the step</param>
		/// <param name="jobStepEventData">List of the step's logged events</param>
		/// <param name="underlyingStep">Optional information about the step's dependent step</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>True if a job step notification needed to be updated, otherwise returns false</returns>
		async Task<bool> UpdateAndSendSlackNotificationsForStepAsync(JobId jobId, IJobStep step, List<LogData> jobStepEventData, IJobStep? underlyingStep = null, CancellationToken cancellationToken = default)
		{
			// Update our job step if it's being monitored and send an updated summary and post to the thread if needed
			FilterDefinition<JobStepNotificationStateDocument> filter = Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobId, jobId) &
																		Builders<JobStepNotificationStateDocument>.Filter.Eq(x => x.JobStepId, step.Id);
			List<JobStepNotificationStateDocument>? jobStepNotificationStates = await GetJobStepNotificationStatesAsync(filter, cancellationToken);
			if (jobStepNotificationStates is null || jobStepNotificationStates.Count == 0)
			{
				_logger.LogInformation("No notification to be sent for step '{JobStepId}' in job '{JobId}'", step.Id, jobId);
				return false;
			}

			string badge = GetBadgeForStep(step);
			SlackMessage? threadMessage = null;

			// Notify on any problems of the Job Step
			if (step.Outcome != JobStepOutcome.Success)
			{
				threadMessage = GenerateSlackThreadMessage(step, badge, jobStepEventData, underlyingStep);
			}

			foreach (JobStepNotificationStateDocument jobStepNotificationState in jobStepNotificationStates)
			{
				SlackMessageId? threadMessageId = null;
				if (threadMessage is not null)
				{
					// Fetch our initial job notification to get the Message Id for threads
					JobNotificationStateDocument? jobNotificationState = await GetJobNotificationStateAsync(jobId, jobStepNotificationState.TemplateId, jobStepNotificationState.Recipient, cancellationToken);
					if (jobNotificationState is null)
					{
						_logger.LogInformation("No message id found for job '{JobId}' with template '{TemplateId}' for thread to be posted.", jobId, jobStepNotificationState.TemplateId);
						continue;
					}
					threadMessageId = await SendSlackThreadMessageAsync(jobNotificationState.MessageId, jobStepNotificationState, threadMessage, cancellationToken);
				}
				_ = await AddOrUpdateJobStepNotificationStateAsync(jobStepNotificationState.JobId, jobStepNotificationState.TemplateId, jobStepNotificationState.Recipient, jobStepNotificationState.JobStepId, jobStepNotificationState.Group, jobStepNotificationState.TargetPlatform, badge, threadMessageId, cancellationToken);
			}

			return true;
		}

		/// <summary>
		/// Adds a context to the Slack message with log details
		/// </summary>
		/// <param name="slackBlockContainer">Slack block container</param>
		/// <param name="logData">List of our log information</param>
		/// <param name="logId">Optional identifier of the log</param>
		void AddLogDataContext(ISlackBlockContainer slackBlockContainer, List<LogData> logData, LogId? logId = null)
		{
			// Don't clutter the message with all of the events and do a preliminary check to see if the user needs to be made aware that events have been truncated
			if (logData.Count > MaxEventMessages)
			{
				ContextBlock limitContext = new ContextBlock();
				limitContext.Elements.Add(new TextObject($":warning: *Step has multiple events reported. Will only show first 5.* :warning:"));
				slackBlockContainer.Blocks.Add(limitContext);
			}

			int logEventCount = Math.Min(logData.Count, MaxEventMessages);
			int maxLogEventLength = logEventCount <= 0 ? MaxLogEventLength : MaxLogEventLength / logEventCount;
			foreach (LogData log in logData.Take(MaxEventMessages))
			{
				SectionBlock logSection = new SectionBlock(new TextObject(SanitizeQuoteText(log.Message, maxLogEventLength)));
				slackBlockContainer.Blocks.Add(logSection);
			}

			if (logId is not null)
			{
				string logUrl = new Uri(_serverInfo.DashboardUrl, $"log/{logId}").ToString();

				ContextBlock detailsContext = new ContextBlock();
				detailsContext.Elements.Add(new TextObject($"<{logUrl}|View Job Step Log>"));
				slackBlockContainer.Blocks.Add(detailsContext);
			}
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="step">Information about the step</param>
		/// <param name="badge">Slack emoji associated with the notification</param>
		/// <param name="logData">List of our log information</param>
		/// <param name="underlyingStep">Optional information about the step's dependent step</param>
		/// <returns>Generated <see cref="SlackMessage"/> if successful, otherwise returns null</returns>
		SlackMessage? GenerateSlackThreadMessage(IJobStep step, string badge, List<LogData> logData, IJobStep? underlyingStep = null)
		{
			if (logData.Count == 0)
			{
				return null;
			}

			List<LogData> data = logData.Where(x => x.Severity == LogEventSeverity.Error).ToList();
			if (!data.Any())
			{
				data = logData.Where(x => x.Severity == LogEventSeverity.Warning).ToList();
			}

			string jobStepLink = new Uri($"{_serverInfo.DashboardUrl}job/{step.Job.Id}?step={step.Id}").ToString();

			SlackMessage alertMessage = new SlackMessage();

			ContextBlock alertStepBlock = new ContextBlock();
			alertStepBlock.Elements.Add(new PlainTextObject(badge, true));
			alertStepBlock.Elements.Add(new TextObject($"<{jobStepLink}|*{step.Name}*>"));
			alertStepBlock.Elements.Add(new PlainTextObject(badge, true));
			alertMessage.Blocks.Add(alertStepBlock);

			// If an underlying step was provided then the error occurred further up the job and impacted the current step
			if (underlyingStep is not null)
			{
				ContextBlock dependencyContext = new ContextBlock();
				dependencyContext.Elements.Add(new TextObject("*Step was marked as skipped due to errors in the following dependency*"));
				alertMessage.Blocks.Add(dependencyContext);

				// Slack Attachments are marked as being legacy and is recommended to be avoided
				// The reason why Attachments are used is because this information is secondary to describe why a test had skipped
				// We also wanted to differentiate the dependencies from the actual monitored node by indenting the dependency information
				SlackAttachment attachment = new SlackAttachment();
				attachment.Color = "#666666";

				string dependencyJobStepLink = new Uri($"{_serverInfo.DashboardUrl}job/{step.Job.Id}?step={underlyingStep.Id}").ToString();

				attachment.AddContext(new TextObject($"<{dependencyJobStepLink}|*{underlyingStep.Name}*>"));
				AddLogDataContext(attachment, data, underlyingStep.LogId);
				alertMessage.Attachments.Add(attachment);
			}
			else
			{
				AddLogDataContext(alertMessage, data, step.LogId);
			}

			return alertMessage;
		}

		/// <summary>
		/// Generates the title for the summary messages
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="branch">Name of the branch from the stream</param>
		/// <param name="hordeJobURL">Optional URL of the job in Horde</param>
		/// <returns>Title message using Slack's markdown format</returns>
		static string GenerateSlackMessageTitle(IJob job, string branch, string? hordeJobURL = null)
		{
			string changelistDetails = $"CL {job.CommitId}";
			if (job.PreflightCommitId is not null)
			{
				changelistDetails = $"Preflight CL {job.PreflightCommitId} against {changelistDetails}";
			}

			if (!String.IsNullOrEmpty(hordeJobURL))
			{
				return $"<{hordeJobURL}|*{branch} - {changelistDetails} - {job.Name}*>";
			}

			return $"{branch} - {changelistDetails} - {job.Name}";
		}

		/// <summary>
		/// Sanitizes the text for a Slack quote message
		/// </summary>
		/// <param name="text">Text to sanitize</param>
		/// <param name="maxLength">Maximum allowed length for the message</param>
		static string SanitizeQuoteText(string text, int maxLength = MaxLogEventLength)
		{
			if (text.Length > maxLength)
			{
				text = text.Substring(0, maxLength - 4) + "...";
			}
			return $"```{text}```";
		}

		/// <summary>
		/// Adds a context to the Slack message with cancellation details
		/// </summary>
		/// <param name="message"><see cref="SlackMessage"/> to add the context to</param>
		/// <param name="text">Information to provide in the context</param>
		/// <param name="cancellationReason">Optional message explaining the cancellation</param>
		static void AddCancelledJobSlackContext(SlackMessage message, string text, string? cancellationReason = null)
		{
			ContextBlock context = new ContextBlock();
			context.Elements.Add(new TextObject(text));
			message.Blocks.Add(context);

			if (!String.IsNullOrEmpty(cancellationReason))
			{
				ContextBlock cancellationHeader = new ContextBlock();
				cancellationHeader.Elements.Add(new TextObject($"*Cancellation Reason*"));
				message.Blocks.Add(cancellationHeader);

				ContextBlock cancellationContext = new ContextBlock();
				cancellationContext.Elements.Add(new TextObject(cancellationReason));
				message.Blocks.Add(cancellationContext);
			}
		}

		/// <summary>
		/// Create the job's summary message
		/// </summary>
		/// <param name="job">Information about the job</param>
		/// <param name="branch">Name of the branch from the stream</param>
		/// <param name="hordeJobURL">URL of the job in Horde</param>
		/// <param name="jobStepNotificationStateDocuments">List of <see cref="JobStepNotificationStateDocument"/></param>
		/// <param name="abortedByUserName">Optional username provided when cancelling a job</param>
		/// <returns>Generated <see cref="SlackMessage"/></returns>
		static SlackMessage CreateSlackSummaryNotification(IJob job, string branch, string hordeJobURL, List<JobStepNotificationStateDocument> jobStepNotificationStateDocuments, string? abortedByUserName = null)
		{
			DividerBlock divider = new DividerBlock();
			SlackMessage message = new SlackMessage();

			// Create our notification text
			string notificationText = GenerateSlackMessageTitle(job, branch);
			message.Text = $"{notificationText} Details...";

			// Create a Block for the Slack Title
			string messageTitle = GenerateSlackMessageTitle(job, branch, hordeJobURL);
			ContextBlock jobContext = new ContextBlock();
			jobContext.Elements.Add(new TextObject(messageTitle));
			message.Blocks.Add(jobContext);

			// If the job was manually aborted, then provide a message that catches the recipients eyes that the full information may not be available
			if (!String.IsNullOrEmpty(abortedByUserName))
			{
				AddCancelledJobSlackContext(message, $"*{AlertBadge} Job was canceled by {abortedByUserName} and may be missing information {AlertBadge}*", job.CancellationReason);
				message.Blocks.Add(divider);
			}

			int itemsInGroup = 0;
			string currentGroup = String.Empty;
			ContextBlock? header = null;
			ContextBlock? stepContext = null;
			foreach (JobStepNotificationStateDocument state in jobStepNotificationStateDocuments)
			{
				// Nothing to report on if the step is no longer in the job
				if (!job.TryGetStep(state.JobStepId, out IJobStep? step))
				{
					continue;
				}

				if (currentGroup != state.Group || header is null)
				{
					// Check to see if we have an existing step context that needs to be added
					if (stepContext is not null)
					{
						message.Blocks.Add(stepContext);
						message.Blocks.Add(divider);
						stepContext = null;
					}

					currentGroup = state.Group;
					header = new ContextBlock();
					header.Elements.Add(new TextObject($"*{currentGroup}*"));
					message.Blocks.Add(header);
				}

				string jobStepLink = $"{hordeJobURL}?step={state.JobStepId}";

				// Slack can only allow for 10 elements per block (https://api.slack.com/reference/block-kit/blocks#context) and we want to track when to create new ContextBlocks
				bool bNeedsNewContext = (itemsInGroup % MaxSlackBlocks == 0 || stepContext is null);
				if (bNeedsNewContext)
				{
					if (stepContext is not null)
					{
						message.Blocks.Add(stepContext);
					}
					stepContext = new ContextBlock();
				}
				stepContext?.Elements.Add(new TextObject($"<{jobStepLink}|{state.Badge} {state.TargetPlatform}>"));

				// The StepContext should always be valid here, but to disable the warning, we provide a default so that we only have 1 block per context.
				itemsInGroup = stepContext?.Elements.Count ?? MaxSlackBlocks;
			}

			// Check to see if we have an existing step context that needs to be added
			if (stepContext is not null)
			{
				message.Blocks.Add(stepContext);
				message.Blocks.Add(divider);
			}

			return message;
		}

		#endregion Slack
	}
}
