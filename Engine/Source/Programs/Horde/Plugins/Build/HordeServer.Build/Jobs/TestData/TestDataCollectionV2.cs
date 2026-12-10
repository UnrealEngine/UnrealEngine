// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Analytics;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Issues;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Jobs.TestData;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Telemetry;
using EpicGames.Horde.Users;
using HordeServer.Auditing;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.Telemetry;
using HordeServer.Utilities;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;
using MongoDB.Driver.Linq;
using OpenTelemetry.Trace;

namespace HordeServer.Jobs.TestData
{
	/// <summary>
	/// Collection of test data documents v2
	/// </summary>
	public class TestDataCollectionV2 : ITestDataCollectionV2
	{
		/// <summary>
		/// Interface to handle expiration
		/// </summary>
		internal interface ITestExpire
		{
			DateTime LastSeenUtc { get; }
		}

		/// <summary>
		/// Metadata key value pair
		/// </summary>
		class TestMetaEntry : ITestMetaEntry
		{
			[BsonRequired, BsonElement("k")]
			public string Key { get; set; }

			[BsonRequired, BsonElement("v")]
			public string Value { get; set; }

			private TestMetaEntry()
			{
				Key = String.Empty;
				Value = String.Empty;
			}

			public TestMetaEntry(string key, string data)
			{
				Key = key;
				Value = data;
			}
		}

		/// <summary>
		/// Test metadata document
		/// </summary>
		class TestMetadataDocument : ITestMetaRef, ITestExpire
		{
			[BsonRequired, BsonId]
			public TestMetaId Id { get; set; }

			[BsonRequired, BsonElement("m")]
			public List<TestMetaEntry> Entries { get; set; }
			IReadOnlyList<ITestMetaEntry> ITestMetaRef.Entries => Entries;

			[BsonRequired, BsonElement("s")]
			public DateTime LastSeenUtc { get; set; }

			private TestMetadataDocument()
			{
				Entries = new();
			}

			public TestMetadataDocument(IReadOnlyDictionary<string, string> entries)
			{
				Id = TestMetaId.GenerateNewId();
				Entries = entries.Select(i => new TestMetaEntry(i.Key, i.Value)).ToList();
				LastSeenUtc = DateTime.UtcNow;
			}
		}

		/// <summary>
		/// Param key value pair
		/// </summary>
		class TestParamEntry : ITestParamEntry
		{
			[BsonRequired, BsonElement("k")]
			public string Key { get; set; }

			[BsonRequired, BsonElement("v")]
			public object Value { get; set; }

			private TestParamEntry()
			{
				Key = String.Empty;
				Value = false;
			}

			public TestParamEntry(string key, object data)
			{
				Key = key;
				Value = data;
			}
		}

		/// <summary>
		/// Test recipe reference document
		/// </summary>
		class TestRecipeDocument : ITestRecipeRef, ITestExpire
		{
			[BsonRequired, BsonId]
			public TestRecipeId Id { get; set; }

			[BsonRequired, BsonElement("t")]
			public TestId NameRef { get; set; }

			[BsonRequired, BsonElement("sid")]
			public StreamId StreamId { get; set; }

			[BsonRequired, BsonElement("n")]
			public string NodeClass { get; set; }

			[BsonRequired, BsonElement("v")]
			public string Version { get; set; }

			[BsonRequired, BsonElement("o")]
			public float TimeoutMinutes { get; set; }

			[BsonRequired, BsonElement("jt")]
			public TemplateId JobTemplateId { get; set; }
			
			[BsonRequired, BsonElement("js")]
			public string JobStep { get; set; }

			[BsonIgnoreIfNull, BsonElement("w")]
			public WorkflowId? WorkflowId { get; set; }

			[BsonIgnoreIfNull, BsonElement("p")]
			public List<TestParamEntry>? Params { get; set; }
			IReadOnlyList<ITestParamEntry>? ITestRecipeRef.Params => Params;

			[BsonRequired, BsonElement("s")]
			public DateTime LastSeenUtc { get; set; }

			private TestRecipeDocument()
			{
				NodeClass = String.Empty;
				Version = String.Empty;
				JobStep = String.Empty;
			}

			public TestRecipeDocument(TestId testId, StreamId streamId, TemplateId jobTemplate, string jobStep, string nodeClass, string version, float timeoutMinutes, WorkflowId? workflow = null)
			{
				Id = TestRecipeId.GenerateNewId();
				NameRef = testId;
				StreamId = streamId;
				JobTemplateId = jobTemplate;
				JobStep = jobStep;
				NodeClass = nodeClass;
				Version = version;
				TimeoutMinutes = timeoutMinutes;
				WorkflowId = workflow;
				LastSeenUtc = DateTime.UtcNow;
			}

			public IReadOnlyList<ITestParamEntry> UpdateParams(IReadOnlyDictionary<string, object> @params)
			{
				Params = @params.Select(i => new TestParamEntry(i.Key, i.Value)).ToList();

				return Params;
			}
		}

		/// <summary>
		/// Test tag reference document
		/// </summary>
		class TestTagDocument : ITestTagRef, ITestExpire
		{
			[BsonRequired, BsonId] 
			public TestTagId Id { get; set; }

			[BsonRequired, BsonElement("n")] 
			public string Name { get; set; }

			[BsonRequired, BsonElement("s")]
			public DateTime LastSeenUtc { get; set; }

			private TestTagDocument()
			{
				Name = String.Empty;
			}

			public TestTagDocument(string name)
			{
				Id = TestTagId.GenerateNewId();
				Name = name;
				LastSeenUtc = DateTime.UtcNow;
			}
		}

		/// <summary>
		/// Test name reference document
		/// </summary>
		class TestNameDocument : ITestNameRef, ITestExpire
		{
			[BsonRequired, BsonId]
			public TestId Id { get; set; }

			[BsonRequired, BsonElement("n")]
			public string Name { get; set; }

			[BsonRequired, BsonElement("k")]
			public string Key { get; set; }

			[BsonIgnoreIfNull, BsonElement("t")]
			public string? Team { get; set; }

			[BsonIgnoreIfNull, BsonElement("i")]
			public string? Intent { get; set; }

			[BsonIgnoreIfNull, BsonElement("h")]
			public string? Harness { get; set;  }

			[BsonIgnoreIfNull, BsonElement("p")]
			public string? Profile { get; set; }

			[BsonRequired, BsonElement("s")]
			public DateTime LastSeenUtc { get; set; }

			private TestNameDocument()
			{
				Key = String.Empty;
				Name = String.Empty;
			}

			public TestNameDocument(string key, string name)
			{
				Id = TestId.GenerateNewId();
				Key = key;
				Name = name;
				LastSeenUtc = DateTime.UtcNow;
			}

			public void AddDescription(string? team, string? intent, string? harness, string? profile)
			{
				Team = team;
				Intent = intent;
				Harness = harness;
				Profile = profile;
			}
		}

		/// <summary>
		/// Test phase reference document
		/// </summary>
		class TestPhaseDocument : ITestPhaseRef, ITestExpire
		{
			[BsonRequired, BsonId]
			public TestPhaseId Id { get; set; }

			[BsonRequired, BsonElement("tid")]
			public TestId TestNameRef { get; set; }

			[BsonRequired, BsonElement("n")]
			public string Name { get; set; }

			[BsonRequired, BsonElement("k")]
			public string Key { get; set; }

			[BsonRequired, BsonElement("s")]
			public DateTime LastSeenUtc { get; set; }

			private TestPhaseDocument()
			{
				Name = String.Empty;
				Key = String.Empty;
			}

			public TestPhaseDocument(TestId testId, string key, string name)
			{
				Id = TestPhaseId.GenerateNewId();
				TestNameRef = testId;
				Name = name;
				Key = key;
				LastSeenUtc = DateTime.UtcNow;
			}
		}

		/// <summary>
		/// Stores the tests running in a stream
		/// </summary>
		class TestSessionStreamDocument : ITestSessionStream
		{
			[BsonRequired, BsonId]
			public ObjectId Id { get; set; }

			[BsonRequired, BsonElement("sid")]
			public StreamId StreamId { get; set; }

			[BsonRequired, BsonElement("t")]
			public List<TestId> Tests { get; set; } = new List<TestId>();
			IReadOnlyList<TestId> ITestSessionStream.Tests => Tests;

			[BsonRequired, BsonElement("m")]
			public List<TestMetaId> Metadata { get; set; } = new List<TestMetaId>();
			IReadOnlyList<TestMetaId> ITestSessionStream.Metadata => Metadata;

			[BsonRequired, BsonElement("tg")]
			public List<TestTagId> Tags { get; set; } = new List<TestTagId>();
			IReadOnlyList<TestTagId> ITestSessionStream.Tags => Tags;

			private TestSessionStreamDocument()
			{

			}

			public TestSessionStreamDocument(StreamId streamId)
			{
				Id = ObjectId.GenerateNewId();
				StreamId = streamId;
			}
		}

		/// <summary>
		/// Store the error fingerprint entries
		/// </summary>
		class TestErrorfingerprintEntry : IErrorFingerprintEntry
		{
			[BsonRequired, BsonElement("k")]

			public string Key { get; set; }

			[BsonRequired, BsonElement("p")]
			public IReadOnlyList<string> Phases { get; set; }

			private TestErrorfingerprintEntry()
			{
				Key = String.Empty;
				Phases = new List<string>();
			}

			public TestErrorfingerprintEntry(string key, IReadOnlyList<string> phases)
			{
				Key = key;
				Phases = phases;
			}
		}

		/// <summary>
		/// Store the test session overall result
		/// </summary>
		class TestSessionDocument : ITestSession
		{
			[BsonRequired, BsonId]
			public TestSessionId Id { get; set; }

			[BsonRequired, BsonElement("sid")]
			public StreamId StreamId { get; set; }

			[BsonRequired, BsonElement("m")]
			public TestMetaId Metadata { get; set; }

			[BsonIgnoreIfNull, BsonElement("r")]
			public TestRecipeId? Recipe { get; set; }

			[BsonIgnoreIfNull, BsonElement("tg")]
			public IReadOnlyList<TestTagId>? Tags { get; set; }

			[BsonIgnoreIfNull, BsonElement("ef")]
			public List<TestErrorfingerprintEntry>? ErrorFingerprints { get; set; }
			IReadOnlyList<IErrorFingerprintEntry>? ITestSession.ErrorFingerprints => ErrorFingerprints;

			[BsonRequired, BsonElement("did")]
			public ObjectId TestDataId { get; set; }

			public CommitIdWithOrder BuildCommitId
			{
				get => (BuildCommitName != null) ? new CommitIdWithOrder(BuildCommitName, BuildCommitOrder) : CommitIdWithOrder.FromPerforceChange(BuildCommitOrder);
				set => (BuildCommitName, BuildCommitOrder) = (value.Name, value.Order);
			}

			[BsonIgnoreIfNull, BsonElement("bcn")]
			public string? BuildCommitName { get; set; }

			[BsonRequired, BsonElement("bcl")]
			public int BuildCommitOrder { get; set; }

			[BsonRequired, BsonElement("d")]
			public TimeSpan Duration { get; set; }

			[BsonRequired, BsonElement("s")]
			public DateTime StartDateTime { get; set; }

			[BsonRequired, BsonElement("tid")]
			public TestId NameRef { get; set; }

			[BsonRequired, BsonElement("o")]
			public TestOutcome Outcome { get; set; }

			[BsonRequired, BsonElement("ptc")]
			public int PhasesTotalCount { get; set; }

			[BsonRequired, BsonElement("psc")]
			public int PhasesSucceededCount { get; set; }

			[BsonRequired, BsonElement("puc")]
			public int PhasesUndefinedCount { get; set; }

			[BsonRequired, BsonElement("pfc")]
			public int PhasesFailedCount { get; set; }

			[BsonRequired, BsonElement("jid")]
			public JobId JobId { get; set; }

			[BsonRequired, BsonElement("sjid")]
			public JobStepId StepId { get; set; }

			private TestSessionDocument()
			{

			}

			public TestSessionDocument(StreamId streamId, ObjectId testDataId, TestId testId, TestMetaId metaId)
			{
				Id = TestSessionId.GenerateNewId();
				StreamId = streamId;
				TestDataId = testDataId;
				NameRef = testId;
				Metadata = metaId;
			}
		}

		/// <summary>
		/// Store the test phase result
		/// </summary>
		class TestPhaseSessionDocument : ITestPhaseSession
		{
			[BsonRequired, BsonId]
			public TestPhaseSessionId Id { get; set; }

			[BsonRequired, BsonElement("tid")]
			public TestPhaseId PhaseRef { get; set; }

			[BsonRequired, BsonElement("tsid")]
			public TestSessionId SessionId { get; set; }

			[BsonRequired, BsonElement("sid")]
			public StreamId StreamId { get; set; }

			[BsonRequired, BsonElement("m")]
			public TestMetaId Metadata { get; set; }

			public CommitIdWithOrder BuildCommitId
			{
				get => (BuildCommitName != null) ? new CommitIdWithOrder(BuildCommitName, BuildCommitOrder) : CommitIdWithOrder.FromPerforceChange(BuildCommitOrder);
				set => (BuildCommitName, BuildCommitOrder) = (value.Name, value.Order);
			}

			[BsonIgnoreIfNull, BsonElement("bcn")]
			public string? BuildCommitName { get; set; }

			[BsonRequired, BsonElement("bcl")]
			public int BuildCommitOrder { get; set; }

			[BsonRequired, BsonElement("d")]
			public TimeSpan Duration { get; set; }

			[BsonRequired, BsonElement("s")]
			public DateTime StartDateTime { get; set; }

			[BsonRequired, BsonElement("o")]
			public TestPhaseOutcome Outcome { get; set; }

			[BsonIgnoreIfNull, BsonElement("esp")]
			public string? EventStreamPath { get; set; }

			[BsonIgnoreIfNull, BsonElement("hw")]
			public bool? HasWarning { get; set; }

			[BsonIgnoreIfNull, BsonElement("ef")]
			public string? ErrorFingerprint { get; set; }

			[BsonIgnoreIfNull, BsonElement("tg")]
			public IReadOnlyList<TestTagId>? Tags { get; set; }

			[BsonRequired, BsonElement("jid")]
			public JobId JobId { get; set; }

			[BsonRequired, BsonElement("sjid")]
			public JobStepId StepId { get; set; }

			private TestPhaseSessionDocument()
			{

			}

			public TestPhaseSessionDocument(StreamId streamId, TestSessionId sessionId, TestPhaseId phaseId, TestMetaId metaId)
			{
				Id = TestPhaseSessionId.GenerateNewId();
				StreamId = streamId;
				SessionId = sessionId;
				PhaseRef = phaseId;
				Metadata = metaId;
			}
		}

		/// <summary>
		/// Store test health report info
		/// </summary>
		class TestHealthReportDocument : ITestHealthReport
		{
			[BsonRequired, BsonId]
			public ObjectId Id { get; set; }

			[BsonRequired, BsonElement("tid")]
			public TestId TestId { get; set; }

			[BsonRequired, BsonElement("tn")]
			public string TestName { get; set; } = String.Empty;

			[BsonRequired, BsonElement("sid")]
			public StreamId StreamId { get; set; }

			[BsonRequired, BsonElement("lud")]
			public DateTime LastUpdateDateUtc { get; set; }

			[BsonRequired, BsonElement("h")]
			public bool IsHealthy { get; set; }

			[BsonRequired, BsonElement("s")]
			public string State { get; set; } = String.Empty;

