// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Text.Json.Serialization;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Stores the version (or a unique build ID) for the modules for a target in a certain folder.
	/// 
	/// This allows the runtime to identify which modules are used for which files, and which version they're at. This prevents stale binaries from being
	/// loaded by the runtime when making a local unversioned build, and allows faster incremental builds than compiling the build changelist into every 
	/// module when making versioned builds.
	/// </summary>
	[Serializable]
	public class ModuleManifest
	{
		/// <summary>
		/// Unique build id for the modules described in the manifest.
		/// </summary>
		public required string BuildId { get; set; }

		/// <summary>
		/// Compiler used to build these modules. Null on non-Microsoft platforms, or for manifests written before this field existed.
		/// </summary>
		public WindowsCompiler? Compiler { get; set; }

		/// <summary>
		/// Version of the compiler used to build these modules. Null on non-Microsoft platforms, or for manifests written before this field existed.
		/// </summary>
		public VersionNumber? CompilerVersion { get; set; }

#pragma warning disable CA2227 // Collection properties should be read only - preserve user-facing API
		/// <summary>
		/// Map of module name to file name.
		/// </summary>
		public Dictionary<string, string> ModuleNameToFileName { get; set; } = [];

		/// <summary>
		/// Map of dependencies for each merged library.
		/// </summary>
		public Dictionary<string, HashSet<string>> LibraryDependencies { get; set; } = [];

		/// <summary>
		/// A hash of each listed module's source files, for modules selected by TargetRules.bWriteModuleSourceHashes and
		/// TargetRules.ModuleSourceHashTargets
		/// </summary>
		public Dictionary<string, IoHash> ModuleSourceHashes { get; set; } = [];
#pragma warning restore CA2227

		/// <summary>
		/// Constructs the module map with the given changelist
		/// </summary>
		/// <param name="inBuildId">The unique build id</param>
		[SetsRequiredMembers]
		public ModuleManifest(string inBuildId)
		{
			BuildId = inBuildId;
		}

		[JsonConstructor]
		private ModuleManifest()
		{
		}

		/// <summary>
		/// Merge another manifest into this one
		/// </summary>
		/// <param name="other">The manifest to merge in</param>
		public void Include(ModuleManifest other)
		{
			foreach (KeyValuePair<string, string> pair in other.ModuleNameToFileName)
			{
				if (!ModuleNameToFileName.ContainsKey(pair.Key))
				{
					ModuleNameToFileName.Add(pair.Key, pair.Value);
					if (other.ModuleSourceHashes.TryGetValue(pair.Key, out IoHash sourceHash))
					{
						ModuleSourceHashes[pair.Key] = sourceHash;
					}
				}
			}
		}

		/// <summary>
		/// Gets the standard path for an manifest
		/// </summary>
		/// <param name="appName">The modular app name being built</param>
		/// <param name="configuration">The target configuration</param>
		/// <param name="platform">The target platform</param>
		/// <param name="buildArchitectures">The architecture of the target platform</param>
		/// <param name="isGameDirectory"></param>
		/// <returns>Filename for the app receipt</returns>
		public static string GetStandardFileName(string appName, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, UnrealArchitectures buildArchitectures, bool isGameDirectory)
		{
			string baseName = appName;
			if (configuration != UnrealTargetConfiguration.Development && !(configuration == UnrealTargetConfiguration.DebugGame && !isGameDirectory))
			{
				baseName += String.Format("-{0}-{1}", platform.ToString(), configuration.ToString());
			}
			if (UnrealArchitectureConfig.ForPlatform(platform).RequiresArchitectureFilenames(buildArchitectures))
			{
				baseName += buildArchitectures.ToString();
			}
			return String.Format("{0}.modules", baseName);
		}

		/// <summary>
		/// Read an app receipt from disk
		/// </summary>
		/// <param name="fileName">Filename to read from</param>
		/// <returns>The receipt that was read</returns>
		public static ModuleManifest Read(FileReference fileName)
		{
			JsonObject jsonObject = JsonObject.Read(fileName);

			ModuleManifest receipt = new(jsonObject.GetStringField("BuildId"));

			if (jsonObject.TryGetStringField("Compiler", out string? compilerName) && Enum.TryParse(compilerName, out WindowsCompiler compiler) && Enum.IsDefined(compiler))
			{
				receipt.Compiler = compiler;
			}

			if (jsonObject.TryGetStringField("CompilerVersion", out string? compilerVersionName) && VersionNumber.TryParse(compilerVersionName, out VersionNumber? compilerVersion))
			{
				receipt.CompilerVersion = compilerVersion;
			}

			JsonObject modules = jsonObject.GetObjectField("Modules");
			foreach (string moduleName in modules.KeyNames)
			{
				receipt.ModuleNameToFileName.Add(moduleName, modules.GetStringField(moduleName));
			}

			if (jsonObject.TryGetObjectField("ModuleSourceHashes", out JsonObject? moduleSourceHashes))
			{
				foreach (string moduleName in moduleSourceHashes.KeyNames)
				{
					// A malformed entry only loses that module's hash, rather than the module list the rest of the manifest provides
					if (moduleSourceHashes.TryGetStringField(moduleName, out string? sourceHashString) && IoHash.TryParse(sourceHashString, out IoHash sourceHash))
					{
						receipt.ModuleSourceHashes.Add(moduleName, sourceHash);
					}
				}
			}
			return receipt;
		}

		/// <summary>
		/// Tries to read a receipt from disk.
		/// </summary>
		/// <param name="fileName">The filename that was read</param>
		/// <param name="result">If successful, the receipt that was read. Null otherwise.</param>
		/// <returns>True if the file was read succesfully.</returns>
		public static bool TryRead(FileReference fileName, [NotNullWhen(true)] out ModuleManifest? result)
		{
			if (!FileReference.Exists(fileName))
			{
				result = null;
				return false;
			}
			try
			{
				result = Read(fileName);
				return true;
			}
			catch (Exception)
			{
				result = null;
				return false;
			}
		}

		/// <summary>
		/// Write the receipt to disk.
		/// </summary>
		/// <param name="fileName">The file to write to</param>
		public void Write(FileReference fileName)
		{
			DirectoryReference.CreateDirectory(fileName.Directory);
			using (StreamWriter writer = new(fileName.FullName))
			{
				Write(writer);
			}
		}

		/// <summary>
		/// Write the receipt to disk.
		/// </summary>
		/// <param name="writer">The writer to output to</param>
		public void Write(TextWriter writer)
		{
			using (JsonWriter outputWriter = new(writer, true))
			{
				outputWriter.WriteObjectStart();
				outputWriter.WriteValue("BuildId", BuildId);

				if (Compiler != null)
				{
					outputWriter.WriteValue("Compiler", Compiler.ToString());
				}

				if (CompilerVersion != null)
				{
					outputWriter.WriteValue("CompilerVersion", CompilerVersion.ToString());
				}

				outputWriter.WriteObjectStart("Modules");
				foreach (KeyValuePair<string, string> moduleNameToFileNamePair in ModuleNameToFileName.OrderBy(x => x.Key))
				{
					outputWriter.WriteValue(moduleNameToFileNamePair.Key, moduleNameToFileNamePair.Value);
				}
				outputWriter.WriteObjectEnd();

				if (LibraryDependencies.Count != 0)
				{
					outputWriter.WriteObjectStart("LibraryDependencies");
					foreach (KeyValuePair<string, HashSet<string>> libraryNameToDependenciesPair in LibraryDependencies.Where(x => x.Value.Count != 0).OrderBy(x => x.Key))
					{
						outputWriter.WriteArrayStart(libraryNameToDependenciesPair.Key);
						foreach (string dependencyName in libraryNameToDependenciesPair.Value)
						{
							outputWriter.WriteValue(dependencyName);
						}
						outputWriter.WriteArrayEnd();
					}
					outputWriter.WriteObjectEnd();
				}

				if (ModuleSourceHashes.Count != 0)
				{
					outputWriter.WriteObjectStart("ModuleSourceHashes");
					foreach (KeyValuePair<string, IoHash> moduleSourceHash in ModuleSourceHashes.OrderBy(x => x.Key, StringComparer.Ordinal))
					{
						outputWriter.WriteValue(moduleSourceHash.Key, moduleSourceHash.Value.ToString());
					}
					outputWriter.WriteObjectEnd();
				}

				outputWriter.WriteObjectEnd();
			}
		}
	}
}
