// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

// The class members contained here are all self-explanatory enough that public
// comments on each of them are unnecessary.
#pragma warning disable CS1591 // Missing XML comment for publicly visible type or member

namespace EpicGames.Horde.Utilities;

/// <summary>
/// Contains the environment variable names for common Horde environment
/// variables.
/// </summary>
/// <remarks>
/// WARNING: Do NOT change the string VALUE of any const in this class (you may
/// freely add new ones or rename the C# members, since a rename is resolved at
/// compile time). The value is the actual environment variable name, and it is
/// a shared contract between two independently deployed sides:
///   1. Horde itself (the server and agents), which SETS these environment
///      variables on the processes it launches.
///   2. All the tooling, build scripts, and streams that READ them.
///
/// These two sides are not deployed together. Horde is rolled out on its own
/// cadence, while tooling ships with each stream/branch at whatever changelist
/// that stream happens to be synced to. If you change a value here, the writer
/// and the reader will disagree about the variable name until BOTH sides have
/// been rolled out everywhere. There is no point in time at which we can
/// guarantee that happens simultaneously across every tool, stream, and Horde
/// deployment. The result is that the variable silently reads back as null/empty
/// on one side of the split, which breaks builds in ways that are hard to trace.
///
/// In short: the value is a contract. Treat it as immutable. If a variable
/// genuinely needs a new name, introduce a new const alongside the old one,
/// migrate readers and writers over time, and only retire the old value once
/// you are certain nothing still depends on it.
/// </remarks>

public static class HordeEnvKeys
{
	public const string AvailabilityZone = "UE_HORDE_AVAILABILITY_ZONE";
	public const string BatchEndCommand = "UE_HORDE_BATCH_END_COMMAND";
	public const string BatchEndCommandTimeout = "UE_HORDE_BATCH_END_COMMAND_TIMEOUT";
	public const string BatchId = "UE_HORDE_BATCHID";
	public const string BatchStartCommand = "UE_HORDE_BATCH_START_COMMAND";
	public const string BatchStartCommandTimeout = "UE_HORDE_BATCH_START_COMMAND_TIMEOUT";
	public const string CleanupScriptPath = "UE_HORDE_CLEANUP";
	public const string ComputeIpc = "UE_HORDE_COMPUTE_IPC";
	public const string CpuCount = "UE_HORDE_CPU_COUNT";
	public const string CpuMultiplier = "UE_HORDE_CPU_MULTIPLIER";
	public const string DisableExtractFlush = "UE_HORDE_DISABLE_EXTRACT_FLUSH";
	public const string GraphUpdatePath = "UE_HORDE_GRAPH_UPDATE";
	public const string HordeToken = "UE_HORDE_TOKEN";
	public const string HordeUrl = "UE_HORDE_URL";
	public const string JobBatchCleanup = "UE_HORDE_JOB_BATCH_CLEANUP";
	public const string JobDriverTaskArg = "UE_HORDE_JOB_DRIVER_TASK_ARG";
	public const string JobExecutorAbortEvent = "UE_HORDE_JOB_EXECUTOR_ABORT_EVENT_NAME";
	public const string JobId = "UE_HORDE_JOBID";
	public const string LastChange = "UE_HORDE_LAST_CL";
	public const string LastSuccessChange = "UE_HORDE_LAST_SUCCESS_CL";
	public const string LastWarningChange = "UE_HORDE_LAST_WARNING_CL";
	public const string LeaseCleanupScriptPath = "UE_HORDE_LEASE_CLEANUP";
	public const string LeaseId = "UE_HORDE_LEASEID";
	public const string LogOptionalInputFailureAsWarning = "UE_HORDE_LOG_OPTIONAL_INPUT_FAILURE_AS_WARNING";
	public const string OtelSettings = "UE_HORDE_OTEL_SETTINGS";
	public const string PreflightChange = "UE_HORDE_PREFLIGHT_CL";
	public const string PreflightTags = "UE_HORDE_PREFLIGHT_TAGS";
	public const string Region = "UE_HORDE_REGION";
	public const string SharedDirPath = "UE_HORDE_SHARED_DIR";
	public const string StepId = "UE_HORDE_STEPID";
	public const string StepName = "UE_HORDE_STEPNAME";
	public const string StreamId = "UE_HORDE_STREAMID";
	public const string TempStorageMaxBatchSize = "UE_HORDE_TEMP_STORAGE_MAX_BATCH_SIZE";
	public const string TemplateId = "UE_HORDE_TEMPLATEID";
	public const string TemplateName = "UE_HORDE_TEMPLATENAME";
	public const string TerminationSignalFile = "UE_HORDE_TERMINATION_SIGNAL_FILE";
}

