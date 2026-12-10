// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Reflection;
using System.Text;
using EpicGames.Core;
using EpicGames.LogMatchers;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.Emit;
using Microsoft.CodeAnalysis.Text;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Methods for dynamically compiling C# source files
	/// </summary>
	public static class DynamicCompilation
	{
		/// <summary>
		/// Checks to see if the assembly needs compilation
		/// </summary>
		/// <param name="sourceFiles">Set of source files</param>
		/// <param name="assemblyManifestFilePath">File containing information about this assembly, like which source files it was built with and engine version</param>
		/// <param name="outputAssemblyPath">Output path for the assembly</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the assembly needs to be built</returns>
		private static bool RequiresCompilation(IEnumerable<FileReference> sourceFiles, FileReference assemblyManifestFilePath, FileReference outputAssemblyPath, ILogger logger)
		{
			// Do not compile the file if it's installed
			if (Unreal.IsFileInstalled(outputAssemblyPath))
			{
				logger.LogDebug("Skipping {OutputAssemblyPath}: File is installed", outputAssemblyPath);
				return false;
			}

			// Check to see if we already have a compiled assembly file on disk
			FileItem outputAssemblyInfo = FileItem.GetItemByFileReference(outputAssemblyPath);
			if (!outputAssemblyInfo.Exists)
			{
				logger.LogDebug("Compiling {OutputAssemblyPath}: Assembly does not exist", outputAssemblyPath);
				return true;
			}

			// Check the time stamp of the UnrealBuildTool assembly.  If Unreal Build Tool was compiled more
			// recently than the dynamically-compiled assembly, then we'll always recompile it.  This is
			// because Unreal Build Tool's code may have changed in such a way that invalidate these
			// previously-compiled assembly files.
			FileItem unrealBuildToolDllItem = FileItem.GetItemByFileReference(Unreal.UnrealBuildToolDllPath);
			if (unrealBuildToolDllItem.LastWriteTimeUtc > outputAssemblyInfo.LastWriteTimeUtc)
			{
				logger.LogDebug("Compiling {OutputAssemblyPath}: {UnrealBuildToolDllItemName} is newer", outputAssemblyPath, unrealBuildToolDllItem.Name);
				return true;
			}

			// Make sure we have a manifest of source files used to compile the output assembly.  If it doesn't exist
			// for some reason (not an expected case) then we'll need to recompile.
			FileItem assemblySourceListFile = FileItem.GetItemByFileReference(assemblyManifestFilePath);
			if (!assemblySourceListFile.Exists)
			{
				logger.LogDebug("Compiling {OutputAssemblyPath}: Missing source file list ({AssemblyManifestFilePath})", outputAssemblyPath, assemblyManifestFilePath);
				return true;
			}

			JsonObject manifest;
			try
			{
				manifest = JsonObject.Read(assemblyManifestFilePath);
			}
			catch (Exception)
			{
				logger.LogDebug("Compiling {OutputAssemblyPath}: Error reading source file list ({AssemblyManifestFilePath})", outputAssemblyPath, assemblyManifestFilePath);
				return true;
			}

			// check if the engine version is different
			string engineVersionManifest = manifest.GetStringField("EngineVersion");
			string engineVersionCurrent = FormatVersionNumber(ReadOnlyBuildVersion.Current);
			if (engineVersionManifest != engineVersionCurrent)
			{
				logger.LogDebug("Compiling {OutputAssemblyPath}: Engine Version changed from {EngineVersionManifest} to {EngineVersionCurrent}", outputAssemblyPath, engineVersionManifest, engineVersionCurrent);
				return true;
			}

			// Make sure the source files we're compiling are the same as the source files that were compiled
			// for the assembly that we want to load
			HashSet<FileItem> currentSourceFileItems = [];
			foreach (string line in manifest.GetStringArrayField("SourceFiles"))
			{
				currentSourceFileItems.Add(FileItem.GetItemByPath(line));
			}

			// Get the new source files
			HashSet<FileItem> sourceFileItems = [];
			foreach (FileReference sourceFile in sourceFiles)
			{
				sourceFileItems.Add(FileItem.GetItemByFileReference(sourceFile));
			}

			// Check if there are any differences between the sets
			foreach (FileItem currentSourceFileItem in currentSourceFileItems)
			{
				if (!sourceFileItems.Contains(currentSourceFileItem))
				{
					logger.LogDebug("Compiling {OutputAssemblyPath}: Removed source file ({CurrentSourceFileItem})", outputAssemblyPath, currentSourceFileItem);
					return true;
				}
			}
			foreach (FileItem sourceFileItem in sourceFileItems)
			{
				if (!currentSourceFileItems.Contains(sourceFileItem))
				{
					logger.LogDebug("Compiling {OutputAssemblyPath}: Added source file ({SourceFileItem})", outputAssemblyPath, sourceFileItem);
					return true;
				}
			}

			// Check if any of the timestamps are newer
			foreach (FileItem sourceFileItem in sourceFileItems)
			{
				if (sourceFileItem.LastWriteTimeUtc > outputAssemblyInfo.LastWriteTimeUtc)
				{
					logger.LogDebug("Compiling {OutputAssemblyPath}: {SourceFileItem} is newer", outputAssemblyPath, sourceFileItem);
					return true;
				}
			}

			return false;
		}

		private static void LogDiagnostics(IEnumerable<Diagnostic> diagnostics, ILogger logger)
		{
			using LogEventParser parser = new(logger);
			parser.AddMatchers(LogMatcherCollections.UBTMatchers);

			foreach (Diagnostic diag in diagnostics)
			{
				switch (diag.Severity)
				{
					// Diagnostics are pre-formatted suitable for Visual Studio consumption - print them without an additional severity prefix
					case DiagnosticSeverity.Error:
						{
							parser.WriteLine(diag.ToString());
							break;
						}
					case DiagnosticSeverity.Hidden:
						{
							break;
						}
					case DiagnosticSeverity.Warning:
						{
							parser.WriteLine(diag.ToString());
							break;
						}
					case DiagnosticSeverity.Info:
						{
							parser.WriteLine(diag.ToString());
							break;
						}
				}
			}
		}

		private static SyntaxTree ParseSyntaxTree(FileReference sourceFileName, CSharpParseOptions parseOptions, CancellationToken cancellationToken)
		{
			using FileStream fs = File.OpenRead(sourceFileName.FullName);
			SourceText text = SourceText.From(fs, encoding: Encoding.UTF8, canBeEmbedded: true);
			return CSharpSyntaxTree.ParseText(text, parseOptions, path: sourceFileName.FullName, cancellationToken: cancellationToken);
		}

		private static async Task<IEnumerable<SyntaxTree>> ParseSyntaxTreesAsync(IEnumerable<FileReference> sourceFileNames, IEnumerable<string>? preprocessorDefines, CancellationToken cancellationToken)
		{
			CSharpParseOptions parseOptions = new(
				 languageVersion: LanguageVersion.CSharp12, // Prefer specific version, faster than using Latest due to version probing
				 kind: SourceCodeKind.Regular,
				 preprocessorSymbols: preprocessorDefines,
				 documentationMode: DocumentationMode.None);

			ConcurrentBag<SyntaxTree> trees = [];
			int dop = Math.Max(1, Environment.ProcessorCount - 1);

			await Parallel.ForEachAsync(sourceFileNames, new ParallelOptions { MaxDegreeOfParallelism = dop, CancellationToken = cancellationToken },
				(f, token) =>
				{
					trees.Add(ParseSyntaxTree(f, parseOptions, token));
					return ValueTask.CompletedTask;
				});
			return [.. trees.OrderBy(t => t.FilePath)];
		}

		/// <summary>
		/// Opens a compiler output for writing, naming the processes that hold it if it is locked
		/// </summary>
		private static FileStream OpenOutputFile(FileReference location)
		{
			try
			{
				return FileReference.Open(location, FileMode.Create);
			}
			catch (IOException ex) when (ExceptionUtils.GetContext(ex).Any())
			{
				throw new BuildLogEventException(ex, "{File} is out of date but cannot be overwritten because it is in use. Wait for the processes using it to exit and try again.", location);
			}
		}

		private static async Task<Assembly?> CompileAssemblyAsync(FileReference outputAssemblyPath, IEnumerable<FileReference> sourceFileNames, ILogger logger, IEnumerable<string>? referencedAssembies, IEnumerable<string>? preprocessorDefines = null, bool treatWarningsAsErrors = false)
		{
			IEnumerable<SyntaxTree> syntaxTrees = await ParseSyntaxTreesAsync(sourceFileNames, preprocessorDefines, default);

			// Check for errors
			{
				IEnumerable<Diagnostic> syntaxTreeErrors = syntaxTrees.SelectMany(x => x.GetDiagnostics());
				if (syntaxTreeErrors.Where(x => x.Severity == DiagnosticSeverity.Error).Any())
				{
					LogDiagnostics(syntaxTreeErrors, logger);
					return null;
				}
			}

			// Create the output directory if it doesn't exist already
			DirectoryInfo dirInfo = new(outputAssemblyPath.Directory.FullName);
			if (!dirInfo.Exists)
			{
				try
				{
					dirInfo.Create();
				}
				catch (Exception ex)
				{
					throw new BuildException(ex, "Unable to create directory '{0}' for intermediate assemblies (Exception: {1})", outputAssemblyPath, ex.Message);
				}
			}

			List<Type> referenceAssemblyTypes = [
				typeof(object),
				typeof(UnrealBuildTool),
				typeof(FileReference),
				typeof(UEBuildPlatformSDK),
			];

			List<string> referenceAssemblyStrings = [
				// system references,
				"System.Runtime",
				"System.CodeDom",
				"System.Collections",
				"System.IO",
				"System.IO.FileSystem",
				"System.Linq",
				"System.Text.Json",
				"System.Threading.Tasks",
				"System.Threading.Tasks.Parallel",
				"System.Collections.Concurrent",
				"System.Private.Uri",
				"System.Private.Xml",
				"System.Private.Xml.Linq",
				"System.Text.RegularExpressions",
				"Microsoft.CodeAnalysis.CSharp",
				"System.Console",
				"System.Runtime.Extensions",
				"Microsoft.Extensions.Logging.Abstractions",
				"netstandard",

				// process start dependencies
				"System.ComponentModel.Primitives",
				"System.Diagnostics.Process",

				// registry access
				"Microsoft.Win32.Registry",

				// RNGCryptoServiceProvider, used to generate random hex bytes
				"System.Security.Cryptography",
				"System.Security.Cryptography.Algorithms",
				"System.Security.Cryptography.Csp",
			];

			List<MetadataReference> metadataReferences = [
				.. referencedAssembies?.Select(x => MetadataReference.CreateFromFile(x)) ?? [],
				.. referenceAssemblyTypes.Select(x => MetadataReference.CreateFromFile(x.Assembly.Location)),
				.. referenceAssemblyStrings.Select(x => MetadataReference.CreateFromFile(Assembly.Load(x).Location))
			];

			// The engine rules assembly also compiles the rules of a project or plugin under the engine, so each type that one of them takes from another conflicts with the imported type
			DirectoryReference engineRulesDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "Build", "BuildRules");
			bool isEngineChildAssembly = outputAssemblyPath.IsUnderDirectory(Unreal.EngineDirectory) && !outputAssemblyPath.IsUnderDirectory(engineRulesDirectory) && referencedAssembies != null && referencedAssembies.Any(x => new FileReference(x).IsUnderDirectory(engineRulesDirectory));
			Dictionary<string, ReportDiagnostic>? specificDiagnosticOptions = isEngineChildAssembly ? new() { ["CS0436"] = ReportDiagnostic.Suppress } : null;

			CSharpCompilationOptions compilationOptions = new(
				outputKind: OutputKind.DynamicallyLinkedLibrary,
#if DEBUG
				optimizationLevel: OptimizationLevel.Debug,
#else
				// Optimize the managed code in Development
				optimizationLevel: OptimizationLevel.Release,
#endif
				warningLevel: 4,
				deterministic: true,
				assemblyIdentityComparer: DesktopAssemblyIdentityComparer.Default,
				reportSuppressedDiagnostics: true,
				specificDiagnosticOptions: specificDiagnosticOptions
			);

			CSharpCompilation compilation = CSharpCompilation.Create(
				assemblyName: outputAssemblyPath.GetFileNameWithoutAnyExtensions(),
				syntaxTrees: syntaxTrees,
				references: metadataReferences,
				options: compilationOptions
				);

			{
				using FileStream assemblyStream = OpenOutputFile(outputAssemblyPath);
				using FileStream pdbStream = OpenOutputFile(outputAssemblyPath.ChangeExtension(".pdb"));

				EmitOptions emitOptions = new(
					includePrivateMembers: true,
					debugInformationFormat: DebugInformationFormat.PortablePdb
				);

				EmitResult result = compilation.Emit(
					peStream: assemblyStream,
					pdbStream: pdbStream,
					options: emitOptions);
				LogDiagnostics(result.Diagnostics, logger);

				if (!result.Success)
				{
					return null;
				}
			}

			return Assembly.LoadFrom(outputAssemblyPath.FullName);
		}

		/// <summary>
		/// Dynamically compiles an assembly async for the specified source file and loads that assembly into the application's
		/// current domain.  If an assembly has already been compiled and is not out of date, then it will be loaded and
		/// no compilation is necessary.
		/// </summary>
		/// <param name="outputAssemblyPath">Full path to the assembly to be created</param>
		/// <param name="sourceFileNames">List of source file name</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="referencedAssembies"></param>
		/// <param name="preprocessorDefines"></param>
		/// <param name="doNotCompile"></param>
		/// <param name="forceCompile"></param>
		/// <param name="treatWarningsAsErrors"></param>
		/// <returns>The assembly that was loaded</returns>
		public static async Task<Assembly?> CompileAndLoadAssemblyAsync(FileReference outputAssemblyPath, IEnumerable<FileReference> sourceFileNames, ILogger logger, IEnumerable<string>? referencedAssembies = null, IEnumerable<string>? preprocessorDefines = null, bool doNotCompile = false, bool forceCompile = false, bool treatWarningsAsErrors = false)
		{
			// Check to see if the resulting assembly is compiled and up to date
			FileReference assemblyManifestFilePath = FileReference.Combine(outputAssemblyPath.Directory, Path.GetFileNameWithoutExtension(outputAssemblyPath.FullName) + "Manifest.json");

			bool needsCompilation = forceCompile;
			if (!doNotCompile)
			{
				needsCompilation = RequiresCompilation(sourceFileNames, assemblyManifestFilePath, outputAssemblyPath, logger);
			}

			// Load the assembly to ensure it is correct
			Assembly? compiledAssembly = null;
			if (!needsCompilation)
			{
				try
				{
					// Load the previously-compiled assembly from disk
					compiledAssembly = Assembly.LoadFrom(outputAssemblyPath.FullName);
				}
				catch (FileLoadException ex)
				{
					logger.LogInformation("Unable to load the previously-compiled assembly file '{File}'.  Unreal Build Tool will try to recompile this assembly now.  (Exception: {Ex})", outputAssemblyPath, ex.Message);
					needsCompilation = true;
				}
				catch (BadImageFormatException ex)
				{
					logger.LogInformation("Compiled assembly file '{File}' appears to be for a newer CLR version or is otherwise invalid.  Unreal Build Tool will try to recompile this assembly now.  (Exception: {Ex})", outputAssemblyPath, ex.Message);
					needsCompilation = true;
				}
				catch (FileNotFoundException)
				{
					throw new BuildException("Precompiled rules assembly '{0}' does not exist.", outputAssemblyPath);
				}
				catch (Exception ex)
				{
					throw new BuildException(ex, "Error while loading previously-compiled assembly file '{0}'.  (Exception: {1})", outputAssemblyPath, ex.Message);
				}
			}

			// Compile the assembly if me
			if (needsCompilation)
			{
				using (UbtTracer.StartActiveSpan($"Compiling rules assembly ({outputAssemblyPath.GetFileName()})"))
				{
					compiledAssembly = await CompileAssemblyAsync(outputAssemblyPath, sourceFileNames, logger, referencedAssembies, preprocessorDefines, treatWarningsAsErrors);
				}

				using (JsonWriter writer = new(assemblyManifestFilePath))
				{
					ReadOnlyBuildVersion version = ReadOnlyBuildVersion.Current;

					writer.WriteObjectStart();
					// Save out a list of all the source files we compiled.  This is so that we can tell if whole files were added or removed
					// since the previous time we compiled the assembly.  In that case, we'll always want to recompile it!
					writer.WriteStringArrayField("SourceFiles", sourceFileNames.Select(x => x.FullName));
					writer.WriteValue("EngineVersion", FormatVersionNumber(version));
					writer.WriteObjectEnd();
				}

				// RequiresCompilation reads these through FileItem, which may hold info cached before they were written
				FileItem.ResetCachedInfo(outputAssemblyPath.FullName);
				FileItem.ResetCachedInfo(assemblyManifestFilePath.FullName);
			}

			return compiledAssembly;
		}

		/// <summary>
		/// Dynamically compiles an assembly for the specified source file and loads that assembly into the application's
		/// current domain.  If an assembly has already been compiled and is not out of date, then it will be loaded and
		/// no compilation is necessary.
		/// </summary>
		/// <param name="outputAssemblyPath">Full path to the assembly to be created</param>
		/// <param name="sourceFileNames">List of source file name</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="referencedAssembies"></param>
		/// <param name="preprocessorDefines"></param>
		/// <param name="doNotCompile"></param>
		/// <param name="forceCompile"></param>
		/// <param name="treatWarningsAsErrors"></param>
		/// <returns>The assembly that was loaded</returns>
		public static Assembly? CompileAndLoadAssembly(FileReference outputAssemblyPath, IEnumerable<FileReference> sourceFileNames, ILogger logger, IEnumerable<string>? referencedAssembies = null, IEnumerable<string>? preprocessorDefines = null, bool doNotCompile = false, bool forceCompile = false, bool treatWarningsAsErrors = false)
		{
			return CompileAndLoadAssemblyAsync(outputAssemblyPath, sourceFileNames, logger, referencedAssembies, preprocessorDefines, doNotCompile, forceCompile, treatWarningsAsErrors).Result;
		}

		private static string FormatVersionNumber(ReadOnlyBuildVersion version) => $"{version.MajorVersion}.{version.MinorVersion}.{version.PatchVersion}";
	}
}
