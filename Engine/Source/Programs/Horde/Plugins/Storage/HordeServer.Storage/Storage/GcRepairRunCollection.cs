// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json.Serialization;
using EpicGames.Horde.Storage;
using HordeServer.Server;
using MongoDB.Bson;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;

namespace HordeServer.Storage
{
	/// <summary>
	/// Operation performed by a GC repair run.
	/// </summary>
	public enum GcRepairMode
	{
		/// <summary>Invalid or unspecified.</summary>
		Unspecified,
		/// <summary>Inspect metadata without publishing GC work.</summary>
		Report,
		/// <summary>Publish eligible metadata through the existing GC queue.</summary>
		Enqueue,
	}

	/// <summary>
	/// Advisory reference checks performed during discovery.
	/// </summary>
	public enum GcRepairReferenceFilter
	{
		/// <summary>Check named refs and incoming imports before offering a seed.</summary>
		ImportsAndRefs,
		/// <summary>Do not perform advisory reference checks.</summary>
		None,
	}

	/// <summary>
	/// Durable lifecycle state for a repair run.
	/// </summary>
	public enum GcRepairRunStatus
	{
		/// <summary>Waiting for an executor.</summary>
		Queued,
		/// <summary>Actively being scanned.</summary>
		Running,
		/// <summary>Stopped until explicitly resumed.</summary>
		Paused,
		/// <summary>The full range has been scanned.</summary>
		Completed,
		/// <summary>Stopped permanently by an administrator.</summary>
		Cancelled,
		/// <summary>Stopped permanently because stored state was invalid.</summary>
		Failed,
	}

	/// <summary>
	/// Mutable performance settings for a repair run.
	/// </summary>
	[JsonUnmappedMemberHandling(JsonUnmappedMemberHandling.Disallow)]
	public sealed class GcRepairTuning
	{
		/// <summary>Maximum concurrent incoming-import existence queries.</summary>
		[JsonRequired]
		public int ImportCheckConcurrency { get; set; } = 8;
		/// <summary>Raw metadata rows per second. Zero disables this rate limit.</summary>
		[JsonRequired]
		public int MaxDocumentsPerSecond { get; set; } = 5000;
		/// <summary>Maximum rows in a read or admission batch.</summary>
		[JsonRequired]
		public int BatchSize { get; set; } = 100;
		/// <summary>Maximum new queue entries per second across all namespaces.</summary>
		[JsonRequired]
		public int MaxNewEntriesPerSecond { get; set; } = 100;
		/// <summary>Repair queue ceiling, also bounded by the ordinary GC queue limit.</summary>
		[JsonRequired]
		public int QueueCeiling { get; set; } = 10000;

		/// <summary>Creates a detached copy.</summary>
		public GcRepairTuning Clone() => (GcRepairTuning)MemberwiseClone();

		/// <summary>Validates all implementation and resource bounds.</summary>
		public void Validate()
		{
			if (ImportCheckConcurrency is < 1 or > 128)
			{
				throw new ArgumentOutOfRangeException(nameof(ImportCheckConcurrency), "ImportCheckConcurrency must be between 1 and 128.");
			}
			if (MaxDocumentsPerSecond is < 0 or > 1000000)
			{
				throw new ArgumentOutOfRangeException(nameof(MaxDocumentsPerSecond), "MaxDocumentsPerSecond must be between 0 and 1000000.");
			}
			if (BatchSize is < 1 or > 1000)
			{
				throw new ArgumentOutOfRangeException(nameof(BatchSize), "BatchSize must be between 1 and 1000.");
			}
			if (MaxNewEntriesPerSecond is < 1 or > 1000000)
			{
				throw new ArgumentOutOfRangeException(nameof(MaxNewEntriesPerSecond), "MaxNewEntriesPerSecond must be between 1 and 1000000.");
			}
			if (QueueCeiling is < 0 or > 10000000)
			{
				throw new ArgumentOutOfRangeException(nameof(QueueCeiling), "QueueCeiling must be between 0 and 10000000.");
			}
		}
	}

	/// <summary>
	/// Scalar counters shared by a run and its namespace summaries.
	/// </summary>
#pragma warning disable CS1591 // Data-only BSON and API models use self-describing property names.
	public sealed class GcRepairCounters
	{
		public long Examined { get; set; }
		public long OutsideNamespaceSelection { get; set; }
		public long OutsideAgeRange { get; set; }
		public long IneligibleMetadata { get; set; }
		public long Eligible { get; set; }
		public long EligibleBytes { get; set; }
		public long NamedRefExcluded { get; set; }
		public long IncomingImportExcluded { get; set; }
		public long Enqueued { get; set; }
		public long EnqueuedBytes { get; set; }

