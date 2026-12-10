// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Reads the contents of C++ dependency files, and caches them for future iterations.
	/// </summary>
	class CppDependencyCache
	{
		/// <summary>
		/// Contents of a single dependency file
		/// </summary>
		internal class DependencyInfo
		{
			public long LastWriteTimeUtc;
			public string? ProducedModule;
			public List<(string Name, string BMI)>? ImportedModules;
			public List<FileItem> Files;

			public DependencyInfo(long lastWriteTimeUtc, string? producedModule, List<(string, string)>? importedModules, List<FileItem> files)
			{
				LastWriteTimeUtc = lastWriteTimeUtc;
				ProducedModule = producedModule;
				ImportedModules = importedModules;
				Files = files;
			}

			public static DependencyInfo Read(BinaryArchiveReader reader)
			{
				long lastWriteTimeUtc = reader.ReadLong();
				string? producedModule = reader.ReadString();
				List<(string, string)>? importedModules = reader.ReadList(() =>
				{
					string name = reader.ReadString()!;
					string? bmi = reader.ReadString();
					return (name, bmi == null ? null! : PortableRoot.LocalizePath(bmi));
				})!;
				List<FileItem> files = reader.ReadList(() => ReadPortableCompactFileItem(reader))!;
				return new DependencyInfo(lastWriteTimeUtc, producedModule, importedModules, files);
			}

			public void Write(BinaryArchiveWriter writer)
			{
				writer.WriteLong(LastWriteTimeUtc);
				writer.WriteString(ProducedModule);
				writer.WriteList(ImportedModules, (module) =>
				{
					writer.WriteString(module.Name);
					writer.WriteString(module.BMI == null ? null : PortableRoot.NormalizePath(module.BMI));
				});
				writer.WriteList<FileItem>(Files, file => WritePortableCompactFileItem(writer, file));
			}
		}

		// Files under the root are stored under the portable root. Each directory is written once, so mapping costs one prefix check per directory.

		/// <summary>
		/// Writes a file item as <see cref="FileItemExtensionMethods.WriteCompactFileItem"/> does, under the portable root
		/// </summary>
		internal static void WritePortableCompactFileItem(BinaryArchiveWriter writer, FileItem fileItem)
		{
			writer.WriteObjectReference(fileItem, static (writer, fileItem) =>
			{
				writer.WriteObjectReference(fileItem.GetDirectoryItem(), static (writer, directory) => writer.WriteDirectoryReference(PortableRoot.Normalize(directory.Location)));
				writer.WriteString(fileItem.Name);
			});
		}

		/// <summary>
		/// Reads what <see cref="WritePortableCompactFileItem"/> wrote
		/// </summary>
		internal static FileItem ReadPortableCompactFileItem(BinaryArchiveReader reader)
		{
			return reader.ReadObjectReference(static reader =>
			{
				DirectoryItem directory = reader.ReadObjectReference(static reader => DirectoryItem.GetItemByDirectoryReference(PortableRoot.Localize(reader.ReadDirectoryReferenceNotNull())))!;
				FileItem fileItem = FileItem.GetItemByFileReference(FileReference.Combine(directory.Location, reader.ReadString()!));
				fileItem.UpdateCachedDirectory(directory);
				return fileItem;
			})!;
		}

		class CachePartition
		{
			/// <summary>
			/// The current file version
			/// </summary>
			public const int CurrentVersion = 7;

			/// <summary>
			/// Location of this dependency cache
			/// </summary>
			public FileReference Location;

			/// <summary>
			/// Map from file item to dependency info
			/// </summary>
			public ConcurrentDictionary<FileItem, DependencyInfo> DependencyFileToInfo = new();

			/// <summary>
			/// Whether the cache has been modified and needs to be saved
			/// </summary>
			public bool Modified;

			/// <summary>
			/// Whether the partition has been loaded or not
			/// </summary>
			public bool Loaded;

			/// <summary>
			/// Constructs a dependency cache. This method is private; call CppDependencyCache.Create() to create a cache hierarchy for a given project.
			/// </summary>
			/// <param name="location">File to store the cache</param>
			public CachePartition(FileReference location)
			{
				Location = location;
			}

			/// <summary>
			/// Reads data for this dependency cache from disk
			/// </summary>
			public void Read(ILogger logger)
			{
				try
				{
					using (BinaryArchiveReader reader = new(Location))
					{
						int version = reader.ReadInt();
						if (version != CurrentVersion)
						{
							logger.LogDebug("Unable to read dependency cache from {File}; version {Version} vs current {CurrentVersion}", Location, version, CurrentVersion);
							return;
						}

						int count = reader.ReadInt();
						for (int idx = 0; idx < count; idx++)
						{
							FileItem file = ReadPortableCompactFileItem(reader);
							DependencyFileToInfo[file] = DependencyInfo.Read(reader);
						}
					}
				}
				catch (Exception ex)
				{
					logger.LogWarning("Unable to read {Location}. See log for additional information.", Location);
					logger.LogDebug("{Ex}", ExceptionUtils.FormatExceptionDetails(ex));
				}
			}

			/// <summary>
			/// Writes data for this dependency cache to disk
			/// </summary>
			public void Write()
			{
				DirectoryReference.CreateDirectory(Location.Directory);
				using (FileStream stream = File.Open(Location.FullName, FileMode.Create, FileAccess.Write, FileShare.Read))
				{
					using (BinaryArchiveWriter writer = new(stream))
					{
						writer.WriteInt(CurrentVersion);

						writer.WriteInt(DependencyFileToInfo.Count);
						foreach (KeyValuePair<FileItem, DependencyInfo> pair in DependencyFileToInfo)
						{
							WritePortableCompactFileItem(writer, pair.Key);
							pair.Value.Write(writer);
						}
					}
				}
				Modified = false;
			}
		}

		/// <summary>
		/// List of partitions
		/// </summary>
		readonly List<(DirectoryReference Root, List<(string Filter, CachePartition Partition)>)> _globalPartitions = [];

		readonly List<Task> _globalTasks = [];

		/// <summary>
		/// Minimum version of a MSVC source dependency json
		/// </summary>
		static readonly VersionNumber s_minVCDependencyVersion = new(1, 0);

		/// <summary>
		/// Minimum version of a MSVC source dependency json that supports additional module info
		/// </summary>
		static readonly VersionNumber s_vcDependencyAdditionalModuleInfoVersion = new(1, 1);

		/// <summary>
		/// Constructs a dependency cache. This method is private; call CppDependencyCache.Create() to create a cache hierarchy for a given project.
		/// </summary>
		public CppDependencyCache()
		{
		}

		/// <summary>
		/// Gets the produced module from a dependencies file
		/// </summary>
		/// <param name="inputFile">The dependencies file</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="outModule">The produced module name</param>
		/// <returns>True if a produced module was found</returns>
		public bool TryGetProducedModule(FileItem inputFile, ILogger logger, [NotNullWhen(true)] out string? outModule)
		{
			DependencyInfo? info;
			if (TryGetDependencyInfo(inputFile, logger, out info) && info.ProducedModule != null)
			{
				outModule = info.ProducedModule;
				return true;
			}
			else
			{
				outModule = null;
				return false;
			}
		}

		/// <summary>
		/// Attempts to get a list of imported modules for the given file
		/// </summary>
		/// <param name="inputFile">The dependency file to query</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="outImportedModules">List of imported modules</param>
		/// <returns>True if a list of imported modules was obtained</returns>
		public bool TryGetImportedModules(FileItem inputFile, ILogger logger, [NotNullWhen(true)] out List<(string Name, string BMI)>? outImportedModules)
		{
			DependencyInfo? info;
			if (TryGetDependencyInfo(inputFile, logger, out info))
			{
				outImportedModules = info.ImportedModules;
				return outImportedModules != null;
			}
			else
			{
				outImportedModules = null;
				return false;
			}
		}

		/// <summary>
		/// Attempts to read the dependencies from the given input file
		/// </summary>
		/// <param name="inputFile">File to be read</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="outDependencyItems">Receives a list of output items</param>
		/// <returns>True if the input file exists and the dependencies were read</returns>
		public bool TryGetDependencies(FileItem inputFile, ILogger logger, [NotNullWhen(true)] out List<FileItem>? outDependencyItems)
		{
			DependencyInfo? info;
			if (TryGetDependencyInfo(inputFile, logger, out info))
			{
				outDependencyItems = info.Files;
				return true;
			}
			else
			{
				outDependencyItems = null;
				return false;
			}
		}

		readonly string _intermediate = $"{Path.DirectorySeparatorChar}Intermediate";
		readonly string _external = $"{Path.DirectorySeparatorChar}External";
		readonly string _build = $"{Path.DirectorySeparatorChar}Build{Path.DirectorySeparatorChar}";

		/// <summary>
		/// Attempts to read dependencies from the given file.
		/// </summary>
		/// <param name="inputFile">File to be read</param>
		/// <param name="logger">Logger</param>
		/// <param name="outInfo">The dependency info</param>
		/// <returns>True if the input file exists and the dependencies were read</returns>
		private bool TryGetDependencyInfo(FileItem inputFile, ILogger logger, [NotNullWhen(true)] out DependencyInfo? outInfo)
		{
			if (!inputFile.Exists)
			{
				outInfo = null;
				return false;
			}

			ReadOnlySpan<char> fullName = inputFile.FullName;
			int index = fullName.IndexOf(_intermediate, FileReference.Comparison);
			if (index == -1)
			{
				logger.LogWarning("Path {InputPath} is not under intermediate folder", inputFile);
				outInfo = null;
				return false;
			}

			ReadOnlySpan<char> filterPath = fullName.Slice(index + _intermediate.Length);

			if (filterPath.StartsWith(_external))
			{
				filterPath = filterPath.Slice(_external.Length);
			}

			if (!filterPath.StartsWith(_build))
			{
				logger.LogWarning("Path {InputPath} is not under intermediate build folder", inputFile);
				outInfo = null;
				return false;
			}
			filterPath = filterPath.Slice(_build.Length);

			CachePartition? partition = null;

			foreach ((DirectoryReference Root, List<(string Filter, CachePartition Partition)>) root in _globalPartitions)
			{
				if (!inputFile.Location.IsUnderDirectory(root.Root))
				{
					continue;
				}

				foreach ((string Filter, CachePartition Partition) entry in root.Item2)
				{
					if (filterPath.StartsWith(entry.Filter, FileReference.Comparison))
					{
						partition = entry.Partition;
						break;
					}
				}
				break;

			}

			if (partition == null)
			{
				logger.LogWarning("CppDependencyCache - There is no partition covering path to {InputPath}!", inputFile);
				outInfo = null;
				return false;
			}

			DependencyInfo? info;
			if (!partition.DependencyFileToInfo.TryGetValue(inputFile, out info) || inputFile.LastWriteTimeUtc.Ticks > info.LastWriteTimeUtc)
			{
				try
				{
					info = ReadDependencyInfo(inputFile);
					partition.DependencyFileToInfo.AddOrUpdate(inputFile, info, (k, v) => info);
					partition.Modified = true;
				}
				catch (Exception ex)
				{
					logger.LogDebug("Unable to read {File}:\n{Ex}", inputFile, ExceptionUtils.FormatExceptionDetails(ex));
					outInfo = null;
					return false;
				}
			}

			outInfo = info;
			return true;
		}

		/// <summary>
		/// Attempts to read the dependencies from the given input file. This static version will not use any caches.
		/// </summary>
		/// <param name="inputFile">File to be read</param>
		/// <param name="outDependencyItems">Receives a list of output items</param>
		/// <returns>True if the input file exists and the dependencies were read</returns>
		public static bool TryGetDependenciesUncached(FileItem inputFile, [NotNullWhen(true)] out List<FileItem>? outDependencyItems)
		{
			if (!inputFile.Exists)
			{
				outDependencyItems = null;
				return false;
			}

			outDependencyItems = ReadDependencyInfo(inputFile).Files;
			return true;
		}

		/// <summary>
		/// Creates a cache hierarchy for a particular target
		/// </summary>
		/// <param name="targetDescriptor">Target descriptor being built</param>
		/// <param name="targetType">The target type</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Dependency cache hierarchy for the given project</returns>
		public void Mount(TargetDescriptor targetDescriptor, TargetType targetType, ILogger logger)
		{

			string appName = targetDescriptor.Name;
			if (targetDescriptor.ProjectFile == null || !Unreal.IsEngineInstalled())
			{
				if (targetType == TargetType.Program)
				{
					appName = targetDescriptor.Name;
				}
				else
				{
					appName = UEBuildTarget.GetAppNameForTargetType(targetType);
				}
			}
			Mount(targetDescriptor.ProjectFile, appName, targetDescriptor.Platform, targetDescriptor.Configuration, targetDescriptor.Architectures, targetDescriptor.IntermediateEnvironment, logger);
		}

		/// <summary>
		/// Same as Mount but in a task
		/// </summary>
		public void MountAsync(TargetDescriptor descriptor, string appName, UnrealIntermediateEnvironment intermediateEnvironment, ILogger logger)
		{
			lock (_globalTasks)
			{
				_globalTasks.Add(Task.Run(() =>
				{
					Mount(descriptor.ProjectFile, appName, descriptor.Platform, descriptor.Configuration, descriptor.Architectures, intermediateEnvironment, logger);
				}));
			}
		}

		public void WaitAsync()
		{
			Task[] tasks;
			lock (_globalTasks)
			{
				tasks = [.. _globalTasks];
				_globalTasks.Clear();
			}

			using TelemetrySpan actionGraphTimer = UbtTracer.StartActiveSpan("CppDependencyCacheWait");
			Task.WaitAll(tasks);
		}

		/// <summary>
		/// Creates a cache hierarchy for a particular target
		/// </summary>
		/// <param name="projectFile">Project file for the target being built</param>
		/// <param name="appName">Name of the app.</param>
		/// <param name="platform">Platform being built</param>
		/// <param name="configuration">Configuration being built</param>
		/// <param name="architectures">The target architectures</param>
		/// <param name="intermediateEnvironment">Intermediate environment to use</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Dependency cache hierarchy for the given project</returns>
		public void Mount(FileReference? projectFile, string appName, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, UnrealArchitectures architectures, UnrealIntermediateEnvironment intermediateEnvironment, ILogger logger)
		{
			using TelemetrySpan actionGraphTimer = UbtTracer.StartActiveSpan("CppDependencyCache");

			appName = UEBuildTarget.GetTargetIntermediateFolderName(appName, intermediateEnvironment);

			string GetFilterPath(UnrealArch arch, UnrealTargetConfiguration configuration)
			{
				StringBuilder sb = new();
				sb.Append(platform).Append(Path.DirectorySeparatorChar).Append(UnrealArchitectureConfig.ForPlatform(platform).GetFolderNameForArchitecture(arch)).Append(Path.DirectorySeparatorChar);
				sb.Append(appName).Append(Path.DirectorySeparatorChar).Append(configuration);
				return sb.ToString();
			}

			void AddPartition(DirectoryReference rootPath, string filterPath)
			{
				CachePartition? partition = null;
				lock (_globalPartitions)
				{
					(DirectoryReference Root, List<(string Filter, CachePartition Partition)>) root = _globalPartitions.FirstOrDefault(e => e.Root == rootPath);
					if (root.Root == null)
					{
						root = new(rootPath, []);
						_globalPartitions.Add(root);
					}
					List<(string Filter, CachePartition Partition)> filters = root.Item2;
					(string Filter, CachePartition Partition) filter = filters.FirstOrDefault(f => f.Filter == filterPath);
					partition = filter.Partition;
					if (partition == null)
					{
						FileReference location = FileReference.Combine(rootPath, "Intermediate", "Build", filterPath, "DependencyCache.bin");
						partition = new CachePartition(location);
						filters.Add((filterPath, partition));
					}
				}

				lock (partition)
				{
					if (!partition.Loaded)
					{
						partition.Loaded = true;
						if (FileReference.Exists(partition.Location))
						{
							partition.Read(logger);
						}
					}
				}
			}

			foreach (UnrealArch arch in architectures.Architectures)
			{
				AddPartition(Unreal.WritableEngineDirectory, GetFilterPath(arch, configuration));
				if (configuration == UnrealTargetConfiguration.DebugGame)
				{
					AddPartition(Unreal.WritableEngineDirectory, GetFilterPath(arch, UnrealTargetConfiguration.Development));
				}

				if (projectFile != null)
				{
					AddPartition(projectFile.Directory, GetFilterPath(arch, configuration));

					// Only needed for targets that has unique build environment
					if (configuration == UnrealTargetConfiguration.DebugGame)
					{
						AddPartition(projectFile.Directory, GetFilterPath(arch, UnrealTargetConfiguration.Development));
					}
				}
			}
		}

		/// <summary>
		/// Save all the caches that have been modified
		/// </summary>
		public void SaveAll()
		{
			Parallel2.ForEach(_globalPartitions.SelectMany(p => p.Item2).Select(f => f.Partition), cache =>
			{
				if (cache.Modified)
				{
					cache.Write();
				}
			});
		}

		/// <summary>
		/// Reads dependencies from the given file.
		/// </summary>
		/// <param name="inputFile">The file to read from</param>
		/// <returns>List of included dependencies</returns>
		internal static DependencyInfo ReadDependencyInfo(FileItem inputFile)
		{
			if (inputFile.HasExtension(".d"))
			{
				string text = FileReference.ReadAllText(inputFile.Location);

				List<string> tokens = [];

				StringBuilder token = new();
				for (int idx = 0; TryReadMakefileToken(text, ref idx, token);)
				{
					tokens.Add(token.ToString());
				}

				int tokenIdx = 0;
				while (tokenIdx < tokens.Count && tokens[tokenIdx] == "\n")
				{
					tokenIdx++;
				}

				if (tokenIdx + 1 >= tokens.Count || tokens[tokenIdx + 1] != ":")
				{
					throw new BuildException($"Unable to parse dependency file {inputFile.Location}");
				}

				tokenIdx += 2;

				// TODO: Move this to the provided from the outside somewhere.
				string currentDir = String.Empty;

				List<FileItem> newDependencyFiles = [];
				for (; tokenIdx < tokens.Count && tokens[tokenIdx] != "\n"; tokenIdx++)
				{
					string filePath = tokens[tokenIdx];
					if (!Path.IsPathFullyQualified(filePath))
					{
						if (currentDir.Length == 0)
						{
							currentDir = Directory.GetCurrentDirectory(); // Get current directory has crazy contention. So we only want to call it once
						}
						filePath = Path.Combine(currentDir, filePath);
					}
					newDependencyFiles.Add(FileItem.GetItemByPath(filePath));
				}

				while (tokenIdx < tokens.Count && tokens[tokenIdx] == "\n")
				{
					tokenIdx++;
				}

				if (tokenIdx != tokens.Count)
				{
					throw new BuildException($"Unable to parse dependency file {inputFile.Location}");
				}

				return new DependencyInfo(inputFile.LastWriteTimeUtc.Ticks, null, null, newDependencyFiles);
			}
			else if (inputFile.HasExtension(".txt"))
			{
				string[] lines = FileReference.ReadAllLines(inputFile.Location);

				HashSet<FileItem> dependencyItems = [];
				foreach (string line in lines)
				{
					if (line.Length > 0)
					{
						// Ignore *.tlh and *.tli files generated by the compiler from COM DLLs
						if (!line.EndsWith(".tlh", StringComparison.OrdinalIgnoreCase) && !line.EndsWith(".tli", StringComparison.OrdinalIgnoreCase))
						{
							string fixedLine = line.Replace("\\\\", "\\", StringComparison.Ordinal); // ISPC outputs files with escaped slashes
							dependencyItems.Add(FileItem.GetItemByPath(fixedLine));
						}
					}
				}
				return new DependencyInfo(inputFile.LastWriteTimeUtc.Ticks, null, null, [.. dependencyItems]);
			}
			else if (inputFile.HasExtension(".json"))
			{
				// https://docs.microsoft.com/en-us/cpp/build/reference/sourcedependencies?view=msvc-160&viewFallbackFrom=vs-2019

				JsonObject jsonObject = JsonObject.Read(inputFile.Location);

				if (!jsonObject.TryGetStringField("Version", out string? versionString))
				{
					throw new BuildException(
						$"Dependency file \"{inputFile.Location}\" does not have have a \"Version\" field.");
				}

				if (!VersionNumber.TryParse(versionString, out VersionNumber? version) || version == null)
				{
					throw new BuildException(
						$"Dependency file \"{inputFile.Location}\" does not have have a valid \"Version\" field (\"{versionString}\").");
				}

				if (version < s_minVCDependencyVersion)
				{
					throw new BuildException(
						$"Dependency file \"{inputFile.Location}\" version (\"{version}\") is not supported version");
				}

				JsonObject? data;
				if (!jsonObject.TryGetObjectField("Data", out data))
				{
					throw new BuildException("Missing 'Data' field in {0}", inputFile);
				}

				data.TryGetStringField("ProvidedModule", out string? producedModule);

				List<(string Name, string BMI)>? importedModules = null;

				if (version >= s_vcDependencyAdditionalModuleInfoVersion && !inputFile.HasExtension(".md.json"))
				{
					if (data.TryGetObjectArrayField("ImportedModules", out JsonObject[]? importedModulesJson))
					{
						if (importedModulesJson.Length > 0)
						{
							importedModules = [];

							foreach (JsonObject importedModule in importedModulesJson)
							{
								importedModule.TryGetStringField("Name", out string? name);
								importedModule.TryGetStringField("BMI", out string? bmi);

								importedModules.Add((name!, bmi!));
							}
						}
					}
				}
				else
				{
					if (data.TryGetStringArrayField("ImportedModules", out string[]? importedModuleArray) && importedModuleArray.Length > 0)
					{
						importedModules = [.. importedModuleArray.ConvertAll(x => (x, ""))];
					}
				}

				List<FileItem> files = [];
				{
					data.TryGetStringArrayField("Includes", out string[]? includes);

					if (includes != null)
					{
						foreach (string include in includes)
						{
							files.Add(FileItem.GetItemByPath(include));
						}
					}
				}

				return new DependencyInfo(inputFile.LastWriteTimeUtc.Ticks, producedModule, importedModules, files);
			}
			else
			{
				throw new BuildException("Unknown dependency list file type: {0}", inputFile);
			}
		}

		/// <summary>
		/// Attempts to read a single token from a makefile
		/// </summary>
		/// <param name="text">Text to read from</param>
		/// <param name="refIdx">Current position within the file</param>
		/// <param name="token">Receives the token characters</param>
		/// <returns>True if a token was read, false if the end of the buffer was reached</returns>
		static bool TryReadMakefileToken(string text, ref int refIdx, StringBuilder token)
		{
			token.Clear();

			int idx = refIdx;
			for (; ; )
			{
				if (idx == text.Length)
				{
					return false;
				}

				// Skip whitespace
				while (text[idx] == ' ' || text[idx] == '\t')
				{
					if (++idx == text.Length)
					{
						return false;
					}
				}

				// Colon token
				if (text[idx] == ':')
				{
					token.Append(':');
					refIdx = idx + 1;
					return true;
				}

				// Check for a newline
				if (text[idx] == '\r' || text[idx] == '\n')
				{
					token.Append('\n');
					refIdx = idx + 1;
					return true;
				}

				// Check for an escaped newline
				if (text[idx] == '\\' && idx + 1 < text.Length)
				{
					if (text[idx + 1] == '\n')
					{
						idx += 2;
						continue;
					}
					if (text[idx + 1] == '\r' && idx + 2 < text.Length && text[idx + 2] == '\n')
					{
						idx += 3;
						continue;
					}
				}

				// Read a token. Special handling for drive letters on Windows!
				for (; idx < text.Length; idx++)
				{
					if (text[idx] == ' ' || text[idx] == '\t' || text[idx] == '\r' || text[idx] == '\n')
					{
						break;
					}
					if (text[idx] == ':' && token.Length > 1)
					{
						break;
					}
					if (text[idx] == '\\' && idx + 1 < text.Length && text[idx + 1] == ' ')
					{
						idx++;
					}
					token.Append(text[idx]);
				}

				refIdx = idx;
				return true;
			}
		}
	}
}
