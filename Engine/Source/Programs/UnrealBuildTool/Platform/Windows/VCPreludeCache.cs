// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Caches predefined state ("prelude") for compiler versions and options
	/// </summary>
	static class VCPreludeCache
	{
		/// <summary>
		/// Set of options which can influence the prelude state. Any options matching entries in this set will be used to generate a separate prelude file.
		/// </summary>
		static readonly HashSet<string> s_filterArguments = new(StringComparer.OrdinalIgnoreCase)
		{
			"/EH",  // Exception handling mode
			"/GR",  // RTTI settings
			"/MD",  // Multithreaded DLL runtime library
			"/MDd", // Multithreaded debug DLL runtime library
			"/MT",  // Multithreaded static runtime library
			"/MTd", // Multithreaded debug static runtime library
		};

		/// <summary>
		/// Object used for ensuring only one thread can create items in the cache at once
		/// </summary>
		static readonly Lock s_lockObject = new();

		/// <summary>
		/// File containing a list of macros to be used to generate a prelude file
		/// </summary>
		static readonly FileReference s_macroNamesFile = FileReference.Combine(Unreal.EngineDirectory, "Build", "Windows", "PreludeMacros.txt");

		/// <summary>
		/// Base directory for the cache
		/// </summary>
		static readonly DirectoryReference s_preludeCacheDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Saved", "UnrealBuildTool", "Prelude", "MSVC");

		/// <summary>
		/// The parsed list of macros
		/// </summary>
		static readonly List<string> s_macroNames = [];

		/// <summary>
		/// Path to the file used to generate prelude headers
		/// </summary>
		static FileReference? s_preludeGeneratorFile;

		/// <summary>
		/// Cached mapping from compiler filename to its version string
		/// </summary>
		static readonly Dictionary<FileReference, string> s_compilerExeToVersion = [];

		/// <summary>
		/// Get the prelude file (or create it) for the given compiler executable and set of options
		/// </summary>
		/// <param name="compiler">Path to the compiler executable</param>
		/// <param name="arguments">Command line arguments for generating the prelude file</param>
		/// <returns>Path to the prelude file</returns>
		public static FileReference GetPreludeHeader(FileReference compiler, List<string> arguments)
		{
			// Cache the compiler version
			string? compilerVersion;
			lock (s_compilerExeToVersion)
			{
				if (!s_compilerExeToVersion.TryGetValue(compiler, out compilerVersion))
				{
					FileVersionInfo versionInfo = FileVersionInfo.GetVersionInfo(compiler.FullName);
					compilerVersion = String.Format("{0} {1}", versionInfo.ProductName, versionInfo.ProductVersion);
				}
			}

			// Cache the macro list
			lock (s_macroNames)
			{
				if (s_macroNames.Count == 0)
				{
					string[] macroListLines = FileReference.ReadAllLines(s_macroNamesFile);
					foreach (string macroListLine in macroListLines)
					{
						string macroName = macroListLine.Trim();
						if (macroName.Length > 0 && macroName[0] != ';')
						{
							s_macroNames.Add(macroName);
						}
					}
				}
			}

			// Create a digest from the command line
			string commandLine = String.Join(" ", arguments.Where(x => s_filterArguments.Contains(x)).OrderBy(x => x));
			ContentHash digest = ContentHash.SHA1(String.Format("{0}\n{1}\n{2}", compilerVersion, commandLine, String.Join("\n", s_macroNames)));

			// Get the prelude file
			FileReference preludeHeader = FileReference.Combine(s_preludeCacheDir, String.Format("{0}.h", digest));
			if (!FileReference.Exists(preludeHeader))
			{
				lock (s_lockObject)
				{
					if (!FileReference.Exists(preludeHeader))
					{
						CreatePreludeHeader(preludeHeader, compiler, compilerVersion, commandLine);
					}
				}
			}
			return preludeHeader;
		}

		/// <summary>
		/// Creates a prelude header
		/// </summary>
		/// <param name="preludeHeader">Path to the file to create</param>
		/// <param name="compiler">Path to the compiler</param>
		/// <param name="compilerVersion">Version number of the compiler</param>
		/// <param name="commandLine">Command line arguments used to generate the header</param>
		static void CreatePreludeHeader(FileReference preludeHeader, FileReference compiler, string compilerVersion, string commandLine)
		{
			// Make sure the cache directory exists
			DirectoryReference.CreateDirectory(s_preludeCacheDir);

			// Make sure the prelude generator file exists
			if (s_preludeGeneratorFile == null)
			{
				s_preludeGeneratorFile = FileReference.Combine(s_preludeCacheDir, "PreludeGenerator.cpp");
				using (StreamWriter writer = new(s_preludeGeneratorFile.FullName))
				{
					writer.WriteLine("#define STRINGIZE_2(x) #x");
					writer.WriteLine("#define STRINGIZE(x) STRINGIZE_2(x)");
					foreach (string macroName in s_macroNames)
					{
						writer.WriteLine("");
						writer.WriteLine("#ifdef {0}", macroName);
						writer.WriteLine("#pragma message(\"#define {0} \" STRINGIZE({0}))", macroName);
						writer.WriteLine("#endif");
					}
				}
			}

			// Invoke the compiler and capture the output
			using (ManagedProcessGroup processGroup = new())
			{
				string fullCommandLine = String.Format("{0} /nologo /c {1}", commandLine, Utils.MakePathSafeToUseWithCommandLine(s_preludeGeneratorFile.FullName));
				using (ManagedProcess process = new(processGroup, compiler.FullName, fullCommandLine, s_preludeCacheDir.FullName, null, null, ProcessPriorityClass.Normal))
				{
					// Filter the output
					FileReference tempPreludeFile = new(preludeHeader.FullName + ".temp");
					using (StreamWriter writer = new(tempPreludeFile.FullName))
					{
						writer.WriteLine("// Compiler: {0}", compilerVersion);
						writer.WriteLine("// Arguments: {0}", commandLine);
						writer.WriteLine();

						string? line;
						while (process.TryReadLine(out line))
						{
							line = line.Trim();
							if (line.Length > 0)
							{
								if (line.StartsWith("#define", StringComparison.Ordinal))
								{
									writer.WriteLine(line);
								}
								else if (line.Trim() != s_preludeGeneratorFile.GetFileName())
								{
									throw new BuildException("Unexpected output from compiler: {0}", line);
								}
							}
						}
					}
					FileReference.Move(tempPreludeFile, preludeHeader);
				}
			}
		}
	}
}