		internal void Add(GcRepairCounters other)
		{
			Examined = checked(Examined + other.Examined);
			OutsideNamespaceSelection = checked(OutsideNamespaceSelection + other.OutsideNamespaceSelection);
			OutsideAgeRange = checked(OutsideAgeRange + other.OutsideAgeRange);
			IneligibleMetadata = checked(IneligibleMetadata + other.IneligibleMetadata);
			Eligible = checked(Eligible + other.Eligible);
			EligibleBytes = checked(EligibleBytes + other.EligibleBytes);
			NamedRefExcluded = checked(NamedRefExcluded + other.NamedRefExcluded);
			IncomingImportExcluded = checked(IncomingImportExcluded + other.IncomingImportExcluded);
			Enqueued = checked(Enqueued + other.Enqueued);
			EnqueuedBytes = checked(EnqueuedBytes + other.EnqueuedBytes);
		}
	}

	/// <summary>
	/// Per-namespace repair counters.
	/// </summary>
	public sealed class GcRepairNamespaceSummary
	{
		public NamespaceId NamespaceId { get; set; }
		public GcRepairCounters Counters { get; set; } = new GcRepairCounters();
	}

	/// <summary>
	/// Durable state for one repair run.
	/// </summary>
	[BsonIgnoreExtraElements]
	public sealed class GcRepairRunDocument
	{
		[BsonId]
		public string Id { get; set; } = "current";
		public ObjectId RunId { get; set; }
		public DateTime CreatedAtUtc { get; set; }
		public DateTime UpdatedAtUtc { get; set; }
		public DateTime? FinishedAtUtc { get; set; }
		public GcRepairMode Mode { get; set; }
		public GcRepairReferenceFilter ReferenceFilter { get; set; }
		/// <summary>Inclusive start and exclusive end, fixed at creation.</summary>
		public ObjectId StartId { get; set; }
		public ObjectId EndId { get; set; }
		/// <summary>Null selects all namespaces; otherwise only these namespaces are scanned.</summary>
		public List<NamespaceId>? NamespaceFilter { get; set; }
		public GcRepairRunStatus Status { get; set; }
		/// <summary>Internal optimistic concurrency token, including across successive runs.</summary>
		public long Revision { get; set; }
		/// <summary>Immutable literal folder prefix. Null selects ID traversal.</summary>
		public string? BlobPrefix { get; set; }
		/// <summary>Exclusive raw-row continuation for path traversal, including rows outside the age range.</summary>
		public string? LastCompletedBlobPath { get; set; }
		public ObjectId? LastCompletedBlobId { get; set; }
		public DateTime? NextRetryAtUtc { get; set; }
		public string? Reason { get; set; }
		/// <summary>Failures since the last checkpoint. Transient failures are retried with backoff until this reaches the configured limit.</summary>
		public int ConsecutiveFailures { get; set; }
		public DateTime? LastFailureAtUtc { get; set; }
		public string? LastFailure { get; set; }
		public GcRepairTuning Tuning { get; set; } = new GcRepairTuning();
		public List<GcRepairNamespaceSummary> Namespaces { get; set; } = new List<GcRepairNamespaceSummary>();

		/// <summary>Calculated for responses; only namespace counters are stored.</summary>
		[BsonIgnore]
		public GcRepairCounters Totals
		{
			get
			{
				GcRepairCounters totals = new GcRepairCounters();
				foreach (GcRepairNamespaceSummary summary in Namespaces)
				{
					totals.Add(summary.Counters);
				}
				return totals;
			}
		}
	}
#pragma warning restore CS1591

	/// <summary>
	/// Persistent repair-run storage with optimistic lifecycle updates.
	/// </summary>
	public sealed class GcRepairRunCollection
	{
		internal const int MaxNamespaceEntries = 512;
		internal const int MaxSerializedBytes = 1024 * 1024;
		static readonly TimeSpan s_queryTimeout = TimeSpan.FromSeconds(15);
		readonly IMongoCollection<GcRepairRunDocument> _runs;

		/// <summary>Uses Mongo's built-in unique document id to hold exactly one current or last run.</summary>
		public GcRepairRunCollection(IMongoService mongoService)
			=> _runs = mongoService.GetCollection<GcRepairRunDocument>("Storage.GcRepair").WithReadPreference(ReadPreference.Primary);

		internal IMongoCollection<GcRepairRunDocument> Collection => _runs;

		internal async Task<GcRepairRunDocument?> FindCurrentAsync(CancellationToken cancellationToken)
		{
			using CancellationTokenSource query = CreateQueryCancellation(cancellationToken);
			return await _runs.Find(x => x.Id == "current", new FindOptions { MaxTime = s_queryTimeout }).FirstOrDefaultAsync(query.Token);
		}

