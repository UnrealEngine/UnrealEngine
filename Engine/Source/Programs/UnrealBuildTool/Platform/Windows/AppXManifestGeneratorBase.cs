// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Information about an executable in an AppX manifest file
	/// </summary>
	public struct AppXManifestExecutable
	{
		/// Constructor
		public AppXManifestExecutable(UnrealTargetConfiguration inConfiguration, string inExecutablePath, UnrealArch? inArchitecture = null)
		{
			Configuration = inConfiguration;
			ExecutablePath = inExecutablePath;
			Architecture = inArchitecture;
		}

		/// The build configuration
		public UnrealTargetConfiguration Configuration { get; }

		/// The path to the executable - relative or absolute
		public string ExecutablePath { get; }

		/// The executable architecture (optional)
		public UnrealArch? Architecture { get; }
	};

	/// <summary>
	/// Base class for VC appx manifest generation
	/// </summary>
	public abstract class AppXManifestGeneratorBase
	{
#pragma warning disable CA1707 // Identifiers should not contain underscores - public facing API
		/// config section for platform-specific target settings
		protected virtual string IniSection_PlatformTargetSettings => String.Format("/Script/{0}PlatformEditor.{0}TargetSettings", Platform.ToString());

		/// config section for  platform-specific general target settings (i.e. settings with are unrelated to manifest generation)
		protected virtual string? IniSection_GeneralPlatformSettings => null;

		/// config section for general target settings
		protected virtual string IniSection_GeneralProjectSettings => "/Script/EngineSettings.GeneralProjectSettings";
#pragma warning restore CA1707

		/// default subdirectory for build resources
		protected const string BuildResourceSubPath = "Resources";

		/// default subdirectory for engine resources
		protected const string EngineResourceSubPath = "DefaultImages";

		/// Manifest compliance values
		protected const int MaxResourceEntries = 200;

		/// cached engine ini
		protected ConfigHierarchy? EngineIni { get; set; }

		/// cached game ini
		protected ConfigHierarchy? GameIni { get; set; }

		/// AppX package resource generator
		protected UEAppXResources? AppXResources { get; set; }

		/// the default culture to use
		protected string? DefaultAppXCultureId { get; set; }

#pragma warning disable CA2227 // Collection properties should be read only - preserve user-facing API
		/// lookup table for UE's CultureToStage StageId to AppX CultureId
		protected Dictionary<string, string> UEStageIdToAppXCultureId { get; set; } = [];
#pragma warning restore CA2227

		/// the platform to generate the manifest for
		protected UnrealTargetPlatform Platform { get; set; }

		/// project file to use
		protected FileReference? ProjectFile { get; set; }

		/// target name to use
		protected string? TargetName { get; set; }

		/// Logger for output
		protected ILogger Logger { get; }

		/// CustomConfig to use when reading the ini files
		public string CustomConfig { get; set; } = "";

		/// <summary>
		/// Create a manifest generator for the given platform variant.
		/// </summary>
		protected AppXManifestGeneratorBase(UnrealTargetPlatform inPlatform, ILogger inLogger)
		{
			Platform = inPlatform;
			Logger = inLogger;
		}

		/// <summary>
		/// Returns a valid version of the given package version string
		/// </summary>
		protected string? ValidatePackageVersion(string inVersionNumber)
		{
			string workingVersionNumber = Regex.Replace(inVersionNumber, "[^.0-9]", "");
			string completedVersionString = "";
			if (workingVersionNumber != null)
			{
				string[] splitVersionString = workingVersionNumber.Split(['.']);
				int numVersionElements = Math.Min(4, splitVersionString.Length);
				for (int versionElement = 0; versionElement < numVersionElements; versionElement++)
				{
					string quadElement = splitVersionString[versionElement];
					if (quadElement.Length == 0 || !Int32.TryParse(quadElement, out int quadValue))
					{
						completedVersionString += "0";
					}
					else
					{
						if (quadValue < 0)
						{
							quadValue = 0;
						}
						if (quadValue > 65535)
						{
							quadValue = 65535;
						}
						completedVersionString += quadValue;
					}
					if (versionElement < 3)
					{
						completedVersionString += ".";
					}
				}
				for (int versionElement = numVersionElements; versionElement < 4; versionElement++)
				{
					completedVersionString += "0";
					if (versionElement < 3)
					{
						completedVersionString += ".";
					}
				}
			}
			if (completedVersionString == null || completedVersionString.Length <= 0)
			{
				Logger.LogError("Invalid package version {Ver}. Package versions must be in the format #.#.#.# where # is a number 0-65535.", inVersionNumber);
				Logger.LogError("Consider setting [{IniSection}]:PackageVersion to provide a specific value.", IniSection_PlatformTargetSettings);
			}
			return completedVersionString;
		}

		/// <summary>
		/// Returns a valid version of the given application id
		/// </summary>
		protected string? ValidateProjectBaseName(string inApplicationId)
		{
			string returnVal = Regex.Replace(inApplicationId, "[^A-Za-z0-9]", "");
			if (returnVal != null)
			{
				// Remove any leading numbers (must start with a letter)
				returnVal = Regex.Replace(returnVal, "^[0-9]*", "");
			}
			if (returnVal == null || returnVal.Length <= 0)
			{
				Logger.LogError("Invalid application ID {AppId}. Application IDs must only contain letters and numbers. And they must begin with a letter.", inApplicationId);
			}
			return returnVal;
		}

		/// <summary>
		/// Reads an integer from the cached ini files
		/// </summary>
		[return: NotNullIfNotNull(nameof(defaultValue))]
		protected string? ReadIniString(string? key, string section, string? defaultValue = null)
		{
			if (key == null)
			{
				return defaultValue;
			}

			string value;
			if (GameIni!.GetString(section, key, out value) && !String.IsNullOrWhiteSpace(value))
			{
				return value;
			}

			if (EngineIni!.GetString(section, key, out value) && !String.IsNullOrWhiteSpace(value))
			{
				return value;
			}

			return defaultValue;
		}

		/// <summary>
		/// Reads a string from the cached ini files
		/// </summary>
		[return: NotNullIfNotNull(nameof(defaultValue))]
		protected string? GetConfigString(string platformKey, string? genericKey, string? defaultValue = null)
		{
			string? generalPlatformValue = (IniSection_GeneralPlatformSettings != null) ? ReadIniString(platformKey, IniSection_GeneralPlatformSettings) : null;
			string? genericValue = ReadIniString(genericKey, IniSection_GeneralProjectSettings, defaultValue);
			return generalPlatformValue ?? ReadIniString(platformKey, IniSection_PlatformTargetSettings, genericValue);
		}

		/// <summary>
		/// Reads a bool from the cached ini files
		/// </summary>
		protected bool GetConfigBool(string platformKey, string? genericKey, bool defaultValue = false)
		{
			string? generalPlatformValue = (IniSection_GeneralPlatformSettings != null) ? ReadIniString(platformKey, IniSection_GeneralPlatformSettings) : null;
			string? genericValue = ReadIniString(genericKey, IniSection_GeneralProjectSettings, null);
			string? resultStr = generalPlatformValue ?? ReadIniString(platformKey, IniSection_PlatformTargetSettings, genericValue);

			if (resultStr == null)
			{
				return defaultValue;
			}

			resultStr = resultStr.Trim().ToUpperInvariant();

			return resultStr == "TRUE" || resultStr == "1" || resultStr == "YES";
		}

		/// <summary>
		/// Reads a color from the cached ini files
		/// </summary>
		protected string GetConfigColor(string platformConfigKey, string defaultValue)
		{
			string? configValue = GetConfigString(platformConfigKey, null, null);
			if (configValue == null)
			{
				return defaultValue;
			}

			Dictionary<string, string>? pairs;
			int r, g, b;
			if (ConfigHierarchy.TryParse(configValue, out pairs) &&
				Int32.TryParse(pairs["R"], out r) &&
				Int32.TryParse(pairs["G"], out g) &&
				Int32.TryParse(pairs["B"], out b))
			{
				return "#" + r.ToString("X2") + g.ToString("X2") + b.ToString("X2");
			}

			Logger.LogWarning("Failed to parse color config value. Using default.");
			return defaultValue;
		}

		/// <summary>
		/// Create all the localization data. Returns whether there is any per-culture data set up
		/// </summary>
		protected virtual bool BuildLocalizationData()
		{
			bool hasPerCultureResources = false;

			// reset per-culture strings and make sure the default culture entry exists
			AppXResources!.ClearStrings();

			// add all default strings
			if (EngineIni!.GetString(IniSection_PlatformTargetSettings, "CultureStringResources", out string defaultCultureScratchValue) && ConfigHierarchy.TryParse(defaultCultureScratchValue, out Dictionary<string, string>? defaultStrings))
			{
				AppXResources!.AddDefaultStrings(defaultStrings);
			}

			// read StageId overrides
			if (EngineIni!.GetString(IniSection_PlatformTargetSettings, "StageIdOverrides", out string? stageIdOverridesString) &&
				ConfigHierarchy.TryParseAsMap(stageIdOverridesString, out Dictionary<string, string>? stageIdOverrides))
			{
				UEStageIdToAppXCultureId = stageIdOverrides;
				AppXResources!.AddCultures(UEStageIdToAppXCultureId.Values);
			}

			// add per culture strings
			if (EngineIni.GetArray(IniSection_PlatformTargetSettings, "PerCultureResources", out List<string>? perCultureResources))
			{
				hasPerCultureResources = true;

				foreach (string cultureResources in perCultureResources)
				{
					if (!ConfigHierarchy.TryParse(cultureResources, out Dictionary<string, string>? cultureProperties)
						|| !cultureProperties.ContainsKey("CultureStringResources")
						|| !cultureProperties.ContainsKey("StageId"))
					{
						Logger.LogWarning("Invalid per-culture resource value: {Culture}", cultureResources);
						continue;
					}

					string stageId = cultureProperties["StageId"];
					if (String.IsNullOrEmpty(stageId))
					{
						Logger.LogWarning("Missing StageId value: {Culture}", cultureResources);
						continue;
					}

					string cultureId;
					if (UEStageIdToAppXCultureId.TryGetValue(stageId, out string? value))
					{
						cultureId = value;
					}
					else
					{
						cultureId = stageId;
						UEStageIdToAppXCultureId[stageId] = cultureId;
						AppXResources.AddCulture(cultureId);
					}

					// read culture strings
					if (!ConfigHierarchy.TryParse(cultureProperties["CultureStringResources"], out Dictionary<string, string>? cultureStringResources))
					{
						Logger.LogError("Invalid culture string resources: \"{Culture}\". Unable to add resource entry.", cultureResources);
						continue;
					}
					AppXResources!.AddCultureStrings(cultureId, cultureStringResources);
				}
			}

			return hasPerCultureResources;
		}

		/// <summary>
		/// Register the locations where resource binary files can be found
		/// </summary>
		protected virtual void PrepareResourceBinaryPaths()
		{
			if (ProjectFile != null)
			{
				AppXResources!.ProjectBinaryResourceDirectories.Add(DirectoryReference.Combine(ProjectFile.Directory, "Build", Platform.ToString(), BuildResourceSubPath));
				AppXResources!.ProjectBinaryResourceDirectories.Add(DirectoryReference.Combine(ProjectFile.Directory, "Platforms", Platform.ToString(), "Build", BuildResourceSubPath));
			}

			AppXResources!.EngineFallbackBinaryResourceDirectories.Add(DirectoryReference.Combine(Unreal.EngineDirectory, "Build", Platform.ToString(), EngineResourceSubPath));
			AppXResources!.EngineFallbackBinaryResourceDirectories.Add(DirectoryReference.Combine(Unreal.EngineDirectory, "Platforms", Platform.ToString(), "Build", EngineResourceSubPath));
		}

		/// <summary>
		/// Get the resources element
		/// </summary>
		protected XElement GetResources()
		{
			List<string> resourceCulturesList = [.. AppXResources!.GetAllCultureIds()];

			// Move the default culture to the front of the list
			resourceCulturesList.Remove(DefaultAppXCultureId!);
			resourceCulturesList.Insert(0, DefaultAppXCultureId!);

			// Check that we have a valid number of cultures
			if (resourceCulturesList!.Count < 1 || resourceCulturesList.Count >= MaxResourceEntries)
			{
				Logger.LogWarning("Incorrect number of cultures to stage. There must be between 1 and {MaxCultures} cultures selected.", MaxResourceEntries);
			}

			// Create the culture list. This list is unordered except that the default language must be first which we already took care of above.
			IEnumerable<XElement> cultureElements = resourceCulturesList.Select(c =>
				new XElement("Resource", new XAttribute("Language", c)));

			return new XElement("Resources", cultureElements);
		}

		/// <summary>
		/// Get the package identity name string
		/// </summary>
		protected virtual string GetIdentityPackageName()
		{
			// Read the PackageName from config
			string defaultName = (ProjectFile != null) ? ProjectFile.GetFileNameWithoutAnyExtensions() : (TargetName ?? "DefaultUEProject");
			string packageName = Regex.Replace(GetConfigString("PackageName", "ProjectName", defaultName), "[^-.A-Za-z0-9]", "");
			if (String.IsNullOrWhiteSpace(packageName))
			{
				Logger.LogError("Invalid package name {Name}. Package names must only contain letters, numbers, dash, and period and must be at least one character long.", packageName);
				Logger.LogError("Consider using the setting [{IniSection}]:PackageName to provide a specific value.", IniSection_PlatformTargetSettings);
			}

			// If specified in the project settings append the users machine name onto the package name to allow sharing of devkits without stomping of deploys
			bool packageNameUseMachineName;
			if (EngineIni!.GetBool(IniSection_PlatformTargetSettings, "bPackageNameUseMachineName", out packageNameUseMachineName) && packageNameUseMachineName)
			{
				string machineName = Regex.Replace(Unreal.MachineName, "[^-.A-Za-z0-9]", "");
				packageName = packageName + ".NOT.SHIPPABLE." + machineName;
			}

			return packageName;
		}

		/// <summary>
		/// Get the publisher name string
		/// </summary>
		protected virtual string GetIdentityPublisherName()
		{
			string publisherName = GetConfigString("PublisherName", "CompanyDistinguishedName", "CN=NoPublisher");
			return publisherName;
		}

		/// <summary>
		/// Get the package version string
		/// </summary>
		protected virtual string? GetIdentityVersionNumber()
		{
			string? versionNumber = GetConfigString("PackageVersion", "ProjectVersion", "1.0.0.0");
			versionNumber = ValidatePackageVersion(versionNumber);

			// If specified in the project settings attempt to retrieve the current build number and increment the version number by that amount, accounting for overflows
			bool includeEngineVersionInPackageVersion;
			if (EngineIni!.GetBool(IniSection_PlatformTargetSettings, "bIncludeEngineVersionInPackageVersion", out includeEngineVersionInPackageVersion) && includeEngineVersionInPackageVersion)
			{
				versionNumber = IncludeBuildVersionInPackageVersion(versionNumber);
			}

			return versionNumber;
		}

		/// <summary>
		/// Get the package identity element
		/// </summary>
		protected XElement GetIdentity(out string identityName)
		{
			string packageName = GetIdentityPackageName();
			string publisherName = GetIdentityPublisherName();
			string? versionNumber = GetIdentityVersionNumber();

			identityName = packageName;

			return new XElement("Identity",
				new XAttribute("Name", packageName),
				new XAttribute("Publisher", publisherName),
				new XAttribute("Version", versionNumber!));
		}

		/// <summary>
		/// Updates the given package version to include the engine build version, if requested
		/// </summary>
		protected virtual string? IncludeBuildVersionInPackageVersion(string? versionNumber)
		{
			BuildVersion? buildVersionForPackage;
			if (versionNumber != null && BuildVersion.TryRead(BuildVersion.GetDefaultFileName(), out buildVersionForPackage) && buildVersionForPackage.Changelist != 0)
			{
				// Break apart the version number into individual elements
				string[] splitVersionString = versionNumber.Split('.');
				versionNumber = String.Format("{0}.{1}.{2}.{3}",
					splitVersionString[0],
					splitVersionString[1],
					buildVersionForPackage.Changelist / 10000,
					buildVersionForPackage.Changelist % 10000);
			}

			return versionNumber;
		}

		/// <summary>
		/// Get the path to the makepri.exe tool
		/// </summary>
		protected virtual FileReference GetMakePriBinaryPath()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				throw new BuildException("unsupported platform");
			}			
			
			if (!MicrosoftPlatformSDK.TryGetWindowsSdkDir(null, Logger, out VersionNumber? sdkVersion, out DirectoryReference? sdkDir))
			{
				throw new BuildException("Cannot get default Windows Sdk directory");
			}

			FileReference makePriPath = FileReference.Combine(sdkDir, "bin", sdkVersion.ToString(), "x64", "makepri.exe");
			if (!FileReference.Exists(makePriPath))
			{
				throw new BuildException($"{makePriPath} - file not found");
			}

			return makePriPath;
		}

		/// <summary>
		/// Get any additional platform-specific parameters for makepri.exe
		/// </summary>
		protected virtual string GetMakePriExtraCommandLine()
		{
			return "";
		}

		/// <summary>
		/// Return the entire manifest element
		/// </summary>
		protected abstract XElement GetManifest(IEnumerable<AppXManifestExecutable> inExecutables, out string identityName);

		/// <summary>
		/// Perform any platform-specific processing on the manifest before it is saved
		/// </summary>
		protected virtual void ProcessManifest(IEnumerable<AppXManifestExecutable> inExecutables, string manifestName, string manifestTargetPath, string manifestIntermediatePath)
		{
		}

		/// <summary>
		/// Perform any additional initialization once all parameters and configuration are ready
		/// </summary>
		protected virtual void PostConfigurationInit()
		{
		}

		/// <summary>
		/// Create a manifest and return the list of modified files
		/// </summary>
		public List<string>? CreateManifest(string inManifestName, DirectoryReference outputDirectory, string? inTargetName, FileReference? inProjectFile, IEnumerable<AppXManifestExecutable> inExecutables)
		{
			FileUtils.CreateDirectoryTree(outputDirectory);

			DirectoryReference projectRoot = (inProjectFile != null) ? inProjectFile.Directory : Unreal.EngineDirectory;
			DirectoryReference intermediateDirectory = DirectoryReference.Combine(projectRoot, "Intermediate", "Manifest", Platform.ToString());
			FileUtils.ForceDeleteDirectory(intermediateDirectory);
			FileUtils.CreateDirectoryTree(intermediateDirectory);

			TargetName = inTargetName;
			ProjectFile = inProjectFile;
			AppXResources = new(Logger, GetMakePriBinaryPath());
			PrepareResourceBinaryPaths();

			// Load up INI settings. We'll use engine settings to retrieve the manifest configuration, but these may reference
			// values in either game or engine settings, so we'll keep both.
			GameIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game, DirectoryReference.FromFile(inProjectFile), Platform, CustomConfig);
			EngineIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(inProjectFile), Platform, CustomConfig);
			PostConfigurationInit();

			// Load and verify/clean culture list
			List<string>? selectedUECultureIds;
			string defaultUECultureId;
			GameIni.GetArray("/Script/UnrealEd.ProjectPackagingSettings", "CulturesToStage", out selectedUECultureIds);
			GameIni.GetString("/Script/UnrealEd.ProjectPackagingSettings", "DefaultCulture", out defaultUECultureId);
			if (selectedUECultureIds == null || selectedUECultureIds.Count < 1)
			{
				Logger.LogError("At least one culture must be selected to stage.");
				return null;
			}
			selectedUECultureIds = [.. selectedUECultureIds.Distinct()];

			if (defaultUECultureId == null || defaultUECultureId.Length < 1)
			{
				defaultUECultureId = selectedUECultureIds[0];
				Logger.LogWarning("A default culture must be selected to stage. Using {DefaultCulture}.", defaultUECultureId);
			}
			if (!selectedUECultureIds.Contains(defaultUECultureId))
			{
				defaultUECultureId = selectedUECultureIds[0];
				Logger.LogWarning("The default culture must be one of the staged cultures. Using {DefaultCulture}.", defaultUECultureId);
			}

			BuildLocalizationData();

			// generate the list of AppX cultures to stage
			foreach (string ueStageId in selectedUECultureIds)
			{
				if (!UEStageIdToAppXCultureId.TryGetValue(ueStageId, out string? appXCultureId) || String.IsNullOrEmpty(appXCultureId))
				{
					// use the culture directly - no remapping required
					appXCultureId = ueStageId;
					UEStageIdToAppXCultureId[ueStageId] = appXCultureId;
					AppXResources.AddCulture(ueStageId);
				}
			}

			// look up the default AppX culture
			if (!UEStageIdToAppXCultureId.TryGetValue(defaultUECultureId, out string? defaultAppXCultureId) || String.IsNullOrEmpty(defaultAppXCultureId))
			{
				// use the default culture directly - no remapping required
				defaultAppXCultureId = defaultUECultureId;
				UEStageIdToAppXCultureId[defaultUECultureId] = defaultAppXCultureId;
			}
			DefaultAppXCultureId = defaultAppXCultureId;

			// Create the manifest document
			string? identityName = null;
			XDocument manifestXmlDocument = new(GetManifest(inExecutables, out identityName));

			// Export manifest to the intermediate directory and add it to the manifest resources files for copying
			FileReference manifestIntermediateFile = FileReference.Combine(intermediateDirectory, inManifestName);
			FileReference manifestTargetFile = FileReference.Combine(outputDirectory, inManifestName);
			manifestXmlDocument.Save(manifestIntermediateFile.FullName);
			AppXResources.AddFileReference(manifestIntermediateFile, inManifestName);
			ProcessManifest(inExecutables, inManifestName, manifestTargetFile.FullName, manifestIntermediateFile.FullName);

			// Generate the package resource index and copy all resource files to the output
			FileReference manifestTargetPath = FileReference.Combine(outputDirectory, inManifestName);
			List<FileReference> updatedFiles = AppXResources.GenerateAppXResources(outputDirectory, intermediateDirectory, manifestTargetFile, DefaultAppXCultureId, identityName);

			// Clean up and reutrn the list of updated files
			FileUtils.ForceDeleteDirectory(intermediateDirectory);
			return updatedFiles.ConvertAll(x => x.FullName);
		}
	}
}
