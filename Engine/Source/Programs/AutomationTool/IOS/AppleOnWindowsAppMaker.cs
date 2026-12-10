// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using AutomationTool;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool;

namespace IOS.Automation
{
	/** Helper class to make Apple apps on Windows.
	 * It contains most of the functionality that used to exist as "Legacy Xcode"
	 */
	public class AppleOnWindowsAppMaker
	{
		public static FileReference GetTargetReceiptFileName(UnrealTargetConfiguration Config, string InExecutablePath, DirectoryReference InEngineDir, DirectoryReference InProjectDirectory, FileReference ProjectFile, bool bIsUEGame)
		{
			Console.WriteLine("target receipt executable path: {0}", InExecutablePath);
			string TargetName = Path.GetFileNameWithoutExtension(InExecutablePath).Split("-".ToCharArray())[0];
			FileReference TargetReceiptFileName;
			UnrealArchitectures Architectures = UnrealArchitectureConfig.ForPlatform(UnrealTargetPlatform.IOS).ActiveArchitectures(ProjectFile, TargetName);
			if (bIsUEGame)
			{
				TargetReceiptFileName = TargetReceipt.GetDefaultPath(InEngineDir, "UnrealGame", UnrealTargetPlatform.IOS, Config, Architectures);
			}
			else
			{
				TargetReceiptFileName = TargetReceipt.GetDefaultPath(ProjectFile.Directory, TargetName, UnrealTargetPlatform.IOS, Config, Architectures);
			}
			return TargetReceiptFileName;
		}
		
		static string MakeIPAFileName(UnrealTargetConfiguration TargetConfiguration, ProjectParams Params, DeploymentContext SC, bool bAllowDistroPrefix, string PlatformName)
		{
			string ExeName = SC.StageExecutables[0];
			if (!SC.IsCodeBasedProject)
			{
				ExeName = ExeName.Replace("UnrealGame", Params.RawProjectPath.GetFileNameWithoutExtension());
			}
			return Path.Combine(Path.GetDirectoryName(Params.RawProjectPath.FullName), "Binaries", PlatformName,
				((bAllowDistroPrefix && Params.Distribution) ? "Distro_" : "") + ExeName + ".ipa");
		}

		public static string GetStagedIPAPath(ProjectParams Params, DeploymentContext SC, string PlatformName)
		{
			UnrealTargetConfiguration TargetConfiguration = SC.StageTargetConfigurations[0];
			string ProjectIPA = MakeIPAFileName(TargetConfiguration, Params, SC, true, PlatformName);
			string StagedIPA = SC.StageDirectory + "\\" + Path.GetFileName(ProjectIPA);

			// verify the .ipa exists
			if (!CommandUtils.FileExists(StagedIPA))
			{
				StagedIPA = ProjectIPA;
				if (!CommandUtils.FileExists(StagedIPA))
				{
					throw new AutomationException("DEPLOY FAILED - {0} was not found", ProjectIPA);
				}
			}

			return StagedIPA;
		}

		public static void GetFilesToArchive(ProjectParams Params, DeploymentContext SC, ILogger Logger, string PlatformName)
		{
			if (SC.StageTargetConfigurations.Count != 1)
			{
				throw new AutomationException("iOS is currently only able to package one target configuration at a time, but StageTargetConfigurations contained {0} configurations", SC.StageTargetConfigurations.Count);
			}
			var TargetConfiguration = SC.StageTargetConfigurations[0];
			var ProjectIPA = MakeIPAFileName(TargetConfiguration, Params, SC, true, PlatformName);

			// verify the .ipa exists
			if (!CommandUtils.FileExists(ProjectIPA))
			{
				throw new AutomationException("ARCHIVE FAILED - {0} was not found", ProjectIPA);
			}

			ConfigHierarchy PlatformGameConfig;
			bool bXCArchive = false;
			if (Params.EngineConfigs.TryGetValue(SC.StageTargetPlatform.PlatformType, out PlatformGameConfig))
			{
				PlatformGameConfig.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bGenerateXCArchive", out bXCArchive);
			}

			if (bXCArchive)
			{
				Logger.LogWarning("Can not produce an XCArchive on windows");
			}
			SC.ArchiveFiles(Path.GetDirectoryName(ProjectIPA), Path.GetFileName(ProjectIPA));
		}
		
