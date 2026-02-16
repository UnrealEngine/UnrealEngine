// Copyright Epic Games, Inc. All Rights Reserved.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.IO;
using AutomationTool;
using UnrealBuildTool;
using UnrealBuildTool.GDK;
using EpicGames.Core;
using System.Xml.Linq;
using Microsoft.Extensions.Logging;

namespace AutomationUtils.GDK
{
	public class GDKAutomationUtils
	{
		public static void GenerateGameConfigForStaging(ProjectParams Params, DeploymentContext SC, string IniSection_TargetSettings, ILogger Logger)
		{
			DirectoryReference ManifestTargetDirectory = DirectoryReference.Combine(SC.ProjectRoot, "Saved", SC.StageTargetPlatform.PlatformType.ToString(), "Manifest");
			InternalUtils.SafeDeleteDirectory(ManifestTargetDirectory.FullName);

			Dictionary<UnrealTargetConfiguration, string> ExecutablePairs = GetGameConfigExecutables(Params, SC, GameConfigPurpose.ForStaging, IniSection_TargetSettings);
			GDKGameConfigGenerator.Create(SC.StageTargetPlatform.PlatformType, Logger, ManifestTargetDirectory, SC.ShortProjectName, Params.RawProjectPath, ExecutablePairs, DLCFile: Params.DLCFile, CustomConfig: SC.CustomConfig, NoBootstrapExe: Params.NoBootstrapExe);

			if (Params.ApplyIoStoreOnDemand)
			{
				ApplyIoStoreOnDemandSettings(Params, ManifestTargetDirectory, Logger);
			}

			SC.StageFiles(StagedFileType.SystemNonUFS, ManifestTargetDirectory, "*", StageFilesSearch.AllDirectories, StagedDirectoryReference.Root);
		}

		public enum GameConfigPurpose
		{
			ForStaging,
			ForPackaging,
			ForBootstrapping,
		}
		public static Dictionary<UnrealTargetConfiguration, string> GetGameConfigExecutables(ProjectParams Params, DeploymentContext SC, GameConfigPurpose Purpose, string IniSection_TargetSettings, UnrealTargetConfiguration? OnlyConfig = null)
		{
			bool bForStaging = (Purpose == GameConfigPurpose.ForStaging);
			bool bOnlyBootstrap = (Purpose == GameConfigPurpose.ForBootstrapping);

			// build filtered stage target list
			List<StageTarget> FilteredStageTargets = SC.StageTargets.Where(X => OnlyConfig == null || (X.Receipt.Configuration == OnlyConfig!.Value)).ToList();
			if (OnlyConfig != null && !FilteredStageTargets.Any())
			{
				throw new AutomationException($"Could not find receipt for config {OnlyConfig!.Value} in currently stage targets - has the game been built & staged for this configuration?");
			}

			Dictionary<UnrealTargetConfiguration, string> ExecutablePairs = FilteredStageTargets  // note: only takes the first staged file per configuration at the moment
				.GroupBy( X => X.Receipt.Configuration )
				.ToDictionary(X => X.Key, X => SC.GetStagedFileLocation(X.First().Receipt.Launch!).ToString());

			if (!Params.NoBootstrapExe && SC.StageTargetPlatform.PlatformType.IsInGroup(UnrealPlatformGroup.Windows))
			{
				// bootstrap naming logic from WinPlatform.Automation.cs -> GetFilesToDeployOrStage
				Dictionary<UnrealTargetConfiguration, string> BootstrapExecutablePairs;
				if (SC.StageTargetConfigurations.Count > 1) // note: must check unfiltered stage target here to make sure the correct bootstrap executable is referenced
				{
					BootstrapExecutablePairs = ExecutablePairs.ToDictionary(X => X.Key, X => Path.GetFileName(X.Value));
				}
				else if (Params.IsCodeBasedProject)
				{
					BootstrapExecutablePairs = ExecutablePairs.ToDictionary(X => X.Key, X => SC.StageTargets.First().Receipt.TargetName + ".exe");
				}
				else
				{
					BootstrapExecutablePairs = ExecutablePairs.ToDictionary(X => X.Key, X => SC.ShortProjectName + ".exe");
				}

				// only use the bootstrap executables if they exist (to allow for development iteration scenarios). Bootstrap must exist for distribution
				bool bAllExist = BootstrapExecutablePairs.All(X =>
					bForStaging ? SC.FilesToStage.NonUFSSystemFiles.ContainsKey(new StagedFileReference(X.Value)) : FileReference.Exists(FileReference.Combine(SC.StageDirectory, X.Value)));

				if (Params.Distribution || bAllExist)
				{
					ExecutablePairs = BootstrapExecutablePairs;
				}
				else if (bOnlyBootstrap)
				{
					// bootstrap executables not found
					ExecutablePairs.Clear();
				}
			}
			else if (Params.NoBootstrapExe)
			{
				ConfigHierarchy EngineIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(SC.RawProjectPath), SC.StageTargetPlatform.PlatformType, SC.CustomConfig);

				foreach (UnrealTargetConfiguration Config in ExecutablePairs.Keys)
				{
					string ConfigEntry = $"OverrideLaunchExe_{Config}_x64";
					if (EngineIni.GetString(IniSection_TargetSettings, ConfigEntry, out string OverrideExectuablePath) && !string.IsNullOrEmpty(OverrideExectuablePath))
					{
						ExecutablePairs[Config] = OverrideExectuablePath;
					}
				}
			}
			else if (bOnlyBootstrap)
			{
				// this configuration will never return bootstrap executables
				ExecutablePairs.Clear();
			}

			return ExecutablePairs;
		}

		/// <summary>
		/// Makes sure that the project config file is setup to allow enough persistent local storage
		/// for IoStoreOnDemand caching. If the project is not set up for this or has not requested enough
		/// space then the config file will be modified to satisfy our requirements.
		/// </summary>
		/// <param name="Params">Parameters for the current project</param>
		/// <param name="ManifestTargetDirectory">Path to the directory containing the manifests</param>
		/// <param name="Logger">Logger interface so we can track progress</param>
		private static void ApplyIoStoreOnDemandSettings(ProjectParams Params, DirectoryReference ManifestTargetDirectory, ILogger Logger)
		{
			try
			{
				bool UpdateDoc = false;

				string ConfigFilePath = ManifestTargetDirectory + "\\MicrosoftGame.config";
				XDocument Document = XDocument.Load(ConfigFilePath);

				XElement Node;
				if ((Node = Document.Root.Element("PersistentLocalStorage")?.Element("SizeMB")) != null)
				{
					int SizeMB = 0;
					int.TryParse(Node.Value, out SizeMB);
					if (SizeMB < 256)
					{
						Node.Value = "256";
						UpdateDoc = true;
					}
				}
				else if ((Node = Document.Root.Element("PersistentLocalStorage")) != null)
				{
					Node.Add(new XElement("SizeMB", "256"));
					UpdateDoc = true;
				}
				else
				{
					Document.Root.Add(new XElement("PersistentLocalStorage", new XElement("SizeMB", "256")));
					UpdateDoc = true;
				}

				if (UpdateDoc)
				{
					Document.Save(ConfigFilePath);

					Logger.LogInformation("IoStoreOnDemand applied changes to persistent local storage settings to the project");
				}
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Error encountered while trying to apply persistent download data settings, IoStoreOnDemand may not work! [{Msg}]", Ex.Message);
			}
		}
	}
}
