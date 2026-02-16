// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeServer.Server
{
	/// <summary>
	/// Response from the pool migration status endpoint
	/// </summary>
	public class GetPoolMigrationStatusResponse
	{
		/// <summary>
		/// Current config version number
		/// </summary>
		public int Version { get; set; }

		/// <summary>
		/// Migration progress summary
		/// </summary>
		public PoolMigrationProgressInfo Progress { get; set; } = new PoolMigrationProgressInfo();

		/// <summary>
		/// Actionable recommendations for operators
		/// </summary>
		public List<string> Recommendations { get; set; } = new List<string>();

		/// <summary>
		/// Shadow pools (exist in both config and DB)
		/// </summary>
		public List<ShadowPoolInfo> ShadowPools { get; set; } = new List<ShadowPoolInfo>();

		/// <summary>
		/// Pools that exist only in the database
		/// </summary>
		public List<DbOnlyPoolInfo> DbOnlyPools { get; set; } = new List<DbOnlyPoolInfo>();
	}

	/// <summary>
	/// Migration progress counters
	/// </summary>
	public class PoolMigrationProgressInfo
	{
		/// <summary>
		/// Total number of unique pools across config and DB
		/// </summary>
		public int TotalPools { get; set; }

		/// <summary>
		/// Pools managed via config files
		/// </summary>
		public int ConfigManaged { get; set; }

		/// <summary>
		/// Pools only in the database
		/// </summary>
		public int DbOnly { get; set; }

		/// <summary>
		/// Pools that exist in both config and DB
		/// </summary>
		public int Shadow { get; set; }

		/// <summary>
		/// Percentage of pools that are config-managed
		/// </summary>
		public double MigrationPercent { get; set; }
	}

	/// <summary>
	/// Information about a shadow pool (exists in both config and DB)
	/// </summary>
	public class ShadowPoolInfo
	{
		/// <summary>
		/// Pool identifier
		/// </summary>
		public string Id { get; set; } = string.Empty;

		/// <summary>
		/// Pool name
		/// </summary>
		public string Name { get; set; } = string.Empty;

		/// <summary>
		/// Number of agents assigned to this pool
		/// </summary>
		public int AgentCount { get; set; }

		/// <summary>
		/// Number of online agents
		/// </summary>
		public int OnlineAgents { get; set; }

		/// <summary>
		/// Pool classification (active, dead, suspicious)
		/// </summary>
		public string Classification { get; set; } = string.Empty;

		/// <summary>
		/// Whether the config and DB versions have identical field values
		/// </summary>
		public bool FieldsMatch { get; set; }

		/// <summary>
		/// Field-by-field differences between config and DB (only present when FieldsMatch is false)
		/// </summary>
		public Dictionary<string, FieldDiffEntry>? FieldDiffs { get; set; }

		/// <summary>
		/// Recommended action for this pool
		/// </summary>
		public string Action { get; set; } = string.Empty;
	}

	/// <summary>
	/// Information about a DB-only pool (not in config files)
	/// </summary>
	public class DbOnlyPoolInfo
	{
		/// <summary>
		/// Pool identifier
		/// </summary>
		public string Id { get; set; } = string.Empty;

		/// <summary>
		/// Pool name
		/// </summary>
		public string Name { get; set; } = string.Empty;

		/// <summary>
		/// Number of agents assigned to this pool
		/// </summary>
		public int AgentCount { get; set; }

		/// <summary>
		/// Number of online agents
		/// </summary>
		public int OnlineAgents { get; set; }

		/// <summary>
		/// Pool classification (active, dead, suspicious)
		/// </summary>
		public string Classification { get; set; } = string.Empty;

		/// <summary>
		/// Recommended action for this pool
		/// </summary>
		public string Action { get; set; } = string.Empty;
	}

	/// <summary>
	/// A single field difference between config and DB values
	/// </summary>
	public class FieldDiffEntry
	{
		/// <summary>
		/// Value from config
		/// </summary>
		public object? Config { get; set; }

		/// <summary>
		/// Value from database
		/// </summary>
		public object? Db { get; set; }
	}
}