			[BsonIgnoreIfNull, BsonElement("ps")]
			public string? PreviousState { get; set; }

			[BsonRequired, BsonElement("sr")]
			public int SuccessRate { get; set; }

			[BsonRequired, BsonElement("fr")]
			public int FailureRate { get; set; }

			[BsonRequired, BsonElement("cr")]
			public int CatastrophicFailureRate { get; set; }

			[BsonRequired, BsonElement("rer")]
			public int RedundantErrorRate { get; set; }

			[BsonIgnoreIfNull, BsonElement("nld")]
			public DateTime? NotificationLastDateUtc { get; set; }

			private TestHealthReportDocument() { }

			public TestHealthReportDocument(TestId testId, string testName, StreamId streamId)
			{
				Id = ObjectId.GenerateNewId();
				TestId = testId;
				TestName = testName;
				StreamId = streamId;
				LastUpdateDateUtc = DateTime.UtcNow;
			}
		}

		/// <summary>
		/// Store test notification settings for a stream
		/// </summary>
		class TestNotificationSettingsEntry : ITestNotificationSettings
		{
			[BsonRequired, BsonElement("s")]
			public StreamId Stream { get; set; }

			[BsonRequired, BsonElement("w")]
			public WorkflowId Workflow { get; set; }
		}

		/// <summary>
		/// Store a registered test team
		/// </summary>
		class TestTeamDocument : ITestTeam
		{
			[BsonRequired, BsonId]
			public TestTeamId Id { get; set; }

			[BsonRequired, BsonElement("n")]
			public string Name { get; set; } = String.Empty;

			[BsonIgnoreIfNull, BsonElement("as")]
			public List<string>? Aliases { get; set; }
			IReadOnlyList<string>? ITestTeam.Aliases => Aliases;

			// Normalized name and aliases, back the case-insensitive unique index
			[BsonRequired, BsonElement("nks")]
			public List<string> NameKeys { get; set; } = new List<string>();

			[BsonIgnoreIfNull, BsonElement("c")]
			public string? Category { get; set; }

			[BsonIgnoreIfNull, BsonElement("ch")]
			public string? Channel { get; set; }

			[BsonIgnoreIfNull, BsonElement("nc")]
			public string? NotificationChannel { get; set; }

			[BsonIgnoreIfNull, BsonElement("os")]
			public List<UserId>? Owners { get; set; }
			IReadOnlyList<UserId>? ITestTeam.Owners => Owners;

			[BsonIgnoreIfNull, BsonElement("ms")]
			public List<UserId>? Members { get; set; }
			IReadOnlyList<UserId>? ITestTeam.Members => Members;

			[BsonIgnoreIfNull, BsonElement("ws")]
			public List<TestNotificationSettingsEntry>? Workflows { get; set; }
			IReadOnlyList<ITestNotificationSettings>? ITestTeam.Workflows => Workflows;

			[BsonIgnoreIfNull, BsonElement("col")]
			public string? Color { get; set; }

			// Last register or update, the grace period of the expiry
			[BsonRequired, BsonElement("u")]
			public DateTime UpdatedUtc { get; set; }

			private TestTeamDocument() { }

			public TestTeamDocument(TestTeamOptions options)
			{
				Id = TestTeamId.GenerateNewId();
				UpdateOptions(options);
			}

			public static string GetNameKey(string name) => name.Trim().ToUpperInvariant();

			public bool HasName(string? text) => !String.IsNullOrWhiteSpace(text) && NameKeys.Contains(GetNameKey(text));

			static string? NormalizeText(string? text) => String.IsNullOrWhiteSpace(text) ? null : text.Trim();

			static List<T>? NormalizeList<T>(IEnumerable<T>? items) => items?.ToList() is { Count: > 0 } list ? list : null;

			static bool IsValidColor(string color)
			{
				if (color.Length != 7 || color[0] != '#')
				{
					return false;
				}
				for (int idx = 1; idx < color.Length; idx++)
				{
					if (!Char.IsAsciiHexDigit(color[idx]))
					{
						return false;
					}
				}
				return true;
			}

			public void UpdateOptions(TestTeamOptions options)
			{
				string? name = NormalizeText(options.Name);
				if (name is null)
				{
					throw new ArgumentException("A team name is required.");
				}

				// Aliases are deduplicated by key, and never repeat the name
				List<string> nameKeys = [GetNameKey(name)];
				List<string> aliases = new List<string>();
				foreach (string? alias in (options.Aliases ?? []).Select(NormalizeText))
				{
					if (alias is not null && !nameKeys.Contains(GetNameKey(alias)))
					{
						nameKeys.Add(GetNameKey(alias));
						aliases.Add(alias);
					}
				}

				string? color = NormalizeText(options.Color);
				if (color is not null && !IsValidColor(color))
				{
					throw new ArgumentException($"Invalid team color '{color}', expected #rrggbb.");
				}

				List<TestNotificationSettingsEntry>? workflows = NormalizeList(options.Workflows?.Select(w => new TestNotificationSettingsEntry { Stream = w.Stream, Workflow = w.Workflow }));
				if (workflows is not null && workflows.Select(w => w.Stream).Distinct().Count() != workflows.Count)
				{
					throw new ArgumentException("A team can have at most one workflow per stream.");
				}

				Name = name;
				Aliases = NormalizeList(aliases);
				NameKeys = nameKeys;
				Category = NormalizeText(options.Category);
				Channel = NormalizeText(options.Channel);
				NotificationChannel = NormalizeText(options.NotificationChannel);
				Owners = NormalizeList(options.Owners?.Distinct());
				Members = NormalizeList(options.Members?.Distinct());
				Workflows = workflows;
				Color = color?.ToUpperInvariant();
				UpdatedUtc = DateTime.UtcNow;
			}
		}

		/// <summary>
		/// Store a test audit entry
		/// </summary>
		class TestAuditDocument : ITestAudit
		{
			[BsonRequired, BsonId]
			public TestAuditId Id { get; set; }

			[BsonRequired, BsonElement("tid")]
			public TestId TestId { get; set; }

			[BsonRequired, BsonElement("ui")]
			public DateTime UserInputDate { get; set; }

			[BsonRequired, BsonElement("a")]
			public bool Archived { get; set; }

			[BsonRequired, BsonElement("uid")]
			public UserId UserId { get; set; }

			[BsonRequired, BsonElement("e")]
			public bool EnableSchedule { get; set; }

			[BsonIgnoreIfNull, BsonElement("la")]
			public DateTime? LastAuditDate { get; set; }

			[BsonIgnoreIfNull, BsonElement("ua")]
			public bool? IsUnderAudit { get; set; }

			[BsonIgnoreIfDefault, BsonElement("ft")]
			public bool FollowTeamNotifications { get; set; }

			[BsonIgnoreIfNull, BsonElement("ms")]
			public List<StreamId>? MutedNotificationStreams { get; set; }
			IReadOnlyList<StreamId>? ITestAudit.MutedNotificationStreams => MutedNotificationStreams;

			// Single owner field, kept in sync with the first owner for backward compatibility
			[BsonIgnoreIfNull, BsonElement("o")]
			public UserId? Owner { get; set; }

			[BsonIgnoreIfNull, BsonElement("os")]
			public IReadOnlyList<UserId>? Owners { get; set; }
			IReadOnlyList<UserId>? ITestAudit.Owners => Owners ?? (Owner is null ? null : new List<UserId> { Owner.Value });

			[BsonIgnoreIfNull, BsonElement("c")]
			public IReadOnlyList<UserId>? Customers { get; set; }

			[BsonIgnoreIfNull, BsonElement("ns")]
			public IReadOnlyList<TestNotificationSettingsEntry>? Notifications { get; set; }
			IReadOnlyList<ITestNotificationSettings>? ITestAudit.Notifications => Notifications;

			[BsonIgnoreIfNull, BsonElement("t")]
			public string? Team { get; set; }

			[BsonIgnoreIfNull, BsonElement("h")]
			public string? Harness { get; set; }

			[BsonIgnoreIfNull, BsonElement("i")]
			public string? Intent { get; set; }

			[BsonIgnoreIfNull, BsonElement("p")]
			public string? Profile { get; set; }

			[BsonIgnoreIfNull, BsonElement("n")]
			public string? Notes { get; set; }

			private TestAuditDocument() { }

			public TestAuditDocument(UserId userId, TestId testId)
			{
				Id = TestAuditId.GenerateNewId();
				TestId = testId;
				UserId = userId;
				UserInputDate = DateTime.UtcNow;
				Archived = false;
				EnableSchedule = true;
			}

			public void UpdateOptions(TestAuditOptions options)
			{
				EnableSchedule = options.EnableSchedule;
				LastAuditDate = options.LastAuditDate;
				IsUnderAudit = options.IsUnderAudit;
				FollowTeamNotifications = options.FollowTeamNotifications;
				MutedNotificationStreams = options.MutedNotificationStreams?.Distinct().ToList() is { Count: > 0 } muted ? muted : null;
				Owner = options.Owners?.Count > 0 ? options.Owners[0] : null;
				Owners = options.Owners;
				Customers = options.Customers;
				Notifications = options.Notifications?.Select(
					n => new TestNotificationSettingsEntry()
					{
						Stream = n.Stream,
						Workflow = n.Workflow
					}
				).ToList();
				Team = options.Team;
				Harness = options.Harness;
				Intent = options.Intent;
				Profile = options.Profile;
				Notes = options.Notes;
			}
		}

		class IssuePhaseEntryDocument : IIssuePhaseEntry
		{
			[BsonRequired, BsonElement("t")]
			public TestId TestId { get; set; }

			[BsonRequired, BsonElement("p")]
			public TestPhaseId PhaseId { get; set; }

			[BsonIgnoreIfNull, BsonElement("k")]
			public string? PhaseKey { get; set; }

			public IssuePhaseEntryDocument(TestId test, TestPhaseId phase, string? phaseKey)
			{
				TestId = test;
				PhaseId = phase;
				PhaseKey = phaseKey;
			}
		}

		class TestIssueDocument : ITestIssue, ITestExpire
		{
			[BsonRequired, BsonId]
			public TestIssueId Id { get; set; }

			[BsonRequired, BsonElement("f")]
			public List<string> ErrorFingerprints { get; set; } = new List<string>();
			IReadOnlyList<string> ITestIssue.ErrorFingerprints =>  ErrorFingerprints;

			[BsonIgnoreIfNull, BsonElement("s")]
			public string? Summary { get; set; }

			[BsonIgnoreIfNull, BsonElement("n")]
			public string? Notes { get; set; }

			[BsonRequired, BsonElement("ds")]
			public DateTime StartUtc { get; set; }

			[BsonRequired, BsonElement("dl")]
			public DateTime LastSeenUtc { get; set; }

			[BsonRequired, BsonElement("p")]
			public List<IssuePhaseEntryDocument> Phases { get; set; } = new List<IssuePhaseEntryDocument>();
			IReadOnlyList<IIssuePhaseEntry> ITestIssue.Phases => Phases;

			[BsonIgnoreIfNull, BsonElement("x")]
			public string? ExternalIssueKey { get; set; }

			[BsonIgnoreIfNull, BsonElement("ji")]
			public List<int>? JobIssueIds { get; set; }
			IReadOnlyList<int>? ITestIssue.JobIssueIds => JobIssueIds;

			public TestIssueDocument(IReadOnlyList<string> fingerprints)
			{
				Id = TestIssueId.GenerateNewId();
				ErrorFingerprints.AddRange(fingerprints);
				StartUtc = DateTime.UtcNow;
				LastSeenUtc = StartUtc;
			}
		}

		/// <summary>
		/// Information about a test data document
		/// </summary>
		class TestDataDocument : ITestData
		{
			public ObjectId Id { get; set; }
			public StreamId StreamId { get; set; }
			public TemplateId TemplateRefId { get; set; }
			public JobId JobId { get; set; }
			public JobStepId StepId { get; set; }

			[BsonIgnore]
			public CommitIdWithOrder CommitId
			{
				get => (CommitName != null) ? new CommitIdWithOrder(CommitName, CommitOrder) : CommitIdWithOrder.FromPerforceChange(CommitOrder);
				set => (CommitName, CommitOrder) = (value.Name, value.Order);
			}

			public string? CommitName { get; set; }

			[BsonElement("Change")]
			public int CommitOrder { get; set; }

			[BsonIgnore]
			public CommitId? PreflightCommitId
			{
				get => PreflightCommitName != null ? new CommitId(PreflightCommitName) : null;
				set => PreflightCommitName = value?.Name;
			}

			public string? PreflightCommitName { get; set; }

			public string Key { get; set; }
			public BsonDocument Data { get; set; }

			private TestDataDocument()
			{
				Key = String.Empty;
				Data = new BsonDocument();
			}

			public TestDataDocument(IJob job, IJobStep jobStep, string key, BsonDocument value)
			{
				Id = ObjectId.GenerateNewId();
				StreamId = job.StreamId;
				TemplateRefId = job.TemplateId;
				JobId = job.Id;
				StepId = jobStep.Id;
				CommitId = job.CommitId;
				PreflightCommitId = job.PreflightCommitId;
				Key = key;
				Data = value;
			}
		}

		readonly IMongoCollection<TestDataDocument> _testDataDocuments;
		readonly IMongoCollection<TestMetadataDocument> _testMeta;
		readonly IMongoCollection<TestRecipeDocument> _testRecipes;
		readonly IMongoCollection<TestTagDocument> _testTags;
		readonly IMongoCollection<TestNameDocument> _tests;
		readonly IMongoCollection<TestPhaseDocument> _testPhases;
		readonly IMongoCollection<TestSessionDocument> _testSessions;
		readonly IMongoCollection<TestPhaseSessionDocument> _testPhaseSessions;
		readonly IMongoCollection<TestSessionStreamDocument> _testStreams;
		readonly IMongoCollection<TestAuditDocument> _testAudits;
		readonly IMongoCollection<TestTeamDocument> _testTeams;
		readonly IMongoCollection<TestHealthReportDocument> _testHealthReports;
		readonly IMongoCollection<TestIssueDocument> _testIssues;
		readonly IOptions<BuildServerConfig> _staticBuildConfig;
		readonly IOptionsMonitor<BuildConfig> _buildConfig;
		readonly ITelemetryWriter _telemetryWriter;
		readonly Tracer _tracer;
		readonly ILogger _logger;
		readonly IAuditLog<TestId> _auditLog;
		readonly IAuditLog<TestIssueId> _issueLog;
		readonly IAuditLog<TestTeamId> _teamLog;
		DateTime _lastTeamExpireUtc;
		DateTime _lastSelfHealUtc;
		const int MaxPhaseIdsPerIssueQuery = 1000;