		internal async Task<GcRepairRunDocument?> FindAsync(ObjectId id, CancellationToken cancellationToken)
		{
			using CancellationTokenSource query = CreateQueryCancellation(cancellationToken);
			return await _runs.Find(x => x.Id == "current" && x.RunId == id, new FindOptions { MaxTime = s_queryTimeout }).FirstOrDefaultAsync(query.Token);
		}

		internal async Task<GcRepairRunDocument> CreateAsync(GcRepairRunDocument run, CancellationToken cancellationToken)
		{
			EnsureBounded(run);
			while (true)
			{
				GcRepairRunDocument? current = await FindCurrentAsync(cancellationToken);
				if (current != null)
				{
					if (!IsTerminal(current.Status))
					{
						throw new GcRepairConflictException("A GC repair run is already active. Cancel it before starting another.");
					}
					run.Revision = checked(current.Revision + 1);
					ReplaceOneResult result = await _runs.ReplaceOneAsync(
						x => x.Id == "current" && x.RunId == current.RunId && x.Revision == current.Revision,
						run, cancellationToken: cancellationToken);
					if (result.ModifiedCount == 1)
					{
						return run;
					}
				}
				else
				{
					try
					{
						await _runs.InsertOneAsync(run, cancellationToken: cancellationToken);
						return run;
					}
					catch (MongoWriteException ex) when (ex.WriteError?.Category == ServerErrorCategory.DuplicateKey)
					{
						// Another creator won. Reload to check the active run.
					}
				}
			}
		}

		internal async Task<bool> TryReplaceAsync(GcRepairRunDocument run, DateTime utcNow, CancellationToken cancellationToken)
		{
			long revision = run.Revision;
			DateTime updatedAt = run.UpdatedAtUtc;
			run.Revision = checked(revision + 1);
			run.UpdatedAtUtc = utcNow;
			bool replaced = false;
			try
			{
				EnsureBounded(run);
				// On a timeout the write may still have been applied; callers reload the run rather than trusting it.
				using CancellationTokenSource query = CreateQueryCancellation(cancellationToken);
				ReplaceOneResult result = await _runs.ReplaceOneAsync(
					x => x.Id == "current" && x.RunId == run.RunId && x.Revision == revision,
					run, cancellationToken: query.Token);
				return replaced = result.ModifiedCount == 1;
			}
			finally
			{
				if (!replaced)
				{
					run.Revision = revision;
					run.UpdatedAtUtc = updatedAt;
				}
			}
		}

		internal async Task FailInvalidAsync(GcRepairRunDocument run, string reason, DateTime utcNow, CancellationToken cancellationToken)
		{
			// Update only lifecycle fields so malformed payloads do not prevent stopping the run.
			using CancellationTokenSource query = CreateQueryCancellation(cancellationToken);
			await _runs.UpdateOneAsync(x => x.Id == "current" && x.RunId == run.RunId && x.Revision == run.Revision,
				Builders<GcRepairRunDocument>.Update.Set(x => x.Status, GcRepairRunStatus.Failed)
					.Set(x => x.Reason, reason).Set(x => x.FinishedAtUtc, utcNow).Set(x => x.UpdatedAtUtc, utcNow)
					.Set(x => x.NextRetryAtUtc, null).Inc(x => x.Revision, 1), cancellationToken: query.Token);
		}

		static CancellationTokenSource CreateQueryCancellation(CancellationToken cancellationToken)
		{
			CancellationTokenSource source = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			source.CancelAfter(s_queryTimeout);
			return source;
		}

		internal static bool IsTerminal(GcRepairRunStatus status)
			=> status is GcRepairRunStatus.Completed or GcRepairRunStatus.Cancelled or GcRepairRunStatus.Failed;

		static void EnsureBounded(GcRepairRunDocument run)
		{
			if (run.Namespaces.Count > MaxNamespaceEntries || run.NamespaceFilter?.Count > MaxNamespaceEntries || run.ToBson().Length > MaxSerializedBytes)
			{
				throw new GcRepairConflictException("The repair run exceeded the durable state size limit.");
			}
		}
	}

	/// <summary>Expected repair request failure.</summary>
	public abstract class GcRepairException(string message) : Exception(message);

	/// <summary>Invalid repair request.</summary>
	public sealed class GcRepairValidationException(string message) : GcRepairException(message);

	/// <summary>Repair request conflicts with current state or exceeds its capacity.</summary>
	public sealed class GcRepairConflictException(string message) : GcRepairException(message);
}
