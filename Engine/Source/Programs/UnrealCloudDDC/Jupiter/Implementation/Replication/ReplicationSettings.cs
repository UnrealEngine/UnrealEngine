// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;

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
			return results;
		}
	}

	public class ReplicatorSettings
	{
		/// <summary>
		/// The concrete namespace to replicate on both source and destination; wildcard configuration is not supported.
		/// If replicating DataStore then the namespace is converted into a keyspace (and thus a entire storagepool if replicating such a table)
		/// </summary>
		[Required]
		public string NamespaceToReplicate { get; set; } = "";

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
		/// Max number of replications that can run in parallel, set to -1 to for it to be one per CPU (can easily be oversubscribed)
		/// </summary>
		public int MaxParallelReplications { get; set; } = 64;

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
