// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	static class ToolboxStartupDiagnostics
	{
		internal static void LogStartup(ILogger logger, DeploySettings settings, App.RuntimeFeatures features)
		{
			logger.LogInformation("Starting Unreal Toolbox {AppVersion}. Executable: {Executable}. Application directory: {ApplicationDirectory}. Process: {ProcessId}. Data directory: {DataDirectory}. Startup failure logs: Startup-*.log in the data directory, or UnrealToolbox under the temporary directory if unavailable.",
				App.GetAppVersion(), Environment.ProcessPath, AppContext.BaseDirectory, Environment.ProcessId, Program.DataDir.FullName);
			logger.LogInformation("Deployment features: SelfUpdate={SelfUpdateEnabled}, UpdaterActive={UpdaterActive}, HordeAgent={HordeAgentEnabled}, HordeProxy={HordeProxyEnabled}, HordeMarketplace={HordeMarketplaceEnabled}, GitHubMarketplace={GitHubMarketplaceEnabled}, UnrealGameSyncMarketplace={UnrealGameSyncMarketplaceEnabled}, ExtensionSources={ExtensionSourceCount}, TelemetryEnabled={TelemetryEnabled}, TelemetryDryRun={TelemetryDryRun}",
				features.SelfUpdateEnabled, Program.Update != null, features.HordeAgentEnabled, settings.HordeProxy.Enabled,
				settings.HordeMarketplace.Enabled, features.GitHubMarketplaceEnabled, features.UnrealGameSyncMarketplaceEnabled,
				settings.ToolExtensions.Sources.Count(source => source.Enabled), settings.Telemetry.Enabled, settings.Telemetry.DryRun);
		}

		internal static string WriteFailure(string directory, string phase, Exception exception)
		{
			string file = Path.Combine(directory, $"Startup-{Environment.ProcessId}-{Guid.NewGuid():N}.log");
			string message = $"Unreal Toolbox failed during {phase}. Version: {App.GetAppVersion()}. Executable: {Environment.ProcessPath}. Application directory: {AppContext.BaseDirectory}. Process: {Environment.ProcessId}. Diagnostic: {file}";
			Directory.CreateDirectory(directory);
			File.WriteAllText(file, ToolboxLoggerProvider.FormatMessage(DateTimeOffset.UtcNow, LogLevel.Critical, typeof(Program).FullName!, message, exception).ReplaceLineEndings(Environment.NewLine) + Environment.NewLine);
			return file;
		}

		internal static void ReportFailure(Exception exception, string phase)
		{
			string? file = null;
			Exception? loggingFailure = null;
			try
			{
				// Never open or rotate Log.txt here. A secondary launch may fail while the resident owns it.
				file = WriteFailure(Program.DataDir.FullName, phase, exception);
			}
			catch (Exception error)
			{
				loggingFailure = error;
				try
				{
					file = WriteFailure(Path.Combine(Path.GetTempPath(), "UnrealToolbox"), phase, exception);
				}
				catch (Exception fallbackError)
				{
					loggingFailure = new AggregateException(error, fallbackError);
				}
			}

			try
			{
				using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(Log.Logger);
				ILogger logger = provider.CreateLogger(typeof(Program).FullName!);
				logger.LogCritical(exception, "Unreal Toolbox failed during {Phase}. Startup diagnostic: {StartupLogFile}", phase, file ?? "unavailable");
				if (loggingFailure != null)
				{
					logger.LogWarning(loggingFailure, "The preferred startup diagnostic location could not be written");
				}
				Task.Run(Log.FlushAsync).GetAwaiter().GetResult();
			}
			catch (Exception error)
			{
				try
				{
					Console.Error.WriteLine($"Unreal Toolbox failed during {phase}. Startup diagnostic: {file ?? "unavailable"}{Environment.NewLine}{exception}{Environment.NewLine}Logging also failed: {error}");
				}
				catch (Exception)
				{
					// Diagnostic failures must not replace the original exception rethrown by Main.
				}
			}
		}
	}
}
