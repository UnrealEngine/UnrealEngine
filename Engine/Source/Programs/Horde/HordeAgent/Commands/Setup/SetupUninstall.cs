// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using System.Runtime.Versioning;
using EpicGames.Core;
using HordeAgent.Commands.Service;
using Microsoft.Extensions.Logging;

namespace HordeAgent.Commands.Setup;

/// <summary>
/// Uninstall the agent from Windows
/// </summary>
[Command("setup", "uninstall", "Uninstalls the agent (on Windows)")]
class SetupUninstallCommand : Command
{
	[CommandLine("-ShowStackTrace=")]
	[Description("Whether to show full stack trace on errors (true/false)")]
	public string? ShowStackTrace { get; set; } = "false";
	
	/// <summary>
	/// Uninstall the agent from Windows 
	/// </summary>
	/// <param name="logger">Logger to use</param>
	/// <returns>Exit code</returns>
	public override Task<int> ExecuteAsync(ILogger logger)
	{
		if (!OperatingSystem.IsWindows())
		{
			logger.LogError("This command requires Windows");
			return Task.FromResult(1);
		}
		
		try
		{
			Uninstall(logger);
		}
		catch (InstallException e)
		{
			logger.LogError("Uninstall failed: {Reason}", e.Message);
			if (ShowStackTrace != null && ShowStackTrace.Equals("true", StringComparison.OrdinalIgnoreCase))
			{
				throw;
			}
			
			return Task.FromResult(e.ExitCode);
		}
		
		return Task.FromResult(0);
	}
	
	[SupportedOSPlatform("windows")]
	private static void Uninstall(ILogger logger)
	{
		logger.LogInformation("Uninstalling Horde agent...");
		InstallServiceCommand.StopAndDeleteWindowsService(logger);
		SetupInstallCommand.RemoveFirewallPortRule(SetupInstallCommand.FirewallRuleName);
		SetupInstallCommand.UnregisterAppForUninstall();
		
		// Remove directory containing agent binaries
		logger.LogInformation("Deleting dir {AgentDir}", AppContext.BaseDirectory);
		SetupInstallCommand.RunSelfDeleteScript(new DirectoryReference(AppContext.BaseDirectory), Environment.ProcessId);
	}
}