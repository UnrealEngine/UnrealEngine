// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// The version format for .uproject files. This rarely changes now; project descriptors should maintain backwards compatibility automatically.
	/// </summary>
	enum ProjectDescriptorVersion
	{
		/// <summary>
		/// Invalid
		/// </summary>
		Invalid = 0,

		/// <summary>
		/// Initial version
		/// </summary>
		Initial = 1,

		/// <summary>
		/// Adding SampleNameHash
		/// </summary>
		NameHash = 2,

		/// <summary>
		/// Unifying plugin/project files (since abandoned, but backwards compatibility maintained)
		/// </summary>
		ProjectPluginUnification = 3,

		/// <summary>
		/// This needs to be the last line, so we can calculate the value of Latest below
		/// </summary>
		LatestPlusOne,

#pragma warning disable CA1069 // Enums should not have duplicate values - having access to Latest is useful
		/// <summary>
		/// The latest plugin descriptor version
		/// </summary>
		Latest = LatestPlusOne - 1
#pragma warning restore CA1069
	}

	/// <summary>
	/// In-memory representation of a .uproject file
	/// </summary>
	public class ProjectDescriptor
	{
		/// <summary>
		/// Descriptor version number.
		/// </summary>
		public int FileVersion { get; set; }

		/// <summary>
		/// The engine to open this project with.
		/// </summary>
		public string? EngineAssociation { get; set; }

		/// <summary>
		/// Category to show under the project browser
		/// </summary>
		public string? Category { get; set; }

		/// <summary>
		/// Description to show in the project browser
		/// </summary>
		public string? Description { get; set; }

		/// <summary>
		/// List of all modules associated with this project
		/// </summary>
		public ModuleDescriptor[]? Modules { get; set; }

		/// <summary>
		/// List of plugins for this project (may be enabled/disabled)
		/// </summary>
		public PluginReferenceDescriptor[]? Plugins { get; set; }

#pragma warning disable CA2227 // Collection properties should be read only - preserve user-facing API
		/// <summary>
		/// Array of additional root directories
		/// </summary>
		public List<DirectoryReference> AdditionalRootDirectories { get; set; } = [];

		/// <summary>
		/// List of additional plugin directories to scan for available plugins
		/// </summary>
		public List<DirectoryReference> AdditionalPluginDirectories { get; set; } = [];
#pragma warning restore CA2227

		/// <summary>
		/// Array of platforms that this project is targeting
		/// </summary>
		public string[]? TargetPlatforms { get; set; }

		/// <summary>
		/// A hash that is used to determine if the project was forked from a sample
		/// </summary>
		public uint EpicSampleNameHash { get; set; }

		/// <summary>
		/// Steps to execute before creating rules assemblies in this project
		/// </summary>
		public CustomBuildSteps? InitSteps { get; set; }

		/// <summary>
		/// Steps to execute before cleaning targets in this project
		/// </summary>
		public CustomBuildSteps? PreCleanSteps { get; set; }

		/// <summary>
		/// Steps to execute after cleaning targets in this project
		/// </summary>
		public CustomBuildSteps? PostCleanSteps { get; set; }

		/// <summary>
		/// Steps to execute before building targets in this project
		/// </summary>
		public CustomBuildSteps? PreBuildSteps { get; set; }

		/// <summary>
		/// Steps to execute after building targets in this project
		/// </summary>
		public CustomBuildSteps? PostBuildSteps { get; set; }

		/// <summary>
		/// Indicates if this project is an Enterprise project
		/// </summary>
		public bool IsEnterpriseProject { get; set; }

		/// <summary>
		/// Indicates that enabled by default engine plugins should not be enabled unless explicitly enabled by the project or target files.
		/// </summary>
		public bool DisableEnginePluginsByDefault { get; set; }

		/// <summary>
		/// Constructor.
		/// </summary>
		public ProjectDescriptor()
		{
			FileVersion = (int)ProjectDescriptorVersion.Latest;
			IsEnterpriseProject = false;
			DisableEnginePluginsByDefault = false;
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="rawObject">Raw JSON object to parse</param>
		/// <param name="baseDir">Base directory for resolving relative paths</param>
		/// <param name="jsonFilePath"></param>
		public ProjectDescriptor(JsonObject rawObject, DirectoryReference baseDir, FileReference jsonFilePath)
		{
			// Read the version
			if (!rawObject.TryGetIntegerField("FileVersion", out int fileVersion))
			{
				if (!rawObject.TryGetIntegerField("ProjectFileVersion", out fileVersion))
				{
					throw new BuildException("Project does not contain a valid FileVersion entry");
				}
			}
			FileVersion = fileVersion;

			// Check it's not newer than the latest version we can parse
			if (FileVersion > (int)PluginDescriptorVersion.Latest)
			{
				throw new BuildException("Project descriptor appears to be in a newer version ({0}) of the file format that we can load (max version: {1}).", FileVersion, (int)ProjectDescriptorVersion.Latest);
			}

			// Read simple fields
			if (rawObject.TryGetStringField("EngineAssociation", out string? engineAssociation))
			{
				EngineAssociation = engineAssociation;
			}
			if (rawObject.TryGetStringField("Category", out string? category))
			{
				Category = category;
			}
			if (rawObject.TryGetStringField("Description", out string? description))
			{
				Description = description;
			}
			if (rawObject.TryGetBoolField("Enterprise", out bool isEnterpriseProject))
			{
				IsEnterpriseProject = isEnterpriseProject;
			}
			if (rawObject.TryGetBoolField("DisableEnginePluginsByDefault", out bool disableEnginePluginsByDefault))
			{
				DisableEnginePluginsByDefault = disableEnginePluginsByDefault;
			}

			// Read the modules
			JsonObject[]? modulesArray;
			if (rawObject.TryGetObjectArrayField("Modules", out modulesArray))
			{
				Modules = Array.ConvertAll(modulesArray, x => ModuleDescriptor.FromJsonObject(x, jsonFilePath));
			}

			// Read the plugins
			JsonObject[]? pluginsArray;
			if (rawObject.TryGetObjectArrayField("Plugins", out pluginsArray))
			{
				Plugins = Array.ConvertAll(pluginsArray, x => PluginReferenceDescriptor.FromJsonObject(x));
			}

			// Read the additional root directories
			string[]? rootDirectoryStrings;
			if (rawObject.TryGetStringArrayField("AdditionalRootDirectories", out rootDirectoryStrings))
			{
				AdditionalRootDirectories.AddRange(rootDirectoryStrings.Select(x => DirectoryReference.Combine(baseDir, x)));
			}

			// Read the additional plugin directories
			string[]? pluginDirectoryStrings;
			if (rawObject.TryGetStringArrayField("AdditionalPluginDirectories", out pluginDirectoryStrings))
			{
				AdditionalPluginDirectories.AddRange(pluginDirectoryStrings.Select(x => DirectoryReference.Combine(baseDir, x)));
			}

			// Read the target platforms
			if (rawObject.TryGetStringArrayField("TargetPlatforms", out string[]? targetPlatforms))
			{
				TargetPlatforms = targetPlatforms;
			}

			// Get the sample name hash
			if (rawObject.TryGetUnsignedIntegerField("EpicSampleNameHash", out uint epicSampleNameHash))
			{
				EpicSampleNameHash = epicSampleNameHash;
			}

			// Read the init, pre/post-clean and pre/post-build steps
			if (CustomBuildSteps.TryRead(rawObject, "InitSteps", out CustomBuildSteps? initSteps))
			{
				InitSteps = initSteps;
			}
			if (CustomBuildSteps.TryRead(rawObject, "PreCleanSteps", out CustomBuildSteps? preCleanSteps))
			{
				PreCleanSteps = preCleanSteps;
			}
			if (CustomBuildSteps.TryRead(rawObject, "PostCleanSteps", out CustomBuildSteps? postCleanSteps))
			{
				PostCleanSteps = postCleanSteps;
			}
			if (CustomBuildSteps.TryRead(rawObject, "PreBuildSteps", out CustomBuildSteps? preBuildSteps))
			{
				PreBuildSteps = preBuildSteps;
			}
			if (CustomBuildSteps.TryRead(rawObject, "PostBuildSteps", out CustomBuildSteps? postBuildSteps))
			{
				PostBuildSteps = postBuildSteps;
			}
		}

		/// <summary>
		/// Creates a plugin descriptor from a file on disk
		/// </summary>
		/// <param name="fileName">The filename to read</param>
		/// <returns>New plugin descriptor</returns>
		public static ProjectDescriptor FromFile(FileReference fileName)
		{
			try
			{
				JsonObject rawObject = JsonObject.Read(fileName);

				ProjectDescriptor descriptor = new(rawObject, fileName.Directory, fileName);
				if (descriptor.Modules != null)
				{
					foreach (ModuleDescriptor module in descriptor.Modules)
					{
						module.Validate(fileName);
					}
				}
				return descriptor;
			}
			catch (JsonException ex)
			{
				throw new JsonException($"{ex.Message} (in {fileName})", fileName.FullName, ex.LineNumber, ex.BytePositionInLine, ex);
			}
			catch (Exception ex)
			{
				throw new Exception($"{ex.Message} (while reading project file {fileName})", ex);
			}
		}

		/// <summary>
		/// Creates a plugin descriptor based on a directory, searching for best uproject
		/// </summary>
		/// <param name="directoryName">The directory to search for a uproject</param>
		/// <returns>New plugin descriptor</returns>
		public static ProjectDescriptor FromDirectory(DirectoryReference directoryName)
		{
			FileReference projectFile = FileReference.Combine(directoryName, directoryName.GetDirectoryName() + ".uproject");
			if (FileReference.Exists(projectFile))
			{
				return ProjectDescriptor.FromFile(projectFile);
			}

			// find any uproject file, in case the name doesn't match
			List<FileReference> foundProjects = [.. DirectoryReference.EnumerateFiles(directoryName, "*.uproject", SearchOption.TopDirectoryOnly)];
			if (foundProjects.Count == 0)
			{
				throw new FileNotFoundException($"Unable to find a .uproject file in {directoryName}");
			}
			if (foundProjects.Count > 1)
			{
				Log.TraceWarningOnce("Found multiple uproject files in {0}, choosing {1}", directoryName, foundProjects[0].GetFileName());
			}
			return ProjectDescriptor.FromFile(foundProjects[0]);
		}

		/// <summary>
		/// If the descriptor has either additional plugin directories or additional root directories
		/// then it is considered to have additional paths.  The additional paths will be relative
		/// to the provided directory.
		/// </summary>
		/// <param name="rootDirectories">The directory set to add the paths too.</param>
		/// <param name="projectDir">The directory which is used to setup the additional paths</param>
		public void AddAdditionalPaths(List<DirectoryReference> rootDirectories, DirectoryReference projectDir)
		{
			rootDirectories.AddRange(AdditionalRootDirectories);
			rootDirectories.AddRange(AdditionalPluginDirectories);
		}

		/// <summary>
		/// Saves the descriptor to disk
		/// </summary>
		/// <param name="fileName">The filename to write to</param>
		public void Save(FileReference fileName)
		{
			using (JsonWriter writer = new(fileName))
			{
				writer.WriteObjectStart();
				Write(writer, fileName.Directory);
				writer.WriteObjectEnd();
			}
		}

		/// <summary>
		/// Writes the plugin descriptor to an existing Json writer
		/// </summary>
		/// <param name="writer">The writer to receive plugin data</param>
		/// <param name="baseDir">Base directory to save paths relative to</param>
		public void Write(JsonWriter writer, DirectoryReference baseDir)
		{
			writer.WriteValue("FileVersion", (int)ProjectDescriptorVersion.Latest);
			writer.WriteValue("EngineAssociation", EngineAssociation);
			writer.WriteValue("Category", Category);
			writer.WriteValue("Description", Description);

			if (DisableEnginePluginsByDefault)
			{
				writer.WriteValue("DisableEnginePluginsByDefault", DisableEnginePluginsByDefault);
			}

			// Write the enterprise flag
			if (IsEnterpriseProject)
			{
				writer.WriteValue("Enterprise", IsEnterpriseProject);
			}

			// Write the module list
			ModuleDescriptor.WriteArray(writer, "Modules", Modules);

			// Write the plugin list
			PluginReferenceDescriptor.WriteArray(writer, "Plugins", Plugins);

			// Write the custom module roots
			if (AdditionalRootDirectories.Count > 0)
			{
				writer.WriteStringArrayField("AdditionalRootDirectories", AdditionalRootDirectories.Select(x => x.MakeRelativeTo(baseDir).Replace(Path.DirectorySeparatorChar, '/')));
			}

			// Write out the additional plugin directories to scan
			if (AdditionalPluginDirectories.Count > 0)
			{
				writer.WriteStringArrayField("AdditionalPluginDirectories", AdditionalPluginDirectories.Select(x => x.MakeRelativeTo(baseDir).Replace(Path.DirectorySeparatorChar, '/')));
			}

			// Write the target platforms
			if (TargetPlatforms != null && TargetPlatforms.Length > 0)
			{
				writer.WriteStringArrayField("TargetPlatforms", TargetPlatforms);
			}

			// If it's a signed sample, write the name hash
			if (EpicSampleNameHash != 0)
			{
				writer.WriteValue("EpicSampleNameHash", (uint)EpicSampleNameHash);
			}

			// Write the custom build steps
			InitSteps?.Write(writer, "InitSteps");
			PreCleanSteps?.Write(writer, "PreCleanSteps");
			PostCleanSteps?.Write(writer, "PostCleanSteps");
			PreBuildSteps?.Write(writer, "PreBuildSteps");
			PostBuildSteps?.Write(writer, "PostBuildSteps");
		}
	}
}
