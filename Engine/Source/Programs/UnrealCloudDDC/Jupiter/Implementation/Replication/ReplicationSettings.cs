// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;
using System.Linq;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.Options;

namespace Jupiter
{
	// ReSharper disable once ClassNeverInstantiated.Global
	public class ReplicationSettings : IValidatableObject
	{
		/// <summary>
		/// Enable to start a replicating another Jupiter instance into this one
		/// </summary>
		public bool Enabled { get; set; } = false;

		/// <summary>
		/// The frequency at which to poll for new replication events
		/// </summary>
		[Required]
		[Range(15, int.MaxValue)]
		public int ReplicationPollFrequencySeconds { get; set; } = 60;

		[Required]
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "Used by serialization")]
		// ReSharper disable once CollectionNeverUpdated.Global
		public List<ReplicatorSettings> Replicators { get; set; } = new List<ReplicatorSettings>();

		public IEnumerable<ValidationResult> Validate(ValidationContext validationContext)
		{
			List<ValidationResult> results = new List<ValidationResult>();
			if (!Enabled)
			{
				return results;
			}

			Validator.TryValidateProperty(ReplicationPollFrequencySeconds, new ValidationContext(this, null, null) { MemberName = nameof(ReplicationPollFrequencySeconds) }, results);
			Validator.TryValidateProperty(Replicators, new ValidationContext(this, null, null) { MemberName = nameof(Replicators) }, results);
			if (Replicators == null)
			{
				return results;
			}
			foreach (ReplicatorSettings replicator in Replicators)
			{
				results.AddRange(replicator.Validate(new ValidationContext(replicator)));
			}
			return results;
		}
	}

	/// <summary>Validates DataStore namespace expansion and worker budgets against the configured storage pools.</summary>
	internal sealed class DataStoreReplicationSettingsValidator(INamespacePolicyResolver namespacePolicyResolver, IOptionsMonitor<NamespaceSettings> namespaceSettings) : IValidateOptions<ReplicationSettings>
	{
		public ValidateOptionsResult Validate(string? name, ReplicationSettings options)
		{
			List<string> errors = new();
			if (!options.Enabled)
			{
				return ValidateOptionsResult.Success;
			}
			if (options.Replicators == null)
			{
				return ValidateOptionsResult.Fail("The Replicators field is required.");
			}
			foreach (ReplicatorSettings replicator in options.Replicators.Where(replicator => replicator.Version == ReplicatorVersion.DataStore))
			{
				try
				{
					NamespaceId[] namespaces = replicator.ResolveNamespaces(namespaceSettings.CurrentValue.Policies.Keys);
					TableType[] types = replicator.ResolveDataStoreTables();
					int jobs = types.Contains(TableType.Ref) ? namespaces.Length : 0;
					HashSet<KeyspaceId> pools = new();
					if (types.Contains(TableType.Cid))
					{
						foreach (NamespaceId ns in namespaces)
						{
							try
							{
								pools.Add(KeyspaceId.FromStoragePool(namespacePolicyResolver.GetPoliciesForNs(ns).StoragePool));
							}
							catch (NamespaceNotFoundException)
							{
								// A missing policy retains its own failing CID job instead of joining a pool.
								jobs++;
							}
						}
					}
					replicator.ResolveDataStoreBudget(jobs + pools.Count, namespaces.Length);
				}
				catch (ArgumentException exception)
				{
					errors.Add(exception.Message);
				}
			}
			return errors.Count == 0 ? ValidateOptionsResult.Success : ValidateOptionsResult.Fail(errors);
		}
	}

	public class ReplicatorSettings : IValidatableObject
	{
		/// <summary>
		/// The concrete namespace to replicate on both source and destination; wildcard configuration is not supported.
		/// If replicating DataStore then the namespace is converted into a keyspace (and thus a entire storagepool if replicating such a table)
		/// </summary>
		public string NamespaceToReplicate { get; set; } = "";

		/// <summary>
		/// DataStore namespace selectors, instead of NamespaceToReplicate: '*' matches configured names and leading '!' excludes matches.
		/// Exclusions win regardless of order. Membership changes require a restart.
		/// CID replication includes a whole storage pool if any selected namespace uses it.
		/// </summary>
		public List<string>? NamespacesToReplicate { get; init; }

		internal NamespaceId[] ResolveNamespaces(IEnumerable<string>? policyNames = null)
			=> ParseNamespaceSelection().Resolve(policyNames ?? Array.Empty<string>(), out _);

		internal DataStoreNamespaceSelection ParseNamespaceSelection()
		{
			bool singular = !String.IsNullOrEmpty(NamespaceToReplicate);
			if (NamespacesToReplicate != null && (Version != ReplicatorVersion.DataStore || singular || NamespacesToReplicate.Count == 0))
			{
				throw new ArgumentException($"Replicator {ReplicatorName}: NamespacesToReplicate requires DataStore and a nonempty list without NamespaceToReplicate.");
			}
			if (NamespacesToReplicate == null)
			{
				if (String.IsNullOrWhiteSpace(NamespaceToReplicate))
				{
					throw new ArgumentException($"Replicator {ReplicatorName}: a concrete namespace is required.");
				}
				_ = new NamespaceId(NamespaceToReplicate);
			}
			return new DataStoreNamespaceSelection(ReplicatorName, NamespacesToReplicate ?? new List<string> { NamespaceToReplicate });
		}

		internal TableType[] ResolveDataStoreTables()
		{
			IEnumerable<TableType> types = DataStoreTableTypes is { Length: > 0 }
				? DataStoreTableTypes.Select(value => Enum.Parse<TableType>(value, ignoreCase: true)) : Enum.GetValues<TableType>();
			TableType[] selected = types.Distinct().OrderBy(type => type).ToArray();
			if (selected.Any(type => !Enum.IsDefined(type)))
			{
				throw new ArgumentException($"Replicator {ReplicatorName}: unknown DataStore table type.");
			}
			return selected.Where(type => type is TableType.Ref or TableType.Cid).ToArray();
		}

		internal int ResolveDataStoreBudget(int jobCount, int? namespaceCount = null)
		{
			if (DataStoreMaxParallelReplicationsPerJob is <= 0)
			{
				throw new ArgumentException($"Replicator {ReplicatorName}: DataStoreMaxParallelReplicationsPerJob must be positive or null to disable lending.");
			}
			int budget = MaxParallelReplications == -1 ? Environment.ProcessorCount : MaxParallelReplications;
			if (budget <= 0 || budget < jobCount)
			{
				string selection = namespaceCount.HasValue ? $" from {namespaceCount.Value} resolved namespaces" : "";
				throw new ArgumentException($"Replicator {ReplicatorName}: MaxParallelReplications must provide at least {Math.Max(1, jobCount)} workers for {jobCount} replication jobs{selection} (resolved budget {budget}).");
			}
			return budget;
		}

		public IEnumerable<ValidationResult> Validate(ValidationContext validationContext)
		{
			List<ValidationResult> results = new();
			try
			{
				DataStoreNamespaceSelection selection = ParseNamespaceSelection();
				if (Version == ReplicatorVersion.Blobs)
				{
					ResolveBlobReadIdleTimeout();
				}
				if (Version == ReplicatorVersion.DataStore)
				{
					TableType[] types = ResolveDataStoreTables();
					// Options validation also checks the resolved pools; construction checks its actual jobs.
					int namespaceCount = selection.RequiresExpansion ? 0 : selection.Resolve(Array.Empty<string>(), out _).Length;
					int minimumJobs = (types.Contains(TableType.Ref) ? namespaceCount : 0) + (types.Contains(TableType.Cid) ? 1 : 0);
					ResolveDataStoreBudget(minimumJobs);
					if (!Enum.IsDefined(DataStoreReplicationMode) || MaxSegmentAge <= TimeSpan.Zero)
					{
						results.Add(new ValidationResult("DataStore replication requires a known mode and positive MaxSegmentAge."));
					}
				}
			}
			catch (ArgumentException exception)
			{
				results.Add(new ValidationResult(exception.Message));
			}
			return results;
		}

		/// <summary>
		/// Name of this replicator instance, should be unique within the cluster
		/// </summary>
		[Required]
		[Key]
		public string ReplicatorName { get; set; } = "";

		/// <summary>
		/// The site name of the peer which will be replicated
		/// </summary>
		public string? SourceSite { get; set; } = null;

		/// <summary>
		/// The connection string to the remote jupiter instance which will be replicated
		/// </summary>
		[Url]
		public string ConnectionString { get; set; } = "";
		
		public ReplicatorVersion Version { get; set; } = ReplicatorVersion.Refs;

		/// <summary>
		/// Maximum pending blob response body read time; null disables the deadline. Changes require a restart.
		/// </summary>
		public TimeSpan? BlobReadIdleTimeout { get; set; } = TimeSpan.FromMinutes(2);

		internal TimeSpan? ResolveBlobReadIdleTimeout()
		{
			if (BlobReadIdleTimeout is TimeSpan timeout && (timeout < TimeSpan.FromMilliseconds(1) || timeout.TotalMilliseconds > uint.MaxValue - 1))
			{
				throw new ArgumentException($"Replicator {ReplicatorName}: BlobReadIdleTimeout must be between 1 and {uint.MaxValue - 1} milliseconds, or null to disable it.");
			}
			return BlobReadIdleTimeout;
		}

		/// <summary>
		/// Max number of replications that can run in parallel, set to -1 to for it to be one per CPU (can easily be oversubscribed)
		/// </summary>
		public int MaxParallelReplications { get; set; } = 64;

		/// <summary>
		/// Opts DataStore jobs into borrowing idle capacity within this replicator. Null retains fixed shares.
		/// Must be positive; each job's limit is at least its fixed share and at most MaxParallelReplications.
		/// Changes require a restart. This does not change the total budget or checkpoint format.
		/// </summary>
		public int? DataStoreMaxParallelReplicationsPerJob { get; set; }

		/// <summary>
		/// Whether to enable multipart transfers, when using blob stores that support it.
		/// </summary>
		public bool EnableMultipartReplications { get; set; } = false;

		/// <summary>
		/// Do not read in old history using a snapshot, instead just start replicating the new incremental state. Means we will only have partial state but we will also get going quicker on relatively useful blobs.
		/// </summary>
		public bool SkipSnapshot { get; set; } = false;

		/// <summary>
		/// The number of records returned in a single response (page) if available, this needs to be bumped as you increase `MaxParallelReplications`
		/// </summary>
		public int PageSize { get; set; } = 1000;

		/// <summary>
		/// Merge records into regional logs by default, or copy unchanged segments to seed a region before enabling Merge.
		/// Seed does not resolve record versions against local writes and can cause version mismatches.
		/// </summary>
		public DataStoreReplicationMode DataStoreReplicationMode { get; set; } = DataStoreReplicationMode.Merge;

		/// <summary>
		/// For DataStore replication in Seed or Merge mode: skip source segments older than this age, based on their segment id.
		/// Must be positive. This limits backfill history without changing destination retention.
		/// </summary>
		public TimeSpan MaxSegmentAge { get; set; } = TimeSpan.FromDays(7);

		/// <summary>
		/// For the DataStore replicator only: restricts which data store table types are replicated.
		/// Leave null or empty to replicate all tables whose records support merging.
		/// </summary>
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Performance", "CA1819:Properties should not return arrays", Justification = "Used by serialization")]
		public string[]? DataStoreTableTypes { get; set; } = null;

	}

	public enum DataStoreReplicationMode
	{
		/// <summary>Merge records into local regional logs and record completed imports.</summary>
		Merge,
		/// <summary>Copy segments unchanged for initial seeding; switch to Merge before accepting local writes.</summary>
		Seed
	}

	public enum ReplicatorVersion
	{
		Refs,
		Blobs,
		/// <summary>Replicate DataStore metadata using the configured DataStoreReplicationMode.</summary>
		DataStore
	}

	public class ServiceCredentialSettings
	{
		/// <summary>
		/// The client id to use for communication with other services
		/// </summary>
		public string OAuthClientId { get; set; } = "";

		/// <summary>
		/// The client secret to use for communication with other services
		/// </summary>
		public string OAuthClientSecret { get; set; } = "";

		/// <summary>
		/// The url to login for a token to use to connect to the other services. Set to empty to disable login, assuming a unprotected service.
		/// </summary>
		public Uri? OAuthLoginUrl { get; set; } = null;

		/// <summary>
		/// The scope to request
		/// </summary>
		public string OAuthScope { get; set; } = "cache_access";

		/// <summary>
		/// The authentication scheme to use for this token
		/// </summary>
		public string SchemeName { get; set; } = "Bearer";

		/// <summary>
		/// The access token to use if not using OIDC. Can be resolved using a secret string.
		/// </summary>
		public string? AccessToken { get; set; } = null;
	}
}
