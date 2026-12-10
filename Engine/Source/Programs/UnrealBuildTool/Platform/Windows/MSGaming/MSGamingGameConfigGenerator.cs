// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Xml.Linq;
using UnrealBuildBase;
using static UnrealBuildTool.MSGamingExports;

namespace UnrealBuildTool.GDK
{
	internal partial struct GDKGameConfigGeneratorFactory
	{
#pragma warning disable CA1823 // Avoid unused private fields - instantiation is side-effectful, preferable to a static ctor
#pragma warning disable IDE0052
		private static readonly Type s_msGamingGen = RegisterGenerator(UnrealTargetPlatform.Win64, typeof(MSGamingGameConfigGenerator));
#pragma warning restore CA1823
#pragma warning restore IDE0052
	}

	class MSGamingGameConfigGenerator : GDKGameConfigGenerator
	{
		protected override string TargetDeviceFamily => "PC";
		protected override string DefaultArchitecture => "x64";
		protected override string IniSection_PlatformTargetSettings => "/Script/MSGamingSupport.MSGamingSettings";
		protected override string? IniSection_GeneralPlatformSettings => "/Script/WindowsTargetPlatform.WindowsTargetSettings"; // for querying DefaultGraphicsRHI etc.

		protected virtual string IniPlatformName => "Windows";

		/// <summary>
		/// Create a manifest generator for Win64 using MS Gaming Runtime and MS Game Store
		/// </summary>
		public MSGamingGameConfigGenerator(ILogger inLogger)
			: base(UnrealTargetPlatform.Win64, inLogger)
		{
		}

		/// <summary>
		/// Create a manifest generator for other platforms
		/// </summary>
		internal MSGamingGameConfigGenerator(UnrealTargetPlatform inPlatform, ILogger inLogger)
			: base(inPlatform, inLogger)
		{
		}

		/// <summary>
		/// Register the locations where resource binary files can be found
		/// </summary>
		protected override void PrepareResourceBinaryPaths()
		{
			base.PrepareResourceBinaryPaths();

			// check for DLC plugin images first, in the <plugin>/Build/<platform>/MSGaming/Resources/ folder (and Platform extension equivalent)
			if (DLCFile != null)
			{
				AppXResources!.ProjectBinaryResourceDirectories.Add(DirectoryReference.Combine(DLCFile.Directory, "Build", IniPlatformName, "MSGaming", BuildResourceSubPath));
				AppXResources!.ProjectBinaryResourceDirectories.Add(DirectoryReference.Combine(DLCFile.Directory, "Platforms", IniPlatformName, "Build", "MSGaming", BuildResourceSubPath));
			}

			// check for DLC package images next, in <project>/Build/<platform>/MSGaming/<dlc>/Resources/ folder (and Platform extension equivalent)
			if (DLCPackage != null && ProjectFile != null)
			{
				AppXResources!.ProjectBinaryResourceDirectories.Add(DirectoryReference.Combine(ProjectFile.Directory, "Build", IniPlatformName, "MSGaming", DLCPackage, BuildResourceSubPath));
				AppXResources!.ProjectBinaryResourceDirectories.Add(DirectoryReference.Combine(ProjectFile.Directory, "Platforms", IniPlatformName, "Build", "MSGaming", DLCPackage, BuildResourceSubPath));
			}

			// allow projects to keep their resources in an MSGaming subfolder to help with project organization
			if (ProjectFile != null)
			{
				AppXResources!.ProjectBinaryResourceDirectories.Add(DirectoryReference.Combine(ProjectFile.Directory, "Build", IniPlatformName, "MSGaming", BuildResourceSubPath));
				AppXResources!.ProjectBinaryResourceDirectories.Add(DirectoryReference.Combine(ProjectFile.Directory, "Platforms", IniPlatformName, "Build", "MSGaming", BuildResourceSubPath));
			}

			// default images are stored under MSGamingSupport plugin folder
			DirectoryReference msGamingSupportResourcePath = DirectoryReference.Combine(Unreal.EngineDirectory, "Build", EngineResourceSubPath);
			PluginInfo? msGamingSupportPlugin = Plugins.GetPlugin("MSGamingSupport");
			if (msGamingSupportPlugin != null)
			{
				msGamingSupportResourcePath = DirectoryReference.Combine( msGamingSupportPlugin.File.Directory, "Build", EngineResourceSubPath);
			}
			AppXResources!.EngineFallbackBinaryResourceDirectories.Add(msGamingSupportResourcePath);

			// fallback path because Program targets do not load plugins
			AppXResources!.EngineFallbackBinaryResourceDirectories.Add(DirectoryReference.Combine(Unreal.EngineDirectory, @"Plugins\Runtime\Windows\MSGamingSupport\Build\DefaultImages"));
		}