/// <summary>
/// Contains static references to common Horde environment variables.
///
/// Note that for each of these we use expression bodied members so that the
/// value of the environment variable is read again each time. Ideally no one
/// would be changing any of these environment variables and this wouldn't be
/// required, however we have no way to guarantee that doesn't happen (and
/// in fact have seen cases where it does).
/// </summary>
public static class HordeEnvVars
{
	public static string? AvailabilityZone => Environment.GetEnvironmentVariable(HordeEnvKeys.AvailabilityZone);
	public static string? BatchEndCommand => Environment.GetEnvironmentVariable(HordeEnvKeys.BatchEndCommand);
	public static string? BatchEndCommandTimeout => Environment.GetEnvironmentVariable(HordeEnvKeys.BatchEndCommandTimeout);
	public static string? BatchId => Environment.GetEnvironmentVariable(HordeEnvKeys.BatchId);
	public static string? BatchStartCommand => Environment.GetEnvironmentVariable(HordeEnvKeys.BatchStartCommand);
	public static string? BatchStartCommandTimeout => Environment.GetEnvironmentVariable(HordeEnvKeys.BatchStartCommandTimeout);
	public static string? CleanupScriptPath => Environment.GetEnvironmentVariable(HordeEnvKeys.CleanupScriptPath);
	public static string? ComputeIpc => Environment.GetEnvironmentVariable(HordeEnvKeys.ComputeIpc);
	public static string? CpuCount => Environment.GetEnvironmentVariable(HordeEnvKeys.CpuCount);
	public static string? CpuMultiplier => Environment.GetEnvironmentVariable(HordeEnvKeys.CpuMultiplier);
	public static string? DisableExtractFlush => Environment.GetEnvironmentVariable(HordeEnvKeys.DisableExtractFlush);
	public static string? GraphUpdatePath => Environment.GetEnvironmentVariable(HordeEnvKeys.GraphUpdatePath);
	public static string? HordeToken => Environment.GetEnvironmentVariable(HordeEnvKeys.HordeToken);
	public static Uri? HordeUrl
	{
		get
		{
			string? value = Environment.GetEnvironmentVariable(HordeEnvKeys.HordeUrl);
			if (String.IsNullOrWhiteSpace(value))
			{
				return null;
			}

			return Uri.TryCreate(value, UriKind.Absolute, out Uri? uri) ? uri : null;
		}
	}
	public static string? JobBatchCleanup => Environment.GetEnvironmentVariable(HordeEnvKeys.JobBatchCleanup);
	public static string? JobDriverTaskArg => Environment.GetEnvironmentVariable(HordeEnvKeys.JobDriverTaskArg);
	public static string? JobExecutorAbortEvent => Environment.GetEnvironmentVariable(HordeEnvKeys.JobExecutorAbortEvent);
	public static string? JobId => Environment.GetEnvironmentVariable(HordeEnvKeys.JobId);
	public static string? LastChange => Environment.GetEnvironmentVariable(HordeEnvKeys.LastChange);
	public static string? LastSuccessChange => Environment.GetEnvironmentVariable(HordeEnvKeys.LastSuccessChange);
	public static string? LastWarningChange => Environment.GetEnvironmentVariable(HordeEnvKeys.LastWarningChange);
	public static string? LeaseCleanupScriptPath => Environment.GetEnvironmentVariable(HordeEnvKeys.LeaseCleanupScriptPath);
	public static string? LeaseId => Environment.GetEnvironmentVariable(HordeEnvKeys.LeaseId);
	public static string? LogOptionalInputFailureAsWarning => Environment.GetEnvironmentVariable(HordeEnvKeys.LogOptionalInputFailureAsWarning);
	public static string? OtelSettings => Environment.GetEnvironmentVariable(HordeEnvKeys.OtelSettings);
	public static int? PreflightChange
	{
		get
		{
			string? value = Environment.GetEnvironmentVariable(HordeEnvKeys.PreflightChange);
			if (String.IsNullOrWhiteSpace(value))
			{
				return null;
			}

			return Int32.TryParse(value, System.Globalization.NumberStyles.Integer, System.Globalization.CultureInfo.InvariantCulture, out int result) ? result : null;
		}
	}
	public static string? PreflightTags => Environment.GetEnvironmentVariable(HordeEnvKeys.PreflightTags);
	public static string? Region => Environment.GetEnvironmentVariable(HordeEnvKeys.Region);
	public static string? SharedDirPath => Environment.GetEnvironmentVariable(HordeEnvKeys.SharedDirPath);
	public static string? StepId => Environment.GetEnvironmentVariable(HordeEnvKeys.StepId);
	public static string? StepName => Environment.GetEnvironmentVariable(HordeEnvKeys.StepName);
	public static string? StreamId => Environment.GetEnvironmentVariable(HordeEnvKeys.StreamId);
	public static string? TempStorageMaxBatchSize => Environment.GetEnvironmentVariable(HordeEnvKeys.TempStorageMaxBatchSize);
	public static string? TemplateId => Environment.GetEnvironmentVariable(HordeEnvKeys.TemplateId);
	public static string? TemplateName => Environment.GetEnvironmentVariable(HordeEnvKeys.TemplateName);
	public static string? TerminationSignalFile => Environment.GetEnvironmentVariable(HordeEnvKeys.TerminationSignalFile);

	/// <summary>
	/// Whether the current job is a preflight. True when <see cref="PreflightChange"/> is set.
	/// </summary>
	public static bool IsPreflight => PreflightChange.HasValue;
}