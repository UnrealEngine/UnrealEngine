// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Commits;
using EpicGames.Horde.Streams;

namespace HordeServer.VersionControl.Perforce
{
	/// <summary>
	/// Record used for Commit telemetry. Models a <see cref="ICommit"/>.
	/// </summary>
	/// <remarks>Modifications to this record's structure should be versioned appropriately through <see cref="SchemaVersion"/> via <see cref="CurrentSchemaVersion"/>, and call sites should continue to publish in a backwards compatible manner.</remarks>
	public record CommitTelemetry(string EventName, int SchemaVersion, StreamId StreamId, int Change, int OriginalChange, DateTime SubmitDate, string? ExternalIssueKey, string? RobomergeAuthorTag, string? RobomergeSourceTag, string? RobomergeOwnerTag, string? RobomergeBotTag, string? ReviewTag)
	{
		/// <summary>
		/// Default event name for the CommitTelemetry.
		/// </summary>
		public static readonly string DefaultEventName = "State.Change.Dev";

		/// <summary>
		/// Current schema version.
		/// </summary>
		public static readonly int CurrentSchemaVersion = 4;

		/// <summary>
		/// Constructs a CommitTelemetry event based on the provided commit and commit tag container.
		/// </summary>
		/// <param name="commit">The commit to base the telemetry event off of.</param>
		/// <param name="commitTagContainer">The commit description tag container to base the telemetry off of.</param>
		public CommitTelemetry(ICommit commit, CommitDescriptionTagContainer commitTagContainer) : this(DefaultEventName, CurrentSchemaVersion, commit.StreamId, commit.Id.Order, commit.OriginalCommitId.Order, commit.DateUtc, commitTagContainer.JiraTag, commitTagContainer.RobomergeAuthorTag, commitTagContainer.RobomergeSourceTag, commitTagContainer.RobomergeOwnerTag, commitTagContainer.RobomergeBotTag, commitTagContainer.ReviewTag) { }
	}
}