		protected override XElement GetGame(IEnumerable<AppXManifestExecutable> inExecutables, out string identityName)
		{
			XElement game = base.GetGame(inExecutables, out identityName);

			game.Add(GetDesktopRegistration());

			if (!IsDLC)
			{
				if (EngineIni!.GetBool(IniSection_PlatformTargetSettings, "bMSAFullTrust", out bool msaFullTrust) && msaFullTrust)
				{
					game.Add(new XElement(XName.Get("MSAFullTrust"), "true"));
				}
			}

			return game;
		}

		private XElement GetDesktopRegistration()
		{
			XElement desktopRegistration = new(XName.Get("DesktopRegistration"),
				new XElement(XName.Get("ProcessorArchitecture"), DefaultArchitecture)
				);

			if (!IsDLC)
			{
				int manifestVersion = GetManifestVersion();

				desktopRegistration.Add(
					new XElement(XName.Get("MultiplayerProtocol"), "true"),
					GetDependencyList(),
					GetCustomInstallActions(),
					GetWindowsOSVersion()
					);

				// Note: Manifest Version 0 has been deprecated as of October 2023 GDK and is not supported,
				// but keeping this here in case Manifest version is overridden.  
				if (manifestVersion == 0) // ModFolder is deprecated in Manifest Version 1
				{
					if (EngineIni!.GetBool(IniSection_PlatformTargetSettings, "bUseModFolder", out bool useModFolder) && useModFolder)
					{
						if (EngineIni.GetString(IniSection_PlatformTargetSettings, "ModFolder", out string modFolder) && !String.IsNullOrEmpty(modFolder))
						{
							desktopRegistration.Add(new XElement(XName.Get("ModFolder"),
								new XAttribute(XName.Get("Name"), modFolder)
								)
							);
						}
					}
				}
			}
			else
			{
				string mainPackageIdentityName = GetMainPackageIdentityPackageName();

				desktopRegistration.Add(new XElement(XName.Get("MainPackageDependency"),
					new XAttribute(XName.Get("Name"), mainPackageIdentityName)
					)
				);
			}

			return desktopRegistration;
		}

		private XElement? GetDependencyList()
		{
			XElement dependencyList = new(XName.Get("DependencyList"));

			if (NoBootstrapExe)
			{
				// Without a bootstrapper, need Windows to install VC runtime libraries during package install
				// this will cause VC DLL loads to be redirected from %System32% to %ProgramFiles%\WindowsApps\Microsoft.VCLibs.140.00.UWPDesktop_14.0.32530.0_x64__8wekyb3d8bbwe
				dependencyList.Add(new XElement(XName.Get("KnownDependency"), new XAttribute(XName.Get("Name"), "VC14")));
			}

			bool needsDX11 = (GetConfigString("DefaultGraphicsRHI", null) == "DefaultGraphicsRHI_DX11") ||
							  (GetConfigBool("bAlwaysIncludeDX11Dependency", null));
			if (needsDX11)
			{
				// this will cause DX DLL loads to be redirected from %System32% to %ProgramFiles%\WindowsApps\Microsoft.DirectXRuntime_9.29.1974.0_x64__8wekyb3d8bbwe
				Log.TraceInformationOnce("Adding KnownDependency on DX11 redist in MicrosoftGame.config");
				dependencyList.Add(new XElement(XName.Get("KnownDependency"), new XAttribute(XName.Get("Name"), "DX11")));
			}

			return dependencyList.HasElements ? dependencyList : null;
		}

