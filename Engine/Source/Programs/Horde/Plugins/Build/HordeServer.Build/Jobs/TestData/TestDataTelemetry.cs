// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel.DataAnnotations.Schema;
using EpicGames.Analytics;
using EpicGames.Analytics.Telemetry;
using TelemetryEventAttribute = EpicGames.Analytics.Telemetry.TelemetryEventAttribute;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Jobs.TestData;
using EpicGames.Horde.Streams;

namespace HordeServer.Jobs.TestData
{
	/// <summary>
	/// Record used for Test Session telemetry. Models a <see cref="ITestSession"/>.
	/// </summary>
	/// <remarks>Modifications to this record's structure should be versioned appropriately through <see cref="AbstractTelemetryRecord.SchemaVersion"/>, and call sites should continue to publish in a backwards compatible manner.</remarks>
	[AnalyticsTableGen]
	[Table("horde.testdata_test_session", Schema = "ingest")]
	[TelemetryEvent(DefaultEventName)]
	public record TestSessionTelemetry : AbstractTelemetryRecord
	{
		/// <summary>
		/// The test session id.
		/// </summary>
		[Column("session_id")]
		public string SessionId { get; init; }

		/// <summary>
		/// The stream of the test session.
		/// </summary>
		[Column("stream_id")]
		public StreamId StreamId { get; init; }

		/// <summary>
		/// The template of the owning job.
		/// </summary>
		[Column("template_id")]
		public TemplateId TemplateId { get; init; }

		/// <summary>
		/// The owning job id.
		/// </summary>
		[Column("job_id")]
		public JobId JobId { get; init; }

		/// <summary>
		/// The owning job step id.
		/// </summary>
		[Column("step_id")]
		public string StepId { get; init; }

		/// <summary>
		/// The reference id of the test name. <see cref="ITestSession.NameRef"/>.
		/// </summary>
		[Column("test_id")]
		public string TestId { get; init; }

		/// <summary>
		/// The name of the test.
		/// </summary>
		[Column("test_name")]
		public string TestName { get; init; }

		/// <summary>
		/// The metadata reference id associated with the test session.
		/// </summary>
		[Column("metadata_id")]
		public string MetadataId { get; init; }

		/// <summary>
		/// The metadata key/value pairs associated with the test session.
		/// </summary>
		[Column("metadata")]
		public TestMetaEntryTelemetry[] Metadata { get; init; }

		/// <summary>
		/// The recipe reference id associated with the test session, if any.
		/// </summary>
		[Column("recipe_id")]
		public string? RecipeId { get; init; }

		/// <summary>
		/// The reference id of the test data document backing this session.
		/// </summary>
		[Column("test_data_id")]
		public string TestDataId { get; init; }

		/// <summary>
		/// The names of the tags associated with the test session.
		/// </summary>
		[Column("tags")]
		public string[] Tags { get; init; }

		/// <summary>
		/// The build commit the test ran against. <see cref="ITestSession.BuildCommitId"/>.
		/// </summary>
		[Column("commit_id")]
		public string CommitId { get; init; }

		/// <summary>
		/// The order of the build commit the test ran against.
		/// </summary>
		[Column("commit_order")]
		public int CommitOrder { get; init; }

		/// <summary>
		/// The time the test session started.
		/// </summary>
		[Column("start_time_utc")]
		public DateTime StartTimeUtc { get; init; }

		/// <summary>
		/// The duration of the test session, in seconds.
		/// </summary>
		[Column("duration")]
		public float Duration { get; init; }

		/// <summary>
		/// The outcome of the test session.
		/// </summary>
		[Column("outcome")]
		public TestOutcome Outcome { get; init; }

		/// <summary>
		/// The total number of phases in the test session.
		/// </summary>
		[Column("phases_total_count")]
		public int PhasesTotalCount { get; init; }

		/// <summary>
		/// The number of phases that succeeded during the test session.
		/// </summary>
		[Column("phases_succeeded_count")]
		public int PhasesSucceededCount { get; init; }

