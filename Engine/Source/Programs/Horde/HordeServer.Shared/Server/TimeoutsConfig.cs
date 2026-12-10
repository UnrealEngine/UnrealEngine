// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace HordeServer.Server
{
	/// <summary>
	/// Time limits for requests served by the server and the database operations they issue
	/// </summary>
	public class TimeoutsConfig
	{
		/// <summary>
		/// Time limit for HTTP requests
		/// </summary>
		public HttpTimeoutConfig Http { get; set; } = new HttpTimeoutConfig();

		/// <summary>
		/// Server-side time limit (maxTimeMS) for database operations issued while serving a request
		/// </summary>
		public DatabaseTimeoutConfig Database { get; set; } = new DatabaseTimeoutConfig();

		/// <summary>
		/// Called after the config file has been read. Rejects zero or negative time limits, which would fail or cancel every
		/// request once their mode is switched on.
		/// </summary>
		public void PostLoad()
		{
			ValidateTimeout(Http.Timeout, "Timeouts.Http.Timeout");
			ValidateTimeout(Http.TransferTimeout, "Timeouts.Http.TransferTimeout");
			ValidateTimeout(Database.Timeout, "Timeouts.Database.Timeout");
		}

		static void ValidateTimeout(TimeSpan timeout, string name)
		{
			if (timeout <= TimeSpan.Zero)
			{
				throw new InvalidOperationException($"{name} must be greater than zero (was {timeout})");
			}
		}
	}

	/// <summary>
	/// How the HTTP request time limit is applied
	/// </summary>
	public enum HttpTimeoutMode
	{
		/// <summary>
		/// No time limit
		/// </summary>
		Off,

		/// <summary>
		/// Log requests that run past the time limit without cancelling them
		/// </summary>
		LogOnly,

		/// <summary>
		/// Cancel requests that run past the time limit and respond with 504
		/// </summary>
		Enforce,
	}

	/// <summary>
	/// Time limit for HTTP requests. gRPC calls are always exempt. The limit is not applied while a debugger is attached.
	/// </summary>
	public class HttpTimeoutConfig
	{
		/// <summary>
		/// Name of the request timeout policy for actions that stream a request or response body whose size is up to the
		/// caller (downloads, uploads, zips). It applies <see cref="TransferTimeout"/> instead of <see cref="Timeout"/>.
		/// </summary>
		public const string TransferPolicy = "Transfer";

		/// <summary>
		/// How the time limit is applied
		/// </summary>
		public HttpTimeoutMode Mode { get; set; } = HttpTimeoutMode.Off;

		/// <summary>
		/// Time limit for regular requests
		/// </summary>
		public TimeSpan Timeout { get; set; } = TimeSpan.FromMinutes(5.0);

		/// <summary>
		/// Time limit for endpoints that stream a body whose size is up to the caller (downloads, uploads)
		/// </summary>
		public TimeSpan TransferTimeout { get; set; } = TimeSpan.FromHours(2.0);

		/// <summary>
		/// Route templates exempt from the time limit, e.g. "/api/v1/jobs/{jobId}". Compared case-insensitively.
		/// </summary>
		public List<string> ExemptRoutes { get; set; } = new List<string>();
	}

	/// <summary>
	/// How the database operation time limit is applied
	/// </summary>
	public enum DatabaseTimeoutMode
	{
		/// <summary>
		/// No time limit
		/// </summary>
		Off,

		/// <summary>
		/// Send the time limit with each read operation, so the database aborts it when the limit expires
		/// </summary>
		Enforce,
	}

	/// <summary>
	/// Server-side time limit for database reads (find, aggregate, count, distinct) issued while serving a request. Writes
	/// (including find-and-modify) and background operations are not limited. Amazon DocumentDB enforces the limit from a
	/// periodic sweeper rather than as the operation runs, so operations may run well past it before being stopped, and it
	/// applies to each cursor batch separately.
	/// </summary>
	public class DatabaseTimeoutConfig
	{
		/// <summary>
		/// How the time limit is applied
		/// </summary>
		public DatabaseTimeoutMode Mode { get; set; } = DatabaseTimeoutMode.Off;

		/// <summary>
		/// Time limit for a single database operation
		/// </summary>
		public TimeSpan Timeout { get; set; } = TimeSpan.FromMinutes(5.0);
	}
}
