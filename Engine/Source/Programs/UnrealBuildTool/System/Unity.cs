// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class Unity
	{
		/// <summary>
		/// Prefix used for all dynamically created Unity modules
		/// </summary>
		public const string ModulePrefix = "Module.";

		/// <summary>
		/// Constant used to estimate file size for generated files
		/// </summary>
		/// <remarks>
		/// When sampled, the median size for a generated file going into a Unity module was ~7.3KB.
		/// 4KB is rounding down to the closest power of two, as generated code has been observed to
		/// compile faster than non-generated code of equivalent size.
		/// </remarks>
		public const long PlaceholderFileSize = 4 * 1024;

		/// <summary>
		/// Safe way to get file length
		/// </summary>
		static long FileLength(FileItem file)
		{
			// Temp: Currently there is a race between unity generation and UHT file generation that can cause files to move across Unity TUs
			// based on whether they've been generated or not yet, which can cause errors about modified build files if multiple targets
			// generate unity sets for the same intermediates (e.g. DebugGame, Development).
			// Until this is fixed properly, we'll always use the placeholder size to make this deterministic.
			if (file.Location.ContainsName("Intermediate", 0))
			{
				return PlaceholderFileSize;
			}
			// Files outside of an Intermediate directory must never be placeholder.
			return file.Length;
		}

		/// <summary>
		/// A class which represents a list of files and the sum of their lengths.
		/// </summary>
		public class FileCollection
		{
			public List<FileItem> Files { get; private set; }
			public List<FileItem> VirtualFiles { get; private set; }
			public long TotalLength { get; private set; }

			/// The length of this file collection, plus any additional virtual space needed for bUseAdapativeUnityBuild.
			/// See the comment above AddVirtualFile() below for more information.
			public long VirtualLength { get; private set; }

			public FileCollection()
			{
				Files = [];
				VirtualFiles = [];
				TotalLength = 0;
				VirtualLength = 0;
			}

			public void AddFile(FileItem file)
			{
				Files.Add(file);

				long length = FileLength(file);
				TotalLength += length;
				VirtualLength += length;
			}

			/// <summary>
			/// Doesn't actually add a file, but instead reserves space.  This is used with "bUseAdaptiveUnityBuild", to prevent
			/// other compiled unity blobs in the module's numbered set from having to be recompiled after we eject source files
			/// one of that module's unity blobs.  Basically, it can prevent dozens of files from being recompiled after the first
			/// time building after your working set of source files changes
			/// </summary>
			/// <param name="file">The virtual file to add to the collection</param>
			public void AddVirtualFile(FileItem file)
			{
				VirtualFiles.Add(file);
				VirtualLength += file.Length;
			}
		}

		/// <summary>
		/// A class for building up a set of unity files.  You add files one-by-one using AddFile then call EndCurrentUnityFile to finish that one and
		/// (perhaps) begin a new one.
		/// </summary>
		public class UnityFileBuilder
		{
			private List<FileCollection> _unityFiles;
			private FileCollection _currentCollection;
			private readonly int _splitLength;

			/// <summary>
			/// Constructs a new UnityFileBuilder.
			/// </summary>
			/// <param name="inSplitLength">The accumulated length at which to automatically split a unity file, or -1 to disable automatic splitting.</param>
			public UnityFileBuilder(int inSplitLength)
			{
				_unityFiles = [];
				_currentCollection = new FileCollection();
				_splitLength = inSplitLength;
			}

			/// <summary>
			/// Adds a file to the current unity file.  If splitting is required and the total size of the
			/// unity file exceeds the split limit, then a new file is automatically started.
			/// </summary>
			/// <param name="file">The file to add.</param>
			public void AddFile(FileItem file)
			{
				if (_splitLength != -1 && FileLength(file) > _splitLength)
				{
					EndCurrentUnityFile();
				}
				_currentCollection.AddFile(file);
				if (_splitLength != -1 && _currentCollection.VirtualLength > _splitLength)
				{
					EndCurrentUnityFile();
				}
			}

			/// <summary>
			/// Doesn't actually add a file, but instead reserves space, then splits the unity blob normally as if it
			/// was a real file that was added.  See the comment above FileCollection.AddVirtualFile() for more info.
			/// </summary>
			/// <param name="file">The file to add virtually.  Only the size of the file is tracked.</param>
			public void AddVirtualFile(FileItem file)
			{
				if (_splitLength != -1 && FileLength(file) > _splitLength)
				{
					EndCurrentUnityFile();
				}
				_currentCollection.AddVirtualFile(file);
				if (_splitLength != -1 && _currentCollection.VirtualLength > _splitLength)
				{
					EndCurrentUnityFile();
				}
			}

			/// <summary>
			/// Starts a new unity file.  If the current unity file contains no files, this function has no effect, i.e. you will not get an empty unity file.
			/// </summary>
			public void EndCurrentUnityFile()
			{
				if (_currentCollection.Files.Count == 0)
				{
					return;
				}

				_unityFiles.Add(_currentCollection);
				_currentCollection = new FileCollection();
			}

			/// <summary>
			/// Returns the list of built unity files.  The UnityFileBuilder is unusable after this.
			/// </summary>
			/// <returns></returns>
			public List<FileCollection> GetUnityFiles()
			{
				EndCurrentUnityFile();

				List<FileCollection> result = _unityFiles;

				// Null everything to ensure that failure will occur if you accidentally reuse this object.
				_currentCollection = null!;
				_unityFiles = null!;

				return result;
			}
		}

		/// <summary>
		/// Returns the path a generated source file should use to #include the given file.
		/// </summary>
		/// <param name="file">The file to include</param>
		/// <param name="compileEnvironment">The environment the generated file is compiled with</param>
		/// <returns>The include path, with forward slashes</returns>
		static string GetIncludePath(FileItem file, CppCompileEnvironment compileEnvironment)
		{
			// The compiler only knows files under the VFS overlay by their overlay path.
			string includePath = file.AbsolutePath;
			if (compileEnvironment.RootPaths.GetVfsOverlayPath(file.Location, out string? vfsPath))
			{
				includePath = vfsPath;
			}
			else if (file.Location.IsUnderDirectory(Unreal.RootDirectory))
			{
				includePath = file.Location.MakeRelativeTo(Unreal.EngineSourceDirectory);
			}
			return includePath.Replace('\\', '/');
		}

		/// <summary>
		/// Given a set of source files, generates another set of source files that #include all the original
		/// files, the goal being to compile the same code in fewer translation units.
		/// The "unity" files are written to the IntermediateDirectory.
		/// </summary>
		/// <param name="target">The target we're building</param>
		/// <param name="sourceFiles">The source files to #include.</param>
		/// <param name="headerFiles">The header files that might correspond to the source files.</param>
		/// <param name="compileEnvironment">The environment that is used to compile the source files.</param>
		/// <param name="workingSet">Interface to query files which belong to the working set</param>
		/// <param name="baseName">Base name to use for the Unity files</param>
		/// <param name="intermediateDirectory">Intermediate directory for unity source files</param>
		/// <param name="graph">The makefile being built</param>
		/// <param name="sourceFileToUnityFile">Receives a mapping of source file to unity file</param>
		/// <param name="normalFiles">Receives the files to compile using the normal configuration.</param>
		/// <param name="adaptiveFiles">Receives the files to compile using the adaptive unity configuration.</param>
		/// <param name="numIncludedBytesPerUnitySource">An approximate number of bytes of source code to target for inclusion in a single unified source file.</param>
		public static void GenerateUnitySource(
			ReadOnlyTargetRules target,
			List<FileItem> sourceFiles,
			List<FileItem> headerFiles,
			CppCompileEnvironment compileEnvironment,
			ISourceFileWorkingSet workingSet,
			string baseName,
			DirectoryReference intermediateDirectory,
			IActionGraphBuilder graph,
			Dictionary<FileItem, FileItem> sourceFileToUnityFile,
			out List<FileItem> normalFiles,
			out List<FileItem> adaptiveFiles,
			int numIncludedBytesPerUnitySource)
		{
			List<FileItem> newSourceFiles = [];

			// Figure out size of all input files combined. We use this to determine whether to use larger unity threshold or not.
			long totalBytesInSourceFiles = sourceFiles.Sum(f => FileLength(f));

			// We have an increased threshold for unity file size if, and only if, all files fit into the same unity file. This
			// is beneficial when dealing with PCH files. The default PCH creation limit is X unity files so if we generate < X 
			// this could be fairly slow and we'd rather bump the limit a bit to group them all into the same unity file.
			// Optimization only makes sense if PCH files are enabled.
			bool forceIntoSingleUnityFile = target.bStressTestUnity || (totalBytesInSourceFiles < numIncludedBytesPerUnitySource * 2 && target.bUsePCHFiles);

			// Even if every single file in the module appears in the working set adaptive unity should still be used even if it's slower.
			GetAdaptiveFiles(target, sourceFiles, headerFiles, compileEnvironment, workingSet, intermediateDirectory, graph, out normalFiles, out adaptiveFiles);

			// Build the list of unity files.
			List<FileCollection> allUnityFiles;
			{
				// Sort the incoming file paths lexicographically, so there will be consistency in unity blobs across multiple machines.
				// Note that we're relying on this not only sorting files within each directory, but also the directories
				// themselves, so the whole list of file paths is the same across computers.
				// Case-insensitive file path compare, because you never know what is going on with local file systems.
				List<FileItem> sortedSourceFiles = [.. sourceFiles];
				sortedSourceFiles.Sort((a, b) =>
				{
					// Generated files from UHT need to be first in the list because they implement templated functions that aren't
					// declared in the header but are required to link. If they are placed later in the list, you will see
					// compile errors because the templated function is instantiated but is defined later in the same translation unit
					// which results in 'error C2908: explicit specialization; '*****' has already been instantiated'
					bool isGeneratedA = a.AbsolutePath.EndsWith(".gen.cpp", StringComparison.Ordinal) || compileEnvironment.FileMatchesExtraGeneratedCPPTypes(a.AbsolutePath);
					bool isGeneratedB = b.AbsolutePath.EndsWith(".gen.cpp", StringComparison.Ordinal) || compileEnvironment.FileMatchesExtraGeneratedCPPTypes(b.AbsolutePath);
					if (isGeneratedA != isGeneratedB)
					{
						return isGeneratedA && !isGeneratedB ? -1 : 1;
					}

					// Sort oversized files to the end of the list so they will be placed into their own unity file
					if (!forceIntoSingleUnityFile)
					{
						bool isOversizedA = FileLength(a) > numIncludedBytesPerUnitySource;
						bool isOversizedB = FileLength(b) > numIncludedBytesPerUnitySource;
						if (isOversizedA != isOversizedB)
						{
							return !isOversizedA && isOversizedB ? -1 : 1;
						}
					}

					return String.Compare(a.AbsolutePath, b.AbsolutePath, StringComparison.OrdinalIgnoreCase);
				});

				HashSet<FileItem> adaptiveFileSet = [.. adaptiveFiles];
				UnityFileBuilder sourceUnityFileBuilder = new(forceIntoSingleUnityFile ? -1 : numIncludedBytesPerUnitySource);
				foreach (FileItem sourceFile in sortedSourceFiles)
				{
					if (!forceIntoSingleUnityFile && sourceFile.AbsolutePath.Contains(".GeneratedWrapper.", StringComparison.InvariantCultureIgnoreCase))
					{
						newSourceFiles.Add(sourceFile);
					}

					// When adaptive unity is enabled, go ahead and exclude any source files that we're actively working with
					if (adaptiveFileSet.Contains(sourceFile))
					{
						// Let the unity file builder know about the file, so that we can retain the existing size of the unity blobs.
						// This won't actually make the source file part of the unity blob, but it will keep track of how big the
						// file is so that other existing unity blobs from the same module won't be invalidated. This prevents much
						// longer compile times the first time you build after your working file set changes.
						sourceUnityFileBuilder.AddVirtualFile(sourceFile);
					}
					else
					{
						// Compile this file as part of the unity blob
						sourceUnityFileBuilder.AddFile(sourceFile);
					}
				}

				allUnityFiles = sourceUnityFileBuilder.GetUnityFiles();
			}

			// Create a set of CPP files that combine smaller CPP files into larger compilation units, along with the corresponding 
			// actions to compile them.
			int currentUnityFileCount = 0;
			foreach (FileCollection unityFile in allUnityFiles)
			{
				++currentUnityFileCount;

				FileItem firstFile = unityFile.Files.FirstOrDefault() ?? unityFile.VirtualFiles.First();
#pragma warning disable CA1308 // Normalize strings to uppercase - File extensions are safe to lowercase under normal usage
				string unityExt = firstFile.Location.GetExtension().ToLowerInvariant();
#pragma warning restore CA1308
				using StringWriter outputUnitySourceWriter = new();

				outputUnitySourceWriter.WriteLine($"// This file is automatically generated at compile-time to include some subset of the user-created {unityExt.Trim('.')} files.");

				// Determine unity file path name
				string unitySourceFileName = allUnityFiles.Count > 1
					? $"{ModulePrefix}{baseName}.{currentUnityFileCount}{unityExt}"
					: $"{ModulePrefix}{baseName}{unityExt}";
				FileReference unitySourceFilePath = FileReference.Combine(intermediateDirectory, unitySourceFileName);

				HashSet<FileItem> inlinedSourceFilesInUnity = [];

				// Add source files to the unity file
				foreach (FileItem sourceFile in unityFile.Files)
				{
					outputUnitySourceWriter.WriteLine("#include \"{0}\"", GetIncludePath(sourceFile, compileEnvironment));

					if (compileEnvironment.FileInlineSourceMap.TryGetValue(sourceFile, out HashSet<FileItem>? inlinedFiles))
					{
						inlinedSourceFilesInUnity.UnionWith(inlinedFiles);
					}
					inlinedSourceFilesInUnity.Add(sourceFile);
				}

				// Write the unity file to the intermediate folder.
				FileItem unitySourceFile = graph.CreateIntermediateTextFile(unitySourceFilePath, outputUnitySourceWriter.ToString());
				newSourceFiles.Add(unitySourceFile);

				// Store all the inlined gen.cpp files
				compileEnvironment.FileInlineSourceMap[unitySourceFile] = inlinedSourceFilesInUnity;

				// Store the mapping of source files to unity files in the makefile
				foreach (FileItem sourceFile in unityFile.Files)
				{
					sourceFileToUnityFile[sourceFile] = unitySourceFile;
				}
				foreach (FileItem sourceFile in unityFile.VirtualFiles)
				{
					sourceFileToUnityFile[sourceFile] = unitySourceFile;
				}
			}

			normalFiles = newSourceFiles;
		}

		public static void GetAdaptiveFiles(
			ReadOnlyTargetRules target,
			List<FileItem> cppFiles,
			List<FileItem> headerFiles,
			CppCompileEnvironment compileEnvironment,
			ISourceFileWorkingSet workingSet,
			DirectoryReference intermediateDirectory,
			IActionGraphBuilder graph,
			out List<FileItem> normalFiles,
			out List<FileItem> adaptiveFiles)
		{
			normalFiles = [];
			adaptiveFiles = [];

			if (!target.bUseAdaptiveUnityBuild || target.bStressTestUnity)
			{
				normalFiles = cppFiles;
				return;
			}

			HashSet<FileItem> headerFilesInWorkingSet = [.. headerFiles.Where(workingSet.Contains)];

			// Figure out which uniquely-named header files are in the working set.
			// Unique names are important to avoid ambiguity about which header a source file includes.
			Dictionary<string, FileItem> nameToHeaderFileInWorkingSet = [];
			List<string> duplicateHeaderNames = [];
			HashSet<string> headerNames = [];
			foreach (FileItem headerFile in headerFiles)
			{
				string headerFileName = headerFile.Location.GetFileName();
				if (!headerNames.Add(headerFileName))
				{
					duplicateHeaderNames.Add(headerFileName);
				}
				else if (headerFilesInWorkingSet.Contains(headerFile))
				{
					nameToHeaderFileInWorkingSet[headerFileName] = headerFile;
				}
			}
			foreach (string name in duplicateHeaderNames)
			{
				nameToHeaderFileInWorkingSet.Remove(name);
			}

			HashSet<FileItem> unhandledHeaderFilesInWorkingSet = [.. headerFilesInWorkingSet];

			// Add source files to the adaptive set if they or their first included header are in the working set.
			foreach (FileItem cppFile in cppFiles)
			{
				bool headerInWorkingSet = false;
				if (cppFile.Name.EndsWith(".gen.cpp", StringComparison.Ordinal))
				{
					// Ignore these files, does not need to be in adapt 
				}
				else if (compileEnvironment.MetadataCache.GetFirstInclude(cppFile) is string firstInclude &&
					nameToHeaderFileInWorkingSet.TryGetValue(Path.GetFileName(firstInclude), out FileItem? headerFile))
				{
					headerInWorkingSet = true;
					unhandledHeaderFilesInWorkingSet.Remove(headerFile);
				}

				bool adaptive = (headerInWorkingSet || workingSet.Contains(cppFile)) && !compileEnvironment.FileMatchesExtraGeneratedCPPTypes(cppFile.FullName);
				List<FileItem> files = adaptive ? adaptiveFiles : normalFiles;
				files.Add(cppFile);
			}

			// Add adaptive files to the working set that will invalidate the makefile if it changes.
			foreach (FileItem file in adaptiveFiles)
			{
				graph.AddFileToWorkingSet(file);
			}

			// We also need to add the headers since we don't want to invalidate makefile if they are changing
			foreach (FileItem file in headerFilesInWorkingSet)
			{
				graph.AddFileToWorkingSet(file);
			}

			// Add header files in the working set to the adaptive files if they are not the first include of a source file.
			if (target.bAdaptiveUnityCompilesHeaderFiles)
			{
				foreach (FileItem headerFile in unhandledHeaderFilesInWorkingSet)
				{
					// If file is skipped by header units it means they can't be compiled by themselves and we must skip them too
					if (compileEnvironment.MetadataCache.GetHeaderUnitType(headerFile) != HeaderUnitType.Valid)
					{
						continue;
					}

					using StringWriter outputHeaderCPPWriter = new();
					outputHeaderCPPWriter.WriteLine("// This file is automatically generated at compile-time to include a modified header file.");
					outputHeaderCPPWriter.WriteLine($"#include \"{GetIncludePath(headerFile, compileEnvironment)}\"");

					string headerCPPFileName = $"{headerFile.Location.GetFileNameWithoutExtension()}.h.cpp";
					FileReference headerCPPFilePath = FileReference.Combine(intermediateDirectory, headerCPPFileName);

					adaptiveFiles.Add(graph.CreateIntermediateTextFile(headerCPPFilePath, outputHeaderCPPWriter.ToString()));
				}
			}

			HashSet<FileItem> candidateAdaptiveFiles = [];
			candidateAdaptiveFiles.UnionWith(cppFiles);
			candidateAdaptiveFiles.UnionWith(headerFiles);
			candidateAdaptiveFiles.ExceptWith(adaptiveFiles);
			candidateAdaptiveFiles.ExceptWith(headerFilesInWorkingSet);

			foreach (FileItem file in candidateAdaptiveFiles)
			{
				graph.AddCandidateForWorkingSet(file);
			}
		}
	}
}