		/// <summary>
		/// The number of phases left undefined during the test session.
		/// </summary>
		[Column("phases_undefined_count")]
		public int PhasesUndefinedCount { get; init; }

		/// <summary>
		/// The number of phases that failed during the test session.
		/// </summary>
		[Column("phases_failed_count")]
		public int PhasesFailedCount { get; init; }

		/// <summary>
		/// The unique error fingerprint keys collected from the session's phases.
		/// </summary>
		[Column("error_fingerprints")]
		public string[] ErrorFingerprints { get; init; }

		/// <summary>
		/// Default event name for the TestSessionTelemetry.
		/// </summary>
		public const string DefaultEventName = "TestData.TestSession";

		/// <summary>
		/// Current schema version.
		/// </summary>
		public static readonly int CurrentSchemaVersion = 1;

		/// <summary>
		/// Default constructor for an empty telemetry object.
		/// </summary>
		/// <remarks>This constructor is effectively reserved for ORM mapping.</remarks>
		public TestSessionTelemetry() : base(DefaultEventName, CurrentSchemaVersion)
		{
			SessionId = String.Empty;
			StreamId = new StreamId(String.Empty);
			TemplateId = new TemplateId(String.Empty);
			JobId = JobId.Empty;
			StepId = String.Empty;
			TestId = String.Empty;
			TestName = String.Empty;
			MetadataId = String.Empty;
			Metadata = [];
			TestDataId = String.Empty;
			Tags = [];
			CommitId = String.Empty;
			CommitOrder = 0;
			StartTimeUtc = DateTime.UtcNow;
			Duration = 0;
			Outcome = TestOutcome.Unspecified;
			PhasesTotalCount = 0;
			PhasesSucceededCount = 0;
			PhasesUndefinedCount = 0;
			PhasesFailedCount = 0;
			ErrorFingerprints = [];
		}

		/// <summary>
		/// Constructs a TestSession telemetry event.
		/// </summary>
		/// <param name="job">The owning job.</param>
		/// <param name="session">The test session to base this telemetry event on.</param>
		/// <param name="testName">The name of the test.</param>
		/// <param name="metadata">The key/value pairs referenced by the session's metadata.</param>
		/// <param name="tags">The tags referenced by the session, resolved so their names can be published rather than their ids.</param>
		public TestSessionTelemetry(IJob job, ITestSession session, string testName, IReadOnlyList<ITestMetaEntry> metadata, IReadOnlyList<ITestTagRef>? tags) : base(DefaultEventName, CurrentSchemaVersion)
		{
			SessionId = session.Id.ToString();
			StreamId = session.StreamId;
			TemplateId = job.TemplateId;
			JobId = session.JobId;
			StepId = session.StepId.ToString();
			TestId = session.NameRef.ToString();
			TestName = testName;
			MetadataId = session.Metadata.ToString();
			Metadata = metadata.Select(m => new TestMetaEntryTelemetry(m)).ToArray();
			RecipeId = session.Recipe?.ToString();
			TestDataId = session.TestDataId.ToString();
			Tags = tags?.Select(t => t.Name).ToArray() ?? [];
			CommitId = session.BuildCommitId.Name;
			CommitOrder = session.BuildCommitId.Order;
			StartTimeUtc = session.StartDateTime;
			Duration = (float)session.Duration.TotalSeconds;
			Outcome = session.Outcome;
			PhasesTotalCount = session.PhasesTotalCount;
			PhasesSucceededCount = session.PhasesSucceededCount;
			PhasesUndefinedCount = session.PhasesUndefinedCount;
			PhasesFailedCount = session.PhasesFailedCount;
			ErrorFingerprints = session.ErrorFingerprints?.Select(e => e.Key).ToArray() ?? [];
		}
	}