		private XElement? GetCustomInstallActions()
		{
			IEnumerable<CustomInstallAction> customInstallActions = CustomInstallAction.GetFromConfig(EngineIni!, IniSection_PlatformTargetSettings);
			if (!customInstallActions.Any())
			{
				return null;
			}

			string targetRoot = CustomInstallAction.GetTargetRootFolder(EngineIni!, IniSection_PlatformTargetSettings);

			List<XElement> installActionList = [];
			List<XElement> repairActionList = [];
			List<XElement> uninstallActionList = [];
			foreach (CustomInstallAction action in customInstallActions)
			{
				foreach (KeyValuePair<CustomInstallActionType, CustomInstallAction.InstallCommand> command in action.Commands)
				{
					List<XAttribute> attribs =
					[
						new("File",      Path.Combine( action.TargetFolder, command.Value.Command.MakeRelativeTo(action.SourceFolder))),
						new("Name",      action.Name),
					];
					if (!String.IsNullOrEmpty(command.Value.Arguments))
					{
						attribs.Add(new("Arguments", command.Value.Arguments));
					}
					switch (command.Key)
					{
						case CustomInstallActionType.Install: installActionList.Add(new XElement("InstallAction", attribs)); break;
						case CustomInstallActionType.Repair: repairActionList.Add(new XElement("RepairAction", attribs)); break;
						case CustomInstallActionType.Uninstall: uninstallActionList.Add(new XElement("UninstallAction", attribs)); break;
					}
				}
			}

			XElement customInstallActionsElement = new("CustomInstallActions",
				new XElement("Folder", new XText(targetRoot)),
				installActionList.Count != 0 ? new XElement("InstallActionList", installActionList) : null,
				repairActionList.Count != 0 ? new XElement("RepairActionList", repairActionList) : null,
				uninstallActionList.Count != 0 ? new XElement("UninstallActionList", uninstallActionList) : null
			);
			return customInstallActionsElement;
		}

		private XElement? GetWindowsOSVersion()
		{
			EngineIni!.GetString(IniSection_PlatformTargetSettings, "RequiredMinimumWindowsVersion", out string requiredMinVersion);
			EngineIni!.GetString(IniSection_PlatformTargetSettings, "SuggestedMinimumWindowsVersion", out string suggestedMinVersion);
			EngineIni!.GetString(IniSection_PlatformTargetSettings, "RecommendedWindowsVersion", out string recommendedVersion);

			XElement windowsOsVersion = new(XName.Get("WindowsOsVersion"));

			if (!String.IsNullOrWhiteSpace(requiredMinVersion))
			{
				windowsOsVersion.SetAttributeValue("RequiredMinimum", requiredMinVersion);
			}

			if (!String.IsNullOrWhiteSpace(suggestedMinVersion))
			{
				windowsOsVersion.SetAttributeValue("SuggestedMinimum", suggestedMinVersion);
			}

			if (!String.IsNullOrWhiteSpace(recommendedVersion))
			{
				windowsOsVersion.SetAttributeValue("Recommended", recommendedVersion);
			}

			// The <WindowsOsVersion> element is optional. If none of the values were configured, omit it.
			return windowsOsVersion.HasAttributes ? windowsOsVersion : null;
		}

		protected override string? IncludeBuildVersionInPackageVersion(string? versionNumber)
		{
			// GDK on Windows reserves the lowest version element (Revision) for internal use so package versioning needs to be a little different

			if (versionNumber != null && BuildVersion.TryRead(BuildVersion.GetDefaultFileName(), out BuildVersion? buildVersionForPackage) && buildVersionForPackage.Changelist != 0)
			{
				// Break apart the version number into individual elements
				string[] splitVersionString = versionNumber.Split('.');
				versionNumber = String.Format("{0}.{1}.{2}.{3}",
					splitVersionString[0],
					buildVersionForPackage.Changelist / 10000,
					buildVersionForPackage.Changelist % 10000,
					0); //must be zero
			}

			return versionNumber;
		}
	}
}
