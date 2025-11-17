// Copyright Epic Games, Inc. All Rights Reserved.

using System;


namespace EpicGames.Horde.Utilities;

/// <summary>
/// Provides simple access to different Horde dashboard routes. The primary use
/// case is when adding a link to Horde that is inserted into a log or report.
/// </summary>
public static class HordeRoutes
{
	/// <summary>
	/// Returns an HTTP url for a given Horde job.
	///
	/// Example: https://horde.example.com/job/690b24e0c619fc760780db81
	/// </summary>
	public static string JobPath(string hordeUrl, string jobId)
	{
		return $"{hordeUrl.TrimEnd('/')}/job/{jobId}";
	}

	/// <summary>
	/// Returns an HTTP url for a Horde job with details taken from environment
	/// variables. If any required environment variables are not set an empty
	/// string will be returned instead.
	///
	/// Example: https://horde.example.com/job/690b24e0c619fc760780db81
	/// </summary>
	public static string JobPathFromEnv()
	{
		string url = HordeEnvVars.HordeUrl ?? String.Empty;
		string jobId = HordeEnvVars.JobId ?? String.Empty;

		if (String.IsNullOrEmpty(url) || String.IsNullOrEmpty(jobId))
		{
			return String.Empty;
		}
		
		return JobPath(url, jobId);
	}

	/// <summary>
	/// Returns an HTTP url for a given Horde step.
	///
	/// Example: https://horde.example.com/job/690b24e0c619fc760780db81?step=ab17
	/// </summary>
	public static string StepPath(string hordeUrl, string jobId, string stepId)
	{
		return new UriBuilder($"{hordeUrl.TrimEnd('/')}/job/{jobId}")
		{
			Query = $"step={Uri.EscapeDataString(stepId)}"
		}.ToString();
	}

	/// <summary>
	/// Returns an HTTP url for a Horde step with details taken from environment
	/// variables. If any required environment variables are not set an empty
	/// string will be returned instead.
	///
	/// Example: https://horde.example.com/job/690b24e0c619fc760780db81?step=ab17
	/// </summary>
	public static string StepPathFromEnv()
	{
		string url = HordeEnvVars.HordeUrl ?? String.Empty;
		string jobId = HordeEnvVars.JobId ?? String.Empty;
		string stepId = HordeEnvVars.StepId ?? String.Empty;

		if (
			String.IsNullOrEmpty(url)
			|| String.IsNullOrEmpty(jobId)
			|| String.IsNullOrEmpty(stepId)
		)
		{
			return String.Empty;
		}
		
		return StepPath(url, jobId, stepId);
	}

	/// <summary>
	/// Returns an HTTP url for a given Horde test automation.
	///
	/// Example: https://horde.example.com/test-automation?job-690b24e0c619fc760780db81&amp;step=ab17
	/// </summary>
	public static string TestAutomationPath(string hordeUrl, string jobId, string stepId)
	{
		return new UriBuilder($"{hordeUrl.TrimEnd('/')}/test-automation")
		{
			Query = $"job={Uri.EscapeDataString(jobId)}&step={Uri.EscapeDataString(stepId)}"
		}.ToString();
	}

	/// <summary>
	/// Returns an HTTP url for a Horde test automation with details taken from
	/// environment variables. If any required environment variables are not set
	/// an empty string will be returned instead.
	///
	/// Example: https://horde.example.com/test-automation?job-690b24e0c619fc760780db81&amp;step=ab17
	/// </summary>
	public static string TestAutomationPathFromEnv()
	{
		string url = HordeEnvVars.HordeUrl ?? String.Empty;
		string jobId = HordeEnvVars.JobId ?? String.Empty;
		string stepId = HordeEnvVars.StepId ?? String.Empty;

		if (
			String.IsNullOrEmpty(url)
			|| String.IsNullOrEmpty(jobId)
			|| String.IsNullOrEmpty(stepId)
		)
		{
			return String.Empty;
		}
		
		return TestAutomationPath(url, jobId, stepId);
	}

	/// <summary>
	/// Returns an HTTP url for a given Horde log
	///
	/// Example: https://horde.example.com/log/690b24e0c619fc760780db81?step=ab17
	/// </summary>
	public static string LogPath(string hordeUrl, string logId)
	{
		return $"{hordeUrl.TrimEnd('/')}/log/{logId}";
	}
}