	/// <summary>
	/// Record used for a test metadata key/value pair. Models a <see cref="ITestMetaEntry"/>.
	/// </summary>
	/// <remarks>Modifications to this record's structure should be versioned appropriately through the owning record's <see cref="AbstractTelemetryRecord.SchemaVersion"/>, and call sites should continue to publish in a backwards compatible manner.</remarks>
	[AnalyticsTableGen]
	[Table("default")]
	public record TestMetaEntryTelemetry
	{
		/// <summary>
		/// The metadata key.
		/// </summary>
		[Column("key")]
		public string Key { get; init; }

		/// <summary>
		/// The metadata value.
		/// </summary>
		[Column("value")]
		public string Value { get; init; }

		/// <summary>
		/// Default constructor for an empty telemetry object.
		/// </summary>
		/// <remarks>This constructor is effectively reserved for ORM mapping.</remarks>
		public TestMetaEntryTelemetry()
		{
			Key = String.Empty;
			Value = String.Empty;
		}

		/// <summary>
		/// Constructs a metadata key/value pair telemetry object.
		/// </summary>
		/// <param name="entry">The metadata entry to base this telemetry object on.</param>
		public TestMetaEntryTelemetry(ITestMetaEntry entry)
		{
			Key = entry.Key;
			Value = entry.Value;
		}
	}

	/// <summary>
	/// Record used for Test Phase Session telemetry. Models a <see cref="ITestPhaseSession"/>.
	/// </summary>
	/// <remarks>Modifications to this record's structure should be versioned appropriately through <see cref="AbstractTelemetryRecord.SchemaVersion"/>, and call sites should continue to publish in a backwards compatible manner.</remarks>
	[AnalyticsTableGen]
	[Table("horde.testdata_test_phase_session", Schema = "ingest")]
	[TelemetryEvent(DefaultEventName)]
	public record TestPhaseSessionTelemetry : AbstractTelemetryRecord
	{
		/// <summary>
		/// The test phase session id.
		/// </summary>
		[Column("phase_session_id")]
		public string PhaseSessionId { get; init; }

		/// <summary>
		/// The owning test session id. <see cref="ITestPhaseSession.SessionId"/>.
		/// </summary>
		[Column("session_id")]
		public string SessionId { get; init; }

		/// <summary>
		/// The test phase reference id. <see cref="ITestPhaseSession.PhaseRef"/>.
		/// </summary>
		[Column("phase_id")]
		public string PhaseId { get; init; }

		/// <summary>
		/// The stream of the test phase session.
		/// </summary>
		[Column("stream_id")]
		public StreamId StreamId { get; init; }

		/// <summary>
		/// The template of the owning job.
		/// </summary>
		[Column("template_id")]
		public TemplateId TemplateId { get; init; }

		/// <summary>
		/// The owning job id.
		/// </summary>
		[Column("job_id")]
		public JobId JobId { get; init; }

		/// <summary>
		/// The owning job step id.
		/// </summary>
		[Column("step_id")]
		public string StepId { get; init; }

		/// <summary>
		/// The reference id of the test name this phase belongs to.
		/// </summary>
		[Column("test_id")]
		public string TestId { get; init; }

		/// <summary>
		/// The name of the test this phase belongs to.
		/// </summary>
		[Column("test_name")]
		public string TestName { get; init; }

		/// <summary>
		/// The name of the phase.
		/// </summary>
		[Column("phase_name")]
		public string PhaseName { get; init; }

		/// <summary>
		/// The metadata reference id associated with the phase session.
		/// </summary>
		[Column("metadata_id")]
		public string MetadataId { get; init; }

		/// <summary>
		/// The names of the tags associated with the phase session.
		/// </summary>
		[Column("tags")]
		public string[] Tags { get; init; }

		/// <summary>
		/// The build commit the test ran against. <see cref="ITestPhaseSession.BuildCommitId"/>.
		/// </summary>
		[Column("commit_id")]
		public string CommitId { get; init; }

		/// <summary>
		/// The order of the build commit the test ran against.
		/// </summary>
		[Column("commit_order")]
		public int CommitOrder { get; init; }

