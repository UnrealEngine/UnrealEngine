// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Issues;
using EpicGames.Horde.Streams;
using HordeServer.Auditing;
using HordeServer.Issues;
using HordeServer.Notifications;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Utilities;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace HordeServer.Jobs.TestData
{

	[SingletonDocument("test-health-report-state")]
	class TestHealthReportState : SingletonBase
	{
		public DateTime ReportTime { get; set; } = DateTime.MinValue;
	}

	enum TestHealthState
	{
		Healthy = 5,
		Fair = 4,
		Unstable = 3,
		Bad = 2,
		Broken = 1,
	}

	/// <summary>
	/// Test Health Service
	/// </summary>
	public sealed class TestHealthService : IHostedService, IAsyncDisposable
	{
		readonly ILogger<TestHealthService> _logger;
		readonly Tracer _tracer;
		readonly ITicker _ticker;
		readonly IClock _clock;
		readonly ITestDataCollectionV2 _testData;
		readonly SingletonDocument<TestHealthReportState> _state;
		readonly IOptions<BuildServerConfig> _staticBuildConfig;
		readonly IOptions<BuildConfig> _buildConfig;
		readonly INotificationService _notificationService;

		readonly int _reportIntervalMinutes = 12 * 60; // every 12 hours
		private bool _forceReport = false;

		/// <summary>
		/// Test Health Service constructor
		/// </summary>
		/// <param name="mongoService"></param>
		/// <param name="testData"></param>
		/// <param name="notificationService"></param>
		/// <param name="clock"></param>
		/// <param name="logger"></param>
		/// <param name="tracer"></param>
		/// <param name="staticBuildConfig"></param>
		/// <param name="buildConfig"></param>
		public TestHealthService(IMongoService mongoService, ITestDataCollectionV2 testData, INotificationService notificationService, IClock clock, ILogger<TestHealthService> logger, Tracer tracer, IOptions<BuildServerConfig> staticBuildConfig, IOptions<BuildConfig> buildConfig)
		{
			_state = new SingletonDocument<TestHealthReportState>(mongoService);
			_testData = testData;
			_clock = clock;
			_logger = logger;
			_tracer = tracer;
			_ticker = clock.AddSharedTicker<TestHealthService>(TimeSpan.FromMinutes(10.0), TickAsync, logger);
			_staticBuildConfig = staticBuildConfig;
			_buildConfig = buildConfig;
			_notificationService = notificationService;
		}

		/// <inheritdoc/>
		public async Task StartAsync(CancellationToken cancellationToken)
		{
			await _ticker.StartAsync();
		}

		/// <inheritdoc/>
		public async Task StopAsync(CancellationToken cancellationToken)
		{
			await _ticker.StopAsync();
		}

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			await _ticker.DisposeAsync();
		}

		internal async Task TickForTestingAsync(bool bForceReport = false)
		{
			_forceReport = bForceReport;
			await TickAsync(CancellationToken.None);
		}

		/// <summary>
		/// Ticks service
		/// </summary>
		async ValueTask TickAsync(CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(TestHealthService)}.{nameof(TickAsync)}");

			TestHealthReportState state = await _state.GetAsync(cancellationToken);
			DateTime currentTime = _clock.UtcNow;
			DateTime lastReportTime = state.ReportTime == DateTime.MinValue ? currentTime.Subtract(TimeSpan.FromMinutes(_reportIntervalMinutes + 1)) : state.ReportTime;

			if (!_forceReport && (currentTime - lastReportTime).TotalMinutes <= _reportIntervalMinutes)
			{
				return;
			}

			IReadOnlyList<ITestNameRef> testNameRefs;
			IReadOnlyList<TestHealthSetting> settings;
			(settings, testNameRefs) = await GetHealthSettingsAsync(cancellationToken);
			if (settings.Count > 0)
			{
				_logger.LogInformation("Generating test health reports");

				IReadOnlyDictionary<TestId, ITestNameRef> nameRefByTestId = testNameRefs.ToDictionary(t => t.Id);
				IReadOnlyDictionary<StreamId, StreamConfig> configByStreamId = _buildConfig.Value.Projects.SelectMany(p => p.Streams).ToDictionary(s => s.Id);

				int historyEvaluationDays = _staticBuildConfig.Value.TestHealthHistoryEvaluationDays;
				DateTime minCreateTime = currentTime.Subtract(TimeSpan.FromDays(historyEvaluationDays));

				int reportRemindDays = _staticBuildConfig.Value.TestHealthReportRemindDays;
				DateTime reportRemindTime = currentTime.Subtract(TimeSpan.FromDays(reportRemindDays));

				int maxSessionsPerTest = _staticBuildConfig.Value.TestHealthMaxSessionsPerTest;

				StreamId[] streamIds = settings.Select(s => s.Stream).Distinct().ToArray();
				span.SetAttribute("horde.test_health.audit_workflow_count", settings.Select(s => s.TestId).Distinct().Count());
				span.SetAttribute("horde.test_health.audit_stream_count", streamIds.Length);
				HashSet<(TestTeamId TeamId, StreamId StreamId)> reportedTeamWorkflows = new HashSet<(TestTeamId, StreamId)>();
				foreach (StreamId streamId in streamIds)
				{
					StreamConfig? streamConfig = configByStreamId.GetValueOrDefault(streamId);

					if (streamConfig is null)
					{
						_logger.LogWarning("Skipping Test Health reporting for stream '{StreamId}'; reason: No stream config found for this stream", streamId);
						continue;
					}

					IReadOnlyDictionary<TestId, TestHealthSetting> settingByTestId = settings.Where(s => s.Stream == streamId).ToDictionary(s => s.TestId);
					TestId[] testIds = settingByTestId.Keys.ToArray();
					IReadOnlyList<ITestSession> sessions = await _testData.FindTestSessionsAsync([streamId], testIds, minCreateTime: minCreateTime, maxSessionsPerTest: maxSessionsPerTest, cancellationToken: cancellationToken);
					IReadOnlyList<ITestHealthReport> previousReports = await _testData.FindTestHealthReportsAsync([streamId], testIds, cancellationToken);
					IReadOnlyDictionary<TestId, ITestHealthReport> previousRepostsByTestId = previousReports.ToDictionary(r => r.TestId);

					// Re-organize data
					IReadOnlyDictionary<TestId, List<ITestSession>> sessionByTestId = testIds.ToDictionary(t => t, t => new List<ITestSession>());
					foreach (ITestSession session in sessions)
					{
						sessionByTestId.GetValueOrDefault(session.NameRef)!.Add(session);
					}

					// Apply Health Heuristic to each test
					foreach ((TestId testId, List<ITestSession> history) in sessionByTestId)
					{
						IAuditLogChannel<TestId> auditLog = _testData.GetTestAuditLogger(testId);
						ITestNameRef? nameRef = nameRefByTestId.GetValueOrDefault(testId);
						if (nameRef is null)
						{
							auditLog.LogError("No name reference found for test {TestId}", testId);
							continue;
						}

						if (history.Count == 0)
						{
							auditLog.LogInformation("No session history found for stream {Stream} in the last {Days} days", streamConfig.Name, historyEvaluationDays);
							continue;
						}

						TestHealthSetting setting = settingByTestId[testId];

						WorkflowConfig? workflowConfig = streamConfig.Workflows.FirstOrDefault(w => w.Id == setting.Workflow);
						if (workflowConfig is null)
						{
							// Removed from its holder, so the error is logged once rather than at every tick
							if (setting.WorkflowFromTeam)
							{
								ITestTeam team = setting.Team!;
								if (reportedTeamWorkflows.Add((team.Id, streamId)))
								{
									await _testData.RemoveTestTeamWorkflowAsync(team.Id, streamId, cancellationToken);
									_testData.GetTestTeamLogger(team.Id).LogError("Workflow '{WorkflowId}' no longer exists in stream {Stream}, it was removed from the team and the tests following the team are no longer reported there", setting.Workflow, streamConfig.Name);
								}
								auditLog.LogError("Workflow '{WorkflowId}' of team {TeamName} no longer exists in stream {Stream}, it was removed from the team and this test is no longer reported there", setting.Workflow, team.Name, streamConfig.Name);
							}
							else
							{
								await _testData.RemoveTestAuditNotificationAsync(testId, streamId, cancellationToken);
								auditLog.LogError("Workflow '{WorkflowId}' no longer exists in stream {Stream}, it was removed from the audit and this test is no longer reported there", setting.Workflow, streamConfig.Name);
							}
							continue;
						}
						if (workflowConfig.ReportChannel is null)
						{
							// Not healed, a missing channel is a config choice, logged once per team and stream per tick
							if (setting.WorkflowFromTeam)
							{
								ITestTeam team = setting.Team!;
								if (reportedTeamWorkflows.Add((team.Id, streamId)))
								{
									_testData.GetTestTeamLogger(team.Id).LogError("Workflow '{WorkflowId}' has no report channel in stream {Stream}, the tests following the team are not reported there", setting.Workflow, streamConfig.Name);
								}
							}
							else
							{
								auditLog.LogError("Workflow '{WorkflowId}' has no report channel in stream {Stream}", setting.Workflow, streamConfig.Name);
							}
							continue;
						}

						ITestHealthReport? previousReport = previousRepostsByTestId.GetValueOrDefault(testId);
						if (previousReport is not null && history.First().Id.CreationTime.AddMinutes(1) < previousReport.LastUpdateDateUtc)
						{
							// Nothing new to compute
							continue;
						}

						ComputedTestHealth? computedHealth = ComputeHealthHeuristic(history);
						if (computedHealth is not null)
						{
							ITestHealthReport report = await _testData.AddOrUpdateTestHealthReportAsync(testId, streamId, nameRef.Name, computedHealth, cancellationToken);

							if (setting.IsUnderAudit)
							{
								// No notification if under audit
								continue;
							}

							bool hasOpenNotificationThread = report.NotificationLastDateUtc is not null;
							if ((report.IsHealthy && !hasOpenNotificationThread) /* no open notification thread */
								|| (!report.IsHealthy && hasOpenNotificationThread && report.PreviousState == report.State && report.NotificationLastDateUtc > reportRemindTime)) /* no state change under remind time */
							{
								continue;
							}

							await _notificationService.NotifyTestHealthReportAsync(report, workflowConfig.ReportChannel, setting.UserIds, cancellationToken);
							// Update notification date or remove it if healthy
							await _testData.UpdateTestHealthReportNotificationDateAsync(report.Id, !report.IsHealthy, cancellationToken);
							auditLog.LogInformation("Reported state {State} to Workflow notification [{Stream}: {Workflow}] channel", report.State, streamId, workflowConfig.Id);
							if (setting.Team is not null)
							{
								auditLog.LogInformation("Team {TeamName} ({TeamId}) provided the {Fallback} of this report", setting.Team.Name, setting.Team.Id, String.Join(" and ", new[] { setting.WorkflowFromTeam ? "workflow" : null, setting.RecipientsFromTeam ? "recipients" : null }.OfType<string>()));
							}
						}
					}
				}
			}

			await _state.UpdateAsync(s => s.ReportTime = currentTime, cancellationToken);
			_forceReport = false;
		}

		/// <summary>
		/// The effective notification setting of a test in a stream. The audit overrides, the team only fills what the audit leaves unset.
		/// </summary>
		/// <param name="TestId">The test</param>
		/// <param name="Stream">The stream</param>
		/// <param name="Workflow">The workflow to report to</param>
		/// <param name="IsUnderAudit">Whether the test is under audit, which suppresses the message</param>
		/// <param name="UserIds">The users attached to the report</param>
		/// <param name="Team">The team the fallback comes from, null when the audit provides everything</param>
		/// <param name="WorkflowFromTeam">Whether the workflow comes from the team</param>
		/// <param name="RecipientsFromTeam">Whether the recipients come from the team</param>
		private sealed record TestHealthSetting(TestId TestId, StreamId Stream, WorkflowId Workflow, bool IsUnderAudit, string[]? UserIds, ITestTeam? Team, bool WorkflowFromTeam, bool RecipientsFromTeam);

		private async Task<(IReadOnlyList<TestHealthSetting>, IReadOnlyList<ITestNameRef>)> GetHealthSettingsAsync(CancellationToken cancellationToken)
		{
			// Only the audits with a workflow or following their team, a team alone reports nothing
			IReadOnlyList<ITestAudit> audits = (await _testData.FindTestWithAuditNotificationWorkflowAsync(cancellationToken)).DistinctBy(a => a.TestId).ToList();
			if (audits.Count == 0)
			{
				return (Array.Empty<TestHealthSetting>(), Array.Empty<ITestNameRef>());
			}

			IReadOnlyList<ITestTeam> teams = await _testData.FindTestTeamsAsync(cancellationToken: cancellationToken);
			IReadOnlyList<ITestNameRef> testNameRefs = await _testData.FindTestNameRefsAsync(audits.Select(a => a.TestId).ToArray(), cancellationToken: cancellationToken);
			Dictionary<TestId, ITestAudit> auditByTestId = audits.ToDictionary(a => a.TestId);

			List<TestHealthSetting> settings = new List<TestHealthSetting>();
			foreach (ITestNameRef nameRef in testNameRefs)
			{
				ITestAudit audit = auditByTestId[nameRef.Id];
				ITestTeam? team = teams.FirstOrDefault(t => t.HasName(nameRef.Team));

				IReadOnlyList<ITestNotificationSettings> auditWorkflows = audit.Notifications ?? [];
				IReadOnlyList<ITestNotificationSettings> teamWorkflows = (audit.FollowTeamNotifications ? team?.Workflows : null) ?? [];

				string[]? auditUserIds = GetAuditAttachedUsers(audit);
				string[]? userIds = auditUserIds ?? team?.Owners?.Select(o => o.ToString()).ToArray();
				bool recipientsFromTeam = auditUserIds is null && userIds is not null;

				// A muted stream gets no setting, whoever provides the workflow
				IReadOnlyList<StreamId> mutedStreams = audit.MutedNotificationStreams ?? [];
				foreach (StreamId streamId in auditWorkflows.Select(n => n.Stream).Union(teamWorkflows.Select(n => n.Stream)).Except(mutedStreams))
				{
					// Audit and team entries are never mixed within a stream
					ITestNotificationSettings? auditWorkflow = auditWorkflows.FirstOrDefault(n => n.Stream == streamId);
					ITestNotificationSettings workflow = auditWorkflow ?? teamWorkflows.First(n => n.Stream == streamId);
					bool workflowFromTeam = auditWorkflow is null;

					settings.Add(new TestHealthSetting(nameRef.Id, streamId, workflow.Workflow, audit.IsUnderAudit ?? false, userIds, (workflowFromTeam || recipientsFromTeam) ? team : null, workflowFromTeam, recipientsFromTeam));
				}
			}

			// Still visited to report the missing name reference
			HashSet<TestId> nameRefIds = testNameRefs.Select(n => n.Id).ToHashSet();
			foreach (ITestAudit audit in audits.Where(a => !nameRefIds.Contains(a.TestId)))
			{
				string[]? userIds = GetAuditAttachedUsers(audit);
				IReadOnlyList<StreamId> mutedStreams = audit.MutedNotificationStreams ?? [];
				foreach (ITestNotificationSettings workflow in (audit.Notifications ?? []).Where(n => !mutedStreams.Contains(n.Stream)))
				{
					settings.Add(new TestHealthSetting(audit.TestId, workflow.Stream, workflow.Workflow, audit.IsUnderAudit ?? false, userIds, null, false, false));
				}
			}

			return (settings, testNameRefs);
		}

		private sealed record HealthCounts(double PhaseCount, double FailureCount, double UndefinedCount, double SuccessCount, int FingerprintCount);

		private sealed record MetaHealth(int Stars, double Weight);

		private sealed class MetaCounts
		{
			public double Phase { get; set; }
			public double Failure { get; set; }
			public double Undefined { get; set; }
			public double Success { get; set; }
			public HashSet<string> Fingerprints { get; } = new();
		}

		// Metadata with fewer phases than this can't cap the overall health
		private const int MinMetaHealthWeight = 3;

		private static (int Stars, int SuccessRate, int FailureRate, int CatastrophicFailureRate, int RedundantErrorRate) ComputeStars(HealthCounts counts)
		{
			int catastrophicFailureRate = counts.FailureCount == 0 ? 0 : (int)Math.Round(counts.UndefinedCount / counts.FailureCount * 100);
			int failureRate = (int)Math.Round(counts.FailureCount / counts.PhaseCount * 100);
			int successRate = (int)Math.Round(counts.SuccessCount / counts.PhaseCount * 100);
			int redundantErrorRate = counts.FailureCount == 0 ? 0 : (int)Math.Round((1 - (double)counts.FingerprintCount / counts.FailureCount) * 100);
			int nStars = (int)TestHealthState.Fair;
			if (failureRate > 15)
			{
				if (catastrophicFailureRate > 40 || successRate == 0)
				{
					nStars -= 2;
				}
				else
				{
					nStars -= 1;
				}
				if (redundantErrorRate < 80)
				{
					nStars += redundantErrorRate < 60 ? 1 : 0;
				}
				else if (failureRate > 40)
				{
					nStars -= 1;
				}
			}
			if (successRate > 60)
			{
				nStars += 1;
			}
			return (nStars, successRate, failureRate, catastrophicFailureRate, redundantErrorRate);
		}

		/// <summary>
		/// Compute Health Heuristic
		/// </summary>
		/// <param name="history"></param>
		/// <returns></returns>
		private static ComputedTestHealth? ComputeHealthHeuristic(List<ITestSession> history)
		{
			double totalPhaseCount = 0;
			double totalUndefinedCount = 0;
			double totalFailureCount = 0;
			double totalSuccessCount = 0;
			HashSet<string> errorFingerprints = new HashSet<string>();
			Dictionary<TestMetaId, MetaCounts> metaCounts = new();

			foreach (ITestSession session in history)
			{
				double phases = session.PhasesSucceededCount + session.PhasesUndefinedCount + session.PhasesFailedCount;
				double failures = session.PhasesUndefinedCount + session.PhasesFailedCount;
				totalPhaseCount += phases;
				totalFailureCount += failures;
				totalUndefinedCount += session.PhasesUndefinedCount;
				totalSuccessCount += session.PhasesSucceededCount;

				if (!metaCounts.TryGetValue(session.Metadata, out MetaCounts? meta))
				{
					meta = new MetaCounts();
					metaCounts[session.Metadata] = meta;
				}
				meta.Phase += phases;
				meta.Failure += failures;
				meta.Undefined += session.PhasesUndefinedCount;
				meta.Success += session.PhasesSucceededCount;

				session.ErrorFingerprints?.ToList().ForEach(f =>
				{
					errorFingerprints.Add(f.Key);
					meta.Fingerprints.Add(f.Key);
				});
			}

			if (totalPhaseCount == 0)
			{
				return null;
			}

			// Overall rates are pooled, the stars weigh in each metadata health
			(int pooledStars, int successRate, int failureRate, int catastrophicFailureRate, int redundantErrorRate) = ComputeStars(new HealthCounts(totalPhaseCount, totalFailureCount, totalUndefinedCount, totalSuccessCount, errorFingerprints.Count));
			List<MetaHealth> metaHealths = metaCounts.Values
				.Where(m => m.Phase > 0)
				.Select(m => new MetaHealth(ComputeStars(new HealthCounts(m.Phase, m.Failure, m.Undefined, m.Success, m.Fingerprints.Count)).Stars, m.Phase))
				.ToList();
			int nStars = AggregateMetaStars(metaHealths) ?? pooledStars;

			bool isHealthy = nStars >= (int)TestHealthState.Fair;
			string state = Enum.GetName(typeof(TestHealthState), nStars) ?? "Unknown";
			if (!isHealthy)
			{
				state += $"[{nStars} star{(nStars > 1 ? "s" : "")}]";
			}

			return new ComputedTestHealth()
			{
				IsHealthy = isHealthy,
				State = state,
				SuccessRate = successRate,
				FailureRate = failureRate,
				CatastrophicFailureRate = catastrophicFailureRate,
				RedundantErrorRate = redundantErrorRate
			};
		}

		// Weighted average of per-metadata stars, capped to one star above the worst well-sampled metadata
		private static int? AggregateMetaStars(List<MetaHealth> metaHealths)
		{
			double totalWeight = metaHealths.Sum(m => m.Weight);
			if (totalWeight == 0)
			{
				return null;
			}

			int nStars = (int)Math.Round(metaHealths.Sum(m => m.Stars * m.Weight) / totalWeight, MidpointRounding.AwayFromZero);
			List<MetaHealth> sampled = metaHealths.Where(m => m.Weight >= MinMetaHealthWeight).ToList();
			if (sampled.Count > 0)
			{
				nStars = Math.Min(nStars, sampled.Min(m => m.Stars) + 1);
			}
			return nStars;
		}

		private static string[]? GetAuditAttachedUsers(ITestAudit testAudit)
		{
			List<string>? userIds = null;
			bool hasOwner = testAudit.Owners?.Any() ?? false;
			bool hasCustomers = testAudit.Customers?.Any() ?? false;
			if (hasOwner || hasCustomers)
			{
				userIds = new List<string>();
				if (hasOwner)
				{
					userIds.AddRange(testAudit.Owners!.Select(o => o.ToString()));
				}
				if (hasCustomers)
				{
					userIds.AddRange(testAudit.Customers!.Select(c => c.ToString()));
				}
			}

			return userIds?.ToArray();
		}
	}
}
