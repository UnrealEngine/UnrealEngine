// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Commits;
using EpicGames.Horde.Issues;
using EpicGames.Horde.Jobs.Graphs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Users;
using MongoDB.Bson;

namespace HordeServer.Issues
{
	/// <summary>
	/// Trace of a set of errors in a single step across multiple jobs
	/// </summary>
	public interface IIssueSpan
	{
		/// <summary>
		/// Unique id for the span
		/// </summary>
		public ObjectId Id { get; }

		/// <summary>
		/// The unique stream id
		/// </summary>
		public StreamId StreamId { get; }

		/// <summary>
		/// The stream name
		/// </summary>
		public string StreamName { get; }

		/// <summary>
		/// The template containing this node
		/// </summary>
		public TemplateId TemplateRefId { get; }

		/// <summary>
		/// Name of the node
		/// </summary>
		public string NodeName { get; }

		/// <summary>
		/// Fingerprint for this issue
		/// </summary>
		public IIssueFingerprint Fingerprint { get; }

		/// <summary>
		/// The previous build 
		/// </summary>
		public IIssueStep? LastSuccess { get; }

		/// <summary>
		/// Minimum changelist number that failed
		/// </summary>
		public IIssueStep FirstFailure { get; }

		/// <summary>
		/// Maximum changelist number that failed
		/// </summary>
		public IIssueStep LastFailure { get; }

		/// <summary>
		/// The following successful build
		/// </summary>
		public IIssueStep? NextSuccess { get; }

		/// <summary>
		/// Whether to promote issues containing this span by default
		/// </summary>
		public bool PromoteByDefault { get; }

		/// <summary>
		/// Suspects for this span
		/// </summary>
		public IReadOnlyList<IIssueSpanSuspect> Suspects { get; }

		/// <summary>
		/// The maximum rank achieved during suspect scoring for this span. A value of 0 means all suspects
		/// are tied with no meaningful differentiation (no file/symbol/note matches). Null if not yet computed
		/// or for spans created before this property was added.
		/// </summary>
		public int? MaxSuspectRank { get; }

		/// <summary>
		/// The issue that this span is assigned to
		/// </summary>
		public int IssueId { get; }
	}

	/// <summary>
	/// Lightweight projection of an <see cref="IIssueSpan"/> exposing the fields needed to summarize
	/// an issue's per-stream status, workflows, and labels. Returned by a projected query that omits
	/// the heavy span fields (suspects, fingerprint, full first/last-success step objects), so callers
	/// that only summarize spans avoid transferring and deserializing data they never read. Includes
	/// scalar commit IDs (FirstFailureCommitId, LastSuccessCommitId) for changelist range derivation.
	/// </summary>
	public interface IIssueSpanInfo
	{
		/// <summary>
		/// The issue that this span is assigned to
		/// </summary>
		public int IssueId { get; }

		/// <summary>
		/// The unique stream id
		/// </summary>
		public StreamId StreamId { get; }

		/// <summary>
		/// Name of the node
		/// </summary>
		public string NodeName { get; }

		/// <summary>
		/// Whether a following successful build exists (i.e. the span is closed)
		/// </summary>
		public bool HasNextSuccess { get; }

		/// <summary>
		/// Log id of the last failing step, if any
		/// </summary>
		public LogId? LastFailureLogId { get; }

		/// <summary>
		/// Annotations of the last failing step (empty if none)
		/// </summary>
		public IReadOnlyNodeAnnotations LastFailureAnnotations { get; }

		/// <summary>
		/// Commit ID of the first failure
		/// </summary>
		public CommitIdWithOrder? FirstFailureCommitId { get; }

		/// <summary>
		/// Commit ID of the last success
		/// </summary>
		public CommitIdWithOrder? LastSuccessCommitId { get; }
	}

	/// <summary>
	/// Information about a suspect changelist that may have caused an issue
	/// </summary>
	public interface IIssueSpanSuspect
	{
		/// <summary>
		/// The submitted changelist
		/// </summary>
		public CommitIdWithOrder CommitId { get; }

		/// <summary>
		/// Id of the changelist's author
		/// </summary>
		public UserId AuthorId { get; }

		/// <summary>
		/// The original changelist number, if merged from another branch. For changes merged between several branches, this is the originally submitted change.
		/// </summary>
		public CommitIdWithOrder? SourceCommitId { get; }
	}
}
