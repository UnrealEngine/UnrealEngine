// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Text;
using EpicGames.Core;
using Microsoft.Build.Construction;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Base class for platform-specific project generators
	/// </summary>
	abstract class PlatformProjectGenerator
	{
		public const string DefaultPlatformConfigurationType = "Makefile";
		protected readonly ILogger Logger;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="logger">Logger for output</param>
		public PlatformProjectGenerator(ILogger logger)
		{
			Logger = logger;
		}

		/// <summary>
		/// Register the platform with the UEPlatformProjectGenerator class
		/// </summary>
		public abstract IEnumerable<UnrealTargetPlatform> GetPlatforms();

		public virtual void GenerateGameProjectStub(ProjectFileGenerator inGenerator, string inTargetName, string inTargetFilepath, TargetRules inTargetRules,
			List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations)
		{
			// Do nothing
		}

		public virtual void GenerateGameProperties(UnrealTargetConfiguration configuration, StringBuilder vcProjectFileContent, TargetType targetType, DirectoryReference rootDirectory, FileReference targetFilePath)
		{
			// Do nothing
		}

		/// <summary>
		/// Appends the platform-specific properties of a project configuration to a property group. By default, appends the text of <see cref="GenerateGameProperties"/>.
		/// </summary>
		/// <param name="inPlatform">The UnrealTargetPlatform being built</param>
		/// <param name="configuration">The UnrealTargetConfiguration being built</param>
		/// <param name="targetType">The type of target (game or program)</param>
		/// <param name="rootDirectory">The root directory of the target</param>
		/// <param name="targetFilePath">Path to the .target.cs file</param>
		/// <param name="propertyGroup">The property group of the configuration</param>
		public virtual void AppendGameProperties(UnrealTargetPlatform inPlatform, UnrealTargetConfiguration configuration, TargetType targetType, DirectoryReference rootDirectory, FileReference targetFilePath, ProjectPropertyGroupElement propertyGroup)
		{
			StringBuilder text = new();
			GenerateGameProperties(configuration, text, targetType, rootDirectory, targetFilePath);
			MSBuildFile.AppendFragment(propertyGroup, text.ToString(), $"{nameof(GenerateGameProperties)} of {inPlatform}");
		}

		public virtual bool RequiresVSUserFileGeneration()
		{
			return false;
		}

		readonly ConcurrentDictionary<int, bool> _foundVSISupportDict = new();

		public struct VSSettings
		{
			public UnrealTargetPlatform Platform;
			public UnrealTargetConfiguration Configuration = UnrealTargetConfiguration.Development;
			public VCProjectFileFormat ProjectFileFormat = VCProjectFileFormat.Default;
			public UnrealArch? Architecture = null;

			public VSSettings(UnrealTargetPlatform inPlatform, UnrealTargetConfiguration inConfiguration, VCProjectFileFormat inProjectFileFormat, UnrealArch? inArchitecture)
			{
				Platform = inPlatform;
				Configuration = inConfiguration;
				ProjectFileFormat = inProjectFileFormat;
				Architecture = inArchitecture;
			}
		};

		/// <summary>
		/// Checks the local VS install directories to see if the platform is supported.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <returns>bool true if native VisualStudio support (or custom VSI) is available</returns>
		public virtual bool HasVisualStudioSupport(VSSettings inVSSettings)
		{
			int hashResult = 691;
			hashResult *= inVSSettings.Platform.ToString().GetHashCode(StringComparison.Ordinal);
			hashResult *= inVSSettings.Configuration.ToString().GetHashCode(StringComparison.Ordinal);
			hashResult *= inVSSettings.ProjectFileFormat.ToString().GetHashCode(StringComparison.Ordinal);
			hashResult *= inVSSettings.Architecture != null ? inVSSettings.Architecture.ToString()!.GetHashCode(StringComparison.Ordinal) : 1;

			return _foundVSISupportDict.GetOrAdd(hashResult, _ =>
			{
				WindowsCompiler vsCompiler;
				string vcVersion;

				switch (inVSSettings.ProjectFileFormat)
				{
					case VCProjectFileFormat.VisualStudio2022:
						vsCompiler = WindowsCompiler.VisualStudio2022;
						vcVersion = "v170";
						break;
					case VCProjectFileFormat.VisualStudio2026:
						vsCompiler = WindowsCompiler.VisualStudio2026;
						vcVersion = "v180";
						break;
					default:
						// Unknown VS Version
						return false;
				}

				IEnumerable<DirectoryReference>? installDirs = WindowsPlatform.TryGetVSInstallDirs(vsCompiler, Logger);
				if (installDirs != null)
				{
					foreach (DirectoryReference vsInstallDir in installDirs)
					{
						DirectoryReference platformsPath = new(System.IO.Path.Combine(vsInstallDir.FullName, "MSBuild\\Microsoft\\VC\\", vcVersion, "Platforms", GetVisualStudioPlatformName(inVSSettings)));
						if (DirectoryReference.Exists(platformsPath))
						{
							return true;
						}
					}
				}
				return false;
			});
		}

		/// <summary>
		/// Return the VisualStudio platform name for this build platform
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <returns>string    The name of the platform that VisualStudio recognizes</returns>
		public virtual string GetVisualStudioPlatformName(VSSettings inVSSettings)
		{
			// By default, return the platform string
			return inVSSettings.Platform.ToString();
		}

		/// <summary>
		/// Return whether we need a distinct platform name - for cases where there are two targets of the same VS solution platform
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <returns>bool</returns>
		public virtual bool RequiresDistinctVisualStudioConfigurationName(VSSettings inVSSettings)
		{
			return false;
		}

		/// <summary>
		/// Return project configuration settings that must be included before the default props file for all configurations
		/// </summary>
		/// <param name="inPlatform">The UnrealTargetPlatform being built</param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		/// <returns>string    The custom configuration section for the project file; Empty string if it doesn't require one</returns>
		public virtual void GetVisualStudioPreDefaultString(UnrealTargetPlatform inPlatform, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends the project configuration properties that must be included before the default props file for all configurations. By default, appends the text of <see cref="GetVisualStudioPreDefaultString(UnrealTargetPlatform, StringBuilder)"/>.
		/// </summary>
		/// <param name="inPlatform">The UnrealTargetPlatform being built</param>
		/// <param name="propertyGroup">The property group that receives the properties</param>
		public virtual void AppendVisualStudioPreDefaultProperties(UnrealTargetPlatform inPlatform, ProjectPropertyGroupElement propertyGroup)
		{
			StringBuilder text = new();
			GetVisualStudioPreDefaultString(inPlatform, text);
			MSBuildFile.AppendFragment(propertyGroup, text.ToString(), $"{nameof(GetVisualStudioPreDefaultString)} of {inPlatform}");
		}

		/// <summary>
		/// Return project configuration settings that must be included before the default props file
		/// </summary>
		/// <param name="inPlatform">The UnrealTargetPlatform being built</param>
		/// <param name="inConfiguration">The UnrealTargetConfiguration being built</param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		/// <returns>string    The custom configuration section for the project file; Empty string if it doesn't require one</returns>
		public virtual void GetVisualStudioPreDefaultString(UnrealTargetPlatform inPlatform, UnrealTargetConfiguration inConfiguration, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends the project configuration properties that must be included before the default props file. By default, appends the text of <see cref="GetVisualStudioPreDefaultString(UnrealTargetPlatform, UnrealTargetConfiguration, StringBuilder)"/>.
		/// </summary>
		/// <param name="inPlatform">The UnrealTargetPlatform being built</param>
		/// <param name="inConfiguration">The UnrealTargetConfiguration being built</param>
		/// <param name="propertyGroup">The property group that receives the properties</param>
		public virtual void AppendVisualStudioPreDefaultProperties(UnrealTargetPlatform inPlatform, UnrealTargetConfiguration inConfiguration, ProjectPropertyGroupElement propertyGroup)
		{
			StringBuilder text = new();
			GetVisualStudioPreDefaultString(inPlatform, inConfiguration, text);
			MSBuildFile.AppendFragment(propertyGroup, text.ToString(), $"{nameof(GetVisualStudioPreDefaultString)} of {inPlatform}");
		}

		/// <summary>
		/// Return the platform toolset string to write into the project configuration
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		/// <returns>string    The custom configuration section for the project file; Empty string if it doesn't require one</returns>
		public virtual void GetVisualStudioPlatformToolsetString(VSSettings inVSSettings, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends the platform toolset properties of the project configuration. By default, appends the text of <see cref="GetVisualStudioPlatformToolsetString"/>.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="propertyGroup">The property group that receives the properties</param>
		public virtual void AppendVisualStudioPlatformToolsetProperties(VSSettings inVSSettings, ProjectPropertyGroupElement propertyGroup)
		{
			StringBuilder text = new();
			GetVisualStudioPlatformToolsetString(inVSSettings, text);
			MSBuildFile.AppendFragment(propertyGroup, text.ToString(), $"{nameof(GetVisualStudioPlatformToolsetString)} of {inVSSettings.Platform}");
		}

		/// <summary>
		/// Return any custom property group lines
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		/// <returns>string    The custom property import lines for the project file; Empty string if it doesn't require one</returns>
		public virtual void GetAdditionalVisualStudioPropertyGroups(VSSettings inVSSettings, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends any custom property groups to the project file. By default, appends the text of <see cref="GetAdditionalVisualStudioPropertyGroups"/>.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="project">The root element of the project file</param>
		public virtual void AppendAdditionalVisualStudioPropertyGroups(VSSettings inVSSettings, ProjectRootElement project)
		{
			StringBuilder text = new();
			GetAdditionalVisualStudioPropertyGroups(inVSSettings, text);
			MSBuildFile.AppendFragment(project, text.ToString(), $"{nameof(GetAdditionalVisualStudioPropertyGroups)} of {inVSSettings.Platform}");
		}

		/// <summary>
		/// Return any custom property group lines
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <returns>string    The platform configuration type.  Defaults to "Makefile" unless overridden</returns>
		public virtual string GetVisualStudioPlatformConfigurationType(VSSettings inVSSettings)
		{
			return DefaultPlatformConfigurationType;
		}

		/// <summary>
		/// Return any custom paths for VisualStudio this platform requires
		/// This include ReferencePath, LibraryPath, LibraryWPath, IncludePath and ExecutablePath.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="targetType">The type of target (game or program)</param>
		/// <param name="targetRulesPath">Path to the .target.cs file</param>
		/// <param name="projectFilePath"></param>
		/// <param name="nmakeOutputPath"></param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		/// <returns>The custom path lines for the project file; Empty string if it doesn't require one</returns>
		public virtual void GetVisualStudioPathsEntries(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends any custom paths for VisualStudio this platform requires, such as ReferencePath, LibraryPath, LibraryWPath, IncludePath and ExecutablePath. By default, appends the text of <see cref="GetVisualStudioPathsEntries"/>.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="targetType">The type of target (game or program)</param>
		/// <param name="targetRulesPath">Path to the .target.cs file</param>
		/// <param name="projectFilePath">Path to the project file</param>
		/// <param name="nmakeOutputPath">Output path for NMake</param>
		/// <param name="propertyGroup">The property group of the configuration</param>
		public virtual void AppendVisualStudioPathsEntries(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath, ProjectPropertyGroupElement propertyGroup)
		{
			StringBuilder text = new();
			GetVisualStudioPathsEntries(inVSSettings, targetType, targetRulesPath, projectFilePath, nmakeOutputPath, text);
			MSBuildFile.AppendFragment(propertyGroup, text.ToString(), $"{nameof(GetVisualStudioPathsEntries)} of {inVSSettings.Platform}");
		}

		/// <summary>
		/// Return any custom property settings. These will be included in the ImportGroup section
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		/// <returns>string    The custom property import lines for the project file; Empty string if it doesn't require one</returns>
		public virtual void GetVisualStudioImportGroupProperties(VSSettings inVSSettings, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends a PropertySheets import group with any custom property settings to the project file, if the platform has any. By default, appends the text of <see cref="GetVisualStudioImportGroupProperties"/>.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="condition">Value of the Condition attribute of the import group</param>
		/// <param name="project">The root element of the project file</param>
		public virtual void AppendVisualStudioImportGroupProperties(VSSettings inVSSettings, string condition, ProjectRootElement project)
		{
			StringBuilder text = new();
			GetVisualStudioImportGroupProperties(inVSSettings, text);
			if (text.Length != 0)
			{
				ProjectImportGroupElement propertySheets = MSBuildFile.AppendImportGroup(project, "PropertySheets", condition);
				MSBuildFile.AppendFragment(propertySheets, text.ToString(), $"{nameof(GetVisualStudioImportGroupProperties)} of {inVSSettings.Platform}");
			}
		}

		/// <summary>
		/// Return any custom property settings. These will be included right after Global properties to make values available to all other imports.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		/// <returns>string    The custom property import lines for the project file; Empty string if it doesn't require one</returns>
		public virtual void GetVisualStudioGlobalProperties(VSSettings inVSSettings, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends any custom property settings that make values available to all other imports. By default, appends the text of <see cref="GetVisualStudioGlobalProperties"/>.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="project">The root element of the project file</param>
		public virtual void AppendVisualStudioGlobalProperties(VSSettings inVSSettings, ProjectRootElement project)
		{
			StringBuilder text = new();
			GetVisualStudioGlobalProperties(inVSSettings, text);
			MSBuildFile.AppendFragment(project, text.ToString(), $"{nameof(GetVisualStudioGlobalProperties)} of {inVSSettings.Platform}");
		}

		/// <summary>
		/// Return any custom target overrides. These will be included last in the project file so they have the opportunity to override any existing settings.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		/// <returns>string    The custom property import lines for the project file; Empty string if it doesn't require one</returns>
		public virtual void GetVisualStudioTargetOverrides(VSSettings inVSSettings, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends any custom target overrides, which can override existing settings when they come last in the project file. By default, appends the text of <see cref="GetVisualStudioTargetOverrides"/>.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="project">The root element of the project file</param>
		public virtual void AppendVisualStudioTargetOverrides(VSSettings inVSSettings, ProjectRootElement project)
		{
			StringBuilder text = new();
			GetVisualStudioTargetOverrides(inVSSettings, text);
			MSBuildFile.AppendFragment(project, text.ToString(), $"{nameof(GetVisualStudioTargetOverrides)} of {inVSSettings.Platform}");
		}

		/// <summary>
		/// Return any custom layout directory sections
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="inConditionString"></param>
		/// <param name="targetType">The type of target (game or program)</param>
		/// <param name="nmakeOutputPath"></param>
		/// <param name="projectFilePath"></param>
		/// <param name="targetRulesPath"></param>
		/// <returns>string    The custom property import lines for the project file; Empty string if it doesn't require one</returns>
		public virtual string GetVisualStudioLayoutDirSection(VSSettings inVSSettings, string inConditionString, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath)
		{
			return "";
		}

		/// <summary>
		/// Appends any custom layout directory sections to the project file. By default, appends the text of <see cref="GetVisualStudioLayoutDirSection"/>.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="inConditionString">The Condition attribute of the configuration, as text</param>
		/// <param name="targetType">The type of target (game or program)</param>
		/// <param name="targetRulesPath">Path to the .target.cs file</param>
		/// <param name="projectFilePath">Path to the project file</param>
		/// <param name="nmakeOutputPath">Output path for NMake</param>
		/// <param name="project">The root element of the project file</param>
		public virtual void AppendVisualStudioLayoutDirSection(VSSettings inVSSettings, string inConditionString, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath, ProjectRootElement project)
		{
			MSBuildFile.AppendFragment(project, GetVisualStudioLayoutDirSection(inVSSettings, inConditionString, targetType, targetRulesPath, projectFilePath, nmakeOutputPath), $"{nameof(GetVisualStudioLayoutDirSection)} of {inVSSettings.Platform}");
		}

		/// <summary>
		/// Get the output manifest section, if required
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="targetType">The type of the target being built</param>
		/// <param name="targetRulesPath">Path to the .target.cs file</param>
		/// <param name="projectFilePath">Path to the project file</param>
		/// <returns>The output manifest section for the project file; Empty string if it doesn't require one</returns>
		public virtual string GetVisualStudioOutputManifestSection(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath)
		{
			return "";
		}

		/// <summary>
		/// Appends the output manifest section to the project file, if required. By default, appends the text of <see cref="GetVisualStudioOutputManifestSection"/>.
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="targetType">The type of the target being built</param>
		/// <param name="targetRulesPath">Path to the .target.cs file</param>
		/// <param name="projectFilePath">Path to the project file</param>
		/// <param name="project">The root element of the project file</param>
		public virtual void AppendVisualStudioOutputManifestSection(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, ProjectRootElement project)
		{
			MSBuildFile.AppendFragment(project, GetVisualStudioOutputManifestSection(inVSSettings, targetType, targetRulesPath, projectFilePath), $"{nameof(GetVisualStudioOutputManifestSection)} of {inVSSettings.Platform}");
		}

		/// <summary>
		/// Get whether this platform deploys
		/// </summary>
		/// <returns>bool  true if the 'Deploy' option should be enabled</returns>
		public virtual bool GetVisualStudioDeploymentEnabled(VSSettings inVSSettings)
		{
			return false;
		}

		/// <summary>
		/// Additional configuration related to Visual Studio user file (.vcxproj.user). 
		/// </summary>
		public class VisualStudioUserFileSettings
		{
			public IReadOnlySet<string> PropertiesToPatch => _propertiesToPatchContainer;

			public IReadOnlySet<string> PropertiesToPatchOrderButPreserveValue => _propertiesToPatchOrderButPreserveValueContainer;

			/// <summary>
			/// Patch existing .vcxproj.user file based on the new file content and corresponding patching settings, by doing the following:
			/// - Go over every &lt;PropertyGroup&gt; in the new document.
			/// - Finds &lt;PropertyGroup&gt; in the current document with matching "Condition" attribute.
			/// - If no property group is found, appends property group from new document to the end of current document.
			/// - Otherwise, saves values of properties configured with bPreserveExistingValue == true.
			/// - Removes all properties flagged for patching from current document property group.
			/// - Adds all properties required for patching from new document property group as declared in new document order.
			///
			/// This makes possible to override some properties crucial for UE features while keeping rest of user configuration intact.
			/// 
			/// Otherwise, if .vcxproj.user doesn't exist, patching do nothing and instead creates a new file based on new file content.
			/// </summary>
			/// <param name="propertyName">Name of the property to patch.</param>
			/// <param name="preserveExistingValue">If true, the value of the property will be taken from existing user file, but relative order will be taken from newly generated file.</param>
			public void PatchProperty(string propertyName, bool preserveExistingValue = false)
			{
				lock (_propertiesToPatchContainer)
				{
					_propertiesToPatchContainer.Add(propertyName);

					if (preserveExistingValue && !_propertiesToPatchOrderButPreserveValueContainer.Contains(propertyName))
					{
						_propertiesToPatchOrderButPreserveValueContainer.Add(propertyName);
					}
				}
			}

			private readonly HashSet<string> _propertiesToPatchContainer = [];
			private readonly HashSet<string> _propertiesToPatchOrderButPreserveValueContainer = [];
		}

		/// <summary>
		/// Get the text to insert into the user file for the given platform/configuration/target
		/// </summary>
		/// <param name="vcUserFileSettings">Configuration for user file creation/patching/etc.</param>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="inConditionString">The condition string </param>
		/// <param name="inTargetRules">The target rules </param>
		/// <param name="targetRulesPath">The target rules path</param>
		/// <param name="projectFilePath">The project file path</param>
		/// <param name="nmakeOutputPath">Output path for NMake</param>
		/// <param name="projectName">The name of the project</param>
		/// <param name="uprojectPath">Path to the project .uproject file</param>
		/// <param name="foreignUProjectPath">Path to foreign .uproject file, if any</param>
		/// <returns>The string to append to the user file</returns>
		public virtual string GetVisualStudioUserFileStrings(VisualStudioUserFileSettings vcUserFileSettings, VSSettings inVSSettings, string inConditionString, TargetRules inTargetRules, FileReference targetRulesPath, FileReference projectFilePath, FileReference? nmakeOutputPath, string projectName, string uprojectPath, string? foreignUProjectPath)
		{
			return String.Empty;
		}

		/// <summary>
		/// Appends the elements of the user file for the given platform/configuration/target. By default, appends the text of <see cref="GetVisualStudioUserFileStrings"/>.
		/// </summary>
		/// <param name="vcUserFileSettings">Configuration for user file creation/patching/etc.</param>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		/// <param name="inConditionString">The Condition attribute of the configuration, as text</param>
		/// <param name="inTargetRules">The target rules</param>
		/// <param name="targetRulesPath">The target rules path</param>
		/// <param name="projectFilePath">The project file path</param>
		/// <param name="nmakeOutputPath">Output path for NMake</param>
		/// <param name="projectName">The name of the project</param>
		/// <param name="uprojectPath">Path to the project .uproject file</param>
		/// <param name="foreignUProjectPath">Path to foreign .uproject file, if any</param>
		/// <param name="userFile">The root element of the user file</param>
		public virtual void AppendVisualStudioUserFileElements(VisualStudioUserFileSettings vcUserFileSettings, VSSettings inVSSettings, string inConditionString, TargetRules inTargetRules, FileReference targetRulesPath, FileReference projectFilePath, FileReference? nmakeOutputPath, string projectName, string uprojectPath, string? foreignUProjectPath, ProjectRootElement userFile)
		{
			MSBuildFile.AppendFragment(userFile, GetVisualStudioUserFileStrings(vcUserFileSettings, inVSSettings, inConditionString, inTargetRules, targetRulesPath, projectFilePath, nmakeOutputPath, projectName, uprojectPath, foreignUProjectPath), $"{nameof(GetVisualStudioUserFileStrings)} of {inVSSettings.Platform}");
		}

		/// <summary>
		/// For Additional Project Property files that need to be written out.  This is currently used only on Android. 
		/// </summary>
		public virtual void WriteAdditionalPropFile()
		{
		}

		/// <summary>
		/// For additional Project files (ex. *PROJECTNAME*-AndroidRun.androidproj.user) that needs to be written out.  This is currently used only on Android. 
		/// </summary>
		/// <param name="projectFile">Project file this will be related to</param>
		public virtual void WriteAdditionalProjUserFile(ProjectFile projectFile)
		{
		}

		/// <summary>
		/// For additional Project files (ex. *PROJECTNAME*-AndroidRun.androidproj) that needs to be written out.  This is currently used only on Android. 
		/// </summary>
		/// <param name="projectFile">Project file this will be related to</param>
		/// <returns>Project file written out, Solution folder it should be put in</returns>
		public virtual Tuple<ProjectFile, string>? WriteAdditionalProjFile(ProjectFile projectFile)
		{
			return null;
		}

		/// <summary>
		/// Gets the text to insert into the UnrealVS configuration file
		/// </summary>
		public virtual void GetUnrealVSConfigurationEntries(StringBuilder unrealVSContent)
		{
		}

		/// <summary>
		/// Gets the text to insert into the Project files as additional build arguments for given platform/configuration
		/// </summary>
		/// <param name="inVSSettings">The ProjectFileSettings that contains the project platform/configuration/etc info being built</param>
		public virtual string GetExtraBuildArguments(VSSettings inVSSettings)
		{
			return "";
		}

		/// <summary>
		/// Indicates whether this generator will be emitting additional build targets.
		/// Functionally, it's fine to return true and not return any additional text in GetVisualStudioTargetsString, but doing
		/// so may incur additional cost of preparing data for generation.
		/// </summary>
		/// <param name="inPlatform">The platform being added</param>
		/// <returns>True if Targets will be generate, false otherwise. If true is returned, GetVisualStudioTargetsString will be called next.</returns>
		/// <seealso cref="GetVisualStudioTargetsString"/>
		public virtual bool HasVisualStudioTargets(UnrealTargetPlatform inPlatform)
		{
			return false;
		}

		/// <summary>
		/// Get the text to insert into the Project files as additional build targets for the given platform.
		/// </summary>
		/// <param name="inPlatform">The platform being added</param>
		/// <param name="inPlatformConfigurations">List of build configurations for the platform</param>
		/// <param name="projectFileBuilder">String builder for the project file</param>
		public virtual void GetVisualStudioTargetsString(UnrealTargetPlatform inPlatform, List<ProjectBuildConfiguration> inPlatformConfigurations, StringBuilder projectFileBuilder)
		{
		}

		/// <summary>
		/// Appends any additional build targets for the given platform to the project file. By default, appends the text of <see cref="GetVisualStudioTargetsString"/>.
		/// </summary>
		/// <param name="inPlatform">The platform being added</param>
		/// <param name="inPlatformConfigurations">List of build configurations for the platform</param>
		/// <param name="project">The root element of the project file</param>
		public virtual void AppendVisualStudioTargets(UnrealTargetPlatform inPlatform, List<ProjectBuildConfiguration> inPlatformConfigurations, ProjectRootElement project)
		{
			StringBuilder text = new();
			GetVisualStudioTargetsString(inPlatform, inPlatformConfigurations, text);
			MSBuildFile.AppendFragment(project, text.ToString(), $"{nameof(GetVisualStudioTargetsString)} of {inPlatform}");
		}

		/// <summary>
		/// Get include paths to system headers (STL, SDK, ...) needed for coding assistance features in IDE
		/// </summary>
		/// <param name="inTarget">Target for which include paths shall be returned</param>
		/// <returns>The list of include paths</returns>
		public virtual IList<string> GetSystemIncludePaths(UEBuildTarget inTarget)
		{
			return [];
		}

		/// <summary>
		/// Gets the include paths of the system headers (STL, SDK, ...) for coding assistance in an IDE. By default, returns the paths of <see cref="GetSystemIncludePaths"/>.
		/// </summary>
		/// <param name="inTarget">Target for which include paths shall be returned</param>
		/// <returns>The include paths in search order</returns>
		public virtual IReadOnlyList<string> GetSystemIncludeSearchPaths(UEBuildTarget inTarget)
		{
			return [.. GetSystemIncludePaths(inTarget)];
		}
	}
}
