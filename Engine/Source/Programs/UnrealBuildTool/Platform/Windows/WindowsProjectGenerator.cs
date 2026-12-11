// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Base class for platform-specific project generators
	/// </summary>
	class WindowsProjectGenerator : PlatformProjectGenerator
	{
		/// <summary>
		/// This will configure the Visual Studio project settings for remote debugging based on the fields below.
		/// Refer to https://learn.microsoft.com/en-us/visualstudio/debugger/remote-debugging-cpp for details on setting up Visual Studio and the remote device for remote debugging.
		/// 
		/// The is also dependent on the new remote Windows dev tools. See https://aka.ms/GameRemoteDevtools and assumes the remote device has the game deployed already
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform", Name = "bConfigureVSRemoteDebugger")]
		protected bool ConfigureVSRemoteDebugger = true;

		/// <summary>
		/// Default remote deployment path for Windows Remote Deployment. Must match wdendpoint
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform")]
		protected string RemoteWinRoot = @"C:\ProgramData\Microsoft GDK\gameroot\";

		/// <summary>
		/// Default remote machine name for Windows X64 remote debugging. Must previously be paired
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform")]
		protected string? RemoteDebugMachineX64;

		/// <summary>
		/// Default remote machine name for Windows Arm64 and Arm64ec remote debugging. Must previously be paired
		/// </summary>
		[XmlConfigFile(Category="WindowsPlatform")]
		protected string? RemoteDebugMachineArm64;

		/// <summary>
		/// Whether remote debugging should use authentication or not
		/// </summary>
		[XmlConfigFile(Category="WindowsPlatform", Name = "bRemoteDebuggerAuthentication")]
		protected bool RemoteDebuggerAuthentication = false;

		/// <summary>
		/// Location of the windows remote deployment tools (not user-configurable)
		/// </summary>
		private static string WdRemotePath => System.Environment.ExpandEnvironmentVariables("%LocalAppData%\\Microsoft\\WinGet\\Links\\wdRemote.exe");

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="arguments">Command line arguments passed to the project generator</param>
		/// <param name="logger">Logger for output</param>
#pragma warning disable IDE0060 // Remove unused parameter - constructor is found by reflection in GenerateProjectFilesMode.ExecuteAsync
		public WindowsProjectGenerator(CommandLineArguments arguments, ILogger logger)
			: base(logger)
#pragma warning restore IDE0060
		{
			XmlConfig.ApplyTo(this);
		}

		/// <inheritdoc/>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms()
		{
			yield return UnrealTargetPlatform.Win64;
		}

		/// <inheritdoc/>
		public override string GetVisualStudioPlatformName(VSSettings inVSSettings)
		{
			if (inVSSettings.Platform == UnrealTargetPlatform.Win64)
			{
				if (inVSSettings.Architecture == UnrealArch.Arm64)
				{
					return "arm64";
				}
				else if (inVSSettings.Architecture == UnrealArch.Arm64ec)
				{
					return "arm64ec";
				}
				return "x64";
			}
			return inVSSettings.Platform.ToString();
		}

		/// <inheritdoc/>
		public override string GetVisualStudioUserFileStrings(VisualStudioUserFileSettings vcUserFileSettings, VSSettings inVSSettings, string inConditionString, TargetRules inTargetRules, FileReference targetRulesPath, FileReference projectFilePath, FileReference? nmakeOutputPath, string projectName, string uprojectPath, string? foreignUProjectPath)
		{
			StringBuilder vcUserFileContent = new();

			string localOrRemoteString = inVSSettings.Architecture == null || (inVSSettings.Architecture.Value.bIsX64 == UnrealArch.Host.Value.bIsX64)
				? "Local" : "Remote";

			vcUserFileContent.AppendLine("  <PropertyGroup {0}>", inConditionString);
			if (inTargetRules.Type != TargetType.Game)
			{
				string debugOptions = "";

				if (foreignUProjectPath != null)
				{
					debugOptions += MSBuildEscaping.EscapeText(foreignUProjectPath);
					debugOptions += " -skipcompile";
				}
				else if (inTargetRules.Type == TargetType.Editor && inTargetRules.ProjectFile != null)
				{
					debugOptions += MSBuildEscaping.EscapeLiteralText(projectName);
				}

				vcUserFileContent.AppendLine(debugOptions.Length > 0 ? $"    <{localOrRemoteString}DebuggerCommandArguments>{debugOptions}</{localOrRemoteString}DebuggerCommandArguments>" : $"    <{localOrRemoteString}DebuggerCommandArguments />");
			}

			vcUserFileContent.AppendLine($"    <DebuggerFlavor>Windows{localOrRemoteString}Debugger</DebuggerFlavor>");
			vcUserFileContent.AppendLine("  </PropertyGroup>");

			return vcUserFileContent.ToString();
		}

		/// <inheritdoc/>
		public override void GetVisualStudioPathsEntries(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath, StringBuilder projectFileBuilder)
		{
			base.GetVisualStudioPathsEntries(inVSSettings, targetType, targetRulesPath, projectFilePath, nmakeOutputPath, projectFileBuilder);

			if (ConfigureVSRemoteDebugger && 
				(targetType == TargetType.Game || targetType == TargetType.Client || targetType == TargetType.Server) &&
				GetRemoteDebugProperties(inVSSettings, out string? remoteDebugMachine))
			{			
				string targetName = targetRulesPath.GetFileNameWithoutAnyExtensions();
				string remoteDeployFolder = (inVSSettings.Platform == UnrealTargetPlatform.Win64) ? targetName : $"{targetName}_{inVSSettings.Platform}";
				DirectoryReference baseDir = DirectoryReference.Combine(nmakeOutputPath.Directory, @"..\..\..");

				DirectoryReference remoteWorkingDir = DirectoryReference.Combine( new DirectoryReference(RemoteWinRoot), remoteDeployFolder);
				FileReference remoteDebugCommand = FileReference.Combine(remoteWorkingDir, nmakeOutputPath.Directory.MakeRelativeTo(baseDir), nmakeOutputPath.GetFileName());
				string remoteAuthentication = RemoteDebuggerAuthentication ? "RemoteWithAuthentication" : "RemoteWithoutAuthentication";
				string outDir = ProjectFile.NormalizeProjectPath(baseDir); // need to override OutDir for remote debugging so that VS deploys the executable relative to the project root, not the engine root

				projectFileBuilder.AppendLine($"    <OutDir>{MSBuildEscaping.EscapeLiteralText(outDir)}</OutDir>");
				projectFileBuilder.AppendLine($"    <DeploymentDirectory>{MSBuildEscaping.EscapeLiteralText(remoteWorkingDir.FullName)}</DeploymentDirectory>");
				projectFileBuilder.AppendLine($"    <RemoteDebuggerCommand>{MSBuildEscaping.EscapeLiteralText(remoteDebugCommand.FullName)}</RemoteDebuggerCommand>");
				projectFileBuilder.AppendLine($"    <RemoteDebuggerWorkingDirectory>{MSBuildEscaping.EscapeLiteralText(remoteDebugCommand.Directory.FullName)}</RemoteDebuggerWorkingDirectory>");
				projectFileBuilder.AppendLine($"    <RemoteDebuggerServerName>{MSBuildEscaping.EscapeLiteralText(remoteDebugMachine)}</RemoteDebuggerServerName>");
				projectFileBuilder.AppendLine($"    <RemoteDebuggerDebuggerType>NativeOnly</RemoteDebuggerDebuggerType>");
				projectFileBuilder.AppendLine($"    <RemoteDebuggerDeployCppRuntime>false</RemoteDebuggerDeployCppRuntime>");
				projectFileBuilder.AppendLine($"    <RemoteDebuggerConnection>{remoteAuthentication}</RemoteDebuggerConnection>");

				// default to remote debugging for other architectures
				if (inVSSettings.Architecture != null && inVSSettings.Architecture.Value.bIsX64 != UnrealArch.Host.Value.bIsX64)
				{
					projectFileBuilder.AppendLine($"    <DebuggerFlavor>WindowsRemoteDebugger</DebuggerFlavor>");
				}
			}
		}

		/// <inheritdoc/>
		public override bool GetVisualStudioDeploymentEnabled(VSSettings inVSSettings)
		{
			// remote debugging requires deployment
			if (ConfigureVSRemoteDebugger && GetRemoteDebugProperties(inVSSettings, out _))
			{
				return true;
			}

			return false;
		}

		/// <inheritdoc/>
		public override bool RequiresVSUserFileGeneration()
		{
			return true;
		}

		/// <inheritdoc/>
		public override IReadOnlyList<string> GetSystemIncludeSearchPaths(UEBuildTarget inTarget)
		{
			List<string> result = [];
			foreach (DirectoryReference path in inTarget.Rules.WindowsPlatform.Environment!.IncludePaths)
			{
				result.Add(path.FullName);
			}

			return result;
		}

		protected virtual bool GetRemoteDebugProperties(VSSettings inVSSettings, [NotNullWhen(true)] out string? remoteDebugMachine)
		{
			remoteDebugMachine = null;

			// check that the wdremote tool exists
			if (!File.Exists(WdRemotePath))
			{
				return false;
			}

			// check for the default remote device for the current architecture
			if (inVSSettings.Architecture != null)
			{
				if (((UnrealArch)inVSSettings.Architecture).bIsX64)
				{
					remoteDebugMachine = RemoteDebugMachineX64;
				}
				else
				{
					remoteDebugMachine = RemoteDebugMachineArm64;
				}
			}

			// if no specific remote machine was specified, default to the first one in the list of paired devices
			if (remoteDebugMachine == null)
			{
				// read device names from the engine ini. must already be paired
				// best place is %LOCALAPPDATA%\Unreal Engine\Engine\Config\UserEngine.ini
				ConfigHierarchy engineConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, null, inVSSettings.Platform);
				if (engineConfig.GetArray("RemoteWin", "DeviceNames", out List<string>? deviceNames) && deviceNames != null && deviceNames.Count > 0)
				{
					remoteDebugMachine = deviceNames[0];
				}
			}

			return !System.String.IsNullOrEmpty(remoteDebugMachine);
		}
	}
}