		/// <summary>
		/// The time the phase session started.
		/// </summary>
		[Column("start_time_utc")]
		public DateTime StartTimeUtc { get; init; }

		/// <summary>
		/// The duration of the phase session, in seconds.
		/// </summary>
		[Column("duration")]
		public float Duration { get; init; }

		/// <summary>
		/// The outcome of the phase.
		/// </summary>
		[Column("outcome")]
		public TestPhaseOutcome Outcome { get; init; }

		/// <summary>
		/// Whether the phase encountered at least one warning.
		/// </summary>
		[Column("has_warning")]
		public bool? HasWarning { get; init; }

		/// <summary>
		/// The error fingerprint from the event stream, if the phase did not succeed.
		/// </summary>
		[Column("error_fingerprint")]
		public string? ErrorFingerprint { get; init; }

		/// <summary>
		/// The path to the event stream, if any.
		/// </summary>
		[Column("event_stream_path")]
		public string? EventStreamPath { get; init; }

		/// <summary>
		/// Default event name for the TestPhaseSessionTelemetry.
		/// </summary>
		public const string DefaultEventName = "TestData.TestPhaseSession";

		/// <summary>
		/// Current schema version.
		/// </summary>
		public static readonly int CurrentSchemaVersion = 1;

		/// <summary>
		/// Default constructor for an empty telemetry object.
		/// </summary>
		/// <remarks>This constructor is effectively reserved for ORM mapping.</remarks>
		public TestPhaseSessionTelemetry() : base(DefaultEventName, CurrentSchemaVersion)
		{
			PhaseSessionId = String.Empty;
			SessionId = String.Empty;
			PhaseId = String.Empty;
			StreamId = new StreamId(String.Empty);
			TemplateId = new TemplateId(String.Empty);
			JobId = JobId.Empty;
			StepId = String.Empty;
			TestId = String.Empty;
			TestName = String.Empty;
			PhaseName = String.Empty;
			MetadataId = String.Empty;
			Tags = [];
			CommitId = String.Empty;
			CommitOrder = 0;
			StartTimeUtc = DateTime.UtcNow;
			Duration = 0;
			Outcome = TestPhaseOutcome.Unknown;
		}

		/// <summary>
		/// Constructs a TestPhaseSession telemetry event.
		/// </summary>
		/// <param name="job">The owning job.</param>
		/// <param name="phase">The test phase session to base this telemetry event on.</param>
		/// <param name="testId">The reference id of the test name this phase belongs to.</param>
		/// <param name="testName">The name of the test this phase belongs to.</param>
		/// <param name="phaseName">The name of the phase.</param>
		/// <param name="tags">The tags referenced by the phase, resolved so their names can be published rather than their ids.</param>
		public TestPhaseSessionTelemetry(IJob job, ITestPhaseSession phase, string testId, string testName, string phaseName, IReadOnlyList<ITestTagRef>? tags) : base(DefaultEventName, CurrentSchemaVersion)
		{
			PhaseSessionId = phase.Id.ToString();
			SessionId = phase.SessionId.ToString();
			PhaseId = phase.PhaseRef.ToString();
			StreamId = phase.StreamId;
			TemplateId = job.TemplateId;
			JobId = phase.JobId;
			StepId = phase.StepId.ToString();
			TestId = testId;
			TestName = testName;
			PhaseName = phaseName;
			MetadataId = phase.Metadata.ToString();
			Tags = tags?.Select(t => t.Name).ToArray() ?? [];
			CommitId = phase.BuildCommitId.Name;
			CommitOrder = phase.BuildCommitId.Order;
			StartTimeUtc = phase.StartDateTime;
			Duration = (float)phase.Duration.TotalSeconds;
			Outcome = phase.Outcome;
			HasWarning = phase.HasWarning;
			ErrorFingerprint = phase.ErrorFingerprint;
			EventStreamPath = phase.EventStreamPath;
		}
	}
}