		/// <summary>
		/// Constructor
		/// </summary>
		public TestDataCollectionV2(IMongoService mongoService, Tracer tracer, ILogger<TestDataCollection> logger, IAuditLog<TestId> auditLog, IAuditLog<TestIssueId> issueLog, IAuditLog<TestTeamId> teamLog, IOptions<BuildServerConfig> staticBuildConfig, IOptionsMonitor<BuildConfig> buildConfig, ITelemetryWriter telemetryWriter)
		{
			_tracer = tracer;
			_logger = logger;
			_auditLog = auditLog;
			_issueLog = issueLog;
			_teamLog = teamLog;
			_staticBuildConfig = staticBuildConfig;
			_buildConfig = buildConfig;
			_telemetryWriter = telemetryWriter;

			List<MongoIndex<TestDataDocument>> indexes = new List<MongoIndex<TestDataDocument>>();
			indexes.Add(keys => keys.Descending(x => x.JobId).Descending(x => x.StepId));
			_testDataDocuments = mongoService.GetCollection<TestDataDocument>("TestDataV2", indexes);

			List<MongoIndex<TestMetadataDocument>> metaIndexes = new List<MongoIndex<TestMetadataDocument>>();
			metaIndexes.Add(keys => keys.Ascending("m.k").Ascending("m.v"));
			_testMeta = mongoService.GetCollection<TestMetadataDocument>("TestDataV2.Metadata", metaIndexes);

			List<MongoIndex<TestRecipeDocument>> recipeIndexes = new List<MongoIndex<TestRecipeDocument>>();
			recipeIndexes.Add(keys => keys.Ascending(x => x.NameRef).Ascending(x => x.StreamId).Ascending(x => x.JobTemplateId).Ascending(x => x.JobStep), unique: true);
			_testRecipes = mongoService.GetCollection<TestRecipeDocument>("TestDataV2.TestRecipes", recipeIndexes);

			List<MongoIndex<TestTagDocument>> tagIndexes = new List<MongoIndex<TestTagDocument>>();
			tagIndexes.Add(keys => keys.Ascending(x => x.Name), unique: true);
			_testTags = mongoService.GetCollection<TestTagDocument>("TestDataV2.TestTags", tagIndexes);

			List<MongoIndex<TestNameDocument>> testIndexes = new List<MongoIndex<TestNameDocument>>();
			testIndexes.Add(keys => keys.Ascending(x => x.Key), unique: true);
			_tests = mongoService.GetCollection<TestNameDocument>("TestDataV2.TestNames", testIndexes);

			List<MongoIndex<TestPhaseDocument>> testPhaseIndexes = new List<MongoIndex<TestPhaseDocument>>();
			testPhaseIndexes.Add(keys => keys.Ascending(x => x.TestNameRef).Ascending(x => x.Key), unique: true);
			_testPhases = mongoService.GetCollection<TestPhaseDocument>("TestDataV2.TestPhases", testPhaseIndexes);

			List<MongoIndex<TestSessionDocument>> testSessionIndexes = new List<MongoIndex<TestSessionDocument>>();
			testSessionIndexes.Add(keys => keys.Ascending(x => x.StreamId).Ascending(x => x.NameRef).Descending(x => x.BuildCommitOrder));
			_testSessions = mongoService.GetCollection<TestSessionDocument>("TestDataV2.TestSessions", testSessionIndexes);

			List<MongoIndex<TestPhaseSessionDocument>> testPhaseSessionIndexes = new List<MongoIndex<TestPhaseSessionDocument>>();
			testPhaseSessionIndexes.Add(keys => keys.Ascending(x => x.StreamId).Ascending(x => x.PhaseRef).Descending(x => x.BuildCommitOrder));
			_testPhaseSessions = mongoService.GetCollection<TestPhaseSessionDocument>("TestDataV2.TestPhaseSessions", testPhaseSessionIndexes);

			List<MongoIndex<TestSessionStreamDocument>> streamIndexes = new List<MongoIndex<TestSessionStreamDocument>>();
			streamIndexes.Add(keys => keys.Ascending(x => x.StreamId), unique: true);
			_testStreams = mongoService.GetCollection<TestSessionStreamDocument>("TestDataV2.TestStreams", streamIndexes);

			List<MongoIndex<TestAuditDocument>> auditIndexes = new List<MongoIndex<TestAuditDocument>>();
			auditIndexes.Add(keys => keys.Ascending(x => x.TestId).Descending(x => x.Archived));
			_testAudits = mongoService.GetCollection<TestAuditDocument>("TestDataV2.TestAudits", auditIndexes);

			List<MongoIndex<TestTeamDocument>> teamIndexes = new List<MongoIndex<TestTeamDocument>>();
			teamIndexes.Add(keys => keys.Ascending(x => x.NameKeys), unique: true);
			_testTeams = mongoService.GetCollection<TestTeamDocument>("TestDataV2.TestTeams", teamIndexes);

			List<MongoIndex<TestHealthReportDocument>> healthReporIndexes = new List<MongoIndex<TestHealthReportDocument>>();
			healthReporIndexes.Add(keys => keys.Ascending(x => x.StreamId).Ascending(x => x.TestId), unique: true);
			_testHealthReports = mongoService.GetCollection<TestHealthReportDocument>("TestDataV2.TestHealthReports", healthReporIndexes);

			List<MongoIndex<TestIssueDocument>> testIssueIndexes = new List<MongoIndex<TestIssueDocument>>();
			testIssueIndexes.Add(keys => keys.Descending(x => x.LastSeenUtc).Ascending(x => x.ErrorFingerprints));
			_testIssues = mongoService.GetCollection<TestIssueDocument>("TestDataV2.TestIssues", testIssueIndexes);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestSessionStream>> FindTestSessionStreamsAsync(StreamId[] streamIds, CancellationToken cancellationToken = default)
		{
			return await _testStreams.Find(Builders<TestSessionStreamDocument>.Filter.In(x => x.StreamId, streamIds)).ToListAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestSession>> FindTestSessionsAsync(StreamId[] streamIds, TestId[]? testIds = null, TestMetaId[]? metaIds = null, DateTime? minCreateTime = null, DateTime? maxCreateTime = null, CommitId? minCommitId = null, CommitId? maxCommitId = null, int? maxSessionsPerTest = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestSessionDocument> filter = FilterDefinition<TestSessionDocument>.Empty;
			FilterDefinitionBuilder<TestSessionDocument> filterBuilder = Builders<TestSessionDocument>.Filter;
			SortDefinition<TestSessionDocument> groupSortDefinition = Builders<TestSessionDocument>.Sort.Combine(
				Builders<TestSessionDocument>.Sort.Ascending(x => x.StreamId),
				Builders<TestSessionDocument>.Sort.Ascending(x => x.NameRef),
				Builders<TestSessionDocument>.Sort.Descending(x => x.BuildCommitOrder));

			filter &= filterBuilder.In(x => x.StreamId, streamIds);

			if (testIds != null && testIds.Length > 0)
			{
				filter &= filterBuilder.In(x => x.NameRef!, testIds);
			}

			if (metaIds != null && metaIds.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Metadata, metaIds);
			}

			if (minCreateTime != null)
			{
				TestSessionId minTime = TestSessionId.GenerateNewId(minCreateTime.Value);
				filter &= filterBuilder.Gte(x => x.Id!, minTime);

			}
			if (maxCreateTime != null)
			{
				TestSessionId maxTime = TestSessionId.GenerateNewId(maxCreateTime.Value);
				filter &= filterBuilder.Lte(x => x.Id!, maxTime);
			}

			// This method takes a set of streams, so there is no single stream to resolve a bare commit
			// id against. TryGetOrder only answers for an id that already carries an order (or is a
			// Perforce changelist); a content-addressed id - a Lore revision signature - cannot be
			// ordered without its stream, so the bound is dropped rather than applied wrongly.
			if (minCommitId?.TryGetOrder() is int minCommitOrder)
			{
				filter &= filterBuilder.Gte(x => x.BuildCommitOrder, minCommitOrder);
			}
			else if (minCommitId != null)
			{
				_logger.LogWarning("Ignoring minCommitId {CommitId}: it carries no ordering value, and this query spans {NumStreams} streams so it cannot be resolved against one. Results are NOT bounded below.", minCommitId, streamIds.Length);
			}

			if (maxCommitId?.TryGetOrder() is int maxCommitOrder)
			{
				filter &= filterBuilder.Lte(x => x.BuildCommitOrder, maxCommitOrder);
			}
			else if (maxCommitId != null)
			{
				_logger.LogWarning("Ignoring maxCommitId {CommitId}: it carries no ordering value, and this query spans {NumStreams} streams so it cannot be resolved against one. Results are NOT bounded above.", maxCommitId, streamIds.Length);
			}

			if (maxSessionsPerTest != null && maxSessionsPerTest <= 0)
			{
				_logger.LogWarning("Ignoring maxSessionsPerTest {MaxSessionsPerTest}: value must be positive. Results are NOT bounded.", maxSessionsPerTest);
			}

			List<TestSessionDocument> results;

			using (TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(TestDataCollectionV2)}.{nameof(FindTestSessionsAsync)}"))
			{
				if (maxSessionsPerTest > 0)
				{
					span.SetAttribute("horde.test_data.max_sessions_per_test", maxSessionsPerTest.Value);

					results = new List<TestSessionDocument>();

					StreamId? currentStreamId = null;
					TestId? currentNameRef = null;
					Dictionary<TestMetaId, int> lastCommitOrderByMeta = new Dictionary<TestMetaId, int>();
					Dictionary<TestMetaId, int> commitCountByMeta = new Dictionary<TestMetaId, int>();

					using (IAsyncCursor<TestSessionDocument> cursor = await _testSessions.Find(filter).Sort(groupSortDefinition).ToCursorAsync(cancellationToken))
					{
						while (await cursor.MoveNextAsync(cancellationToken))
						{
							foreach (TestSessionDocument document in cursor.Current)
							{
								if (document.StreamId != currentStreamId || document.NameRef != currentNameRef)
								{
									currentStreamId = document.StreamId;
									currentNameRef = document.NameRef;
									lastCommitOrderByMeta.Clear();
									commitCountByMeta.Clear();
								}

								int commitCount;
								if (!lastCommitOrderByMeta.TryGetValue(document.Metadata, out int lastCommitOrder) || lastCommitOrder != document.BuildCommitOrder)
								{
									lastCommitOrderByMeta[document.Metadata] = document.BuildCommitOrder;
									commitCount = commitCountByMeta.GetValueOrDefault(document.Metadata) + 1;
									commitCountByMeta[document.Metadata] = commitCount;
								}
								else
								{
									commitCount = commitCountByMeta[document.Metadata];
								}

								if (commitCount <= maxSessionsPerTest.Value)
								{
									results.Add(document);
								}
							}
						}
					}

					span.SetAttribute("horde.test_data.result_count", results.Count);
				}
				else
				{
					results = await _testSessions.Find(filter).Sort(groupSortDefinition).ToListAsync(cancellationToken);
					span.SetAttribute("horde.test_data.result_count", results.Count);
				}
			}

			return results.ConvertAll<ITestSession>(x => x);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestSession>> FindTestSessionsAsync(TestSessionId[] sessionIds, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestSessionDocument> filter = Builders<TestSessionDocument>.Filter.In(x => x.Id, sessionIds);

			List<TestSessionDocument> results;

			using (TelemetrySpan _ = _tracer.StartActiveSpan($"{nameof(TestDataCollectionV2)}.{nameof(FindTestSessionsAsync)}"))
			{
				results = await _testSessions.Find(filter).ToListAsync(cancellationToken);
			}

			return results.ConvertAll<ITestSession>(x => x);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestNameRef>> FindTestNameRefsAsync(TestId[]? testIds = null, string[]? keys = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestNameDocument> filter = FilterDefinition<TestNameDocument>.Empty;
			FilterDefinitionBuilder<TestNameDocument> filterBuilder = Builders<TestNameDocument>.Filter;

			if (testIds != null && testIds.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Id, testIds);
			}

			if (keys != null && keys.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Key, keys);
			}

			return await _tests.Find(filter).ToListAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestMetaRef>> FindTestMetaAsync(TestMetaId[]? metaIds = null, IReadOnlyDictionary<string, string>? keyValues = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestMetadataDocument> filter = FilterDefinition<TestMetadataDocument>.Empty;
			FilterDefinitionBuilder<TestMetadataDocument> filterDocBuilder = Builders<TestMetadataDocument>.Filter;
			FilterDefinitionBuilder<TestMetaEntry> metaFilterBuilder = Builders<TestMetaEntry>.Filter;

			if (keyValues != null && keyValues.Count > 0)
			{
				foreach (KeyValuePair<string, string> item in keyValues)
				{
					filter &= filterDocBuilder.ElemMatch(x => x.Entries, metaFilterBuilder.Eq(i => i.Key, item.Key) & metaFilterBuilder.Eq(i => i.Value, item.Value));
				}
			}

			if (metaIds != null && metaIds.Length > 0)
			{
				filter &= filterDocBuilder.In(x => x.Id, metaIds);
			}

			return await _testMeta.Find(filter).ToListAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestPhaseRef>> FindTestPhasesAsync(TestId[] testIds, string[]? keys = null, TestPhaseId[]? phaseIds = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestPhaseDocument> filter = FilterDefinition<TestPhaseDocument>.Empty;
			FilterDefinitionBuilder<TestPhaseDocument> filterBuilder = Builders<TestPhaseDocument>.Filter;

			filter &= filterBuilder.In(x => x.TestNameRef, testIds);

			if (keys != null && keys.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Key, keys);
			}

			if (phaseIds != null && phaseIds.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Id, phaseIds);
			}

			return await _testPhases.Find(filter).ToListAsync(cancellationToken);
		}

		private async Task<IReadOnlyList<ITestPhaseRef>> FindTestPhasesByIdAsync(TestPhaseId[] phaseIds, CancellationToken cancellationToken)
		{
			return await _testPhases.Find(Builders<TestPhaseDocument>.Filter.In(x => x.Id, phaseIds)).ToListAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestTagRef>> FindTestTagsAsync(TestTagId[]? tagIds = null, string[]? names = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestTagDocument> filter = FilterDefinition<TestTagDocument>.Empty;
			FilterDefinitionBuilder<TestTagDocument> filterBuilder = Builders<TestTagDocument>.Filter;

			if (tagIds != null && tagIds.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Id, tagIds);
			}

			if (names != null && names.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Name, names);
			}

			return await _testTags.Find(filter).ToListAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestRecipeRef>> FindTestRecipesAsync(TestRecipeId[]? recipeIds = null, TestId[]? testIds = null, StreamId[]? streamIds = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestRecipeDocument> filter = FilterDefinition<TestRecipeDocument>.Empty;
			FilterDefinitionBuilder<TestRecipeDocument> filterBuilder = Builders<TestRecipeDocument>.Filter;

			if (recipeIds != null && recipeIds.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Id, recipeIds);
			}

			if (testIds != null && testIds.Length > 0)
			{
				filter &= filterBuilder.In(x => x.NameRef, testIds);
			}

			if (streamIds != null && streamIds.Length > 0)
			{
				filter &= filterBuilder.In(x => x.StreamId, streamIds);
			}

			return await _testRecipes.Find(filter).ToListAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestPhaseSession>> FindTestPhaseSessionsAsync(StreamId[] streamIds, TestPhaseId[] phaseIds, DateTime? minCreateTime = null, DateTime? maxCreateTime = null, CommitId? minCommitId = null, CommitId? maxCommitId = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestPhaseSessionDocument> filter = FilterDefinition<TestPhaseSessionDocument>.Empty;
			FilterDefinitionBuilder<TestPhaseSessionDocument> filterBuilder = Builders<TestPhaseSessionDocument>.Filter;
			SortDefinition<TestPhaseSessionDocument> sortDefinition = Builders<TestPhaseSessionDocument>.Sort.Descending(x => x.BuildCommitOrder);

			filter &= filterBuilder.In(x => x.StreamId, streamIds);
			filter &= filterBuilder.In(x => x.PhaseRef, phaseIds);

			if (minCreateTime != null)
			{
				TestPhaseSessionId minTime = TestPhaseSessionId.GenerateNewId(minCreateTime.Value);
				filter &= filterBuilder.Gte(x => x.Id!, minTime);

			}
			if (maxCreateTime != null)
			{
				TestPhaseSessionId maxTime = TestPhaseSessionId.GenerateNewId(maxCreateTime.Value);
				filter &= filterBuilder.Lte(x => x.Id!, maxTime);
			}

			// This method takes a set of streams, so there is no single stream to resolve a bare commit
			// id against. TryGetOrder only answers for an id that already carries an order (or is a
			// Perforce changelist); a content-addressed id - a Lore revision signature - cannot be
			// ordered without its stream, so the bound is dropped rather than applied wrongly.
			if (minCommitId?.TryGetOrder() is int minCommitOrder)
			{
				filter &= filterBuilder.Gte(x => x.BuildCommitOrder, minCommitOrder);
			}
			else if (minCommitId != null)
			{
				_logger.LogWarning("Ignoring minCommitId {CommitId}: it carries no ordering value, and this query spans {NumStreams} streams so it cannot be resolved against one. Results are NOT bounded below.", minCommitId, streamIds.Length);
			}

			if (maxCommitId?.TryGetOrder() is int maxCommitOrder)
			{
				filter &= filterBuilder.Lte(x => x.BuildCommitOrder, maxCommitOrder);
			}
			else if (maxCommitId != null)
			{
				_logger.LogWarning("Ignoring maxCommitId {CommitId}: it carries no ordering value, and this query spans {NumStreams} streams so it cannot be resolved against one. Results are NOT bounded above.", maxCommitId, streamIds.Length);
			}

			List<TestPhaseSessionDocument> results;

			using (TelemetrySpan _ = _tracer.StartActiveSpan($"{nameof(TestDataCollectionV2)}.{nameof(FindTestPhaseSessionsAsync)}"))
			{
				results = await _testPhaseSessions.Find(filter).Sort(sortDefinition).ToListAsync(cancellationToken);
			}

			return results.ConvertAll<ITestPhaseSession>(x => x);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestData>> AddAsync(IJob job, IJobStep step, (string key, BsonDocument value)[] data, CancellationToken cancellationToken = default)
		{
			// detailed test data
			List <TestDataDocument> documents = new List<TestDataDocument>();
			for (int i = 0; i < data.Length; i++)
			{
				(string key, BsonDocument document) = data[i];

					int version;
				if (document.TryGetInt32("version", out version) || document.TryGetInt32("Version", out version))
				{
					if (version > 1)
					{
						documents.Add(new TestDataDocument(job, step, key, document));
					}
				}
			}

			if (documents.Count == 0)
			{
				return documents;
			}

			await _testDataDocuments.InsertManyAsync(documents, null, cancellationToken);

			try
			{
				await AddTestReportDataAsync(job, step, documents, cancellationToken);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Exception while adding test data  report, jobId: {JobId} stepId: {StepId}", job.Id, step.Id);
			}

			return documents;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestData>> GetJobStepTestDataAsync(JobId jobId, JobStepId? stepId = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestDataDocument> filter = FilterDefinition<TestDataDocument>.Empty;
			FilterDefinitionBuilder<TestDataDocument> filterBuilder = Builders<TestDataDocument>.Filter;

			filter &= filterBuilder.Eq(x => x.JobId, jobId);

			if (stepId != null)
			{
				filter &= filterBuilder.Eq(x => x.StepId, stepId);
			}

			return await _testDataDocuments.Find(filter).ToListAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<ITestData?> GetAsync(ObjectId id, CancellationToken cancellationToken)
		{
			return await _testDataDocuments.Find<TestDataDocument>(x => x.Id == id).FirstOrDefaultAsync(cancellationToken);
		}

		// --- (Minimal) Parsing of Automation framework tests, geared towards generating indexes for aggregate queries
		class AutomatedTestSessionData
		{
			public class TestSessionSummary
			{
				[BsonRequired, BsonElement("testName")]
				public string TestName { get; set; } = String.Empty;
				[BsonIgnoreIfNull, BsonElement("dateTime")]
				public string? DateTime { get; set; } = String.Empty;
				[BsonRequired, BsonElement("timeElapseSec")]
				public double TimeElapseSec { get; set; }
				[BsonIgnoreIfNull, BsonElement("commandline")]
				public string? CommandLine { get; set; }
				[BsonRequired, BsonElement("phasesTotalCount")]
				public int PhasesTotalCount { get; set; }
				[BsonRequired, BsonElement("phasesSucceededCount")]
				public int PhasesSucceededCount { get; set; }
				[BsonRequired, BsonElement("phasesUndefinedCount")]
				public int PhasesUndefinedCount { get; set; }
				[BsonRequired, BsonElement("phasesFailedCount")]
				public int PhasesFailedCount { get; set; }
			}

			public class TestPhase
			{
				[BsonRequired, BsonElement("name")]
				public string Name { get; set; } = String.Empty;
				[BsonRequired, BsonElement("key")]
				public string Key { get; set; } = String.Empty;
				[BsonIgnoreIfNull, BsonElement("dateTime")]
				public string? DateTime { get; set; } = String.Empty;
				[BsonRequired, BsonElement("timeElapseSec")]
				public double TimeElapseSec { get; set; }
				[BsonRequired, BsonElement("outcome")]
				public TestPhaseOutcome Outcome { get; set; }
				[BsonIgnoreIfNull, BsonElement("errorFingerprint")]
				public string? ErrorFingerprint { get; set; }
				[BsonIgnoreIfNull, BsonElement("hasWarning")]
				public bool? HasWarning { get; set; }
				[BsonIgnoreIfNull, BsonElement("eventStreamPath")]
				public string? EventStreamPath { get; set; }
				[BsonIgnoreIfNull, BsonElement("tags")]
				public List<string>? Tags { get; set; }
			}

			public class TestDescription
			{
				[BsonIgnoreIfNull, BsonElement("team")]
				public string? Team { get; set; }
				[BsonIgnoreIfNull, BsonElement("intent")]
				public string? Intent { get; set; }
				[BsonIgnoreIfNull, BsonElement("profile")]
				public string? Profile { get; set; }
				[BsonIgnoreIfNull, BsonElement("harness")]
				public string? Harness { get; set; }
			}

			public class TestRecipe
			{
				[BsonRequired, BsonElement("nodeClass")]
				public string NodeClass { get; set; } = String.Empty;
				[BsonRequired, BsonElement("version")]
				public string Version { get; set; } = String.Empty;
				[BsonIgnoreIfNull, BsonElement("timeoutMinutes")]
				public float? TimeoutMinutes { get; set; } = 0;
				[BsonIgnoreIfNull, BsonElement("params")]
				public Dictionary<string, object>? Params { get; set; } = new Dictionary<string, object>();
			}

			[BsonRequired, BsonElement("summary")]
			public TestSessionSummary? Summary { get; set; }
			[BsonRequired, BsonElement("phases")]
			public List<TestPhase> Phases { get; set; } = new List<TestPhase>();
			[BsonRequired, BsonElement("metadata")]
			public Dictionary<string, string> Metadata { get; set; } = new Dictionary<string, string>();
			[BsonIgnoreIfNull, BsonElement("tags")]
			public List<string>? Tags { get; set; }
			[BsonIgnoreIfNull, BsonElement("description")]
			public TestDescription? Description { get; set; }
			[BsonIgnoreIfNull, BsonElement("recipe")]
			public TestRecipe? Recipe { get; set; }
		}

		private async Task AddTestReportDataAsync(IJob job, IJobStep step, IReadOnlyList<TestDataDocument> data, CancellationToken cancellationToken = default)
		{
			// do not add preflight to temporal data
			if (job.PreflightCommitId != null)
			{
				return;
			}

			// Resolve the telemetry store for the job's stream, if telemetry is enabled and configured.
			TelemetryStoreId telemetryStoreId = default;
			bool emitTelemetry = false;
			if (_telemetryWriter.Enabled && _buildConfig.CurrentValue.TryGetStream(job.StreamId, out StreamConfig? streamConfig) && !streamConfig.TelemetryStoreId.IsEmpty)
			{
				telemetryStoreId = streamConfig.TelemetryStoreId;
				emitTelemetry = true;
			}

			foreach (TestDataDocument document in data)
			{
				AutomatedTestSessionData testSession = BsonSerializer.Deserialize<AutomatedTestSessionData>(document.Data);

				if (testSession.Summary == null)
				{
					throw new Exception($"Missing summary field in test session {document.Key}.");
				}

				if (testSession.Phases == null)
				{
					throw new Exception($"Missing phases field in test session {testSession.Summary.TestName}.");
				}

				if (testSession.Metadata == null)
				{
					throw new Exception($"Missing metadata field in test session {testSession.Summary.TestName}.");
				}

				IReadOnlyList<ITestTagRef>? tags = await AddTestTagsAsync(testSession.Tags, cancellationToken);
				ITestMetaRef metadata = await AddTestMetadataAsync(testSession.Metadata, cancellationToken);
				ITestNameRef testRef = await AddTestAsync(document.Key, testSession.Summary.TestName, metadata.Id, tags?.Select(t => t.Id).ToList(), testSession.Description, document.StreamId, cancellationToken);

				// test recipe
				ITestRecipeRef? recipe = null;
				if (testSession.Recipe != null)
				{
					recipe = await AddTestRecipeAsync(testRef.Id, testSession.Recipe, job, step, document.StreamId, cancellationToken);
				}

				// test session
				TestSessionDocument sessionDoc = new TestSessionDocument(document.StreamId, document.Id, testRef.Id, metadata.Id);
				// job and commit
				sessionDoc.JobId = job.Id;
				sessionDoc.StepId = step.Id;
				sessionDoc.BuildCommitId = document.CommitId;
				// phase outcomes and summary
				sessionDoc.Outcome = testSession.Summary.PhasesUndefinedCount > 0 ? TestOutcome.Unspecified :
					testSession.Summary.PhasesFailedCount > 0 ? TestOutcome.Failure :
						testSession.Summary.PhasesTotalCount > 0 && testSession.Summary.PhasesSucceededCount > 0 ? TestOutcome.Success : TestOutcome.Skipped;
				sessionDoc.PhasesFailedCount = testSession.Summary.PhasesFailedCount;
				sessionDoc.PhasesSucceededCount = testSession.Summary.PhasesSucceededCount;
				sessionDoc.PhasesTotalCount = testSession.Summary.PhasesTotalCount;
				sessionDoc.PhasesUndefinedCount = testSession.Summary.PhasesUndefinedCount;
				// timing
				DateTime startDateTime;
				if (DateTime.TryParse(testSession.Summary.DateTime, out startDateTime))
				{
					sessionDoc.StartDateTime = startDateTime;
				}
				else
				{
					sessionDoc.StartDateTime = DateTime.UtcNow;
				}
				sessionDoc.Duration = TimeSpan.FromSeconds(testSession.Summary.TimeElapseSec);
				// tags
				sessionDoc.Tags = tags?.Select(t => t.Id).ToList();
				// recipe
				sessionDoc.Recipe = recipe?.Id;
				// error fingerprints
				Dictionary<string, List<ITestPhaseRef>> errorFingerprints = new();

				// phase session
				List<TestPhaseSessionDocument> phaseSessions = new();
				// Telemetry inputs
				List<(TestPhaseSessionDocument phaseDoc, string phaseName, IReadOnlyList<ITestTagRef>? tags)> phaseTelemetryInputs = new();
				foreach (AutomatedTestSessionData.TestPhase phase in testSession.Phases)
				{
					ITestPhaseRef phaseRef = await AddTestPhaseAsync(testRef.Id, phase.Key, phase.Name, cancellationToken);

					TestPhaseSessionDocument phaseDoc = new TestPhaseSessionDocument(document.StreamId, sessionDoc.Id, phaseRef.Id, metadata.Id);
					// job and commit
					phaseDoc.JobId = job.Id;
					phaseDoc.StepId = step.Id;
					phaseDoc.BuildCommitId = document.CommitId;
					// outcome and event summary
					phaseDoc.Outcome = phase.Outcome;
					phaseDoc.ErrorFingerprint = phase.Outcome != TestPhaseOutcome.Success? phase.ErrorFingerprint : null;
					phaseDoc.EventStreamPath = phase.EventStreamPath;
					phaseDoc.HasWarning = phase.HasWarning;
					// timing
					if (DateTime.TryParse(phase.DateTime, out startDateTime))
					{
						phaseDoc.StartDateTime = startDateTime;
					}
					else
					{
						phaseDoc.StartDateTime = DateTime.UtcNow;
					}
					phaseDoc.Duration = TimeSpan.FromSeconds(phase.TimeElapseSec);
					// tags
					List<ITestTagRef>? phaseTags = tags?.Where(tag => phase.Tags?.Contains(tag.Name) ?? false).ToList();
					phaseDoc.Tags = phaseTags?.Select(tag => tag.Id).ToList();
					// collect any error fingerprint
					if (phase.Outcome != TestPhaseOutcome.Success && phase.ErrorFingerprint != null && errorFingerprints.Count < 50)
					{
						if (!errorFingerprints.ContainsKey(phase.ErrorFingerprint))
						{
							errorFingerprints.Add(phase.ErrorFingerprint, new List<ITestPhaseRef>() { phaseRef });
						}
						else
						{
							List<ITestPhaseRef>? phases = errorFingerprints.GetValueOrDefault(phase.ErrorFingerprint);
							if (phases != null && phases.Count < 50)
							{
								phases.Add(phaseRef);
							}
						}
					}

					phaseSessions.Add(phaseDoc);

					if (emitTelemetry)
					{
						phaseTelemetryInputs.Add((phaseDoc, phaseRef.Name, phaseTags));
					}
				}
				if (phaseSessions.Count > 0)
				{
					await _testPhaseSessions.InsertManyAsync(phaseSessions, null, cancellationToken);
				}

				if (errorFingerprints.Count > 0)
				{
					sessionDoc.ErrorFingerprints = errorFingerprints.Select(e => new TestErrorfingerprintEntry(e.Key, e.Value.Select(p => p.Key).ToList())).ToList();
				}

				await _testSessions.InsertOneAsync(sessionDoc, null, cancellationToken);

				// Emit test session and phase telemetry.
				if (emitTelemetry)
				{
					string testId = testRef.Id.ToString();
					int totalCount = phaseTelemetryInputs.Count + 1;
					int emittedCount = 0;

					Exception? failure = TryWriteTestTelemetry(telemetryStoreId, () => new TestSessionTelemetry(job, sessionDoc, testRef.Name, metadata.Entries, tags));
					if (failure == null)
					{
						emittedCount++;
						foreach ((TestPhaseSessionDocument phaseDoc, string phaseName, IReadOnlyList<ITestTagRef>? phaseTagRefs) in phaseTelemetryInputs)
						{
							failure = TryWriteTestTelemetry(telemetryStoreId, () => new TestPhaseSessionTelemetry(job, phaseDoc, testId, testRef.Name, phaseName, phaseTagRefs));
							if (failure != null)
							{
								break;
							}
							emittedCount++;
						}
					}

					if (failure != null)
					{
						emitTelemetry = false;
						_logger.LogError(failure, "Failed to publish test telemetry for job: {JobId} step: {StepId} test: {Test}. Abandoned {AbandonedCount} of {TotalCount} events; telemetry disabled for the remainder of this step.", job.Id, step.Id, testRef.Name, totalCount - emittedCount, totalCount);
					}
				}

				// Update test issue occurence tracking
				foreach (KeyValuePair<string, List<ITestPhaseRef>> fingerprint in errorFingerprints)
				{
					IReadOnlyList<ITestIssue> issues = await FindTestIssuesAsync(DateTime.UtcNow.AddDays(-1 * _staticBuildConfig.Value.TestHealthHistoryEvaluationDays), [testRef.Id], fingerprint.Value.Select(p => p.Id).ToArray(), [fingerprint.Key], cancellationToken);
					foreach (ITestPhaseRef phaseRef in fingerprint.Value)
					{
						ITestIssue? lastIssue = issues.FirstOrDefault(i => i is not null && i.Phases.Any(p => p.PhaseId == phaseRef.Id), null);
						if (lastIssue is not null)
						{
							GetTestIssueLogger(lastIssue.Id).LogInformation("Issue reproduced during job: {JobId} step: {StepId} test: {Test} phase: {Phase} (id: {PhaseId})", job.Id, step.Id, testRef.Name, phaseRef.Name, phaseRef.Id);
							await UpdateTestIssueOccurrenceAsync(lastIssue.Id, [phaseRef], cancellationToken);
						}
					}
				}
			}
		}

		/// <summary>
		/// Builds and emits a single telemetry event, guarding against any failure during construction or emission
		/// </summary>
		private Exception? TryWriteTestTelemetry(TelemetryStoreId telemetryStoreId, Func<AbstractTelemetryRecord> telemetryFactory)
		{
			try
			{
				_telemetryWriter.WriteEvent(telemetryStoreId, telemetryFactory());
				return null;
			}
			catch (Exception ex)
			{
				return ex;
			}
		}

		private async Task<ITestMetaRef> AddTestMetadataAsync(IReadOnlyDictionary<string, string> metaData, CancellationToken cancellationToken)
		{
			FilterDefinition<TestMetadataDocument> filter = FilterDefinition<TestMetadataDocument>.Empty;
			FilterDefinitionBuilder<TestMetadataDocument> filterDocBuilder = Builders<TestMetadataDocument>.Filter;
			FilterDefinitionBuilder<TestMetaEntry> metaFilterBuilder = Builders<TestMetaEntry>.Filter;

			foreach (KeyValuePair<string, string> item in metaData)
			{
				filter &= filterDocBuilder.ElemMatch(x => x.Entries, metaFilterBuilder.Eq(i => i.Key, item.Key) & metaFilterBuilder.Eq(i => i.Value, item.Value));
			}
			// Match the exact number of entries
			filter &= filterDocBuilder.Size(x => x.Entries, metaData.Count);

			TestMetadataDocument? meta = await _testMeta.Find(filter).FirstOrDefaultAsync(cancellationToken);

			if (meta == null)
			{
				meta = new TestMetadataDocument(metaData);
				await _testMeta.InsertOneAsync(meta, null, cancellationToken);
			}
			// update only once per day
			else if (meta.LastSeenUtc < DateTime.UtcNow.AddDays(-1))
			{
				UpdateDefinitionBuilder<TestMetadataDocument> updateBuilder = Builders<TestMetadataDocument>.Update;
				List<UpdateDefinition<TestMetadataDocument>> updates = new List<UpdateDefinition<TestMetadataDocument>>();
				updates.Add(updateBuilder.Set(x => x.LastSeenUtc, DateTime.UtcNow));
				await _testMeta.FindOneAndUpdateAsync(x => x.Id == meta.Id, updateBuilder.Combine(updates), null, cancellationToken);
			}

			return meta;
		}

		private async Task<ITestRecipeRef?> AddTestRecipeAsync(TestId nameRef, AutomatedTestSessionData.TestRecipe recipe, IJob job, IJobStep jobStep, StreamId streamId, CancellationToken cancellationToken)
		{
			TemplateId jobTemplate = job.TemplateId;
			string stepName = jobStep.Name;

			// Template annotations first, node annotations override, same merge as the issue service; an empty id means no workflow
			NodeAnnotations annotations = new NodeAnnotations();
			if (_buildConfig.CurrentValue.TryGetStream(streamId, out StreamConfig? streamConfig)
				&& streamConfig.TryGetTemplate(jobTemplate, out TemplateRefConfig? templateConfig))
			{
				annotations.Merge(templateConfig.Annotations);
			}
			if (jobStep.Annotations != null)
			{
				annotations.Merge(jobStep.Annotations);
			}
			WorkflowId? workflow = annotations.WorkflowId;
			if (workflow is { IsEmpty: true })
			{
				workflow = null;
			}

			FilterDefinition<TestRecipeDocument> filter = FilterDefinition<TestRecipeDocument>.Empty;
			FilterDefinitionBuilder<TestRecipeDocument> filterBuilder = Builders<TestRecipeDocument>.Filter;

			filter &= filterBuilder.Eq(i => i.NameRef, nameRef);
			filter &= filterBuilder.Eq(i => i.StreamId, streamId);
			filter &= filterBuilder.Eq(i => i.JobTemplateId, jobTemplate);
			filter &= filterBuilder.Eq(i => i.JobStep, stepName);

			TestRecipeDocument? recipeDoc = await _testRecipes.Find(filter).FirstOrDefaultAsync(cancellationToken);

			if (recipeDoc == null)
			{
				recipeDoc = new TestRecipeDocument(nameRef, streamId, jobTemplate, stepName, recipe.NodeClass, recipe.Version, recipe.TimeoutMinutes ?? 0, workflow);
				if (recipe.Params != null)
				{
					recipeDoc.UpdateParams(recipe.Params);
				}
				await _testRecipes.InsertOneAsync(recipeDoc, null, cancellationToken);
			}
			// update only once per day
			else if (recipeDoc.LastSeenUtc < DateTime.UtcNow.AddDays(-1))
			{
				UpdateDefinitionBuilder<TestRecipeDocument> updateBuilder = Builders<TestRecipeDocument>.Update;
				List<UpdateDefinition<TestRecipeDocument>> updates = new List<UpdateDefinition<TestRecipeDocument>>();
				updates.Add(updateBuilder.Set(x => x.LastSeenUtc, DateTime.UtcNow));
				updates.Add(updateBuilder.Set(x => x.NodeClass, recipe.NodeClass));
				updates.Add(updateBuilder.Set(x => x.Version, recipe.Version));
				updates.Add(updateBuilder.Set(x => x.TimeoutMinutes, recipe.TimeoutMinutes ?? 0));
				updates.Add(updateBuilder.Set(x => x.WorkflowId, workflow));
				if (recipe.Params != null)
				{
					recipeDoc.UpdateParams(recipe.Params);
					updates.Add(updateBuilder.Set(x => x.Params, recipeDoc.Params));
				}
				await _testRecipes.FindOneAndUpdateAsync(x => x.Id == recipeDoc.Id, updateBuilder.Combine(updates), null, cancellationToken);
			}

			return recipeDoc;
		}

		private async Task<IReadOnlyList<ITestTagRef>?> AddTestTagsAsync(IReadOnlyList<string>? tags, CancellationToken cancellationToken)
		{
			if (tags == null)
			{
				return null;
			}

			FilterDefinitionBuilder<TestTagDocument> filterBuilder = Builders<TestTagDocument>.Filter;
			FilterDefinition<TestTagDocument> filter = filterBuilder.In(i => i.Name, tags);

			List<TestTagDocument> storedTags = await _testTags.Find(filter).ToListAsync(cancellationToken);
			if (storedTags.Count > 0)
			{
				// update only once per day
				List<TestTagId> needUpdateTags = storedTags.Where(i => i.LastSeenUtc < DateTime.UtcNow.AddDays(-1)).Select(i => i.Id).ToList();
				if (needUpdateTags.Count > 0)
				{
					UpdateDefinitionBuilder<TestTagDocument> updateBuilder = Builders<TestTagDocument>.Update;
					List<UpdateDefinition<TestTagDocument>> updates = new List<UpdateDefinition<TestTagDocument>>();
					updates.Add(updateBuilder.Set(x => x.LastSeenUtc, DateTime.UtcNow));
					FilterDefinition<TestTagDocument> filter2 = filterBuilder.In(i => i.Id, needUpdateTags);
					await _testTags.UpdateManyAsync(filter2, updateBuilder.Combine(updates), null, cancellationToken);
				}
			}
			// add the missing ones
			List<TestTagDocument> missingTags = tags.Except(storedTags.Select(i => i.Name)).Select(t => new TestTagDocument(t)).ToList();
			if (missingTags.Count > 0 )
			{
				await _testTags.InsertManyAsync(missingTags, null, cancellationToken);
				storedTags.AddRange(missingTags);
			}

			return storedTags;
		}

		private async Task<ITestNameRef> AddTestAsync(string key, string name, TestMetaId metadataId, IReadOnlyList<TestTagId>? tags, AutomatedTestSessionData.TestDescription? description, StreamId streamId, CancellationToken cancellationToken)
		{
			FilterDefinitionBuilder<TestNameDocument> filterBuilder = Builders<TestNameDocument>.Filter;

			TestNameDocument? test = await _tests.Find(filterBuilder.Eq(i => i.Key, key)).FirstOrDefaultAsync(cancellationToken);

			if (test == null)
			{
				test = new TestNameDocument(key, name);
				if (description != null)
				{
					test.AddDescription(description.Team, description.Intent, description.Harness, description.Profile);
				}
				await _tests.InsertOneAsync(test, null, cancellationToken);
			}
			// update only once per day
			else if (test.LastSeenUtc < DateTime.UtcNow.AddDays(-1))
			{
				UpdateDefinitionBuilder<TestNameDocument> updateBuilder = Builders<TestNameDocument>.Update;
				List<UpdateDefinition<TestNameDocument>> updates = new List<UpdateDefinition<TestNameDocument>>();
				updates.Add(updateBuilder.Set(x => x.LastSeenUtc, DateTime.UtcNow));
				updates.Add(updateBuilder.Set(x => x.Name, name));
				if (description != null)
				{
					IReadOnlyList<ITestAudit> queryResult =  await FindTestAuditsAsync([test.Id], null, cancellationToken);
					bool hasAudit = queryResult.Any();
					// update only if no user override was done through audit
					if (!hasAudit || queryResult[0].Team == null)
					{
						updates.Add(updateBuilder.Set(x => x.Team, description.Team));
					}
					if (!hasAudit || queryResult[0].Intent == null)
					{
						updates.Add(updateBuilder.Set(x => x.Intent, description.Intent));
					}
					if (!hasAudit || queryResult[0].Harness == null)
					{
						updates.Add(updateBuilder.Set(x => x.Harness, description.Harness));
					}
					if (!hasAudit || queryResult[0].Profile == null)
					{
						updates.Add(updateBuilder.Set(x => x.Profile, description.Profile));
					}
				}
				await _tests.FindOneAndUpdateAsync(x => x.Id == test.Id, updateBuilder.Combine(updates), null, cancellationToken);
			}

			await AddTestToStreamSessionAsync(test.Id, metadataId, tags, streamId, cancellationToken);

			return test;
		}

		private async Task AddTestToStreamSessionAsync(TestId testRef, TestMetaId metadataId, IReadOnlyList<TestTagId>? tags, StreamId streamId, CancellationToken cancellationToken)
		{
			List<TestSessionStreamDocument> streams = await _testStreams.Find(Builders<TestSessionStreamDocument>.Filter.Eq(x => x.StreamId, streamId)).ToListAsync(cancellationToken);

			if (streams.Count == 0)
			{
				TestSessionStreamDocument streamDoc = new TestSessionStreamDocument(streamId);
				streamDoc.Tests.Add(testRef);
				streamDoc.Metadata.Add(metadataId);
				if (tags != null)
				{
					streamDoc.Tags.AddRange(tags);
				}
				await _testStreams.InsertOneAsync(streamDoc, null, cancellationToken);
			}
			else
			{
				UpdateDefinitionBuilder<TestSessionStreamDocument> updateBuilder = Builders<TestSessionStreamDocument>.Update;
				List<UpdateDefinition<TestSessionStreamDocument>> updates = new List<UpdateDefinition<TestSessionStreamDocument>>();

				TestSessionStreamDocument streamDoc = streams[0];

				if (!streamDoc.Tests.Contains(testRef))
				{
					streamDoc.Tests.Add(testRef);
					updates.Add(updateBuilder.Set(x => x.Tests, streamDoc.Tests));
				}
				if (!streamDoc.Metadata.Contains(metadataId))
				{
					streamDoc.Metadata.Add(metadataId);
					updates.Add(updateBuilder.Set(x => x.Metadata, streamDoc.Metadata));
				}
				if (tags != null)
				{
					List<TestTagId> missingTags = tags.Except(streamDoc.Tags).ToList();
					if (missingTags.Count > 0)
					{
						streamDoc.Tags.AddRange(missingTags);
						updates.Add(updateBuilder.Set(x => x.Tags, streamDoc.Tags));
					}
				}

				if (updates.Count > 0)
				{
					FilterDefinitionBuilder<TestSessionStreamDocument> ebuilder = Builders<TestSessionStreamDocument>.Filter;
					FilterDefinition<TestSessionStreamDocument> efilter = ebuilder.Eq(x => x.StreamId, streamDoc.StreamId);
					await _testStreams.UpdateOneAsync(efilter, updateBuilder.Combine(updates), null, cancellationToken);
				}
			}
		}

		private async Task<ITestPhaseRef> AddTestPhaseAsync(TestId testId, string key, string name, CancellationToken cancellationToken)
		{
			FilterDefinitionBuilder<TestPhaseDocument> filterBuilder = Builders<TestPhaseDocument>.Filter;
			FilterDefinition<TestPhaseDocument> filter = FilterDefinition<TestPhaseDocument>.Empty;

			filter &= filterBuilder.Eq(i => i.TestNameRef, testId);
			filter &= filterBuilder.Eq(i => i.Key, key);

			TestPhaseDocument? phase = await _testPhases.Find(filter).FirstOrDefaultAsync(cancellationToken);

			if (phase == null)
			{
				phase = new TestPhaseDocument(testId, key, name);
				await _testPhases.InsertOneAsync(phase, null, cancellationToken);
			}
			// update only once per day
			else if (phase.LastSeenUtc < DateTime.UtcNow.AddDays(-1))
			{
				UpdateDefinitionBuilder<TestPhaseDocument> updateBuilder = Builders<TestPhaseDocument>.Update;
				List<UpdateDefinition<TestPhaseDocument>> updates = new List<UpdateDefinition<TestPhaseDocument>>();
				updates.Add(updateBuilder.Set(x => x.LastSeenUtc, DateTime.UtcNow));
				updates.Add(updateBuilder.Set(x => x.Name, name));
				await _testPhases.FindOneAndUpdateAsync(filterBuilder.Eq(x => x.Id, phase.Id), updateBuilder.Combine(updates), null, cancellationToken);
			}

			return phase;
		}

		/// <inheritdoc/>
		public async Task<ITestAudit> AddTestAuditAsync(UserId userId, TestId testId, TestAuditOptions options, CancellationToken cancellationToken = default)
		{
			// update previous one(s) and flag them as archive
			UpdateDefinitionBuilder<TestAuditDocument> updateBuilder = Builders<TestAuditDocument>.Update;
			List<UpdateDefinition<TestAuditDocument>> updates = new List<UpdateDefinition<TestAuditDocument>>();
			updates.Add(updateBuilder.Set(x => x.Archived, true));

			await _testAudits.UpdateManyAsync(x => x.TestId == testId && x.Archived == false, updateBuilder.Combine(updates), null, cancellationToken);

			// add new entry
			TestAuditDocument audit = new TestAuditDocument(userId, testId);
			audit.UpdateOptions(options);

			await _testAudits.InsertOneAsync(audit, null, cancellationToken);

			// update test with user override
			if (audit.Team != null || audit.Intent != null || audit.Harness != null || audit.Profile != null)
			{
				UpdateDefinitionBuilder<TestNameDocument> testUpdateBuilder = Builders<TestNameDocument>.Update;
				List<UpdateDefinition<TestNameDocument>> testUpdates = new List<UpdateDefinition<TestNameDocument>>();
				testUpdates.Add(testUpdateBuilder.Set(x => x.LastSeenUtc, DateTime.UtcNow));
				if (audit.Team != null)
				{
					testUpdates.Add(testUpdateBuilder.Set(x => x.Team, audit.Team));
				}
				if (audit.Intent != null)
				{
					testUpdates.Add(testUpdateBuilder.Set(x => x.Intent, audit.Intent));
				}
				if (audit.Harness != null)
				{
					testUpdates.Add(testUpdateBuilder.Set(x => x.Harness, audit.Harness));
				}
				if (audit.Profile != null)
				{
					testUpdates.Add(testUpdateBuilder.Set(x => x.Profile, audit.Profile));
				}
				await _tests.FindOneAndUpdateAsync(x => x.Id == testId, testUpdateBuilder.Combine(testUpdates), null, cancellationToken);
			}

			return audit;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestAudit>> FindTestAuditsAsync(TestId[] testIds, DateTime? minCreateTime = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestAuditDocument> filter = FilterDefinition<TestAuditDocument>.Empty;
			FilterDefinitionBuilder<TestAuditDocument> filterBuilder = Builders<TestAuditDocument>.Filter;
			SortDefinition<TestAuditDocument> sortDefinition = Builders<TestAuditDocument>.Sort.Descending(x => x.Id);

			filter &= filterBuilder.In(x => x.TestId, testIds);

			if (minCreateTime != null)
			{
				TestAuditId minTime = TestAuditId.GenerateNewId(minCreateTime.Value);
				filter &= filterBuilder.Eq(x => x.Archived, false) | filterBuilder.Gte(x => x.Id, minTime);
			}
			else
			{
				filter &= filterBuilder.Eq(x => x.Archived, false);
			}

			List<TestAuditDocument> results = await _testAudits.Find(filter).Sort(sortDefinition).ToListAsync(cancellationToken);

			return results.ConvertAll<ITestAudit>(x => x);
		}

		/// <inheritdoc/>
		public async Task<ITestTeam> RegisterTestTeamAsync(TestTeamOptions options, CancellationToken cancellationToken = default)
		{
			TestTeamDocument team = new TestTeamDocument(options);
			try
			{
				await _testTeams.InsertOneAsync(team, null, cancellationToken);
			}
			catch (MongoWriteException ex) when (ex.WriteError.Category == ServerErrorCategory.DuplicateKey)
			{
				throw await CreateDuplicateNameExceptionAsync(team, ex, cancellationToken);
			}

			return team;
		}

		// The duplicate key error does not say which team holds the key
		private async Task<InvalidOperationException> CreateDuplicateNameExceptionAsync(TestTeamDocument team, MongoWriteException ex, CancellationToken cancellationToken)
		{
			FilterDefinitionBuilder<TestTeamDocument> filterBuilder = Builders<TestTeamDocument>.Filter;
			List<TestTeamDocument> others = await _testTeams.Find(filterBuilder.AnyIn(x => x.NameKeys, team.NameKeys) & filterBuilder.Ne(x => x.Id, team.Id)).ToListAsync(cancellationToken);
			foreach (string text in (team.Aliases ?? []).Prepend(team.Name))
			{
				string key = TestTeamDocument.GetNameKey(text);
				TestTeamDocument? other = others.FirstOrDefault(o => o.NameKeys.Contains(key));
				if (other != null)
				{
					string role = TestTeamDocument.GetNameKey(other.Name) == key ? "the name" : "an alias";
					return new InvalidOperationException($"'{text}' is already {role} of team '{other.Name}'.", ex);
				}
			}
			return new InvalidOperationException($"Team '{team.Name}' already exists.", ex);
		}

		/// <inheritdoc/>
		public async Task<ITestTeam?> UpdateTestTeamAsync(TestTeamId id, TestTeamOptions options, CancellationToken cancellationToken = default)
		{
			TestTeamDocument? team = await _testTeams.Find(x => x.Id == id).FirstOrDefaultAsync(cancellationToken);
			if (team == null)
			{
				return null;
			}

			// A rename keeps the previous name as an alias
			if (!String.IsNullOrWhiteSpace(options.Name) && TestTeamDocument.GetNameKey(options.Name) != TestTeamDocument.GetNameKey(team.Name))
			{
				options.Aliases = [.. options.Aliases ?? [], team.Name];
			}
			team.UpdateOptions(options);
			try
			{
				ReplaceOneResult result = await _testTeams.ReplaceOneAsync(x => x.Id == id, team, new ReplaceOptions(), cancellationToken);
				if (result.MatchedCount == 0)
				{
					return null;
				}
			}
			catch (MongoWriteException ex) when (ex.WriteError.Category == ServerErrorCategory.DuplicateKey)
			{
				throw await CreateDuplicateNameExceptionAsync(team, ex, cancellationToken);
			}

			return team;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestTeam>> FindTestTeamsAsync(TestTeamId[]? ids = null, string[]? names = null, CancellationToken cancellationToken = default)
		{
			FilterDefinitionBuilder<TestTeamDocument> filterBuilder = Builders<TestTeamDocument>.Filter;
			FilterDefinition<TestTeamDocument> filter = FilterDefinition<TestTeamDocument>.Empty;

			if (ids != null && ids.Length > 0)
			{
				filter &= filterBuilder.In(x => x.Id, ids);
			}
			if (names != null && names.Length > 0)
			{
				filter &= filterBuilder.AnyIn(x => x.NameKeys, names.Select(TestTeamDocument.GetNameKey));
			}

			List<TestTeamDocument> results = await _testTeams.Find(filter).ToListAsync(cancellationToken);
			return results.ConvertAll<ITestTeam>(x => x);
		}

		/// <inheritdoc/>
		public async Task<ITestTeam?> DeleteTestTeamAsync(TestTeamId id, CancellationToken cancellationToken = default)
		{
			TestTeamDocument? team = await _testTeams.Find(x => x.Id == id).FirstOrDefaultAsync(cancellationToken);
			if (team != null)
			{
				await _testTeams.DeleteOneAsync(x => x.Id == id, cancellationToken);
			}
			return team;
		}

		/// <inheritdoc/>
		public IAuditLogChannel<TestTeamId> GetTestTeamLogger(TestTeamId teamId)
		{
			return _teamLog[teamId];
		}

		/// <inheritdoc/>
		public async Task<ITestTeam?> RemoveTestTeamWorkflowAsync(TestTeamId teamId, StreamId streamId, CancellationToken cancellationToken = default)
		{
			FilterDefinitionBuilder<TestTeamDocument> filterBuilder = Builders<TestTeamDocument>.Filter;
			UpdateDefinitionBuilder<TestTeamDocument> updateBuilder = Builders<TestTeamDocument>.Update;
			TestTeamDocument? team = await _testTeams.FindOneAndUpdateAsync(filterBuilder.Eq(x => x.Id, teamId), updateBuilder.PullFilter(x => x.Workflows!, w => w.Stream == streamId), new FindOneAndUpdateOptions<TestTeamDocument> { ReturnDocument = ReturnDocument.After }, cancellationToken);
			if (team?.Workflows is { Count: 0 })
			{
				// An empty list is stored as null, as UpdateOptions does
				await _testTeams.UpdateOneAsync(filterBuilder.Eq(x => x.Id, teamId) & filterBuilder.Size(x => x.Workflows!, 0), updateBuilder.Unset(x => x.Workflows), null, cancellationToken);
				team.Workflows = null;
			}
			return team;
		}

		/// <inheritdoc/>
		public async Task ExpireTestTeamsAsync(DateTime expireTime, CancellationToken cancellationToken = default)
		{
			FilterDefinitionBuilder<TestTeamDocument> filterBuilder = Builders<TestTeamDocument>.Filter;
			List<TestTeamDocument> teams = await _testTeams.Find(filterBuilder.Lte(x => x.UpdatedUtc, expireTime)).ToListAsync(cancellationToken);
			if (teams.Count == 0)
			{
				return;
			}

			// The teams a surviving test name resolves to stay
			IAsyncCursor<string?> distinctTeams = await _tests.DistinctAsync(x => x.Team, Builders<TestNameDocument>.Filter.Ne(x => x.Team, null), null, cancellationToken);
			List<string?> teamTexts = await distinctTeams.ToListAsync(cancellationToken);
			List<TestTeamDocument> expired = teams.Where(team => !teamTexts.Any(team.HasName)).ToList();
			if (expired.Count == 0)
			{
				return;
			}

			// The delete re-checks the stamp, an edit since the read keeps the team
			long numDeleted = 0;
			foreach (TestTeamDocument team in expired)
			{
				DeleteResult result = await _testTeams.DeleteOneAsync(filterBuilder.Eq(x => x.Id, team.Id) & filterBuilder.Lte(x => x.UpdatedUtc, expireTime), cancellationToken);
				if (result.DeletedCount > 0)
				{
					numDeleted++;
					_teamLog[team.Id].LogInformation("Team {TeamName} expired, no test resolves to it since its last update on {UpdatedUtc}", team.Name, team.UpdatedUtc);
				}
			}
			_logger.LogInformation("Expired {NumDeleted} test team documents", numDeleted);
		}

		/// <inheritdoc/>
		public async Task<ITestAudit?> RemoveTestAuditNotificationAsync(TestId testId, StreamId streamId, CancellationToken cancellationToken = default)
		{
			TestAuditDocument? audit = await _testAudits.Find(x => x.TestId == testId && x.Archived == false).SortByDescending(x => x.Id).FirstOrDefaultAsync(cancellationToken);
			if (audit?.Notifications is null || !audit.Notifications.Any(n => n.Stream == streamId))
			{
				return audit;
			}

			List<TestNotificationSettingsOptions> notifications = audit.Notifications.Where(n => n.Stream != streamId).Select(n => new TestNotificationSettingsOptions() { Stream = n.Stream, Workflow = n.Workflow }).ToList();
			TestAuditOptions options = new TestAuditOptions()
			{
				EnableSchedule = audit.EnableSchedule,
				LastAuditDate = audit.LastAuditDate,
				IsUnderAudit = audit.IsUnderAudit,
				FollowTeamNotifications = audit.FollowTeamNotifications,
				MutedNotificationStreams = audit.MutedNotificationStreams,
				Owners = ((ITestAudit)audit).Owners?.ToList(),
				Customers = audit.Customers?.ToList(),
				Notifications = notifications.Count > 0 ? notifications : null,
				Team = audit.Team,
				Harness = audit.Harness,
				Intent = audit.Intent,
				Profile = audit.Profile,
				Notes = audit.Notes
			};

			await _testAudits.UpdateOneAsync(x => x.Id == audit.Id, Builders<TestAuditDocument>.Update.Set(x => x.Archived, true), null, cancellationToken);
			TestAuditDocument healed = new TestAuditDocument(HordeServer.Users.KnownUsers.System, testId);
			healed.UpdateOptions(options);
			await _testAudits.InsertOneAsync(healed, null, cancellationToken);
			return healed;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestAudit>> FindTestWithAuditNotificationWorkflowAsync(CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestAuditDocument> filter = FilterDefinition<TestAuditDocument>.Empty;
			FilterDefinitionBuilder<TestAuditDocument> filterBuilder = Builders<TestAuditDocument>.Filter;
			SortDefinition<TestAuditDocument> sortDefinition = Builders<TestAuditDocument>.Sort.Descending(x => x.Id);

			filter &= filterBuilder.Eq(x => x.Archived, false);
			filter &= filterBuilder.Ne(x => x.Notifications, null) | filterBuilder.Eq(x => x.FollowTeamNotifications, true);

			List<TestAuditDocument> results = await _testAudits.Find(filter).Sort(sortDefinition).ToListAsync(cancellationToken);

			return results.ConvertAll<ITestAudit>(x => x);
		}

		/// <inheritdoc/>
		public IAuditLogChannel<TestId> GetTestAuditLogger(TestId testId)
		{
			return _auditLog[testId];
		}

		/// <inheritdoc/>
		public async Task<ITestHealthReport> AddOrUpdateTestHealthReportAsync(TestId testId, StreamId streamId, string testName, ComputedTestHealth testHealth, CancellationToken cancellationToken = default)
		{
			FilterDefinitionBuilder<TestHealthReportDocument> filterBuilder = Builders<TestHealthReportDocument>.Filter;
			FilterDefinition<TestHealthReportDocument> filter = FilterDefinition<TestHealthReportDocument>.Empty;

			filter &= filterBuilder.Eq(i => i.TestId, testId);
			filter &= filterBuilder.Eq(i => i.StreamId, streamId);

			TestHealthReportDocument? healthReport = await _testHealthReports.Find(filter).FirstOrDefaultAsync(cancellationToken);

			if (healthReport == null)
			{
				healthReport = new TestHealthReportDocument(testId, testName, streamId);
				healthReport.State = testHealth.State;
				healthReport.IsHealthy = testHealth.IsHealthy;
				healthReport.SuccessRate = testHealth.SuccessRate;
				healthReport.FailureRate = testHealth.FailureRate;
				healthReport.CatastrophicFailureRate = testHealth.CatastrophicFailureRate;
				healthReport.RedundantErrorRate = testHealth.RedundantErrorRate;
				await _testHealthReports.InsertOneAsync(healthReport, null, cancellationToken);
			}
			else
			{
				UpdateDefinitionBuilder<TestHealthReportDocument> updateBuilder = Builders<TestHealthReportDocument>.Update;
				List<UpdateDefinition<TestHealthReportDocument>> updates = new List<UpdateDefinition<TestHealthReportDocument>>();
				updates.Add(updateBuilder.Set(x => x.LastUpdateDateUtc, DateTime.UtcNow));
				updates.Add(updateBuilder.Set(x => x.TestName, testName));
				updates.Add(updateBuilder.Set(x => x.IsHealthy, testHealth.IsHealthy));
				updates.Add(updateBuilder.Set(x => x.State, testHealth.State));
				updates.Add(updateBuilder.Set(x => x.PreviousState, healthReport.State));
				updates.Add(updateBuilder.Set(x => x.SuccessRate, testHealth.SuccessRate));
				updates.Add(updateBuilder.Set(x => x.FailureRate, testHealth.FailureRate));
				updates.Add(updateBuilder.Set(x => x.CatastrophicFailureRate, testHealth.CatastrophicFailureRate));
				updates.Add(updateBuilder.Set(x => x.RedundantErrorRate, testHealth.RedundantErrorRate));
				FindOneAndUpdateOptions<TestHealthReportDocument> options = new FindOneAndUpdateOptions<TestHealthReportDocument> { IsUpsert = true, ReturnDocument = ReturnDocument.After };
				healthReport = await _testHealthReports.FindOneAndUpdateAsync(filterBuilder.Eq(x => x.Id, healthReport.Id), updateBuilder.Combine(updates), options, cancellationToken);
			}

			return healthReport;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestHealthReport>> FindTestHealthReportsAsync(StreamId[] streamIds, TestId[]? testIds, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestHealthReportDocument> filter = FilterDefinition<TestHealthReportDocument>.Empty;
			FilterDefinitionBuilder<TestHealthReportDocument> filterBuilder = Builders<TestHealthReportDocument>.Filter;

			filter &= filterBuilder.In(i => i.StreamId, streamIds);
			if (testIds is not null)
			{
				filter &= filterBuilder.In(i => i.TestId, testIds);
			}
			
			List<TestHealthReportDocument> healthReports = await _testHealthReports.Find(filter).ToListAsync(cancellationToken);

			return healthReports;
		}

		/// <inheritdoc/>
		public async Task UpdateTestHealthReportNotificationDateAsync(ObjectId reportId, bool resetDate, CancellationToken cancellationToken = default)
		{
			UpdateDefinitionBuilder<TestHealthReportDocument> updateBuilder = Builders<TestHealthReportDocument>.Update;
			List<UpdateDefinition<TestHealthReportDocument>> updates = new List<UpdateDefinition<TestHealthReportDocument>>();
			updates.Add(updateBuilder.Set(x => x.NotificationLastDateUtc, resetDate ? DateTime.UtcNow : null));
			await _testHealthReports.FindOneAndUpdateAsync(x => x.Id == reportId, updateBuilder.Combine(updates), null, cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<ITestIssue>> FindTestIssuesAsync(DateTime minLastSeenTime, TestId[]? testIds, TestPhaseId[]? phaseIds, string[]? fingerprints, CancellationToken cancellationToken = default)
		{
			FilterDefinition<TestIssueDocument> filter = FilterDefinition<TestIssueDocument>.Empty;
			FilterDefinitionBuilder<TestIssueDocument> filterBuilder = Builders<TestIssueDocument>.Filter;
			SortDefinition<TestIssueDocument> sortDefinition = Builders<TestIssueDocument>.Sort.Descending(x => x.Id);

			filter &= filterBuilder.Gte(x => x.LastSeenUtc, minLastSeenTime);
			if (fingerprints is not null)
			{
				filter &= filterBuilder.AnyIn(i => i.ErrorFingerprints, fingerprints);
			}
			if (testIds is not null || phaseIds is not null)
			{
				FilterDefinition<IssuePhaseEntryDocument> filterOccurence = FilterDefinition<IssuePhaseEntryDocument>.Empty;
				FilterDefinitionBuilder<IssuePhaseEntryDocument> occurenceEntryBuilder = Builders<IssuePhaseEntryDocument>.Filter;
				if (testIds is not null)
				{
					filterOccurence &= occurenceEntryBuilder.In(p => p.TestId, testIds);
				}
				if (phaseIds is not null)
				{
					filterOccurence &= occurenceEntryBuilder.In(p => p.PhaseId, phaseIds);
				}
				filter &= filterBuilder.ElemMatch(i => i.Phases, filterOccurence);
			}

			return await _testIssues.Find(filter).Sort(sortDefinition).ToListAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task<ITestIssue?> FindTestIssueAsync(TestIssueId issueId, CancellationToken cancellationToken = default)
		{
			return await _testIssues.Find(Builders<TestIssueDocument>.Filter.Eq(i => i.Id, issueId)).FirstOrDefaultAsync(cancellationToken);
		}

		/// <inheritdoc/>
		public async Task UpdateTestIssueOccurrenceAsync(TestIssueId issue, IReadOnlyList<ITestPhaseRef> phases, CancellationToken cancellationToken = default)
		{
			UpdateDefinitionBuilder<TestIssueDocument> updateBuilder = Builders<TestIssueDocument>.Update;

			await SetIssuePhaseKeysAsync(issue, phases, cancellationToken);

			// AddToSet skips an identical entry; an old entry naming another test stays beside the new one
			await _testIssues.UpdateOneAsync(
				Builders<TestIssueDocument>.Filter.Eq(i => i.Id, issue),
				updateBuilder.Set(i => i.LastSeenUtc, DateTime.UtcNow).AddToSetEach(i => i.Phases, phases.DistinctBy(p => p.Id).Select(p => new IssuePhaseEntryDocument(p.TestNameRef, p.Id, p.Key))), null, cancellationToken);
		}

		/// <summary>
		/// Finds the phases of the entries stored without a key
		/// </summary>
		private async Task<Dictionary<TestPhaseId, ITestPhaseRef>> FindKeylessEntryPhasesAsync(IEnumerable<IIssuePhaseEntry> entries, CancellationToken cancellationToken)
		{
			TestPhaseId[] keyless = entries.Where(p => p.PhaseKey is null).Select(p => p.PhaseId).Distinct().ToArray();
			if (keyless.Length == 0)
			{
				return new Dictionary<TestPhaseId, ITestPhaseRef>();
			}
			return (await FindTestPhasesByIdAsync(keyless, cancellationToken)).ToDictionary(p => p.Id);
		}

		/// <inheritdoc/>
		public async Task ResolveTestIssuePhaseKeysAsync(IReadOnlyList<ITestIssue> issues, CancellationToken cancellationToken = default)
		{
			Dictionary<TestPhaseId, ITestPhaseRef> found = await FindKeylessEntryPhasesAsync(issues.SelectMany(i => i.Phases), cancellationToken);
			long filled = 0;
			foreach (ITestIssue issue in issues)
			{
				Dictionary<TestPhaseId, ITestPhaseRef> refs = new Dictionary<TestPhaseId, ITestPhaseRef>();
				foreach (IIssuePhaseEntry entry in issue.Phases.Where(p => p.PhaseKey is null))
				{
					if (found.TryGetValue(entry.PhaseId, out ITestPhaseRef? phase) && entry is IssuePhaseEntryDocument document)
					{
						document.PhaseKey = phase.Key;
						refs[phase.Id] = phase;
					}
				}
				if (refs.Count > 0)
				{
					filled += await SetIssuePhaseKeysAsync(issue.Id, refs.Values.ToList(), cancellationToken);
				}
			}

			if (filled > 0)
			{
				_logger.LogInformation("Filled the phase key of {Count} test issue phase entries", filled);
			}
		}

		/// <summary>
		/// Fills the key on existing key-less entries, never adds an entry
		/// </summary>
		/// <returns>The number of entries filled</returns>
		private async Task<long> SetIssuePhaseKeysAsync(TestIssueId issue, IReadOnlyList<ITestPhaseRef> phases, CancellationToken cancellationToken)
		{
			FilterDefinitionBuilder<TestIssueDocument> filterBuilder = Builders<TestIssueDocument>.Filter;
			FilterDefinitionBuilder<IssuePhaseEntryDocument> entryFilterBuilder = Builders<IssuePhaseEntryDocument>.Filter;

			long filled = 0;
			foreach (ITestPhaseRef phase in phases.DistinctBy(p => p.Id))
			{
				// Skipped when the phase already has a keyed entry; the self-heal drops the key-less one
				UpdateResult result = await _testIssues.UpdateOneAsync(
					filterBuilder.Eq(i => i.Id, issue) & filterBuilder.ElemMatch(i => i.Phases, entryFilterBuilder.Eq(p => p.PhaseId, phase.Id) & entryFilterBuilder.Exists(p => p.PhaseKey, false))
						& !filterBuilder.ElemMatch(i => i.Phases, entryFilterBuilder.Eq(p => p.PhaseId, phase.Id) & entryFilterBuilder.Exists(p => p.PhaseKey, true)),
					Builders<TestIssueDocument>.Update.Set("p.$.k", phase.Key), null, cancellationToken);
				filled += result.ModifiedCount;
			}
			return filled;
		}

		/// <summary>
		/// Removes the entries of the given phases and the entries of the given tests from an issue, deleting the issue when none is left
		/// </summary>
		private async Task<bool> RemoveTestIssuePhaseEntriesAsync(TestIssueId issue, TestPhaseId[] phases, TestId[] tests, string reason, CancellationToken cancellationToken)
		{
			FilterDefinitionBuilder<TestIssueDocument> filterBuilder = Builders<TestIssueDocument>.Filter;
			FilterDefinitionBuilder<IssuePhaseEntryDocument> entryFilterBuilder = Builders<IssuePhaseEntryDocument>.Filter;
			FilterDefinition<IssuePhaseEntryDocument> entryFilter = entryFilterBuilder.In(o => o.PhaseId, phases);
			if (tests.Length > 0)
			{
				entryFilter = phases.Length > 0 ? entryFilter | entryFilterBuilder.In(o => o.TestId, tests) : entryFilterBuilder.In(o => o.TestId, tests);
			}
			UpdateDefinition<TestIssueDocument> update = Builders<TestIssueDocument>.Update.PullFilter(i => i.Phases, entryFilter);
			FindOneAndUpdateOptions<TestIssueDocument> options = new FindOneAndUpdateOptions<TestIssueDocument> { ReturnDocument = ReturnDocument.After };

			TestIssueDocument? result = await _testIssues.FindOneAndUpdateAsync(filterBuilder.Eq(i => i.Id, issue), update, options, cancellationToken);
			if (result is null)
			{
				return false;
			}

			bool deleted = result.Phases.Count == 0 && await DeleteTestIssueIfEmptyAsync(issue, cancellationToken);
			List<string> removed = new List<string>();
			if (phases.Length > 0)
			{
				removed.Add($"phases {String.Join(", ", phases.Select(p => p.ToString()))}");
			}
			if (tests.Length > 0)
			{
				removed.Add($"the entries of tests {String.Join(", ", tests.Select(t => t.ToString()))}");
			}
			GetTestIssueLogger(issue).LogInformation("Removed {Entries} from the issue: {Reason}, issue deleted: {Deleted}", String.Join(" and ", removed), reason, deleted);
			return deleted;
		}

		/// <summary>
		/// Deletes an issue unless it has gained a phase entry since it was last read
		/// </summary>
		internal async Task<bool> DeleteTestIssueIfEmptyAsync(TestIssueId issue, CancellationToken cancellationToken)
		{
			FilterDefinitionBuilder<TestIssueDocument> filterBuilder = Builders<TestIssueDocument>.Filter;
			DeleteResult result = await _testIssues.DeleteOneAsync(filterBuilder.Eq(i => i.Id, issue) & (filterBuilder.Size(i => i.Phases, 0) | filterBuilder.Exists(i => i.Phases, false)), cancellationToken);
			return result.DeletedCount > 0;
		}

		/// <inheritdoc/>
		public async Task<ITestIssue?> UnlinkTestIssuePhaseAsync(TestIssueId issue, TestPhaseId[] phases, CancellationToken cancellationToken = default)
		{
			FilterDefinitionBuilder<TestIssueDocument> filterBuilder = Builders<TestIssueDocument>.Filter;
			UpdateDefinitionBuilder<TestIssueDocument> updateBuilder = Builders<TestIssueDocument>.Update;
			FilterDefinitionBuilder<IssuePhaseEntryDocument> occurenceEntryBuilder = Builders<IssuePhaseEntryDocument>.Filter;
			UpdateDefinition<TestIssueDocument> update = updateBuilder.PullFilter(i => i.Phases, occurenceEntryBuilder.In(o => o.PhaseId, phases));

			FindOneAndUpdateOptions<TestIssueDocument> options = new FindOneAndUpdateOptions<TestIssueDocument> { ReturnDocument = ReturnDocument.After };
			TestIssueDocument? result = await _testIssues.FindOneAndUpdateAsync(filterBuilder.Eq(i => i.Id, issue), update, options, cancellationToken);
			if (result is not null && result.Phases.Count == 0)
			{
				await _testIssues.DeleteOneAsync(filterBuilder.Eq(i => i.Id, issue), cancellationToken);
				return null;
			}
			return result;
		}

		/// <inheritdoc/>
		public async Task<ITestIssue> AddTestIssueAsync(string[] fingerprints, CancellationToken cancellationToken = default)
		{
			TestIssueDocument issue = new TestIssueDocument(fingerprints);
			await _testIssues.InsertOneAsync(issue, null, cancellationToken);
			return issue;
		}

		/// <inheritdoc/>
		public async Task UpdateTestIssueOptionalDataAsync(TestIssueId issue, TestIssueOptionalData data, CancellationToken cancellationToken = default)
		{
			FilterDefinitionBuilder<TestIssueDocument> filterBuilder = Builders<TestIssueDocument>.Filter;
			UpdateDefinitionBuilder<TestIssueDocument> updateBuilder = Builders<TestIssueDocument>.Update;
			UpdateDefinition<TestIssueDocument> update = updateBuilder
				.Set(i => i.ErrorFingerprints, data.ErrorFingerprints)
				.Set(i => i.JobIssueIds, data.JobIssueIds)
				.Set(i => i.Summary, data.Summary)
				.Set(i => i.Notes, data.Notes)
				.Set(i => i.ExternalIssueKey, data.ExternalIssueKey);

			await _testIssues.UpdateOneAsync(filterBuilder.Eq(i => i.Id, issue), update, null, cancellationToken);
		}

		/// <inheritdoc/>
		public IAuditLogChannel<TestIssueId> GetTestIssueLogger(TestIssueId issueId)
		{
			return _issueLog[issueId];
		}

		/// <inheritdoc/>
		public async Task<bool> UpdateAsync(int retainMonths, CancellationToken cancellationToken)
		{
			await ExpireTestDataAsync(retainMonths, cancellationToken);

			if (_lastSelfHealUtc < DateTime.UtcNow.AddDays(-1))
			{
				await SelfHealAsync(cancellationToken);
				_lastSelfHealUtc = DateTime.UtcNow;
			}

			return true;
		}

		/// <inheritdoc/>
		public async Task SelfHealAsync(CancellationToken cancellationToken = default)
		{
			// Test issue phase entries: fill the phase key missing on entries written before the key existed, drop duplicates left by a server rollback, remove entries whose phase is gone
			{
				FilterDefinitionBuilder<TestIssueDocument> filterBuilder = Builders<TestIssueDocument>.Filter;
				FilterDefinitionBuilder<IssuePhaseEntryDocument> entryFilterBuilder = Builders<IssuePhaseEntryDocument>.Filter;

				List<TestIssueDocument> issues = await _testIssues.Find(filterBuilder.ElemMatch(i => i.Phases, entryFilterBuilder.Exists(p => p.PhaseKey, false))).ToListAsync(cancellationToken);
				Dictionary<TestPhaseId, ITestPhaseRef> found = await FindKeylessEntryPhasesAsync(issues.SelectMany(i => i.Phases), cancellationToken);

				int filled = 0;
				int duplicates = 0;
				int orphans = 0;
				int deletedIssues = 0;
				foreach (TestIssueDocument issue in issues)
				{
					HashSet<TestPhaseId> keyed = issue.Phases.Where(p => p.PhaseKey is not null).Select(p => p.PhaseId).ToHashSet();
					List<ITestPhaseRef> toFill = new List<ITestPhaseRef>();
					List<TestPhaseId> duplicated = new List<TestPhaseId>();
					List<TestPhaseId> gone = new List<TestPhaseId>();
					foreach (IGrouping<TestPhaseId, IssuePhaseEntryDocument> group in issue.Phases.Where(p => p.PhaseKey is null).GroupBy(p => p.PhaseId))
					{
						bool hasKeyed = keyed.Contains(group.Key);
						int extra = group.Count() - (hasKeyed ? 0 : 1);
						if (extra > 0)
						{
							duplicated.Add(group.Key);
							duplicates += extra;
						}
						if (hasKeyed)
						{
							continue;
						}
						if (found.TryGetValue(group.Key, out ITestPhaseRef? phase))
						{
							toFill.Add(phase);
							filled++;
						}
						else
						{
							gone.Add(group.Key);
							orphans++;
						}
					}

					if (toFill.Count > 0)
					{
						await SetIssuePhaseKeysAsync(issue.Id, toFill, cancellationToken);
					}
					if (duplicated.Count > 0)
					{
						await _testIssues.UpdateOneAsync(filterBuilder.Eq(i => i.Id, issue.Id), Builders<TestIssueDocument>.Update.PullFilter(i => i.Phases, entryFilterBuilder.In(p => p.PhaseId, duplicated) & entryFilterBuilder.Exists(p => p.PhaseKey, false)), null, cancellationToken);
					}
					if (gone.Count > 0 && await RemoveTestIssuePhaseEntriesAsync(issue.Id, gone.ToArray(), [], "phase no longer exists", cancellationToken))
					{
						deletedIssues++;
					}
				}

				if (filled > 0 || duplicates > 0 || orphans > 0 || deletedIssues > 0)
				{
					_logger.LogInformation("Test issue phase entries healed in {Issues} issues: {Filled} keys filled, {Duplicates} duplicates dropped, {Orphans} orphans removed, {Deleted} issues deleted", issues.Count, filled, duplicates, orphans, deletedIssues);
				}
			}
		}

		static async Task<long> ExpireCollectionAsync<DocType>(IMongoCollection<DocType> collection, DateTime expireTime, CancellationToken cancellationToken) where DocType : ITestExpire
		{
			FilterDefinitionBuilder<DocType> filterBuilder = Builders<DocType>.Filter;
			FilterDefinition<DocType> filter = filterBuilder.Empty;
			filter &= filterBuilder.Lte(x => x.LastSeenUtc, expireTime);
			DeleteResult result = await collection.DeleteManyAsync(filter, cancellationToken);

			return result.DeletedCount;
		}

		private async Task ExpireTestDataAsync(int retainMonths, CancellationToken cancellationToken)
		{
			if (retainMonths <= 0)
			{
				return;
			}

			DateTime expireTime = DateTime.UtcNow.AddMonths(-retainMonths);

			// expire and prune root test data
			long testsExpired = await ExpireCollectionAsync(_tests, expireTime, cancellationToken);
			List<TestPhaseId> expiringPhaseIds = await _testPhases.Find(Builders<TestPhaseDocument>.Filter.Lte(x => x.LastSeenUtc, expireTime)).Project(x => x.Id).ToListAsync(cancellationToken);
			long phasesExpired = await ExpireCollectionAsync(_testPhases, expireTime, cancellationToken);
			long metadataExpired = await ExpireCollectionAsync(_testMeta, expireTime, cancellationToken);
			long tagsExpired = await ExpireCollectionAsync(_testTags, expireTime, cancellationToken);
			long recipesExpired = await ExpireCollectionAsync(_testRecipes, expireTime, cancellationToken);
			long issuesExpired = await ExpireCollectionAsync(_testIssues, expireTime, cancellationToken);

			// remove issue entries of the expired phases
			foreach (TestPhaseId[] chunk in expiringPhaseIds.Chunk(MaxPhaseIdsPerIssueQuery))
			{
				FilterDefinitionBuilder<TestIssueDocument> filterBuilder = Builders<TestIssueDocument>.Filter;
				List<TestIssueDocument> issues = await _testIssues.Find(filterBuilder.ElemMatch(i => i.Phases, Builders<IssuePhaseEntryDocument>.Filter.In(p => p.PhaseId, chunk))).ToListAsync(cancellationToken);
				HashSet<TestPhaseId> chunkIds = chunk.ToHashSet();
				foreach (TestIssueDocument issue in issues)
				{
					TestPhaseId[] held = issue.Phases.Select(p => p.PhaseId).Where(chunkIds.Contains).Distinct().ToArray();
					await RemoveTestIssuePhaseEntriesAsync(issue.Id, held, [], "phase expired", cancellationToken);
				}
			}

			// After the test names expired, and daily for the teams edited away from their tests
			if (testsExpired > 0 || _lastTeamExpireUtc < DateTime.UtcNow.AddDays(-1))
			{
				await ExpireTestTeamsAsync(expireTime, cancellationToken);
				_lastTeamExpireUtc = DateTime.UtcNow;
			}

			// Check whether we need to prune
			if (testsExpired > 0 || phasesExpired > 0 || metadataExpired > 0 || tagsExpired > 0 || recipesExpired > 0 || issuesExpired > 0)
			{
				_logger.LogInformation("Expired {TestsExpired} tests, {PhasesExpired} suites, {MetadataExpired} meta, {TagsExpired} tags, {RecipesExpired} recipes, {IssuesExpired} issues", testsExpired, phasesExpired, metadataExpired, tagsExpired, recipesExpired, issuesExpired);
				await PruneDataAsync(cancellationToken);
			}

			// expire test data documents
			{
				ObjectId dataExpireTime = ObjectId.GenerateNewId(expireTime);

				FilterDefinition<TestDataDocument> filter = FilterDefinition<TestDataDocument>.Empty;
				FilterDefinitionBuilder<TestDataDocument> filterBuilder = Builders<TestDataDocument>.Filter;
				filter &= filterBuilder.Lte(x => x.Id!, dataExpireTime);
				DeleteResult result = await _testDataDocuments.DeleteManyAsync(filter, null, cancellationToken);
				if (result.DeletedCount > 0)
				{
					_logger.LogInformation("Expired {NumDeleted} test data documents", result.DeletedCount);
				}
			}

			// expire test sessions
			{
				TestSessionId sessionExpireTime = TestSessionId.GenerateNewId(expireTime);

				FilterDefinition<TestSessionDocument> filter = FilterDefinition<TestSessionDocument>.Empty;
				FilterDefinitionBuilder<TestSessionDocument> filterBuilder = Builders<TestSessionDocument>.Filter;
				filter &= filterBuilder.Lte(x => x.Id!, sessionExpireTime);
				DeleteResult result = await _testSessions.DeleteManyAsync(filter, cancellationToken);
				if (result.DeletedCount > 0)
				{
					_logger.LogInformation("Expired {NumDeleted} test session documents", result.DeletedCount);
				}
			}

			// expire test phase sessions
			{
				TestPhaseSessionId sessionExpireTime = TestPhaseSessionId.GenerateNewId(expireTime);
				FilterDefinition<TestPhaseSessionDocument> filter = FilterDefinition<TestPhaseSessionDocument>.Empty;
				FilterDefinitionBuilder<TestPhaseSessionDocument> filterBuilder = Builders<TestPhaseSessionDocument>.Filter;
				filter &= filterBuilder.Lte(x => x.Id!, sessionExpireTime);
				DeleteResult result = await _testPhaseSessions.DeleteManyAsync(filter, cancellationToken);
				if (result.DeletedCount > 0)
				{
					_logger.LogInformation("Expired {NumDeleted} test phase session documents", result.DeletedCount);
				}
			}

			// expire test audits
			{
				TestAuditId auditExpireTime = TestAuditId.GenerateNewId(expireTime);
				FilterDefinition<TestAuditDocument> filter = FilterDefinition<TestAuditDocument>.Empty;
				FilterDefinitionBuilder<TestAuditDocument> filterBuilder = Builders<TestAuditDocument>.Filter;
				filter &= filterBuilder.Eq(x => x.Archived, true);
				filter &= filterBuilder.Lte(x => x.Id!, auditExpireTime);
				DeleteResult result = await _testAudits.DeleteManyAsync(filter, cancellationToken);
				if (result.DeletedCount > 0)
				{
					_logger.LogInformation("Expired {NumDeleted} test audit documents", result.DeletedCount);
				}
			}
		}

		/// <inheritdoc/>
		public async Task PruneDataAsync(CancellationToken cancellationToken = default)
		{
			HashSet<TestId> testIds = new HashSet<TestId>();
			IAsyncCursor<TestId> distinctTests = await _tests.DistinctAsync(x => x.Id, Builders<TestNameDocument>.Filter.Empty, null, cancellationToken);
			foreach (TestId testId in await distinctTests.ToListAsync(cancellationToken))
			{
				testIds.Add(testId);
			}
			_logger.LogInformation("Test data pruning to {TestIdCount} test name ids", testIds.Count);

			HashSet<TestMetaId> metadataIds = new HashSet<TestMetaId>();
			IAsyncCursor<TestMetaId> distinctMetadata = await _testMeta.DistinctAsync(x => x.Id, Builders<TestMetadataDocument>.Filter.Empty, null, cancellationToken);
			foreach (TestMetaId metaId in await distinctMetadata.ToListAsync(cancellationToken))
			{
				metadataIds.Add(metaId);
			}
			_logger.LogInformation("Test data pruning to {MetadataIdCount} test metadata ids", metadataIds.Count);

			HashSet<TestTagId> tagIds = new HashSet<TestTagId>();
			IAsyncCursor<TestTagId> distinctTags = await _testTags.DistinctAsync(x => x.Id, Builders<TestTagDocument>.Filter.Empty, null, cancellationToken);
			foreach (TestTagId tagId in await distinctTags.ToListAsync(cancellationToken))
			{
				tagIds.Add(tagId);
			}
			_logger.LogInformation("Test data pruning to {TagIdCount} test tag ids", tagIds.Count);

			HashSet<TestRecipeId> recipeIds = new HashSet<TestRecipeId>();
			IAsyncCursor<TestRecipeId> distinctRecipes = await _testRecipes.DistinctAsync(x => x.Id, Builders<TestRecipeDocument>.Filter.Empty, null, cancellationToken);
			foreach (TestRecipeId recipeId in await distinctRecipes.ToListAsync(cancellationToken))
			{
				recipeIds.Add(recipeId);
			}
			_logger.LogInformation("Test data pruning to {RecipeIdCount} test recipe ids", recipeIds.Count);

			HashSet<TestIssueId> issueIds = new HashSet<TestIssueId>();
			IAsyncCursor<TestIssueId> distinctIssues = await _testIssues.DistinctAsync(x => x.Id, Builders<TestIssueDocument>.Filter.Empty, null, cancellationToken);
			foreach (TestIssueId issueId in await distinctIssues.ToListAsync(cancellationToken))
			{
				issueIds.Add(issueId);
			}
			_logger.LogInformation("Test data pruning to {IssueIdCount} test issue ids", issueIds.Count);

			int testStreamsDeleted = 0;

			// update test session streams
			{
				List<TestSessionStreamDocument> testStreams = await _testStreams.Find(Builders<TestSessionStreamDocument>.Filter.Empty).ToListAsync(cancellationToken);
				foreach (TestSessionStreamDocument stream in testStreams)
				{
					List<TestId> tests = stream.Tests.Where(x => testIds.Contains(x)).ToList();
					if (tests.Count == 0)
					{
						await _testStreams.DeleteOneAsync(x => x.Id == stream.Id, cancellationToken);
						testStreamsDeleted++;
						continue;
					}

					List<TestMetaId> metadata = stream.Metadata.Where(x => metadataIds.Contains(x)).ToList();
					List<TestTagId> tags = stream.Tags.Where(x => tagIds.Contains(x)).ToList();
					if (tests.Count != stream.Tests.Count || metadata.Count != stream.Metadata.Count || tags.Count != stream.Tags.Count)
					{
						UpdateDefinitionBuilder<TestSessionStreamDocument> updateBuilder = Builders<TestSessionStreamDocument>.Update;
						List<UpdateDefinition<TestSessionStreamDocument>> updates = new List<UpdateDefinition<TestSessionStreamDocument>>();

						if (tests.Count != stream.Tests.Count)
						{
							updates.Add(updateBuilder.Set(x => x.Tests, tests));
						}
						if (metadata.Count != stream.Metadata.Count)
						{
							updates.Add(updateBuilder.Set(x => x.Metadata, metadata));
						}
						if (tags.Count != stream.Tags.Count)
						{
							updates.Add(updateBuilder.Set(x => x.Tags, tags));
						}

						await _testStreams.FindOneAndUpdateAsync(x => x.Id == stream.Id, updateBuilder.Combine(updates), null, cancellationToken);
					}
				}
			}

			if (testStreamsDeleted > 0)
			{
				_logger.LogInformation("Pruned {TestStreamDeleteCount} test session streams", testStreamsDeleted);
			}

			// pruned all audits related to tests that were NOT kept
			{
				FilterDefinition<TestAuditDocument> filter = FilterDefinition<TestAuditDocument>.Empty;
				FilterDefinitionBuilder<TestAuditDocument> filterBuilder = Builders<TestAuditDocument>.Filter;
				filter &= filterBuilder.Nin(x => x.TestId, testIds);
				DeleteResult result = await _testAudits.DeleteManyAsync(filter, cancellationToken);
				if (result.DeletedCount > 0)
				{
					_logger.LogInformation("Pruned {NumDeleted} test audit documents", result.DeletedCount);
				}
			}
			// pruned all test health reports related to tests that were NOT kept
			{
				FilterDefinition<TestHealthReportDocument> filter = FilterDefinition<TestHealthReportDocument>.Empty;
				FilterDefinitionBuilder<TestHealthReportDocument> filterBuilder = Builders<TestHealthReportDocument>.Filter;
				filter &= filterBuilder.Nin(x => x.TestId, testIds);
				DeleteResult result = await _testHealthReports.DeleteManyAsync(filter, cancellationToken);
				if (result.DeletedCount > 0)
				{
					_logger.LogInformation("Pruned {NumDeleted} test health report documents", result.DeletedCount);
				}
			}
			// pruned all test issue phase entries related to tests or phases that were NOT kept
			{
				// The issues are read first: a test or a phase created after this read is not in them, so it is never taken for a missing one
				List<TestIssueDocument> issues = await _testIssues.Find(Builders<TestIssueDocument>.Filter.Empty).ToListAsync(cancellationToken);
				TestId[] entryTestIds = issues.SelectMany(i => i.Phases).Select(p => p.TestId).Distinct().ToArray();
				TestPhaseId[] entryPhaseIds = issues.SelectMany(i => i.Phases).Select(p => p.PhaseId).Distinct().ToArray();
				HashSet<TestId> keptTestIds = (await _tests.Find(Builders<TestNameDocument>.Filter.In(x => x.Id, entryTestIds)).Project(x => x.Id).ToListAsync(cancellationToken)).ToHashSet();
				HashSet<TestPhaseId> keptPhaseIds = (await FindTestPhasesByIdAsync(entryPhaseIds, cancellationToken)).Select(p => p.Id).ToHashSet();

				int entriesRemoved = 0;
				int issuesDeleted = 0;
				foreach (TestIssueDocument issue in issues)
				{
					TestId[] goneTests = issue.Phases.Select(p => p.TestId).Where(t => !keptTestIds.Contains(t)).Distinct().ToArray();
					TestPhaseId[] gonePhases = issue.Phases.Select(p => p.PhaseId).Where(p => !keptPhaseIds.Contains(p)).Distinct().ToArray();
					if (goneTests.Length == 0 && gonePhases.Length == 0)
					{
						continue;
					}

					entriesRemoved += issue.Phases.Count(p => !keptTestIds.Contains(p.TestId) || !keptPhaseIds.Contains(p.PhaseId));
					if (await RemoveTestIssuePhaseEntriesAsync(issue.Id, gonePhases, goneTests, "test or phase no longer exists", cancellationToken))
					{
						issuesDeleted++;
					}
				}
				if (entriesRemoved > 0)
				{
					_logger.LogInformation("Pruned {NumRemoved} test issue phase entries, {NumDeleted} test issues deleted", entriesRemoved, issuesDeleted);
				}
			}
		}
	}
}
