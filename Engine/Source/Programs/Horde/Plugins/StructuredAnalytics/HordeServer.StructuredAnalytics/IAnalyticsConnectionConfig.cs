// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeServer.Analytics
{
	/// <summary>
	/// Interface for analytics connection configuration.
	/// Allows different plugin configs to provide connection settings to AbstractAnalyticsService.
	/// </summary>
	public interface IAnalyticsConnectionConfig
	{
		/// <summary>
		/// The Databricks token API endpoint.
		/// </summary>
		string DatabricksTokenApi { get; }

		/// <summary>
		/// Connection string for ODBC connector.
		/// </summary>
		/// <remarks>Not ';' terminated.</remarks>
		string ODBCConnectionString { get; }

		/// <summary>
		/// Connection string refresh time, in minutes.
		/// </summary>
		int? ODBCConnectionStringRefreshTimeMins { get; }
	}
}