		private static void StageStandardLaunchScreenStoryboard(ProjectParams Params, DeploymentContext SC)
		{
			string BuildGraphicsDirectory = Path.GetDirectoryName(Params.RawProjectPath.FullName) + "/Build/IOS/Resources/Graphics/";
			if (File.Exists(BuildGraphicsDirectory + "LaunchScreenIOS.png"))
			{
				InternalUtils.SafeCopyFile(BuildGraphicsDirectory + "LaunchScreenIOS.png", SC.StageDirectory + "/LaunchScreenIOS.png");
			}
		}
		
		private static void StageCustomLaunchScreenStoryboard(ProjectParams Params, DeploymentContext SC, ILogger Logger)
		{
			string InterfaceSBDirectory = Path.GetDirectoryName(Params.RawProjectPath.FullName) + "/Build/IOS/Resources/Interface/";
			if (Directory.Exists(InterfaceSBDirectory + "LaunchScreen.storyboardc"))
			{
				string[] StoryboardFilesToStage = Directory.GetFiles(InterfaceSBDirectory + "LaunchScreen.storyboardc", "*", SearchOption.TopDirectoryOnly);

				if (!CommandUtils.DirectoryExists(SC.StageDirectory + "/LaunchScreen.storyboardc"))
				{
					DirectoryInfo createddir = Directory.CreateDirectory(SC.StageDirectory + "/LaunchScreen.storyboardc");
				}

				foreach (string Filename in StoryboardFilesToStage)
				{
					string workingFileName = Filename;
					while (workingFileName.Contains("/"))
					{
						workingFileName = workingFileName.Substring(workingFileName.IndexOf('/') + 1);
					}
					workingFileName = workingFileName.Substring(workingFileName.IndexOf('/') + 1);

					InternalUtils.SafeCopyFile(Filename, SC.StageDirectory + "/" + workingFileName);
				}

				string[] StoryboardAssetsToStage = Directory.GetFiles(InterfaceSBDirectory + "Assets/", "*", SearchOption.TopDirectoryOnly);

				foreach (string Filename in StoryboardAssetsToStage)
				{
					string workingFileName = Filename;
					while (workingFileName.Contains("/"))
					{
						workingFileName = workingFileName.Substring(workingFileName.IndexOf('/') + 1);
					}
					workingFileName = workingFileName.Substring(workingFileName.IndexOf('/') + 1);

					InternalUtils.SafeCopyFile(Filename, SC.StageDirectory + "/" + workingFileName);
				}
			}
			else
			{
				Logger.LogWarning("Use Custom Launch Screen Storyboard is checked but not compiled storyboard could be found. Have you compiled on Mac first ? Falling back to Standard Storyboard");
				StageStandardLaunchScreenStoryboard(Params, SC);
			}
		}

		private static void StageLaunchScreenStoryboard(ProjectParams Params, DeploymentContext SC, ILogger Logger)
		{
			bool bCustomLaunchscreenStoryboard = false;
			ConfigHierarchy PlatformGameConfig;
			if (Params.EngineConfigs.TryGetValue(SC.StageTargetPlatform.PlatformType, out PlatformGameConfig))
			{
				PlatformGameConfig.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bCustomLaunchscreenStoryboard", out bCustomLaunchscreenStoryboard);
			}

			if (bCustomLaunchscreenStoryboard)
			{
				StageCustomLaunchScreenStoryboard(Params, SC, Logger);
			}
			else
			{
				StageStandardLaunchScreenStoryboard(Params, SC);
			}
		}
		
