// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Commits;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Users;
using HordeServer.Users;

namespace HordeServer.VersionControl.Perforce
{
	/// <summary>
	/// Record used for Commit telemetry. Models a <see cref="ICommit"/>.
	/// </summary>
	/// <remarks>Modifications to this record's structure should be versioned appropriately through <see cref="SchemaVersion"/> via <see cref="CurrentSchemaVersion"/>, and call sites should continue to publish in a backwards compatible manner.</remarks>
	public record CommitTelemetry(string EventName, int SchemaVersion, UserId SubmittedBy, StreamId StreamId, int Change, int OriginalChange, DateTime SubmittedAt, string? ExternalIssueKey, string? RobomergeAuthorTag, string? RobomergeSourceTag, string? RobomergeOwnerTag, string? RobomergeBotTag, string? ReviewTag, string? PreflightTag, string? Virtualized)
	{
		/// <summary>
		/// Identifier used when no corresponding user Id can be found when enacting user-to-userId conversion.
		/// </summary>
		public const string UnableToSourceUserId = "NoUserIdFound";

		/// <summary>
		/// Default event name for the CommitTelemetry.
		/// </summary>
		public static readonly string DefaultEventName = "State.Change.Dev";

		/// <summary>
		/// Current schema version.
		/// </summary>
		public static readonly int CurrentSchemaVersion = 5;

		/// <summary>
		/// Constructs a CommitTelemetry event based on the provided commit and commit tag container.
		/// </summary>
		/// <param name="commit">The commit to base the telemetry event off of.</param>
		/// <param name="commitTagContainer">The commit description tag container to base the telemetry off of.</param>
		/// <remarks>This should be used when there is no desire to replace all user names with <see cref="UserId"/>, but instead retain plaintext user names.</remarks>
		public CommitTelemetry(ICommit commit, CommitDescriptionTagContainer commitTagContainer) : this(DefaultEventName, CurrentSchemaVersion, commit.AuthorId, commit.StreamId, commit.Id.Order, commit.OriginalCommitId.Order, commit.DateUtc, commitTagContainer.JiraTag, commitTagContainer.RobomergeAuthorTag, commitTagContainer.RobomergeSourceTag, commitTagContainer.RobomergeOwnerTag, commitTagContainer.RobomergeBotTag, commitTagContainer.ReviewTag, commitTagContainer.PresubmitTag, commitTagContainer.VirtualizedTag) { }

		/// <summary>
		/// Create method used to construct a CommitTelemetry record.
		/// </summary>
		/// <param name="userCollection">The user collection used to derive underlying userId.</param>
		/// <param name="commit">The commit to base the telemetry event off of.</param>
		/// <param name="commitTagContainer">The commit description tag container to base the telemetry off of.</param>
		/// <returns>The CommitTelemetry record, with user names replaced with UserIds (or replaced with <see cref="UnableToSourceUserId"/> if no matching id found.).</returns>
		/// <remarks>This should be used when there is a desire to replace all user names with <see cref="UserId"/>. If no userId is found, replace with <see cref="UnableToSourceUserId"/>.</remarks>
		public static async Task<CommitTelemetry> CreateCommitTelemetryWithUserIdAsync(IUserCollection userCollection, ICommit commit, CommitDescriptionTagContainer commitTagContainer)
		{
			if (commitTagContainer.RobomergeAuthorTag != null)
			{
				IUser? userId = await userCollection.FindUserByLoginAsync(commitTagContainer.RobomergeAuthorTag);
				if (userId != null)
				{
					commitTagContainer.RobomergeAuthorTag = userId.Id.ToString();
				}
				else
				{
					commitTagContainer.RobomergeAuthorTag = UnableToSourceUserId;
				}
			}

			if (commitTagContainer.ReviewTag != null)
			{
				IUser? userId = await userCollection.FindUserByLoginAsync(commitTagContainer.ReviewTag);
				if (userId != null)
				{
					commitTagContainer.ReviewTag = userId.Id.ToString();
				}
				else
				{
					commitTagContainer.ReviewTag = UnableToSourceUserId;
				}
			}

			return new CommitTelemetry(commit, commitTagContainer);
		}
	}
}