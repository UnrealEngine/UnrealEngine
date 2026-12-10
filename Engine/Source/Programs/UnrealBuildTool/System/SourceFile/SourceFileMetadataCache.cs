// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// The header unit type markup is used for multiple things:
	/// 1. To figure out if a header can be compiled by itself or not. Many includes are included in the middle of other includes and those can never be compiled by themselves
	///    This markup is used by both msvc header unit feature and IWYU toolchain
	/// 2. Tell if the header even supports being part of a header unit. If it does not support it will also prevent all includes including it from producing a header unit
	/// This is how to markup in headers to provide above info:
	///    // HEADER_UNIT_SKIP - Here you can write why this file can't be compiled standalone
	///    // HEADER_UNIT_UNSUPPORTED - Here you can write why this file can't be part of header units.
	/// </summary>
	enum HeaderUnitType
	{
		Valid = 0,
		Unsupported = 1,
		Skip = 2,
		Ignore = 3
	}

	/// <summary>
	/// Caches information about C++ source files; whether they contain reflection markup, what the first included header is, and so on.
	/// </summary>
	class SourceFileMetadataCache
	{
		/// <summary>
		/// Source(cpp/c) file info
		/// </summary>
		class SourceFileInfo
		{
			/// <summary>
			/// Last write time of the file when the data was cached
			/// </summary>
			public long LastWriteTimeUtc;

			/// <summary>
			/// Contents of the include directive
			/// </summary>
			public string? IncludeText;

			/// <summary>
			/// List of files this particular file is inlining
			/// </summary>
			public List<string> InlinedFileNames = [];
		}

		/// <summary>
		/// Header file info
		/// </summary>
		class HeaderFileInfo
		{
			/// <summary>
			/// Last write time of the file when the data was cached
			/// </summary>
			public long LastWriteTimeUtc;

			/// <summary>
			/// Whether or not the file contains reflection markup
			/// </summary>
			public bool ContainsMarkup;

			/// <summary>
			/// Whether or not the file has types that use DLL export/import defines
			/// </summary>
			public bool UsesAPIDefine;

			/// <summary>
			/// List of includes that header contains
			/// </summary>
			public List<string>? Includes;

			public HeaderUnitType UnitType;
		}

		/// <summary>
		/// The current file version
		/// </summary>
		public const int CurrentVersion = 8;

		/// <summary>
		/// Location of this dependency cache
		/// </summary>
		readonly FileReference _location;

		/// <summary>
		/// Directory for files to cache dependencies for.
		/// </summary>
		readonly DirectoryReference _baseDirectory;

		/// <summary>
		/// The parent cache.
		/// </summary>
		readonly SourceFileMetadataCache? _parent;

		/// <summary>
		/// Map from file item to source file info
		/// </summary>
		readonly ConcurrentDictionary<FileItem, SourceFileInfo> _fileToSourceFileInfo = new();

		/// <summary>
		/// Map from file item to header file info
		/// </summary>
		readonly ConcurrentDictionary<FileItem, HeaderFileInfo> _fileToHeaderFileInfo = new();

		/// <summary>
		/// Whether the cache has been modified and needs to be saved
		/// </summary>
		bool _modified;

		/// <summary>
		/// Logger for output
		/// </summary>
		readonly ILogger _logger;

		/// <summary>
		/// Regex that matches C++ code with UObject declarations which we will need to generated code for.
		/// </summary>
		static readonly Regex s_reflectionMarkupRegex = new("^\\s*(UCLASS|USTRUCT|UENUM|UINTERFACE|UDELEGATE|UPARTIAL|VMODULE)\\b", RegexOptions.Compiled);

		/// <summary>
		/// Regex that matches #include UE_INLINE_GENERATED_CPP_BY_NAME(****) statements.
		/// </summary>
		static readonly Regex s_inlineReflectionMarkupRegex = new("^\\s*#\\s*include\\s*UE_INLINE_GENERATED_CPP_BY_NAME\\((.+)\\)", RegexOptions.Compiled | RegexOptions.Multiline);

		/// <summary>
		/// Regex that matches #include statements.
		/// </summary>
		static readonly Regex s_includeRegex = new("^[ \t]*#[ \t]*include[ \t]*[<\"](?<HeaderFile>[^\">]*)[\">]", RegexOptions.Compiled | RegexOptions.Singleline | RegexOptions.ExplicitCapture);

		/// <summary>
		/// Regex that matches #import directives in mm files
		/// </summary>
		static readonly Regex s_importRegex = new("^[ \t]*#[ \t]*import[ \t]*[<\"](?<HeaderFile>[^\">]*)[\">]", RegexOptions.Compiled | RegexOptions.Singleline | RegexOptions.ExplicitCapture);

		/// <summary>
		/// Static cache of all constructed dependency caches
		/// </summary>
		static readonly ConcurrentDictionary<FileReference, Lazy<SourceFileMetadataCache>> s_caches = new();

		/// <summary>
		/// Constructs a dependency cache. This method is private; call CppDependencyCache.Create() to create a cache hierarchy for a given project.
		/// </summary>
		/// <param name="location">File to store the cache</param>
		/// <param name="baseDir">Base directory for files that this cache should store data for</param>
		/// <param name="parent">The parent cache to use</param>
		/// <param name="logger">Logger for output</param>
		private SourceFileMetadataCache(FileReference location, DirectoryReference baseDir, SourceFileMetadataCache? parent, ILogger logger)
		{
			_location = location;
			_baseDirectory = baseDir;
			_parent = parent;
			_logger = logger;

			if (FileReference.Exists(location))
			{
				using (UbtTracer.StartActiveSpan("Reading source file metadata cache"))
				{
					Read();
				}
			}
		}

		/// <summary>
		/// Returns a SourceFileInfo struct for a file (and parse the file if not already cached)
		/// </summary>
		/// <param name="sourceFile">The file to parse</param>
		/// <returns>SourceFileInfo for file</returns>
		SourceFileInfo GetSourceFileInfo(FileItem sourceFile)
		{
			if (_parent != null && !sourceFile.Location.IsUnderDirectory(_baseDirectory))
			{
				return _parent.GetSourceFileInfo(sourceFile);
			}
			else
			{
				SourceFileInfo UpdateSourceFileInfo(FileItem sourceFile)
				{
					SourceFileInfo sourceFileInfo = new();
					string fileText = FileReference.ReadAllText(sourceFile.Location);
					string[] fileTextLines = fileText.Split('\n');

					sourceFileInfo.LastWriteTimeUtc = sourceFile.LastWriteTimeUtc.Ticks;

					// Inline reflection data
					MatchCollection fileMatches = s_inlineReflectionMarkupRegex.Matches(fileText);
					foreach (Match match in fileMatches)
					{
						sourceFileInfo.InlinedFileNames.Add(match.Groups[1].Value);
					}

					sourceFileInfo.IncludeText = ParseFirstInclude(sourceFile, fileTextLines);

					_modified = true;
					return sourceFileInfo;
				}

				return _fileToSourceFileInfo.AddOrUpdate(sourceFile, _ =>
				{
					return UpdateSourceFileInfo(sourceFile);
				},
				(k, v) =>
				{
					if (sourceFile.LastWriteTimeUtc.Ticks > v.LastWriteTimeUtc)
					{
						return UpdateSourceFileInfo(sourceFile);
					}
					return v;
				}
				);
			}
		}

		/// <summary>
		/// Parse the first include directive from a source file
		/// </summary>
		/// <param name="sourceFile">The source file to parse</param>
		/// <param name="fileToSourceFileFileText">The source file contents</param>
		/// <returns>The first include directive</returns>
		static string? ParseFirstInclude(FileItem sourceFile, string[] fileToSourceFileFileText)
		{
			bool matchImport = sourceFile.HasExtension(".m") || sourceFile.HasExtension(".mm");
			foreach (string line in fileToSourceFileFileText)
			{
				if (line == null)
				{
					return null;
				}

				Match includeMatch = s_includeRegex.Match(line);
				if (includeMatch.Success)
				{
					return includeMatch.Groups[1].Value;
				}

				if (matchImport)
				{
					Match importMatch = s_importRegex.Match(line);
					if (importMatch.Success)
					{
						return importMatch.Groups[1].Value;
					}
				}
			}
			return null;
		}

		HeaderFileInfo GetHeaderFileInfo(FileItem headerFile)
		{
			if (_parent != null && !headerFile.Location.IsUnderDirectory(_baseDirectory))
			{
				return _parent.GetHeaderFileInfo(headerFile);
			}
			else
			{
				Func<FileItem, HeaderFileInfo> updateHeaderFileInfo = (FileItem headerFile) =>
				{
					HeaderFileInfo headerFileInfo = new();
					string fileText = FileReference.ReadAllText(headerFile.Location);
					string[] fileTextLines = fileText.Split('\n');

					headerFileInfo.LastWriteTimeUtc = headerFile.LastWriteTimeUtc.Ticks;

					ParseHeader(headerFileInfo, fileTextLines);

					_modified = true;
					return headerFileInfo;
				};

				return _fileToHeaderFileInfo.AddOrUpdate(headerFile, _ =>
				{
					return updateHeaderFileInfo(headerFile);
				},
				(k, v) =>
				{
					if (headerFile.LastWriteTimeUtc.Ticks > v.LastWriteTimeUtc)
					{
						return updateHeaderFileInfo(headerFile);
					}
					return v;
				}
				);
			}
		}

		/// <summary>
		/// Read entire header file to find markup and includes
		/// </summary>
		/// <returns>A HeaderInfo struct containing information about header</returns>
		private static void ParseHeader(HeaderFileInfo headerFileInfo, string[] fileText)
		{
			bool containsMarkup = false;
			bool usesAPIDefine = false;
			int insideDeprecationScope = 0;

			SortedSet<string> includes = [];
			foreach (string line in fileText)
			{
				if (!usesAPIDefine)
				{
					usesAPIDefine = line.Contains("_API", StringComparison.Ordinal);
				}

				if (!containsMarkup)
				{
					containsMarkup = s_reflectionMarkupRegex.IsMatch(line);
				}

				ReadOnlySpan<char> lineSpan = line.AsSpan().TrimStart();
				if (lineSpan.StartsWith("#include") && insideDeprecationScope == 0)
				{
					ReadOnlySpan<char> includeSpan = lineSpan.Slice("#include".Length).TrimStart();
					if (includeSpan.IsEmpty)
					{
						continue;
					}
					char endChar;
					bool trimQuotation = true;
					if (includeSpan[0] == '"')
					{
						endChar = '"';
					}
					else if (includeSpan[0] == '<')
					{
						endChar = '>';
					}
					else
					{
						endChar = ')';
						trimQuotation = false;
					}

					if (trimQuotation)
					{
						includeSpan = includeSpan.Slice(1);
					}

					if (includeSpan.Contains("HEADER_UNIT_IGNORE", StringComparison.OrdinalIgnoreCase))
					{
						continue;
					}

					int endIndex = includeSpan.IndexOf(endChar);

					if (endIndex == -1)
					{
						continue;
					}

					// This will include the ')' at the end
					if (!trimQuotation)
					{
						endIndex++;
					}

					includeSpan = includeSpan.Slice(0, endIndex);
					includes.Add(includeSpan.ToString());
				}
				else if (insideDeprecationScope != 0)
				{
					if (lineSpan.StartsWith("#endif"))
					{
						--insideDeprecationScope;
					}
					else if (lineSpan.StartsWith("#if"))
					{
						++insideDeprecationScope;
					}
				}
				else if (lineSpan.StartsWith("#if"))
				{
					if (line.Contains("UE_ENABLE_INCLUDE_ORDER_DEPRECATED_", StringComparison.CurrentCulture))
					{
						++insideDeprecationScope;
					}
				}
				else if (lineSpan.StartsWith("UE_DEPRECATED_HEADER"))
				{
					headerFileInfo.UnitType = HeaderUnitType.Skip;
				}
				else
				{
					int headerUnitIndex = line.IndexOf("HEADER_UNIT_", StringComparison.Ordinal);
					if (headerUnitIndex != -1)
					{
						ReadOnlySpan<char> span = line.AsSpan(headerUnitIndex + "HEADER_UNIT_".Length);
						if (span.StartsWith("UNSUPPORTED"))
						{
							headerFileInfo.UnitType = HeaderUnitType.Unsupported;
						}
						else if (span.StartsWith("SKIP"))
						{
							headerFileInfo.UnitType = HeaderUnitType.Skip;
						}
					}
				}
			}

			headerFileInfo.ContainsMarkup = containsMarkup;
			headerFileInfo.UsesAPIDefine = usesAPIDefine;
			headerFileInfo.Includes = [.. includes];
		}

		/// <summary>
		/// Gets the first included file from a source file
		/// </summary>
		/// <param name="sourceFile">The source file to parse</param>
		/// <returns>Text from the first include directive. Null if the file did not contain any include directives.</returns>
		public string? GetFirstInclude(FileItem sourceFile)
		{
			return GetSourceFileInfo(sourceFile).IncludeText;
		}

		/// <summary>
		/// Returns a list of inlined generated cpps that this source file contains.
		/// </summary>
		/// <param name="sourceFile">The source file to parse</param>
		/// <returns>List of marked files this source file contains</returns>
		public IList<string> GetListOfInlinedGeneratedCppFiles(FileItem sourceFile)
		{
			return GetSourceFileInfo(sourceFile).InlinedFileNames;
		}

		/// <summary>
		/// Determines whether the given file contains reflection markup
		/// </summary>
		/// <param name="headerFile">The source file to parse</param>
		/// <returns>True if the file contains reflection markup</returns>
		public bool ContainsReflectionMarkup(FileItem headerFile)
		{
			return GetHeaderFileInfo(headerFile).ContainsMarkup;
		}

		/// <summary>
		/// Determines whether the given file uses the *_API define
		/// </summary>
		/// <param name="headerFile">The source file to parse</param>
		/// <returns>True if the file uses the *_API define</returns>
		public bool UsesAPIDefine(FileItem headerFile)
		{
			return GetHeaderFileInfo(headerFile).UsesAPIDefine;
		}

		/// <summary>
		/// Returns header unit type for a header file (and parse the file if not already cached)
		/// </summary>
		/// <param name="headerFile">The header file to parse</param>
		/// <returns>Header unit type</returns>
		public HeaderUnitType GetHeaderUnitType(FileItem headerFile)
		{
			return GetHeaderFileInfo(headerFile).UnitType;
		}

		/// <summary>
		/// Returns all #includes existing inside a header file (and parse the file if not already cached)
		/// </summary>
		/// <param name="headerFile">The header file to parse</param>
		/// <returns>List of includes</returns>
		public List<string> GetHeaderIncludes(FileItem headerFile)
		{
			return GetHeaderFileInfo(headerFile).Includes!;
		}

		/// <summary>
		/// Creates a cache hierarchy for a particular target
		/// </summary>
		/// <param name="projectFile">Project file for the target being built</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Dependency cache hierarchy for the given project</returns>
		public static SourceFileMetadataCache CreateHierarchy(FileReference? projectFile, ILogger logger)
		{
			SourceFileMetadataCache? cache = null;

			if (projectFile == null || !Unreal.IsEngineInstalled())
			{
				FileReference engineCacheLocation = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "Build", "SourceFileCache.bin");
				cache = FindOrAddCache(engineCacheLocation, Unreal.EngineDirectory, cache, logger);
			}

			if (projectFile != null)
			{
				FileReference projectCacheLocation = FileReference.Combine(projectFile.Directory, "Intermediate", "Build", "SourceFileCache.bin");
				cache = FindOrAddCache(projectCacheLocation, projectFile.Directory, cache, logger);
			}

			return cache!;
		}

		/// <summary>
		/// Enumerates all the locations of metadata caches for the given target
		/// </summary>
		/// <param name="projectFile">Project file for the target being built</param>
		/// <returns>Dependency cache hierarchy for the given project</returns>
		public static IEnumerable<FileReference> GetFilesToClean(FileReference? projectFile)
		{
			if (projectFile == null || !Unreal.IsEngineInstalled())
			{
				yield return FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "Build", "SourceFileCache.bin");
			}
			if (projectFile != null)
			{
				yield return FileReference.Combine(projectFile.Directory, "Intermediate", "Build", "SourceFileCache.bin");
			}
		}

		/// <summary>
		/// Reads a cache from the given location, or creates it with the given settings
		/// </summary>
		/// <param name="location">File to store the cache</param>
		/// <param name="baseDirectory">Base directory for files that this cache should store data for</param>
		/// <param name="parent">The parent cache to use</param>
		/// <param name="logger"></param>
		/// <returns>Reference to a dependency cache with the given settings</returns>
		static SourceFileMetadataCache FindOrAddCache(FileReference location, DirectoryReference baseDirectory, SourceFileMetadataCache? parent, ILogger logger)
		{
			SourceFileMetadataCache cache = s_caches.GetOrAdd(location, new Lazy<SourceFileMetadataCache>(() =>
			{
				return new SourceFileMetadataCache(location, baseDirectory, parent, logger);
				;
			})).Value;

			Debug.Assert(cache._baseDirectory == baseDirectory);
			Debug.Assert(cache._parent == parent);

			return cache;
		}

		/// <summary>
		/// Save all the caches that have been modified
		/// </summary>
		public static void SaveAll()
		{
			Parallel.ForEach(s_caches.Values, cacheLazy =>
			{
				SourceFileMetadataCache cache = cacheLazy.Value;
				if (cache._modified)
				{
					cache.Write();
				}
			});
		}

		/// <summary>
		/// Reads data for this dependency cache from disk
		/// </summary>
		private void Read()
		{
			try
			{
				using (BinaryArchiveReader reader = new(_location))
				{
					int version = reader.ReadInt();
					if (version != CurrentVersion)
					{
						_logger.LogDebug("Unable to read dependency cache from {File}; version {Version} vs current {CurrentVersion}", _location, version, CurrentVersion);
						return;
					}

					int fileToMarkupFlagCount = reader.ReadInt();
					for (int idx = 0; idx < fileToMarkupFlagCount; idx++)
					{
						FileItem file = reader.ReadCompactFileItem();

						HeaderFileInfo headerFileInfo = new();
						headerFileInfo.LastWriteTimeUtc = reader.ReadLong();
						headerFileInfo.ContainsMarkup = reader.ReadBool();
						headerFileInfo.UsesAPIDefine = reader.ReadBool();
						headerFileInfo.UnitType = (HeaderUnitType)reader.ReadByte();
						headerFileInfo.Includes = reader.ReadList(() => reader.ReadString())!;

						_fileToHeaderFileInfo[file] = headerFileInfo;
					}

					int fileToInlineMarkupFlagCount = reader.ReadInt();
					for (int idx = 0; idx < fileToInlineMarkupFlagCount; idx++)
					{
						FileItem file = reader.ReadCompactFileItem();

						SourceFileInfo sourceFileInfo = new();
						sourceFileInfo.LastWriteTimeUtc = reader.ReadLong();
						sourceFileInfo.IncludeText = reader.ReadString();
						sourceFileInfo.InlinedFileNames = reader.ReadList(() => reader.ReadString())!;

						_fileToSourceFileInfo[file] = sourceFileInfo;
					}
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning("Unable to read {Location}. See log for additional information.", _location);
				_logger.LogDebug(ex, "{Ex}", ExceptionUtils.FormatExceptionDetails(ex));
			}
		}

		/// <summary>
		/// Writes data for this dependency cache to disk
		/// </summary>
		private void Write()
		{
			DirectoryReference.CreateDirectory(_location.Directory);
			using (FileStream stream = File.Open(_location.FullName, FileMode.Create, FileAccess.Write, FileShare.Read))
			{
				using (BinaryArchiveWriter writer = new(stream))
				{
					writer.WriteInt(CurrentVersion);

					writer.WriteInt(_fileToHeaderFileInfo.Count);
					foreach (KeyValuePair<FileItem, HeaderFileInfo> pair in _fileToHeaderFileInfo)
					{
						writer.WriteCompactFileItem(pair.Key);
						writer.WriteLong(pair.Value.LastWriteTimeUtc);
						writer.WriteBool(pair.Value.ContainsMarkup);
						writer.WriteBool(pair.Value.UsesAPIDefine);
						writer.WriteByte((byte)pair.Value.UnitType);
						writer.WriteList(pair.Value.Includes, item => writer.WriteString(item));
					}

					writer.WriteInt(_fileToSourceFileInfo.Count);
					foreach (KeyValuePair<FileItem, SourceFileInfo> pair in _fileToSourceFileInfo)
					{
						writer.WriteCompactFileItem(pair.Key);
						writer.WriteLong(pair.Value.LastWriteTimeUtc);
						writer.WriteString(pair.Value.IncludeText);
						writer.WriteList(pair.Value.InlinedFileNames, item => writer.WriteString(item));
					}
				}
			}
			_modified = false;
		}
	}
}