		private static bool IsBuiltAsFramework(ProjectParams Params, DeploymentContext SC, UnrealTargetPlatform TargetPlatformType)
		{
			UnrealTargetConfiguration Config = SC.StageTargetConfigurations[0];
			string InExecutablePath = CommandUtils.CombinePaths(Path.GetDirectoryName(Params.GetProjectExeForPlatform(TargetPlatformType).ToString()), SC.StageExecutables[0]);
			DirectoryReference InEngineDir = DirectoryReference.Combine(SC.LocalRoot, "Engine");
			DirectoryReference InProjectDirectory = Params.RawProjectPath.Directory;
			bool bIsUEGame = !SC.IsCodeBasedProject;

			FileReference ReceiptFileName = GetTargetReceiptFileName(Config, InExecutablePath, InEngineDir, InProjectDirectory, Params.RawProjectPath, bIsUEGame);
			TargetReceipt Receipt;
			bool bIsReadSuccessful = TargetReceipt.TryRead(ReceiptFileName, out Receipt);

			bool bIsBuiltAsFramework = false;
			if (bIsReadSuccessful)
			{
				bIsBuiltAsFramework = Receipt.HasValueForAdditionalProperty("CompileAsDll", "true");
			}

			return bIsBuiltAsFramework;
		}
		
		private static void WriteEntitlements(ProjectParams Params, DeploymentContext SC, UnrealTargetPlatform PlatTargetPlatformType)
		{
			// game name
			string AppName = SC.IsCodeBasedProject ? SC.StageExecutables[0].Split("-".ToCharArray())[0] : "UnrealGame";

			// mobile provisioning file
			DirectoryReference MobileProvisionDir = AppleExports.GetProvisionDirectory();
			FileReference MobileProvisionFile = null;
		
			if(MobileProvisionDir != null && Params.Provision != null)
			{
				MobileProvisionFile = FileReference.Combine(MobileProvisionDir, Params.Provision);
			}

			// distribution build
			bool bForDistribution = Params.Distribution;

			// intermediate directory
			string IntermediateDir = SC.ProjectRoot + "/Intermediate/" + (PlatTargetPlatformType == UnrealTargetPlatform.IOS ? "IOS" : "TVOS");

			//	entitlements file name
			string OutputFilename = Path.Combine(IntermediateDir, AppName + ".entitlements");

			// ios configuration from the ini file
			ConfigHierarchy PlatformGameConfig;
			if (Params.EngineConfigs.TryGetValue(SC.StageTargetPlatform.PlatformType, out PlatformGameConfig))
			{
				IOSExports.WriteEntitlements(PlatTargetPlatformType, PlatformGameConfig, AppName, MobileProvisionFile, bForDistribution, IntermediateDir);
			}
		}
		
		static void RunIPP(string IPPArguments, ILogger Logger)
		{
			var RunDotnet = CommandUtils.CombinePaths(CommandUtils.CmdEnv.LocalRoot, "Engine/Build/BatchFiles/RunDotnet.bat");
			var IPPExe = CommandUtils.CombinePaths(CommandUtils.CmdEnv.LocalRoot, "Engine/Binaries/DotNET/IOS/IPhonePackager.dll");
			Logger.LogDebug(" Running IPP | IPPExe={IPPExe} | Args {IPPArgs}", IPPExe, IPPArguments);
			CommandUtils.RunAndLog(CommandUtils.CmdEnv, RunDotnet, "\"" + IPPExe + "\" " + IPPArguments);
		}

