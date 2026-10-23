// Copyright Epic Games, Inc. All Rights Reserved.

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
		public required string BuildId;

		/// <summary>
		/// Compiler used to build these modules. Null on non-Microsoft platforms, or for manifests written before this field existed.
		/// </summary>
		public WindowsCompiler? Compiler;

		/// <summary>
		/// Version of the compiler used to build these modules. Null on non-Microsoft platforms, or for manifests written before this field existed.
		/// </summary>
		public VersionNumber? CompilerVersion;

		/// <summary>
		/// Map of module name to file name.
		/// </summary>
		public Dictionary<string, string> ModuleNameToFileName = [];

		/// <summary>
		/// Map of dependencies for each merged library.
		/// </summary>
		public Dictionary<string, HashSet<string>> LibraryDependencies = [];

		/// <summary>
		/// Constructs the module map with the given changelist
		/// </summary>
		/// <param name="InBuildId">The unique build id</param>
		[SetsRequiredMembers]
		public ModuleManifest(string InBuildId)
		{
			BuildId = InBuildId;
		}

		[JsonConstructor]
		private ModuleManifest()
		{
		}

		/// <summary>
		/// Merge another manifest into this one
		/// </summary>
		/// <param name="Other">The manifest to merge in</param>
		public void Include(ModuleManifest Other)
		{
			foreach (KeyValuePair<string, string> pair in Other.ModuleNameToFileName)
			{
				if (!ModuleNameToFileName.ContainsKey(pair.Key))
				{
					ModuleNameToFileName.Add(pair.Key, pair.Value);
				}
			}
		}

		/// <summary>
		/// Gets the standard path for an manifest
		/// </summary>
		/// <param name="AppName">The modular app name being built</param>
		/// <param name="Configuration">The target configuration</param>
		/// <param name="Platform">The target platform</param>
		/// <param name="BuildArchitectures">The architecture of the target platform</param>
		/// <param name="bIsGameDirectory"></param>
		/// <returns>Filename for the app receipt</returns>
		public static string GetStandardFileName(string AppName, UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, UnrealArchitectures BuildArchitectures, bool bIsGameDirectory)
		{
			string baseName = AppName;
			if (Configuration != UnrealTargetConfiguration.Development && !(Configuration == UnrealTargetConfiguration.DebugGame && !bIsGameDirectory))
			{
				baseName += String.Format("-{0}-{1}", Platform.ToString(), Configuration.ToString());
			}
			if (UnrealArchitectureConfig.ForPlatform(Platform).RequiresArchitectureFilenames(BuildArchitectures))
			{
				baseName += BuildArchitectures.ToString();
			}
			return String.Format("{0}.modules", baseName);
		}

		/// <summary>
		/// Read an app receipt from disk
		/// </summary>
		/// <param name="FileName">Filename to read from</param>
		/// <returns>The receipt that was read</returns>
		public static ModuleManifest Read(FileReference FileName)
		{
			JsonObject jsonObject = JsonObject.Read(FileName);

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
			return receipt;
		}

		/// <summary>
		/// Tries to read a receipt from disk.
		/// </summary>
		/// <param name="FileName">The filename that was read</param>
		/// <param name="Result">If successful, the receipt that was read. Null otherwise.</param>
		/// <returns>True if the file was read succesfully.</returns>
		public static bool TryRead(FileReference FileName, [NotNullWhen(true)] out ModuleManifest? Result)
		{
			if (!FileReference.Exists(FileName))
			{
				Result = null;
				return false;
			}
			try
			{
				Result = Read(FileName);
				return true;
			}
			catch (Exception)
			{
				Result = null;
				return false;
			}
		}

		/// <summary>
		/// Write the receipt to disk.
		/// </summary>
		/// <param name="FileName">The file to write to</param>
		public void Write(FileReference FileName)
		{
			DirectoryReference.CreateDirectory(FileName.Directory);
			using (StreamWriter writer = new(FileName.FullName))
			{
				Write(writer);
			}
		}

		/// <summary>
		/// Write the receipt to disk.
		/// </summary>
		/// <param name="Writer">The writer to output to</param>
		public void Write(TextWriter Writer)
		{
			using (JsonWriter outputWriter = new(Writer, true))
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

				outputWriter.WriteObjectEnd();
			}
		}
	}
}