		public static void Package(IOSPlatform PlatformContext, ProjectParams Params, DeploymentContext SC, int WorkingCL, ILogger Logger)
		{
			Logger.LogInformation("Package {Arg0}", Params.RawProjectPath);

			bool bIsBuiltAsFramework = IsBuiltAsFramework(Params, SC, PlatformContext.TargetPlatformType);

			// ensure the UnrealGame binary exists, if applicable
			string ProjectGameExeFilename = Params.GetProjectExeForPlatform(PlatformContext.TargetPlatformType).ToString();
			string FullExePath = CommandUtils.CombinePaths(Path.GetDirectoryName(ProjectGameExeFilename), SC.StageExecutables[0] + ".stub");
			if (!SC.IsCodeBasedProject && !CommandUtils.FileExists_NoExceptions(FullExePath) && !bIsBuiltAsFramework)
			{
				Logger.LogError("{Text}", "Failed to find game binary " + FullExePath);
				throw new AutomationException(ExitCode.Error_MissingExecutable, "Stage Failed. Could not find binary {0}. You may need to build the Unreal Engine project with your target configuration and platform.", FullExePath);
			}

			if (SC.StageTargetConfigurations.Count != 1)
			{
				throw new AutomationException("iOS is currently only able to package one target configuration at a time, but StageTargetConfigurations contained {0} configurations", SC.StageTargetConfigurations.Count);
			}

			var TargetConfiguration = SC.StageTargetConfigurations[0];

			string MobileProvision;
			string SigningCertificate;
			string TeamUUID;
			bool bAutomaticSigning;
			
			PlatformContext.GetProvisioningData(Params.RawProjectPath, Params.Distribution, out MobileProvision, out SigningCertificate, out TeamUUID, out bAutomaticSigning);

			StageLaunchScreenStoryboard(Params, SC, Logger);

			IOSExports.GenerateAssetCatalog(Params.RawProjectPath, new FileReference(FullExePath), new DirectoryReference(CommandUtils.CombinePaths(Params.BaseStageDirectory, (PlatformContext.TargetPlatformType == UnrealTargetPlatform.IOS ? "IOS" : "TVOS"))), PlatformContext.TargetPlatformType, Log.Logger);

			PlatformContext.bCreatedIPA = false;
			bool bNeedsIPA = false;
			if (Params.IterativeDeploy)
			{
				if (Params.Devices.Count != 1)
				{
					throw new AutomationException("Can only interatively deploy to a single device, but {0} were specified", Params.Devices.Count);
				}

				String NonUFSManifestPath = SC.GetNonUFSDeploymentDeltaPath(Params.DeviceNames[0]);
				// check to determine if we need to update the IPA
				if (File.Exists(NonUFSManifestPath))
				{
					string NonUFSFiles = File.ReadAllText(NonUFSManifestPath);
					string[] Lines = NonUFSFiles.Split('\n');
					bNeedsIPA = Lines.Length > 0 && !string.IsNullOrWhiteSpace(Lines[0]);
				}
			}

			if (String.IsNullOrEmpty(Params.Provision))
			{
				Params.Provision = MobileProvision;
			}
			if (String.IsNullOrEmpty(Params.Certificate))
			{
				Params.Certificate = SigningCertificate;
			}
			if (String.IsNullOrEmpty(Params.Team))
			{
				Params.Team = TeamUUID;
			}

			Params.AutomaticSigning = bAutomaticSigning;

			// Scheme name and configuration for code signing with Xcode project
			string SchemeName = SC.StageTargets[0].Receipt.TargetName;
			string SchemeConfiguration = TargetConfiguration.ToString();

			WriteEntitlements(Params, SC, PlatformContext.TargetPlatformType);

			var ProjectIPA = MakeIPAFileName(TargetConfiguration, Params, SC, Params.Distribution, PlatformContext.PlatformName);
			var ProjectStub = Path.GetFullPath(ProjectGameExeFilename);
			var IPPProjectIPA = "";
			if (ProjectStub.Contains("UnrealGame"))
			{
				IPPProjectIPA = Path.Combine(Path.GetDirectoryName(ProjectIPA), Path.GetFileName(ProjectIPA).Replace(Params.RawProjectPath.GetFileNameWithoutExtension(), "UnrealGame"));
			}

			// package a .ipa from the now staged directory


			Logger.LogDebug("ProjectName={Arg0}", Params.ShortProjectName);
			Logger.LogDebug("ProjectStub={ProjectStub}", ProjectStub);
			Logger.LogDebug("ProjectIPA={ProjectIPA}", ProjectIPA);
			Logger.LogDebug("IPPProjectIPA={IPPProjectIPA}", IPPProjectIPA);

			bool cookonthefly = Params.CookOnTheFly || Params.SkipCookOnTheFly;

			// if we are incremental check to see if we need to even update the IPA
			if (!Params.IterativeDeploy || !File.Exists(ProjectIPA) || bNeedsIPA)
			{
				// delete the .ipa to make sure it was made
				CommandUtils.DeleteFile(ProjectIPA);
				if (IPPProjectIPA.Length > 0)
				{
					CommandUtils.DeleteFile(IPPProjectIPA);
				}

				PlatformContext.bCreatedIPA = true;

				string IPPArguments = "RepackageFromStage \"" + (Params.IsCodeBasedProject ? Params.RawProjectPath.FullName : "Engine") + "\"";
				IPPArguments += " -config " + TargetConfiguration.ToString();
				IPPArguments += " -schemename " + SchemeName + " -schemeconfig \"" + SchemeConfiguration + "\"";

				// targetname will be eg FooClient for a Client Shipping build.
				IPPArguments += " -targetname " + SC.StageExecutables[0].Split("-".ToCharArray())[0];

				if (TargetConfiguration == UnrealTargetConfiguration.Shipping)
				{
					IPPArguments += " -compress=best";
				}

				// Determine if we should sign
				bool bNeedToSign = PlatformContext.GetCodeSignDesirability(Params);

				if (!String.IsNullOrEmpty(Params.BundleName))
				{
					// Have to sign when a bundle name is specified
					bNeedToSign = true;
					IPPArguments += " -bundlename " + Params.BundleName;
				}

				if (bNeedToSign)
				{
					IPPArguments += " -sign";
					if (Params.Distribution)
					{
						IPPArguments += " -distribution";
					}
					if (Params.IsCodeBasedProject)
					{
						IPPArguments += (" -codebased");
					}
				}

				if (IsBuiltAsFramework(Params, SC, PlatformContext.TargetPlatformType))
				{
					IPPArguments += " -buildasframework";
				}

				IPPArguments += (cookonthefly ? " -cookonthefly" : "");

				string CookPlatformName = PlatformContext.GetCookPlatform(Params.DedicatedServer, Params.Client);
				IPPArguments += " -stagedir \"" + CommandUtils.CombinePaths(Params.BaseStageDirectory, CookPlatformName) + "\"";
				IPPArguments += " -project \"" + Params.RawProjectPath + "\"";
				if (Params.IterativeDeploy)
				{
					IPPArguments += " -iterate";
				}
				if (!string.IsNullOrEmpty(Params.Provision))
				{
					IPPArguments += " -provision \"" + Params.Provision + "\"";
				}
				if (!string.IsNullOrEmpty(Params.Certificate))
				{
					IPPArguments += " -certificate \"" + Params.Certificate + "\"";
				}
				if (PlatformContext.PlatformName == "TVOS")
				{
					IPPArguments += " -tvos";
				}

				RunIPP(IPPArguments, Logger);

				if (IPPProjectIPA.Length > 0)
				{
					CommandUtils.CopyFile(IPPProjectIPA, ProjectIPA);
					CommandUtils.DeleteFile(IPPProjectIPA);
				}
			}

			// verify the .ipa exists
			if (!CommandUtils.FileExists(ProjectIPA))
			{
				throw new AutomationException(ExitCode.Error_FailedToCreateIPA, "PACKAGE FAILED - {0} was not created", ProjectIPA);
			}

			if (WorkingCL > 0)
			{
				// Open files for add or edit
				var ExtraFilesToCheckin = new List<string>
				{
					ProjectIPA
				};

				// check in the .ipa along with everything else
				UnrealBuild.AddBuildProductsToChangelist(WorkingCL, ExtraFilesToCheckin);
			}

			//@TODO: This automatically deploys after packaging, useful for testing on PC when iterating on IPP
			//Deploy(Params, SC);

			CommandUtils.PrintRunTime();
		}

	}
}

