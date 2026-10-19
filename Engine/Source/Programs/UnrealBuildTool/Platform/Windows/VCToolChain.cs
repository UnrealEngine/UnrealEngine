// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using System.Diagnostics.CodeAnalysis;
using System.Runtime.Versioning;
using System.Text;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class VCToolChain : ISPCToolChain
	{
		/// <summary>
		/// The target being built
		/// </summary>
		protected ReadOnlyTargetRules Target;

		/// <summary>
		/// The Visual C++ environment
		/// </summary>
		protected VCEnvironment EnvVars;

		public VCToolChain(ReadOnlyTargetRules target, ILogger logger)
			: base(logger)
		{
			Target = target;
			EnvVars = target.WindowsPlatform.Environment!;

			logger.LogDebug("Compiler: {Path}", EnvVars.CompilerPath);
			logger.LogDebug("Linker: {Path}", EnvVars.LinkerPath);
			logger.LogDebug("Library Manager: {Path}", EnvVars.LibraryManagerPath);
			logger.LogDebug("Resource Compiler: {Path}", EnvVars.ResourceCompilerPath);
			logger.LogDebug("Resource Converter: {Path}", EnvVars.ResourceToObjectConverterPath);

			if (target.WindowsPlatform.ObjSrcMapFile != null)
			{
				try
				{
					File.Delete(target.WindowsPlatform.ObjSrcMapFile);
				}
				catch
				{
				}
			}
		}

		public override FileReference? GetCppCompilerPath()
		{
			return EnvVars.CompilerPath;
		}

		public IEnumerable<DirectoryReference> GetVCIncludePaths()
		{
			return EnvVars.IncludePaths;
		}

		protected bool IsDynamicDebuggingEnabled => Target.WindowsPlatform.bDynamicDebugging
			&& Target.WindowsPlatform.Compiler.IsMSVC()
			&& !(Target.WindowsPlatform.bAllowRadLinker)
			&& !(Target.bAllowLTCG || Target.bPGOOptimize || Target.bPGOProfile)
			&& !(Target.Configuration == UnrealTargetConfiguration.Debug || Target.Configuration == UnrealTargetConfiguration.DebugGame)
			&& !(Target.Architecture == UnrealArch.Arm64ec)
			&& !(Target.WindowsPlatform.bEnableAddressSanitizer)
			&& !(Target.bSupportEditAndContinue);

		protected void DynamicDebuggingInfo(List<string> lines)
		{
			if (Target.WindowsPlatform.bDynamicDebugging)
			{
				if (IsDynamicDebuggingEnabled)
				{
					lines.Add("Visual Studio Dynamic Debugging is enabled");
					return;
				}

				lines.Add("Visual Studio Dynamic Debugging has been disabled due to the following:");
				if (!Target.WindowsPlatform.Compiler.IsMSVC())
				{
					lines.Add($" * Target.{nameof(Target.WindowsPlatform)}.{nameof(Target.WindowsPlatform.Compiler)} '{Target.WindowsPlatform.Compiler}' is not MSVC");
				}
				if (Target.WindowsPlatform.bAllowRadLinker)
				{
					lines.Add($" * Target.{nameof(Target.WindowsPlatform)}.{nameof(Target.WindowsPlatform.bAllowRadLinker)} is enabled");
				}
				if (Target.bAllowLTCG || Target.bPGOOptimize || Target.bPGOProfile)
				{
					lines.Add($" * Target.{nameof(Target.bAllowLTCG)}, Target.{nameof(Target.bPGOOptimize)}, or Target.{nameof(Target.bPGOProfile)} is enabled");
				}
				if (Target.Configuration == UnrealTargetConfiguration.Debug || Target.Configuration == UnrealTargetConfiguration.DebugGame)
				{
					lines.Add($" * Target.{nameof(Target.Configuration)} '{Target.Configuration}' is Debug or DebugGame. Development, Test, or Shipping configuration is recommended when Dynamic Debugging is requested");
				}
				if (Target.Architecture == UnrealArch.Arm64ec)
				{
					lines.Add($" * Target.{nameof(Target.Architecture)} '{Target.Architecture}' does not currently support Dynamic Debugging.");
				}
				if (Target.WindowsPlatform.bEnableAddressSanitizer)
				{
					lines.Add($" * Target.{nameof(Target.WindowsPlatform)}.{nameof(Target.WindowsPlatform.bEnableAddressSanitizer)} is enabled");
				}
				if (Target.WindowsPlatform.bEnableAutoRTFMSanitizer)
				{
					lines.Add($" * Target.{nameof(Target.WindowsPlatform)}.{nameof(Target.WindowsPlatform.bEnableAutoRTFMSanitizer)} is enabled");
				}
				if (Target.bSupportEditAndContinue)
				{
					lines.Add($" * Target.{nameof(Target.bSupportEditAndContinue)} is enabled");
				}
			}
		}

		/// <inheritdoc/>
		public override void SetEnvironmentVariables()
		{
			EnvVars.SetEnvironmentVariables();

			// This allows PGD files generated from this build to be portable to other machines. It needs to be set in all configurations so we don't split the environment
			HashSet<string> pgoPathTranslations = [];
			string? pgoPathTranslationEnv = Environment.GetEnvironmentVariable("PGO_PATH_TRANSLATION");
			if (!String.IsNullOrWhiteSpace(pgoPathTranslationEnv))
			{
				pgoPathTranslations= [.. pgoPathTranslationEnv.Split(';', StringSplitOptions.RemoveEmptyEntries)];
			}

			CppRootPaths rootPaths = new() { bUseVfs = true };
			rootPaths[CppRootPathFolder.Root] = Unreal.RootDirectory;
			if (Target.ProjectFile != null)
			{
				rootPaths[CppRootPathFolder.Project] = Target.ProjectFile.Directory;
			}
			foreach ((_, DirectoryReference vfs, DirectoryReference local) in rootPaths)
			{
				pgoPathTranslations.Add($"{local}={vfs.GetDirectoryName().ToUpperInvariant()}");
				pgoPathTranslations.Add($"{vfs}={vfs.GetDirectoryName().ToUpperInvariant()}");
			}
			Environment.SetEnvironmentVariable("PGO_PATH_TRANSLATION", String.Join(';', pgoPathTranslations.Order()));

			// Suppress pgomgr warning nothing to merge when /USEPROFILE uses a pre-merged .pgd.
			Environment.SetEnvironmentVariable("PGOMGR", "/nowarn:188", EnvironmentVariableTarget.Process);

			// Don't allow the INCLUDE environment variable to propagate. It's set by the IDE based on the IncludePath property in the project files which we
			// add to improve Visual Studio memory usage, but we don't actually need it to set when invoking the compiler. Doing so results in it being converted
			// into /I arguments by the CL driver, which results in errors due to the command line not fitting into the PDB debug record.
			Environment.SetEnvironmentVariable("INCLUDE", null);

			// Don't allow the CL or _CL_ environment variable to propagate.
			Environment.SetEnvironmentVariable("CL", null);
			Environment.SetEnvironmentVariable("_CL_", null);

			// Don't allow the LIBPATH environment variable to propagate.
			Environment.SetEnvironmentVariable("LIBPATH", null);
		}

		/// <inheritdoc/>
		public override void GetVersionInfo(List<string> Lines)
		{
			base.GetVersionInfo(Lines);
			if (EnvVars.Compiler == EnvVars.ToolChain)
			{
				Lines.Add($"Using {WindowsPlatform.GetCompilerName(EnvVars.Compiler)} {EnvVars.ToolChainVersion} toolchain ({EnvVars.ToolChainDir}) and Windows {EnvVars.WindowsSdkVersion} SDK ({EnvVars.WindowsSdkDir}).");
			}
			else if (EnvVars.Compiler == WindowsCompiler.Intel)
			{
				Lines.Add($"Using {WindowsPlatform.GetCompilerName(EnvVars.Compiler)} {EnvVars.CompilerVersion} compiler ({EnvVars.CompilerDir}) based on Clang {MicrosoftPlatformSDK.GetClangVersionForIntelCompiler(EnvVars.CompilerPath)} with {WindowsPlatform.GetCompilerName(EnvVars.ToolChain)} {EnvVars.ToolChainVersion} runtime ({EnvVars.ToolChainDir}) and Windows {EnvVars.WindowsSdkVersion} SDK ({EnvVars.WindowsSdkDir}).");
			}
			else
			{
				Lines.Add($"Using {WindowsPlatform.GetCompilerName(EnvVars.Compiler)} {EnvVars.CompilerVersion} compiler ({EnvVars.CompilerDir}) with {WindowsPlatform.GetCompilerName(EnvVars.ToolChain)} {EnvVars.ToolChainVersion} runtime ({EnvVars.ToolChainDir}) and Windows {EnvVars.WindowsSdkVersion} SDK ({EnvVars.WindowsSdkDir}).");
			}

			// Sample-based PGO only applies to the Clang compilers; MSVC always uses instrumented PGO.
			bool bSampleBasedPGO = Target.WindowsPlatform.Compiler.IsClang() && Target.WindowsPlatform.bSampleBasedPGO;
			if (Target.bPGOOptimize)
			{
				Lines.Add(bSampleBasedPGO
					? "Using Sample-Based Profile Guided Optimization (PGO)"
					: "Using Profile Guided Optimization (PGO)");
				foreach (FileReference pgoInput in Target.PGOProfileDataFiles ?? [])
				{
					Lines.Add($"  {pgoInput}");
				}
			}
			else if (Target.bPGOProfile)
			{
				Lines.Add(bSampleBasedPGO
					? "Using Sample-Based Profile Guided Instrumentation (PGI)"
					: "Using Profile Guided Instrumentation (PGI)");
			}
			
			if (Target.bAllowLTCG)
			{
				Lines.Add(EnvVars.Compiler.IsClang()
					? "Using Thin Link Time Optimization (ThinLTO). Linking may take a while."
					: "Using Link Time Code Gen Optimization (LTGC). Linking will take a long time.");
			}

			DynamicDebuggingInfo(Lines);

			if (Target.WindowsPlatform.ToolchainVersionWarningLevel == WarningLevel.Warning)
			{
				if (!MicrosoftPlatformSDK.IsPreferredVersion(EnvVars.Compiler, EnvVars.CompilerVersion))
				{
					Lines.Add($"Warning: {WindowsPlatform.GetCompilerName(EnvVars.Compiler)} compiler {EnvVars.CompilerVersion} is not a preferred version");
				}

				if (EnvVars.Compiler != EnvVars.ToolChain && !MicrosoftPlatformSDK.IsPreferredVersion(EnvVars.ToolChain, EnvVars.ToolChainVersion))
				{
					Lines.Add($"Notice: {WindowsPlatform.GetCompilerName(EnvVars.ToolChain)} runtime {EnvVars.ToolChainVersion} is not a preferred version");
				}
			}
		}

		public override void GetExternalDependencies(HashSet<FileItem> ExternalDependencies)
		{
			base.GetExternalDependencies(ExternalDependencies);

			UEBuildPlatformSDK? sdk = UEBuildPlatformSDK.GetSDKForPlatform(UnrealTargetPlatform.Win64.ToString());
			ExternalDependencies.UnionWith(sdk?.ExternalDependencies ?? []);

			ExternalDependencies.Add(FileItem.GetItemByFileReference(EnvVars.CompilerPath));
			ExternalDependencies.Add(FileItem.GetItemByFileReference(EnvVars.LinkerPath));
			ExternalDependencies.Add(FileItem.GetItemByFileReference(EnvVars.ResourceCompilerPath));
			if (EnvVars.Compiler != EnvVars.ToolChain)
			{
				ExternalDependencies.Add(FileItem.GetItemByFileReference(EnvVars.ToolchainCompilerPath));
			}
		}

		public static void AddDefinition(List<string> arguments, string definition)
		{
			// Split the definition into name and value
			int valueIdx = definition.IndexOf('=', StringComparison.Ordinal);
			if (valueIdx == -1)
			{
				AddDefinition(arguments, definition, null);
			}
			else
			{
				AddDefinition(arguments, definition.Substring(0, valueIdx), definition.Substring(valueIdx + 1));
			}
		}

		public static void AddDefinition(List<string> arguments, string variable, string? value)
		{
			// If the value has a space in it and isn't wrapped in quotes, do that now
			if (value != null && !value.StartsWith("\"", StringComparison.Ordinal) && (value.Contains(' ', StringComparison.Ordinal) || value.Contains('$', StringComparison.Ordinal)))
			{
				value = "\"" + value + "\"";
			}

			if (value != null)
			{
				arguments.Add("/D" + variable + "=" + value);
			}
			else
			{
				arguments.Add("/D" + variable);
			}
		}

		public static new string NormalizeCommandLinePath(FileSystemReference reference) =>
			// Try to use a relative path to shorten command line length and to enable remote distribution where absolute paths are not desired
			reference.IsUnderDirectory(Unreal.EngineDirectory)
				? reference.MakeRelativeTo(Unreal.EngineSourceDirectory).Replace('\\', '/')
				: reference.FullName.Replace('\\', '/');

		public static new string NormalizeCommandLinePath(FileItem item) => NormalizeCommandLinePath(item.Location);
		
		public static new string NormalizeCommandLinePath(FileSystemReference reference, CppRootPaths rootPaths) =>
			rootPaths.GetVfsOverlayPath(reference, out string? vfsPath) ? vfsPath : NormalizeCommandLinePath(reference);

		public static new string NormalizeCommandLinePath(FileItem item, CppRootPaths rootPaths) => NormalizeCommandLinePath(item.Location, rootPaths);

		public static void AddResponseFile(List<string> arguments, FileItem responseFile, CppRootPaths rootPaths)
		{
			string responseFileString = NormalizeCommandLinePath(responseFile, rootPaths);
			arguments.Add($"@{Utils.MakePathSafeToUseWithCommandLine(responseFileString)}");
		}

		public static void AddSourceFile(List<string> arguments, FileItem sourceFile, CppRootPaths rootPaths)
		{
			string sourceFileString = NormalizeCommandLinePath(sourceFile, rootPaths);
			arguments.Add(Utils.MakePathSafeToUseWithCommandLine(sourceFileString));
		}

		private static void AddIncludePath(List<string> arguments, DirectoryReference includePath, WindowsCompiler compiler, bool bSystemInclude, CppRootPaths rootPaths)
		{
			// Try to use a relative path to shorten command line length.
			string includePathString = NormalizeCommandLinePath(includePath, rootPaths);

			if (compiler.IsClang() && bSystemInclude)
			{
				// Clang has special treatment for system headers; only system include directories are searched when include directives use angle brackets,
				// and warnings are disabled to allow compiler toolchains to be upgraded separately.
				arguments.Add("/imsvc " + Utils.MakePathSafeToUseWithCommandLine(includePathString));
			}
			else if (compiler.IsMSVC() && bSystemInclude)
			{
				if (!arguments.Contains("/external:W0"))
				{
					arguments.Add("/external:W0");
				}
				// Defines a root directory that contains external headers.
				arguments.Add("/external:I " + Utils.MakePathSafeToUseWithCommandLine(includePathString));
			}
			else
			{
				arguments.Add("/I " + Utils.MakePathSafeToUseWithCommandLine(includePathString));
			}
		}

		public static void AddIncludePath(List<string> arguments, DirectoryReference includePath, WindowsCompiler compiler, CppRootPaths rootPaths)
		{
			AddIncludePath(arguments, includePath, compiler, false, rootPaths);
		}

		public static void AddSystemIncludePath(List<string> arguments, DirectoryReference includePath, WindowsCompiler compiler, CppRootPaths rootPaths)
		{
			AddIncludePath(arguments, includePath, compiler, true, rootPaths);
		}

		public static void AddForceIncludeFile(List<string> arguments, FileItem forceIncludeFile, CppRootPaths rootPaths)
		{
			string forceIncludeFileString = NormalizeCommandLinePath(forceIncludeFile, rootPaths);
			arguments.Add($"/FI\"{forceIncludeFileString}\"");
		}

		public static void AddCreatePchFile(List<string> arguments, FileItem pchThroughHeaderFile, FileItem createPchFile, CppRootPaths rootPaths)
		{
			string pchThroughHeaderFilePath = pchThroughHeaderFile.Location.GetFileName();
			string createPchFilePath = NormalizeCommandLinePath(createPchFile, rootPaths);
			if (createPchFile.Name.EndsWith(".ifc", StringComparison.Ordinal))
			{
				arguments.Add($"/exportHeader");
				arguments.Add($"/translateInclude");
				arguments.Add($"/dxifcInlineFunctions");
				arguments.Add($"/ifcOutput {createPchFilePath}");
				arguments.Add($"/dxifcSuppressDllImportTransform");
				arguments.Add($"-d1experimental:ifcDebugRecords");
			}
			else
			{
				arguments.Add($"/Yc\"{pchThroughHeaderFilePath}\"");
				arguments.Add($"/Fp\"{createPchFilePath}\"");
			}
		}

		public static void AddUsingPchFile(List<string> arguments, FileItem pchThroughHeaderFile, FileItem usingPchFile, CppRootPaths rootPaths)
		{
			string pchThroughHeaderFilePath = NormalizeCommandLinePath(pchThroughHeaderFile, rootPaths);
			string usingPchFilePath = NormalizeCommandLinePath(usingPchFile, rootPaths);
			if (usingPchFile.Name.EndsWith(".ifc", StringComparison.Ordinal))
			{
				arguments.Add("/wd4127"); // with header units pragma warning disable is not propagated and this warning is very spammy so explicitly turned off here. Hoping ms will change so warning disable is propgated from HU
				arguments.Add($"/translateInclude");
				arguments.Add($"/headerUnit:quote {pchThroughHeaderFilePath}={usingPchFilePath}");
				arguments.Add($"/dxifcSuppressDllImportTransform");
				arguments.Add($"-d1experimental:ifcDebugRecords");
			}
			else
			{
				arguments.Add($"/Yu\"{pchThroughHeaderFilePath}\"");
				arguments.Add($"/Fp\"{usingPchFilePath}\"");
			}
		}

		public static void AddPreprocessedFile(List<string> arguments, FileItem preprocessedFile, CppRootPaths rootPaths)
		{
			string preprocessedFileString = NormalizeCommandLinePath(preprocessedFile, rootPaths);
			arguments.Add("/P"); // Preprocess
			arguments.Add("/C"); // Preserve comments when preprocessing
			arguments.Add($"/Fi\"{preprocessedFileString}\""); // Preprocess to a file
		}

		public static void AddObjectFile(List<string> arguments, FileItem objectFile, CppRootPaths rootPaths)
		{
			string objectFileString = NormalizeCommandLinePath(objectFile, rootPaths);
			arguments.Add($"/Fo\"{objectFileString}\"");
		}

		public static void AddAssemblyFile(List<string> arguments, FileItem assemblyFile, CppRootPaths rootPaths)
		{
			string assemblyFileString = NormalizeCommandLinePath(assemblyFile, rootPaths);
			arguments.Add("/FAs");// Write out an assembly file (.asm) with the c++ code embedded in it via comments
			arguments.Add($"/Fa\"{assemblyFileString}\""); // Set the output patj for the asm file
		}

		public static void AddAnalyzeLogFile(List<string> arguments, FileItem analyzeLogFile, CppRootPaths rootPaths)
		{
			string analyzeLogFileString = NormalizeCommandLinePath(analyzeLogFile, rootPaths);
			arguments.Add("/analyze:log " + Utils.MakePathSafeToUseWithCommandLine(analyzeLogFileString));
		}

		public static void AddExperimentalLogFile(List<string> arguments, FileItem experimentalLogFile, CppRootPaths rootPaths)
		{
			string experimentalLogFileString = NormalizeCommandLinePath(experimentalLogFile, rootPaths);
			arguments.Add("/experimental:log " + Utils.MakePathSafeToUseWithCommandLine(experimentalLogFileString));
		}

		public static void AddSourceDependenciesFile(List<string> arguments, FileItem sourceDependenciesFile, CppRootPaths rootPaths)
		{
			string sourceDependenciesFileString = NormalizeCommandLinePath(sourceDependenciesFile, rootPaths);
			arguments.Add("/sourceDependencies " + Utils.MakePathSafeToUseWithCommandLine(sourceDependenciesFileString));
		}

		public static void AddSourceDependsFile(List<string> arguments, FileItem sourceDependsFile, CppRootPaths rootPaths)
		{
			string sourceDependsFileString = NormalizeCommandLinePath(sourceDependsFile, rootPaths);
			arguments.Add($"/clang:-MD /clang:-MF\"{sourceDependsFileString}\"");
		}

		private static void AddExceptionArguments(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			// Enable C++ exceptions when building with the editor or when building UHT.
			if (compileEnvironment.bEnableExceptions)
			{
				// Enable C++ exception handling, but not C exceptions.
				arguments.Add("/EHsc");
				arguments.Add("/DPLATFORM_EXCEPTIONS_DISABLED=0");
			}
			else
			{
				// This is required to disable exception handling in VC platform headers.
				AddDefinition(arguments, "_HAS_EXCEPTIONS=0");
				arguments.Add("/DPLATFORM_EXCEPTIONS_DISABLED=1");
			}
		}

		private void AddClangResourceDirArgument(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			arguments.Add($"-resource-dir=\"{NormalizeCommandLinePath(EnvVars.ClangResourceDir, compileEnvironment.RootPaths)}\"");
		}

		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		protected virtual void AppendCLArguments_Global(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// Prevents the compiler from searching for include files in directories specified in the PATH and INCLUDE environment variables
			Arguments.Add("/X");

			// @todo clang: Clang on Windows doesn't respect "#pragma warning (error: ####)", and we're not passing "/WX", so warnings are not
			// treated as errors when compiling on Windows using Clang right now.

			// NOTE re: clang: the arguments for clang-cl can be found at http://llvm.org/viewvc/llvm-project/cfe/trunk/include/clang/Driver/CLCompatOptions.td?view=markup
			// This will show the cl.exe options that map to clang.exe ones, which ones are ignored and which ones are unsupported.
			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				// Sync the compatibility version with the MSVC toolchain version (14.xx which maps to advertised
				// compiler version of 19.xx).
				Arguments.Add($"-fms-compatibility-version=19.{EnvVars.ToolChainVersion.GetComponent(1)}");

				// We have 'this' vs nullptr comparisons that get optimized away for newer versions of Clang, which is undesirable until we refactor these checks.
				Arguments.Add("-fno-delete-null-pointer-checks");

				// The temp files are there to prevent corrupt output files but with uba we don't write output files until process has finished successfully so creating temp files just create wasteful IOPS
				Arguments.Add("-fno-temp-file");

				// Prevents clang-cl from reading a few files from installed visual studio folders (that we are not even using)
				Arguments.Add("-vctoolsdir undefined");

				if (Target.bWithLiveCoding)
				{
					Arguments.Add("-Z7");
					Arguments.Add("-fms-hotpatch");
					Arguments.Add("-Gy");
					Arguments.Add("-Xclang -mno-constructor-aliases");
				}

				if (Target.StaticAnalyzer == StaticAnalyzer.Default && CompileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.Create && !CompileEnvironment.bDisableStaticAnalysis)
				{
					Arguments.Add("-Wno-unused-command-line-argument");

					// Enable the static analyzer with default checks.
					Arguments.Add("--analyze");

					// Write out a pretty web page with navigation to understand how the analysis was derived if HTML is enabled.
#pragma warning disable CA1308 // Normalize strings to uppercase - Clang arg may be case-sensitive
					Arguments.Add($"-Xclang -analyzer-output={Target.StaticAnalyzerOutputType.ToString().ToLowerInvariant()}");
#pragma warning restore CA1308

					// Needed for some of the C++ checkers.
					Arguments.Add("-Xclang -analyzer-config -Xclang aggressive-binary-operation-simplification=true");

					// If writing to HTML, use the source filename as a basis for the report filename. 
					Arguments.Add("-Xclang -analyzer-config -Xclang stable-report-filename=true");
					Arguments.Add("-Xclang -analyzer-config -Xclang report-in-main-source-file=true");
					Arguments.Add("-Xclang -analyzer-config -Xclang path-diagnostics-alternate=true");

					// Run shallow analyze if requested.
					if (Target.StaticAnalyzerMode == StaticAnalyzerMode.Shallow)
					{
						Arguments.Add("-Xclang -analyzer-config -Xclang mode=shallow");
					}

					HashSet<string> validAnalyzerCheckers = ClangWarnings.ValidAnalyzerCheckers(EnvVars.CompilerPath);

					if (CompileEnvironment.StaticAnalyzerCheckers.Count > 0)
					{
						// Disable all default checks
						Arguments.Add("--analyzer-no-default-checks");

						// Only enable specific checks.
						foreach (string checker in CompileEnvironment.StaticAnalyzerCheckers.Where(validAnalyzerCheckers.Contains))
						{
							Arguments.Add($"-Xclang -analyzer-checker -Xclang {checker}");
						}
					}
					else
					{
						// Disable default checks.
						foreach (string checker in CompileEnvironment.StaticAnalyzerDisabledCheckers.Where(validAnalyzerCheckers.Contains))
						{
							Arguments.Add($"-Xclang -analyzer-disable-checker -Xclang {checker}");
						}
						// Enable additional non-default checks.
						foreach (string checker in CompileEnvironment.StaticAnalyzerAdditionalCheckers.Where(validAnalyzerCheckers.Contains))
						{
							Arguments.Add($"-Xclang -analyzer-checker -Xclang {checker}");
						}
					}
				}
				else if (Target.StaticAnalyzer == StaticAnalyzer.Default && CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create)
				{
					AddDefinition(Arguments, "__clang_analyzer__");
				}

				if (CompileEnvironment.RootPaths.bUseVfs)
				{
					Arguments.Add("-fcoverage-compilation-dir=.");
					Arguments.Add("-fdebug-compilation-dir=.");
					Arguments.Add("-vctoolsdir=.");
					Arguments.Add("-winsdkdir=.");
					Arguments.Add("-winsysroot=.");
					Arguments.Add("-Xclang -gno-codeview-command-line");
					Arguments.Add("-fintegrated-cc1");
				}

				// Resource dir is for built-in includes. We need it for vfs but also for uba include crawler to find includes to transfer
				AddClangResourceDirArgument(CompileEnvironment, Arguments);

			}
			else if (Target.StaticAnalyzer == StaticAnalyzer.Default && !CompileEnvironment.bDisableStaticAnalysis)
			{
				Arguments.Add("/analyze");

				if (CompileEnvironment.bStaticAnalyzerExtensions)
				{
					FileReference espxEngine = FileReference.Combine(EnvVars.CompilerPath.Directory, "EspXEngine.dll");
					Arguments.Add($"/analyze:plugin\"{NormalizeCommandLinePath(espxEngine)}\"");
				}

				foreach (FileReference ruleset in CompileEnvironment.StaticAnalyzerRulesets)
				{
					Arguments.Add($"/analyze:ruleset\"{NormalizeCommandLinePath(ruleset)}\"");
				}

				// Ignore warnings in external headers
				Arguments.Add("/analyze:external-");

				// Report functions that use a LOT of stack space. You can lower this value if you
				// want more aggressive checking for functions that use a lot of stack memory.
				Arguments.Add("/analyze:stacksize" + CompileEnvironment.AnalyzeStackSizeWarning);

				// Don't bother generating code, only analyze code (may report fewer warnings though.)
				//Arguments.Add("/analyze:only");

				// Re-evalulate new analysis warnings at a later time
				Arguments.Add("/wd6031"); // return value ignored: called-function could return unexpected value

				if (CompileEnvironment.SystemIncludePaths.Concat(CompileEnvironment.SharedSystemIncludePaths).Any(x => x.FullName.Contains("GoogleTest", StringComparison.OrdinalIgnoreCase)))
				{
					Arguments.Add("/wd6326"); // Potential comparison of a constant with another constant
				}

				// A lookup table of size 365 isn't sufficient to handle leap years https://learn.microsoft.com/en-us/cpp/code-quality/c6393
				Arguments.Add("/wd6393");
			}

			// Prevents the compiler from displaying its logo for each invocation.
			Arguments.Add("/nologo");

			// Enable intrinsic functions.
			Arguments.Add("/Oi");

			// Trace includes
			if (Target.bShowIncludes)
			{
				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					Arguments.Add("/clang:--trace-includes");
				}
				else if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					Arguments.Add("/showIncludes");
				}
			}

			// Print absolute paths in diagnostics
			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				Arguments.Add("-fdiagnostics-absolute-paths");
			}
			else if (Target.WindowsPlatform.Compiler.IsMSVC())
			{
				Arguments.Add("/FC");

				// Add column (in addition to line) to error messages
				Arguments.Add("/diagnostics:caret");
			}

			if (Target.WindowsPlatform.Compiler.IsClang() && Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				// Tell the Clang compiler to generate 64-bit code
				if (CompileEnvironment.Architecture.bIsX64)
				{
					Arguments.Add("--target=x86_64-pc-windows-msvc");

					// UE5 minspec is 4.2
					Arguments.Add("-msse4.2");

					// Use tpause on supported processors.
					Arguments.Add("-mwaitpkg");

					// Always allow cmpxchg16b.
					// MS STL forces "cx16" for std::atomic in <atomic>, so CPU support is already required.
					// Recent Clang does not support inlining between cx16 and non-cx16 sections,
					// which was preventing std::atomic from inlining even when cmpxchg16b is not involved.
					Arguments.Add("-mcx16");
				}
				else if (CompileEnvironment.Architecture == UnrealArch.Arm64)
				{
					Arguments.Add("--target=arm64-pc-windows-msvc");
				}
				else if (CompileEnvironment.Architecture == UnrealArch.Arm64ec)
				{
					Arguments.Add("--target=arm64ec-pc-windows-msvc");
				}
			}

			// Compile into an .obj file, and skip linking.
			if (!Target.WindowsPlatform.Compiler.IsClang() || !CompileEnvironment.bPreprocessOnly)
			{
				Arguments.Add("/c");
			}

			// Put symbols into different sections so the linker can remove them.
			if (Target.WindowsPlatform.bOptimizeGlobalData)
			{
				Arguments.Add("/Gw");
			}

			// Enable syntax check only mode
			if (Target.WindowsPlatform.bSyntaxCheckOnly)
			{
				Arguments.Add("/Zs");
			}

			// Reduce optimizations for huge functions, may improve compile time a the expense of speed for functions over the threshold
			if (Target.WindowsPlatform.Compiler.IsMSVC() && Target.WindowsPlatform.bReducedOptimizeHugeFunctions)
			{
				Arguments.Add("/d2ReducedOptimizeHugeFunctions");
				Arguments.Add($"/d2ReducedOptimizeThreshold:{Target.WindowsPlatform.ReducedOptimizeHugeFunctionsThreshold}");
			}

			if (IsDynamicDebuggingEnabled)
			{
				Arguments.Add("/dynamicdeopt");
			}

			// Separate functions for linker.
			Arguments.Add("/Gy");

			// Microsoft recommends not passing /Zm except in very limited circumstances, please see:
			// https://learn.microsoft.com/en-us/cpp/build/reference/zm-specify-precompiled-header-memory-allocation-limit
			if (Target.WindowsPlatform.PCHMemoryAllocationFactor > 0)
			{
				Arguments.Add($"/Zm{Target.WindowsPlatform.PCHMemoryAllocationFactor}");
			}

			// Fix Incredibuild errors with helpers using heterogeneous character sets
			Arguments.Add("/utf-8");

			// Disable "The file contains a character that cannot be represented in the current code page" warning for non-US windows.
			Arguments.Add("/wd4819");

			// Disable Microsoft extensions on VS2017+ for improved standards compliance.
			if (Target.WindowsPlatform.bStrictConformanceMode)
			{
				// This define is needed to ensure that MSVC static analysis mode doesn't declare attributes that are incompatible with strict conformance mode
				AddDefinition(Arguments, "SAL_NO_ATTRIBUTE_DECLARATIONS=1");

				Arguments.Add("/permissive-");
				if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					Arguments.Add("/Zc:strictStrings-"); // Have to disable strict const char* semantics due to Windows headers not being compliant.
				}
			}
			else if (Target.WindowsPlatform.Compiler.IsMSVC())
			{
				Arguments.Add("/Zc:hiddenFriend");
			}

			if (Target.WindowsPlatform.bUpdatedCPPMacro)
			{
				Arguments.Add("/Zc:__cplusplus");
			}

			if (CompileEnvironment.bVcRemoveUnreferencedComdat)
			{
				// Suppress generation of object code for unreferenced inline functions. Enabling this option is more standards compliant, and causes a big reduction
				// in object file sizes (and link times) due to the amount of stuff we inline.
				Arguments.Add("/Zc:inline");
			}

			if (Target.WindowsPlatform.Compiler.IsMSVC())
			{
				Arguments.Add("/Zc:preprocessor");
			}

			if (Target.WindowsPlatform.bStrictEnumTypesConformance && Target.WindowsPlatform.Compiler.IsMSVC())
			{
				Arguments.Add("/Zc:enumTypes");
			}

			if (Target.WindowsPlatform.bStrictODRViolationConformance && Target.WindowsPlatform.bOptimizeGlobalData && Target.WindowsPlatform.Compiler.IsMSVC())
			{
				Arguments.Add("/Zc:checkGwOdr");
			}

			if (Target.WindowsPlatform.bStrictVolatileConformance)
			{
				Arguments.Add("/volatile:iso");
			}

			// Ignore secure CRT warnings on Clang
			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				AddDefinition(Arguments, "_CRT_SECURE_NO_WARNINGS");
			}

			// If compiling as a DLL, set the relevant defines
			if (CompileEnvironment.bIsBuildingDLL)
			{
				AddDefinition(Arguments, "_WINDLL");
			}

			// Maintain the old std::aligned_storage behavior from VS from v15.8 onwards, in case of prebuilt third party libraries are reliant on it
			AddDefinition(Arguments, "_DISABLE_EXTENDED_ALIGNED_STORAGE");

			// Do not allow inline method expansion if E&C support is enabled or inline expansion has been disabled, 
			// or if we are compiling in a debug build with `clang-cl`, since this will interfere with debugging capabilities.
			if (!CompileEnvironment.bSupportEditAndContinue && CompileEnvironment.bUseInlining
				&& !(Target.WindowsPlatform.Compiler.IsClang() && CompileEnvironment.Configuration == CppConfiguration.Debug))
			{
				Arguments.Add($"/Ob{Math.Clamp(Target.WindowsPlatform.InlineFunctionExpansionLevel, 1, 3)}");
			}
			else
			{
				// Specifically disable inline expansion to override /O1,/O2/ or /Ox if set
				Arguments.Add("/Ob0");
			}

			// Deterministic compile support
			if (CompileEnvironment.bDeterministic)
			{
				if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					Arguments.Add("/experimental:deterministic");

					// warning C5049: Embedding a full path may result in machine-dependent output
					Arguments.Add("/wd5049");
				}
			}

			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				Arguments.Add("/Brepro");
			}

			if (Target.WindowsPlatform.Compiler.IsMSVC() && Target.WindowsPlatform.bVCFastFail)
			{
				Arguments.Add("/fastfail");
			}

			if (Target.WindowsPlatform.Compiler.IsMSVC() && Target.WindowsPlatform.bVCExtendedWarningInfo)
			{
				Arguments.Add("/d2ExtendedWarningInfo");
			}

			if (Target.WindowsPlatform.bEnableInstrumentation)
			{
				AddDefinition(Arguments, "USING_INSTRUMENTATION=1");

				// EpicClang-cl provides instrumentation via -fepictsan.
				if (Target.WindowsPlatform.Compiler == WindowsCompiler.EpicClang)
				{
					Arguments.Add("-fepictsan");
				}
			}

			// Address sanitizer
			// TODO(jamal.fanaian): We should probably not make this a global property instead?
			if (Target.WindowsPlatform.bEnableAddressSanitizer && !CompileEnvironment.bDisableDynamicAnalysis)
			{
				// Enable address sanitizer. This also requires companion libraries at link time.
				// Works for clang too.
				Arguments.Add("/fsanitize=address");

				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					// Don't check global variables when address sanitizer is enabled. This can lead to false / positive with ASan mixing types of different size in its shadow space
					// (for instance, null character being shared for char and wchar_t but having different sizes (1 for char and 2 for wchar_t))
					Arguments.Add("-mllvm -asan-globals=0");
				}

				if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					// MSVC has no support for __has_feature(address_sanitizer)
					AddDefinition(Arguments, "USING_ADDRESS_SANITISER=1");
				}

				// Disabling a couple annotations to workaround an issue related to building third party libraries with different options than the main binary.
				// This fixes an error that looks like this: error LNK2038: mismatch detected for 'annotate_string': value '0' doesn't match value '1' in Module.Core.XX_of_YY.cpp.obj
				AddDefinition(Arguments, "_DISABLE_STRING_ANNOTATION=1");
				AddDefinition(Arguments, "_DISABLE_VECTOR_ANNOTATION=1");
				// UE containers relocate elements with memmove, which reads the payload std::optional poisons while disengaged
				AddDefinition(Arguments, "_DISABLE_OPTIONAL_ANNOTATION=1");

				// Currently the ASan headers are not default around. They can be found at this location so lets use this until this is resolved in the toolchain
				// Jira with some more info and the MSVC bug at UE-144727
				AddSystemIncludePath(Arguments, DirectoryReference.Combine(EnvVars.CompilerDir, "crt", "src"), Target.WindowsPlatform.Compiler, CompileEnvironment.RootPaths);
			}

			if (Target.WindowsPlatform.bEnableUndefinedBehaviorSanitizer)
			{
				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					Arguments.Add("-fsanitize=undefined");
				}
				else
				{
					Arguments.Add("/fsanitize=undefined");
				}
			}

			if (Target.WindowsPlatform.bEnableAutoRTFMSanitizer)
			{
				Arguments.Add("-fsanitize=autortfm");
			}

			if (Target.WindowsPlatform.bEnableLibFuzzer)
			{
				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					Arguments.Add("-fsanitize=fuzzer");
				}
				else
				{
					Arguments.Add("/fsanitize=fuzzer");
				}
			}

			// Code Coverage Support
			if (CompileEnvironment.bCodeCoverage)
			{
				// Clang llvm-cov coverage flags
				if(Target.WindowsPlatform.Compiler.IsClang())
				{
					// /O1 trades coverage precision for a faster binary; see bCodeCoverageOptimized.
					Arguments.Add(CompileEnvironment.bCodeCoverageOptimized ? "/O1" : "/Od");
					Arguments.Add("/clang:-fprofile-instr-generate");

					if (CompileEnvironment.bCodeCoverageMethodOnly)
					{
						// Skip -fcoverage-mapping: per-function counters only, no line/branch coverage.
						Log.TraceInformationOnce("Enabling Clang code coverage flags (method-only, no coverage-mapping)");
					}
					else
					{
						Arguments.Add("/clang:-fcoverage-mapping");

						// Restrict instrumented files, since bCodeCoverage otherwise covers every linked module.
						if (!string.IsNullOrEmpty(CompileEnvironment.CodeCoverageFilterFilesListPath))
						{
							Arguments.Add($"/clang:-fprofile-list=\"{CompileEnvironment.CodeCoverageFilterFilesListPath}\"");
						}

						Log.TraceInformationOnce("Enabling Clang code coverage flags");
					}
				}
			}

			//
			//	Debug
			//
			if (CompileEnvironment.Configuration == CppConfiguration.Debug)
			{
				// Don't clobber the /O1 added above for bCodeCoverageOptimized.
				if (!(CompileEnvironment.bCodeCoverage && CompileEnvironment.bCodeCoverageOptimized))
				{
					Arguments.Add("/Od");
				}

				// `/Os` causes `clang-cl` to effectively compile with `-Os` which enables optimizations,
				// rendering passing `/Od` to it useless.
				if (!Target.WindowsPlatform.Compiler.IsClang())
				{
					// Favor code size (especially useful for embedded platforms).
					Arguments.Add("/Os");
				}

				// Runtime checks and ASan are incompatible.
				if (!Target.WindowsPlatform.bEnableAddressSanitizer)
				{
					Arguments.Add("/RTCs");
				}
			}
			//
			//	Development
			//
			else
			{
				if (!CompileEnvironment.bOptimizeCode)
				{
					// Don't clobber the /O1 added above for bCodeCoverageOptimized.
					if (!(CompileEnvironment.bCodeCoverage && CompileEnvironment.bCodeCoverageOptimized))
					{
						Arguments.Add("/Od");
					}
				}
				else
				{

					if (Target.WindowsPlatform.Compiler.IsClang())
					{
						switch (CompileEnvironment.OptimizationLevel)
						{
							case OptimizationMode.Size:
								{
									// We use Clang's -Oz here because it produces a smaller binary than /O1
									Arguments.Add("-Xclang -Oz");
								}
								break;
							case OptimizationMode.SizeAndSpeed:
								{
									// Typically the Cl compatible /Ox /Os args result in a smaller binary than just -XClang -Os (by 30MB or so in a Dev build)
									// However, when using PGO, -XClang -Os is the same size but marginally faster
									if ( CompileEnvironment.bPGOProfile || CompileEnvironment.bPGOOptimize )
									{
										Arguments.Add("-Xclang -Os");
									}
									else
									{
										Arguments.Add("/Ox");
										Arguments.Add("/Os");
									}
								}
								break;
							case OptimizationMode.Speed:
								{
									if ( CompileEnvironment.bPGOProfile || CompileEnvironment.bPGOOptimize )
									{
										// This is optimal both for speed and size when PGO is enabled
										Arguments.Add("-Xclang -Os");
									}
									else
									{
										// Maximum optimizations. We just use the MSVC flags and let the Clang-Cl driver translate
										Arguments.Add("/Ox");
										Arguments.Add("/Ot");
									}
								}
								break;
						}
					}
					else
					{
						// Maximum optimizations.
						Arguments.Add("/Ox");

						if (CompileEnvironment.OptimizationLevel != OptimizationMode.Speed)
						{
							Arguments.Add("/Os");
						}
						else
						{
							// Favor code speed.
							Arguments.Add("/Ot");
						}
					}

					// Coalesce duplicate strings
					Arguments.Add("/GF");

					// Only omit frame pointers on the PC (which is implied by /Ox) if wanted.
					if (CompileEnvironment.bOmitFramePointers == false)
					{
						Arguments.Add("/Oy-");
					}
				}
			}

			// Volatile Metadata is enabled by default and improves x64 emulation on arm64, but may come at a small perfomance cost
			if (Target.WindowsPlatform.Compiler.IsMSVC() && CompileEnvironment.Architecture == UnrealArch.X64 && Target.WindowsPlatform.bDisableVolatileMetadata)
			{
				Arguments.Add("/volatileMetadata-");
			}

			//
			// LTCG and PGO
			//
			bool bEnableLTCG =
				CompileEnvironment.bPGOProfile ||
				CompileEnvironment.bPGOOptimize ||
				CompileEnvironment.bAllowLTCG;
			if (bEnableLTCG && !Target.WindowsPlatform.Compiler.IsClang())
			{
				// Enable link-time code generation.
				Arguments.Add("/GL");
			}

			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				if (bEnableLTCG)
				{
					// Enable link-time code generation. Requires Clang linker.
					Arguments.Add("-flto=thin");
				}

				if (CompileEnvironment.bPGOProfile)
				{
					// Generate instrumented code.
					if (Target.WindowsPlatform.bSampleBasedPGO)
					{
						if (Target.WindowsPlatform.Compiler.IsIntel())
						{
							Arguments.Add("-fprofile-sample-generate");
							Arguments.Add($"-fprofile-dwo-dir=\"{CompileEnvironment.PGOProfileFile.Directory}\"");
							Arguments.Add("-gsplit-dwarf");
						}
						else
						{
							Arguments.Add("-gdwarf");
							Arguments.Add("-gsplit-dwarf");
							Arguments.Add("-gline-tables-only");
							Arguments.Add("/clang:-fdebug-info-for-profiling");
							Arguments.Add("/clang:-funique-internal-linkage-names");
						}
					}
					else
					{
						Arguments.Add("-fprofile-generate");

						// generate minimal debugging information for profiling
						Arguments.Add("-gline-tables-only");
					}
				}
				else if (CompileEnvironment.bPGOOptimize)
				{
					// Use a merged profdata file.
					FileReference profDataFilename = CompileEnvironment.PGOProfileFile;
					if (Target.WindowsPlatform.bSampleBasedPGO)
					{
						if (Target.WindowsPlatform.Compiler.IsIntel())
						{
							Arguments.Add($"-fprofile-sample-use=\"{profDataFilename}\"");
						}
						else
						{
							Arguments.Add($"/clang:-fprofile-sample-use=\"{profDataFilename}\"");
						}
					}
					else
					{
						Arguments.Add($"-fprofile-use=\"{profDataFilename}\"");
					}
				}
			}

			//
			//	PC
			//
			if (CompileEnvironment.Architecture == UnrealArch.X64 && CompileEnvironment.MinCpuArchX64 != MinimumCpuArchitectureX64.None)
			{
				MinimumCpuArchitectureX64 minCpuArchX64 = CompileEnvironment.MinCpuArchX64;
				// Define /arch:AVX[2,512] for the current compilation unit.  Machines without AVX support will crash on any SSE/AVX instructions if they run this compilation unit.
				if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					Arguments.Add($"/arch:{minCpuArchX64}".Replace('_', '.'));
				}
				else if (Target.WindowsPlatform.Compiler.IsClang())
				{
					VersionNumber clangVersion = Target.WindowsPlatform.Compiler.IsIntel() ? MicrosoftPlatformSDK.GetClangVersionForIntelCompiler(EnvVars.CompilerPath) : EnvVars.CompilerVersion;
					// Downgrade AVX if unsupported by Clang version
					if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_2 && clangVersion < new VersionNumber(20, 1))
					{
						minCpuArchX64 = MinimumCpuArchitectureX64.AVX10_1;
					}

					if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX)
					{
						// Apparently MSVC enables (a subset?) of BMI (bit manipulation instructions) when /arch:AVX is set. Some code relies on this, so mirror it by enabling BMI1
						Arguments.Add("-mavx");
						Arguments.Add("-mbmi");
					}
					if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX2)
					{
						Arguments.Add("-mavx2");
						Arguments.Add("-mfma"); // Matching MSVC which includes FMA with /arch:AVX2
					}
					if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX512)
					{
						// Match MSVC which says (https://learn.microsoft.com/en-us/cpp/build/reference/arch-x64?view=msvc-170):
						// > The __AVX512F__, __AVX512CD__, __AVX512BW__, __AVX512DQ__ and __AVX512VL__ preprocessor symbols are defined when the /arch:AVX512 compiler option is specified
						if (minCpuArchX64 < MinimumCpuArchitectureX64.AVX10_1)
						{
							Arguments.Add("-mavx512f");
							Arguments.Add("-mavx512cd");
							Arguments.Add("-mavx512bw");
							Arguments.Add("-mavx512dq");
							Arguments.Add("-mavx512vl");
						}
					}
					if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_1)
					{
						Arguments.Add("-mavx10.1");
					}
					if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_2)
					{
						Arguments.Add("-mavx10.2");
					}
				}

				// AVX available implies sse4 and sse2 available.
				// Inform Unreal code that we have sse2, sse4, and AVX, both available to compile and available to run
				// By setting the ALWAYS_HAS defines, we direct Unreal code to skip cpuid checks to verify that the running hardware supports sse/avx.
				AddDefinition(Arguments, "PLATFORM_ENABLE_VECTORINTRINSICS=1");
				AddDefinition(Arguments, "PLATFORM_MAYBE_HAS_AVX=1");
				AddDefinition(Arguments, "PLATFORM_ALWAYS_HAS_AVX=1");
				if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX2)
				{
					AddDefinition(Arguments, "PLATFORM_ALWAYS_HAS_AVX_2=1");
				}
				if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX512)
				{
					AddDefinition(Arguments, "PLATFORM_ALWAYS_HAS_AVX_512=1");
				}
				if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_1)
				{
					AddDefinition(Arguments, "PLATFORM_ALWAYS_HAS_AVX_10_1=1");
				}
				if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_2)
				{
					AddDefinition(Arguments, "PLATFORM_ALWAYS_HAS_AVX_10_2=1");
				}
			}

			if (CompileEnvironment.Architecture == UnrealArch.X64 && CompileEnvironment.bMinCpuArchAPX)
			{
				if (Target.WindowsPlatform.Compiler.IsIntel())
				{
					Arguments.Add("-mapxf");
				}
				else if (Target.WindowsPlatform.Compiler.IsClang() && EnvVars.CompilerVersion >= new VersionNumber(21))
				{
					Arguments.Add("-mapxf");
				}
				else if (Target.WindowsPlatform.Compiler.IsMSVC() && EnvVars.CompilerVersion >= new VersionNumber(14, 51))
				{
					Arguments.Add("/feature:APX");
				}
			}

			if (CompileEnvironment.Architecture == UnrealArch.X64 && CompileEnvironment.MinCpuArchX64 == MinimumCpuArchitectureX64.None && Target.WindowsPlatform.Compiler.IsIntel())
			{
				// Intel oneAPI has /arch switch for sse4.2. Use it when no minimum is set.
				Arguments.Add("/arch:sse4.2");
			}

			// Prompt the user before reporting internal errors to Microsoft.
			Arguments.Add("/errorReport:prompt");

			AddExceptionArguments(CompileEnvironment, Arguments);

			// If enabled, create debug information.
			if (CompileEnvironment.bCreateDebugInfo)
			{
				/*
				Disabled until we can find a better means to limit the cost of /JMC as it can add considerable runtime overhead

				// Enable Just-My-Code in Debug or Development, unless on Clang
				if ((CompileEnvironment.Configuration == CppConfiguration.Debug || CompileEnvironment.Configuration == CppConfiguration.Development) && !Target.WindowsPlatform.Compiler.IsClang())
				{
					Arguments.Add("/JMC");
				}
				*/

				// Store debug info in .pdb files.
				// @todo clang: PDB files are emited from Clang but do not fully work with Visual Studio yet (breakpoints won't hit due to "symbol read error")
				// @todo clang (update): as of clang 3.9 breakpoints work with PDBs, and the callstack is correct, so could be used for crash dumps. However debugging is still impossible due to the large amount of unreadable variables and unpredictable breakpoint stepping behaviour
				if (CompileEnvironment.bUsePDBFiles || CompileEnvironment.bSupportEditAndContinue)
				{
					// Create debug info suitable for E&C if wanted.
					if (CompileEnvironment.bSupportEditAndContinue)
					{
						Arguments.Add("/ZI");
					}
					// Regular PDB debug information.
					else
					{
						Arguments.Add("/Zi");
					}
					// We need to add this so VS won't lock the PDB file and prevent synchronous updates. This forces serialization through MSPDBSRV.exe.
					// See http://msdn.microsoft.com/en-us/library/dn502518.aspx for deeper discussion of /FS switch.
					if (CompileEnvironment.bUseIncrementalLinking)
					{
						Arguments.Add("/FS");
					}
				}
				// Store C7-format debug info in the .obj files, which is faster.
				else
				{
					Arguments.Add("/Z7");
				}

				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					// https://clang.llvm.org/docs/UsersManual.html#cmdoption-gline-tables-only
					if (CompileEnvironment.bDebugLineTablesOnly)
					{
						Arguments.Add("-gline-tables-only");
					}

					// https://clang.llvm.org/docs/UsersManual.html#cmdoption-fstandalone-debug
					if (Target.WindowsPlatform.bClangStandaloneDebug)
					{
						Arguments.Add("-fstandalone-debug");
					}

					if (CompileEnvironment.bDebugNoInlineLineTables)
					{
						Arguments.Add("-Xclang -gno-inline-line-tables");
					}

					if (CompileEnvironment.bDebugSimpleTemplateNames)
					{
						Arguments.Add("-Xclang -gsimple-template-names");
					}

					// https://clang.llvm.org/docs/UsersManual.html#cmdoption-feliminate-unused-debug-types
					// Intel ICX 2024.2 does not have this option, so turn it off here
					// It also doesn't appear to be supported for Windows Arm64
					if (!Target.WindowsPlatform.Compiler.IsIntel() && !CompileEnvironment.bDebugLineTablesOnly && Target.WindowsPlatform.Architecture.bIsX64)
					{
						Arguments.Add("-fno-eliminate-unused-debug-types");
					}
				}
			}

			// Specify the appropriate runtime library based on the platform and config.
			if (CompileEnvironment.bUseStaticCRT)
			{
				if (CompileEnvironment.bUseDebugCRT)
				{
					Arguments.Add("/MTd");
				}
				else
				{
					Arguments.Add("/MT");
				}
			}
			else
			{
				if (CompileEnvironment.bUseDebugCRT)
				{
					Arguments.Add("/MDd");
				}
				else
				{
					Arguments.Add("/MD");
				}
			}

			if (Target.WindowsPlatform.Compiler.IsMSVC())
			{
				// Allow large object files to avoid hitting the 2^16 section limit when running with -StressTestUnity.
				// Note: not needed for clang, it implicitly upgrades COFF files to bigobj format when necessary.
				Arguments.Add("/bigobj");

				// This flag changes so msvc delay instantiation of virtual methods until they are needed.
				// This brings msvc behavior closer to clang/gcc and also reduces pch/binary size a bit while increasing obj files a tiny bit (net win)
				Arguments.Add("/dximplicitlyinstantiatevirtualfunction-");
			}

			FPSemanticsMode fpSemantics = CompileEnvironment.FPSemantics;
			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				// FMath::Sqrt calls get inlined and when reciprical is taken, turned into an rsqrtss instruction,
				// which is *too* imprecise for, e.g., TestVectorNormalize_Sqrt in UnrealMathTest.cpp
				// TODO: Observed in clang 7.0, presumably the same in Intel C++ Compiler?
				fpSemantics = FPSemanticsMode.Precise;
			}

			// If we are the editor we want to be precise to ensure more consistent data generation across builds.
			// Programs may get used as child processes for data generation.
			if (fpSemantics == FPSemanticsMode.Default && Target.DefaultBuildSettings >= BuildSettingsVersion.V7)
			{
				if (Target.Type == TargetType.Editor || Target.Type == TargetType.Program)
				{
					fpSemantics = FPSemanticsMode.Precise;
				}
			}

			switch (fpSemantics)
			{
				case FPSemanticsMode.Default: // Default is imprecise FP semantics.
				case FPSemanticsMode.Imprecise: Arguments.Add("/fp:fast"); break;
				case FPSemanticsMode.Precise:
					if (Target.WindowsPlatform.Compiler.IsClang())
					{
						// Clang defaults to -ffp-contract=on even with /fp:precise, which allows fusing multiplications and additions into FMAs.
						// Passing this alongside /fp:precise emits a warning, but /fp:precise is already the default so it's safe to omit.
						Arguments.Add("/clang:-ffp-contract=off");
					}
					else
					{
						Arguments.Add("/fp:precise");
					}
					break;
				default:
					throw new BuildException($"Unsupported FP semantics: {fpSemantics}");
			}

			if (Target.WindowsPlatform.Compiler.IsIntel())
			{
				Arguments.Add("/Qvec-peel-loops");
				Arguments.Add("/Qvec-remainder-loops");
				Arguments.Add("/Qvec-with-mask");
				Arguments.Add("/Qopt-dynamic-align");
				Arguments.Add("/Qunroll");
				Arguments.Add("/Qopt-streaming-stores:auto");
				Arguments.Add("/Qopt-jump-tables");
				Arguments.Add("/Qbranches-within-32B-boundaries");

				VersionNumber clangVersion = MicrosoftPlatformSDK.GetClangVersionForIntelCompiler(EnvVars.CompilerPath);

				// Intel ICX 2025.1 reports ldexpf as part of math library, but comes up as unresolved
				if (clangVersion >= new VersionNumber(20))
				{
					Arguments.Add("-fno-builtin-ldexpf");
				}
			}

			// Intel oneAPI compiler does not support /Zo
			if (CompileEnvironment.bOptimizeCode && Target.WindowsPlatform.Compiler != WindowsCompiler.Intel)
			{
				// Allow optimized code to be debugged more easily.  This makes PDBs a bit larger, but doesn't noticeably affect
				// compile times.  The executable code is not affected at all by this switch, only the debugging information.
				Arguments.Add("/Zo");
			}

			if (Target.WindowsPlatform.StructMemberAlignment != null)
			{
				Arguments.Add($"/Zp{Target.WindowsPlatform.StructMemberAlignment}");
			}

			if (CompileEnvironment.DefaultWarningLevel == WarningLevel.Error)
			{
				Arguments.Add("/WX");
			}

			if (CompileEnvironment.bUseHeaderUnitsForPch)
			{
				// This is needed when compiling with header units. By default _CRT_MEMCPY_S_INLINE is "static inline"
				// "static inline" means that function is private to module which causes compile errors when other windows includes uses memcpy_s and friends
				AddDefinition(Arguments, "_CRT_MEMCPY_S_INLINE=inline");

				// Header units don't inherit the engine-wide warning policy: under /exportHeader and
				// /headerUnit (import), the #pragma warning(disable/error) state from WindowsPlatformCompilerSetup.h
				// (pulled in textually via the PCH include chain) does not govern the exported unit body, nor the
				// importing TU where template instantiations actually emit. Force-include the policy textually so it
				// applies to every header-unit compile - both the .ifc export and every consumer that imports it.
				FileItem headerUnitSetupFile = FileItem.GetItemByFileReference(
					FileReference.Combine(Unreal.EngineDirectory, "Source", "Runtime", "Core", "Public", "Windows", "WindowsPlatformCompilerSetup.h"));
				AddForceIncludeFile(Arguments, headerUnitSetupFile, CompileEnvironment.RootPaths);
			}

			// Disable C4702: unreachable code. It is unreliable and Microsoft recommends against relying on it.
			Arguments.Add("/wd4702"); // unreachable code

			AppendCLArguments_CompileWarnings(CompileEnvironment, Arguments);

			if (CompileEnvironment.Architecture == UnrealArch.Arm64ec)
			{
				Arguments.Add("/arm64EC");
				// The latest vc toolchain requires that these be manually set for arm64ec.
				AddDefinition(Arguments, "_ARM64EC_");
				AddDefinition(Arguments, "_ARM64EC_WORKAROUND_");
				AddDefinition(Arguments, "ARM64EC");
				AddDefinition(Arguments, "AMD64");
				AddDefinition(Arguments, "_AMD64_");
				AddDefinition(Arguments, "_WINDOWS");
				AddDefinition(Arguments, "WIN32");
			}
		}

		private void AddIncludePathArguments(CppCompileEnvironment compileEnvironment, WindowsCompiler compiler, List<string> arguments)
		{
			foreach (DirectoryReference includePath in compileEnvironment.UserIncludePaths)
			{
				AddIncludePath(arguments, includePath, compiler, compileEnvironment.RootPaths);
			}

			foreach (DirectoryReference includePath in compileEnvironment.SystemIncludePaths)
			{
				AddSystemIncludePath(arguments, includePath, compiler, compileEnvironment.RootPaths);
			}

			foreach (DirectoryReference includePath in EnvVars.IncludePaths)
			{
				AddSystemIncludePath(arguments, includePath, compiler, compileEnvironment.RootPaths);
			}
		}

		internal void AppendCLArguments_GlobalIWYU(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			AddIncludePathArguments(compileEnvironment, Target.WindowsPlatform.Compiler, arguments);

			arguments.Add($"-fms-compatibility-version=19.{EnvVars.ToolChainVersion.GetComponent(1)}");
			arguments.Add("-Wno-invalid-constexpr");

			AddDefinition(arguments, "_CRT_USE_BUILTIN_OFFSETOF");
			AddDefinition(arguments, "_CRT_SECURE_NO_WARNINGS");

			AddExceptionArguments(compileEnvironment, arguments);

			// This is a bit messed up. Since include-what-you-use exe and this path does not really match.
			// But some code includes cpuid.h behind #if PLATFORM_COMPILER_CLANG so we need this folder to find that file
			AddClangResourceDirArgument(compileEnvironment, arguments);

			AppendCLArguments_CompileWarnings(compileEnvironment, arguments);
		}

		internal virtual void AppendCLArguments_H(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			AppendCLArguments_CPP(CompileEnvironment, Arguments);
			
			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				ClangWarnings.GetHeaderDisabledWarnings(Arguments);
			}
		}

		internal virtual void AppendCLArguments_CPP(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// Explicitly compile the file as C++.
			Arguments.Add("/TP");

			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				string fileSpecifier = "c++";
				if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create)
				{
					// Tell Clang to generate a PCH header
					fileSpecifier += "-header";
				}

				Arguments.Add($"-Xclang -x -Xclang \"{fileSpecifier}\"");
			}

			if (!CompileEnvironment.bEnableBufferSecurityChecks)
			{
				// This will disable buffer security checks (which are enabled by default) that the MS compiler adds around arrays on the stack,
				// Which can add some performance overhead, especially in performance intensive code
				// Only disable this if you know what you are doing, because it will be disabled for the entire module!
				Arguments.Add("/GS-");
			}

			// Configure RTTI
			if (CompileEnvironment.bUseRTTI)
			{
				// Enable C++ RTTI.
				Arguments.Add("/GR");
			}
			else
			{
				// Disable C++ RTTI.
				Arguments.Add("/GR-");
			}

			string clangCppStandard;
			switch (CompileEnvironment.CppStandard)
			{
				case CppStandardVersion.Cpp20:
					Arguments.Add("/std:c++20");
					clangCppStandard = "c++20";
					break;
				case CppStandardVersion.Cpp23:
					Arguments.Add(Target.WindowsPlatform.Compiler.IsMSVC() && EnvVars.CompilerVersion >= new VersionNumber(14, 52) ? "/std:c++23" : "/std:c++23preview");
					clangCppStandard = "c++23";
					break;
				case CppStandardVersion.Cpp26:
				case CppStandardVersion.Latest:
					Arguments.Add("/std:c++latest");
					clangCppStandard = "c++26";
					break;
				default:
					throw new BuildException($"Unsupported C++ standard type set: {CompileEnvironment.CppStandard}");
			}

			if (Target.IntermediateEnvironment == UnrealIntermediateEnvironment.GenerateClangDatabase && Target.WindowsPlatform.Compiler.IsClang())
			{
				Arguments.Add($"-Xclang -std={clangCppStandard}");
			}

			if (CompileEnvironment.CppStandard >= CppStandardVersion.Cpp20)
			{
				// warning C5054: operator ___: deprecated between enumerations of different types
				// re: http://www.open-std.org/jtc1/sc22/wg21/docs/papers/2018/p1120r0.html

				// It seems unclear whether the deprecation will be enacted in C++23 or not
				// e.g. http://www.open-std.org/jtc1/sc22/wg21/docs/papers/2020/p2139r2.html
				// Until the path forward is clearer, it seems reasonable to leave things as they are.
				Arguments.Add("/wd5054");
			}

			if (CompileEnvironment.bEnableCoroutines)
			{
				if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					Arguments.Add("/await:strict");
				}
			}

			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				if (!Target.WindowsPlatform.Architecture.bIsX64 && EnvVars.ClangVersion < new VersionNumber(23))
				{
					// Before LLVM 23, MachineCopyPropagation could assign variable locations to NEON register tuples
					// that CodeView cannot encode ("unknown codeview register Q16_Q17_Q18_Q19", UE-300337).
					// Emit CodeView line tables without variable locations until the fix is available:
					// https://github.com/llvm/llvm-project/pull/207861
					Arguments.Add("-gline-tables-only");
				}
				
				// Enable codeview ghash for faster lld links with Clang and Intel
				Arguments.Add("-Xclang -gcodeview-ghash");

				if (CompileEnvironment.bEnableAutoRTFMInstrumentation)
				{
					Arguments.Add("-fautortfm");

					if (CompileEnvironment.bEnableAutoRTFMVerification)
					{
						Arguments.Add("-fautortfm-verify");
					}
				}

				if (CompileEnvironment.bAutoRTFMVerify)
				{
					Arguments.Add("-Xclang -mllvm -Xclang -autortfm-verify");
				}

				if (CompileEnvironment.bAutoRTFMClosedStaticLinkage)
				{
					Arguments.Add("-Xclang -mllvm -Xclang -autortfm-closed-static-linkage");
				}

				if (CompileEnvironment.bAutoRTFMRedirectionInstrumentation)
				{
					Arguments.Add("-Xclang -mllvm -Xclang -autortfm-enable-redirection-instrumentation");
				}
			}
		}

		internal void AppendCLArguments_C(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			// Explicitly compile the file as C.
			arguments.Add("/TC");

			// Level 0 warnings.  Needed for external C projects that produce warnings at higher warning levels.
			// Forcibly remove "/W4" in order to avoid excessive warning that we know will happen.
			// > Command line warning D9025 : overriding '/W4' with '/W0'
			arguments.Remove("/W4");
			arguments.Add("/W0");

			// Select C Standard version available
			// Select C Standard version available
			switch (compileEnvironment.CStandard)
			{
				case CStandardVersion.None:
				case CStandardVersion.C89:
				case CStandardVersion.C99:
					break;
				case CStandardVersion.C11:
					arguments.Add("/std:c11");
					break;
				case CStandardVersion.C17:
				case CStandardVersion.Latest:
					arguments.Add("/std:c17");
					break;
				default:
					throw new BuildException($"Unsupported C standard type set: {compileEnvironment.CStandard}");
			}

			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				if (compileEnvironment.bEnableAutoRTFMInstrumentation)
				{
					arguments.Add("-fautortfm");

					if (compileEnvironment.bEnableAutoRTFMVerification)
					{
						arguments.Add("-fautortfm-verify");
					}
				}

				if (compileEnvironment.bAutoRTFMVerify)
				{
					arguments.Add("-Xclang -mllvm -Xclang -autortfm-verify");
				}

				if (compileEnvironment.bAutoRTFMClosedStaticLinkage)
				{
					arguments.Add("-Xclang -mllvm -Xclang -autortfm-closed-static-linkage");
				}

				if (compileEnvironment.bAutoRTFMRedirectionInstrumentation)
				{
					arguments.Add("-Xclang -mllvm -Xclang -autortfm-enable-redirection-instrumentation");
				}
			}
		}

		void AppendCLArguments_CompileWarnings(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			// Set warning level.
			// Restrictive during regular compilation.
			arguments.Add("/W4");

			// Treat warnings as errors
			if (compileEnvironment.bWarningsAsErrors)
			{
				arguments.Add("/WX");
			}

			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				// Disable specific warnings that cause problems with Clang
				// NOTE: These must appear after we set the MSVC warning level

				// @todo clang: Ideally we want as few warnings disabled as possible

				// Treat all warnings as errors by default
				arguments.Add("-Werror");   // https://clang.llvm.org/docs/UsersManual.html#cmdoption-werror

				VersionNumber clangVersion = Target.WindowsPlatform.Compiler == WindowsCompiler.Intel ? MicrosoftPlatformSDK.GetClangVersionForIntelCompiler(EnvVars.CompilerPath) : EnvVars.CompilerVersion;

				ClangWarnings.GetWarnings(compileEnvironment, clangVersion, arguments, Target.WindowsPlatform.Compiler == WindowsCompiler.EpicClang);
			}

			arguments.AddRange(compileEnvironment.CppCompileWarnings.GenerateWarningCommandLineArgs(compileEnvironment, typeof(VCToolChain)));
		}

		private bool UseDwarf(LinkEnvironment linkEnvironment)
		{
			return (Target.WindowsPlatform.Compiler == WindowsCompiler.Clang || Target.WindowsPlatform.Compiler == WindowsCompiler.EpicClang) &&
				Target.WindowsPlatform.bSampleBasedPGO &&
				linkEnvironment.bPGOProfile;
		}

		protected virtual void AppendLinkArguments(LinkEnvironment LinkEnvironment, List<string> Arguments)
		{
			if (Target.WindowsPlatform.Compiler == WindowsCompiler.Clang || Target.WindowsPlatform.Compiler == WindowsCompiler.EpicClang)
			{
				// @todo clang: The following static libraries aren't linking correctly with Clang:
				//		tbbmalloc.lib, zlib_64.lib, libpng_64.lib, freetype2412MT.lib, IlmImf.lib
				//		LLD: Assertion failed: result.size() == 1, file ..\tools\lld\lib\ReaderWriter\FileArchive.cpp, line 71
				//

				// Only omit frame pointers on the PC (which is implied by /Ox) if wanted.
				if (!LinkEnvironment.bOmitFramePointers)
				{
					Arguments.Add("--disable-fp-elim");
				}
			}

			// Don't create a side-by-side manifest file for the executable.
			if (Target.WindowsPlatform.ManifestFile == null || LinkEnvironment.bIsBuildingDLL)
			{
				Arguments.Add("/MANIFEST:NO");
			}
			else
			{
				Arguments.Add("/MANIFEST:EMBED");
				FileItem manifestFile = FileItem.GetItemByPath(Target.WindowsPlatform.ManifestFile);
				Arguments.Add($"/MANIFESTINPUT:\"{NormalizeCommandLinePath(manifestFile, LinkEnvironment.RootPaths)}\"");

				// Embed a dependency on the SxS assembly manifest. this is for dependent runtime DLLs
				if (!Target.Architecture.bIsX64)
				{
#pragma warning disable CA1308 // Normalize strings to uppercase - external argument should use the correct case
					string assemblyName = Target.Architecture.ToString().ToLowerInvariant();
#pragma warning restore CA1308
					Arguments.Add($"/MANIFESTDEPENDENCY:\"name='{assemblyName}' processorArchitecture='arm64' version='1.0.0.0' type='win32'\"");
				}
			}

			// Prevents the linker from displaying its logo for each invocation.
			Arguments.Add("/NOLOGO");

			// On Clang, use DWARF debug info format for sample based PGO profile configs
			if (UseDwarf(LinkEnvironment))
			{
				Arguments.Add("/DEBUG:DWARF");
			}
			// Address sanitizer requires debug info for symbolizing callstacks whether
			// we're building debug or shipping.
			else if (LinkEnvironment.bCreateDebugInfo || Target.WindowsPlatform.bEnableAddressSanitizer)
			{
				// Output debug info for the linked executable.
				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					Arguments.Add("/DEBUG:GHASH");
				}
				else
				{
					Arguments.Add("/DEBUG:FULL");
				}
			}

			// Prompt the user before reporting internal errors to Microsoft.
			if (!Target.WindowsPlatform.bAllowRadLinker)
			{
				Arguments.Add("/errorReport:prompt");
			}

			//
			//	PC
			//
			if (UseWindowsArchitecture(LinkEnvironment.Platform))
			{
				Arguments.Add($"/MACHINE:{WindowsExports.GetArchitectureName(Target.WindowsPlatform.Architecture)}");
				{
					if (LinkEnvironment.bIsBuildingConsoleApplication)
					{
						Arguments.Add("/SUBSYSTEM:CONSOLE");
					}
					else
					{
						if (Target.WindowsPlatform.bAllowRadLinker) // Suppress Warning(054): RADLINK: /SUBSYSTEM: overriding subystem "windows" with "windows"
						{
							Arguments.Add("/rad_ignore:54");
						}

						Arguments.Add("/SUBSYSTEM:WINDOWS");
					}
				}

				if (LinkEnvironment.bIsBuildingConsoleApplication && !LinkEnvironment.bIsBuildingDLL && !String.IsNullOrEmpty(LinkEnvironment.WindowsEntryPointOverride))
				{
					// Use overridden entry point
					Arguments.Add($"/ENTRY:{LinkEnvironment.WindowsEntryPointOverride}");
				}

				// Allow the OS to load the EXE at different base addresses than its preferred base address.
				Arguments.Add("/FIXED:No");

				// Explicitly declare that the executable is compatible with Data Execution Prevention.
				Arguments.Add("/NXCOMPAT");
			}

			// Set the default stack size.
			if (LinkEnvironment.Platform.IsInGroup(UnrealPlatformGroup.Microsoft))
			{
				if (LinkEnvironment.DefaultStackSize > 0)
				{
					if (LinkEnvironment.DefaultStackSizeCommit > 0)
					{
						Arguments.Add($"/STACK:{LinkEnvironment.DefaultStackSize},{LinkEnvironment.DefaultStackSizeCommit}");
					}
					else
					{
						Arguments.Add($"/STACK:{LinkEnvironment.DefaultStackSize}");
					}
				}
			}

			// Allow delay-loaded DLLs to be explicitly unloaded.
			if (Target.WindowsPlatform.Architecture == UnrealArch.X64)
			{
				Arguments.Add("/DELAY:UNLOAD");
			}

			if (LinkEnvironment.bIsBuildingDLL)
			{
				Arguments.Add("/DLL");
			}

			if (String.IsNullOrEmpty(Target.WindowsPlatform.PdbAlternatePath))
			{
				// Don't embed the full PDB path; we want to be able to move binaries elsewhere. They will always be side by side.
				Arguments.Add("/PDBALTPATH:%_PDB%");
			}
			else
			{
				// Embed an alternate PDB path into the executable
				Arguments.Add($"/PDBALTPATH:\"{Target.WindowsPlatform.PdbAlternatePath}\"");
			}

			// Deterministic link support
			if (LinkEnvironment.bDeterministic)
			{
				if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					Arguments.Add("/experimental:deterministic");
				}
			}

			if (Target.WindowsPlatform.Compiler.IsClang() || Target.WindowsPlatform.bAllowRadLinker)
			{
				Arguments.Add("/Brepro");
			}

			if (Target.WindowsPlatform.Compiler.IsMSVC() && Target.WindowsPlatform.bVCFastFail && !LinkEnvironment.bPGOOptimize && !LinkEnvironment.bPGOProfile)
			{
				Arguments.Add("/fastfail");
			}

			if (Target.WindowsPlatform.Compiler.IsMSVC() && Target.WindowsPlatform.bVCExtendedWarningInfo && !Target.WindowsPlatform.bAllowRadLinker)
			{
				Arguments.Add("/d2:-ExtendedWarningInfo");
			}

			// Allow for PDBs larger than 4GB
			if (Target.WindowsPlatform.PdbPageSize.HasValue)
			{
				Arguments.Add($"/PDBPAGESIZE:{System.Numerics.BitOperations.RoundUpToPowerOf2(Target.WindowsPlatform.PdbPageSize.Value)}");
				//Arguments.Add("/PDBCompress"); // Do not turn this on, it makes link times almost 2x slower. This is _only_ to save local disk space. Will _not_ make actual file smaller for network transfer
			}

			// Reduce optimizations for huge functions, may improve compile time a the expense of speed for functions over the threshold
			if (Target.WindowsPlatform.Compiler.IsMSVC() && Target.WindowsPlatform.bReducedOptimizeHugeFunctions)
			{
				Arguments.Add("/d2:\"-ReducedOptimizeHugeFunctions\"");
				Arguments.Add($"/d2:\"-ReducedOptimizeThreshold:{Target.WindowsPlatform.ReducedOptimizeHugeFunctionsThreshold}\"");
			}

			//
			//	Shipping & LTCG
			//
			if (LinkEnvironment.bAllowLTCG)
			{
				// Use link-time code generation.
				Arguments.Add("/LTCG");

				// This is where we add in the PGO-Lite linkorder.txt if we are using PGO-Lite
				//Result += " /ORDER:@linkorder.txt";
				//Result += " /VERBOSE";
			}

			// Avoid /INCREMENTAL getting ignored (LNK4075) due to /LTCG, /RELEASE, /OPT:ICF, and /DYNAMICDEOPT
			bool bUseIncrementalLinking = LinkEnvironment.bUseIncrementalLinking &&
				LinkEnvironment.Configuration != CppConfiguration.Shipping &&
				!Target.WindowsPlatform.bMergeIdenticalCOMDATs &&
				!LinkEnvironment.bAllowLTCG &&
				!IsDynamicDebuggingEnabled &&
				Target.WindowsPlatform.Architecture == UnrealArch.X64;

			// Generate an image checksum. Always for Shipping, and for other non-incremental links if enabled (see bSetImageChecksum)
			if (LinkEnvironment.Configuration == CppConfiguration.Shipping || (Target.WindowsPlatform.bSetImageChecksum && !bUseIncrementalLinking))
			{
				Arguments.Add("/RELEASE");
			}

			// Eliminate unreferenced symbols.
			if (Target.WindowsPlatform.bStripUnreferencedSymbols)
			{
				Arguments.Add("/OPT:REF");
			}
			else
			{
				Arguments.Add("/OPT:NOREF");
			}

			// Identical COMDAT folding. Prevent Identical Code Folding when instrumentation is enabled to avoid thunks to all be folded together and prevent hotpatching.
			if (Target.WindowsPlatform.bMergeIdenticalCOMDATs && !(Target.WindowsPlatform.Compiler.IsClang() && Target.WindowsPlatform.bSampleBasedPGO && LinkEnvironment.bPGOProfile) && !Target.WindowsPlatform.bEnableInstrumentation)
			{
				Arguments.Add("/OPT:ICF");
			}
			else
			{
				Arguments.Add("/OPT:NOICF");
			}

			// Enable incremental linking if wanted.
			if (bUseIncrementalLinking)
			{
				Arguments.Add("/INCREMENTAL");
				Arguments.Add("/verbose:incr");
			}
			else
			{
				Arguments.Add("/INCREMENTAL:NO");
			}

			// Add any extra options from the target
			if (!String.IsNullOrEmpty(Target.WindowsPlatform.AdditionalLinkerOptions))
			{
				Arguments.Add(Target.WindowsPlatform.AdditionalLinkerOptions);
			}

			// Disable
			//LINK : warning LNK4199: /DELAYLOAD:nvtt_64.dll ignored; no imports found from nvtt_64.dll
			// type warning as we leverage the DelayLoad option to put third-party DLLs into a
			// non-standard location. This requires the module(s) that use said DLL to ensure that it
			// is loaded prior to using it.
			Arguments.Add("/ignore:4199");

			// Suppress warnings about missing PDB files for statically linked libraries.  We often don't want to distribute
			// PDB files for these libraries.
			Arguments.Add("/ignore:4099");      // warning LNK4099: PDB '<file>' was not found with '<file>'

			// Workaround for linker errors when linking against static libraries that were compiled with an older msvc
			// https://github.com/microsoft/STL/issues/2655
			Arguments.Add("/ALTERNATENAME:__imp___std_init_once_begin_initialize=__imp_InitOnceBeginInitialize");
			Arguments.Add("/ALTERNATENAME:__imp___std_init_once_complete=__imp_InitOnceComplete");

			if (Target.WindowsPlatform.bEnableAddressSanitizer)
			{
				// With clang we seemingly need to explicitly pass the .lib's to link against for ASan.
				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					DirectoryReference asanRuntimeDir;
					string asanArchSuffix;
					if (EnvVars.Architecture == UnrealArch.X64)
					{
						asanRuntimeDir = EnvVars.ClangWindowsRuntimeDir;
						// EpicClang ships un-suffixed runtimes (per-target layout); upstream Clang keeps the -<arch> suffix.
						asanArchSuffix = Target.WindowsPlatform.Compiler == WindowsCompiler.EpicClang ? "" : "-x86_64";
					}
					else
					{
						throw new BuildException("Unsupported build architecture for Address Sanitizer");
					}

					// Insert the ASan libraries explicitly at the start so that they lead the import table and initialize before other libs
					string asanRuntimeLib = $"clang_rt.asan_dynamic{asanArchSuffix}.lib";
					string asanDebugRuntimeLib = $"clang_rt.asan_dbg_dynamic{asanArchSuffix}.lib";
					List<FileReference> asanLibraries =
					[
						FileReference.Combine(asanRuntimeDir, Target.bDebugBuildsActuallyUseDebugCRT ? asanDebugRuntimeLib : asanRuntimeLib),
						FileReference.Combine(asanRuntimeDir, $"clang_rt.asan_dynamic_runtime_thunk{asanArchSuffix}.lib")
					];
					LinkEnvironment.Libraries.InsertRange(0, asanLibraries);
				}
			}

			if (Target.WindowsPlatform.bEnableUndefinedBehaviorSanitizer)
			{
				// With clang we seemingly need to explicitly pass the .lib's to link against for UBSan.
				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					DirectoryReference ubsanRuntimeDir;
					string ubsanArchSuffix;
					if (EnvVars.Architecture == UnrealArch.X64)
					{
						ubsanRuntimeDir = EnvVars.ClangWindowsRuntimeDir;
						// EpicClang ships un-suffixed runtimes (per-target layout); upstream Clang keeps the -<arch> suffix.
						ubsanArchSuffix = Target.WindowsPlatform.Compiler == WindowsCompiler.EpicClang ? "" : "-x86_64";
					}
					else
					{
						throw new BuildException("Unsupported build architecture for Undefined Behavior Sanitizer");
					}
					string ubsanRuntimeLib = $"clang_rt.ubsan_standalone{ubsanArchSuffix}.lib";
					LinkEnvironment.Libraries.Add(FileReference.Combine(ubsanRuntimeDir, ubsanRuntimeLib));
				}
			}
			
			if (LinkEnvironment.bCodeCoverage)
			{
				// Link the clang profile runtime.
				if (Target.WindowsPlatform.Compiler.IsClang())
				{
					DirectoryReference profileRuntimeDir;
					string profileArchSuffix;
					if (EnvVars.Architecture == UnrealArch.X64)
					{
						profileRuntimeDir = EnvVars.ClangWindowsRuntimeDir;
						// EpicClang deploys the profile runtime without the -<arch> suffix (matching the
						// bare clang_rt.profile.lib its coverage /DEFAULTLIB directive requests); other
						// Clang layouts keep the suffix.
						profileArchSuffix = Target.WindowsPlatform.Compiler == WindowsCompiler.EpicClang ? "" : "-x86_64";
					}
					else
					{
						throw new BuildException("Unsupported build architecture for Code Coverage");
					}
					string profileRuntimeLib = $"clang_rt.profile{profileArchSuffix}.lib";
					LinkEnvironment.Libraries.Add(FileReference.Combine(profileRuntimeDir, profileRuntimeLib));

					// Export the LLVM profile entry points so the exe can flush each DLL's profile.
					if (LinkEnvironment.bIsBuildingDLL)
					{
						Arguments.Add("/EXPORT:__llvm_profile_write_file");
						Arguments.Add("/EXPORT:__llvm_profile_set_filename");
						Arguments.Add("/EXPORT:__llvm_profile_reset_counters");
						Arguments.Add("/EXPORT:__llvm_profile_begin_counters");
						Arguments.Add("/EXPORT:__llvm_profile_end_counters");
					}
				}
			}
		}

		protected virtual void AppendLibArguments(LinkEnvironment LinkEnvironment, List<string> Arguments)
		{
			// Prevents the linker from displaying its logo for each invocation.
			Arguments.Add("/NOLOGO");

			// Prompt the user before reporting internal errors to Microsoft.
			Arguments.Add("/errorReport:prompt");

			//
			//	PC
			//
			if (UseWindowsArchitecture(LinkEnvironment.Platform))
			{
				Arguments.Add($"/MACHINE:{WindowsExports.GetArchitectureName(Target.WindowsPlatform.Architecture)}");
				{
					if (LinkEnvironment.bIsBuildingConsoleApplication)
					{
						Arguments.Add("/SUBSYSTEM:CONSOLE");
					}
					else
					{
						Arguments.Add("/SUBSYSTEM:WINDOWS");
					}
				}
			}

			//
			//	Shipping & LTCG
			//
			if (LinkEnvironment.bAllowLTCG || LinkEnvironment.Configuration == CppConfiguration.Shipping)
			{
				// Use link-time code generation.
				Arguments.Add("/LTCG");
			}

			// Always build import libraries in deterministic mode, as no codegen is run this does not add any additional time
			if (!EnvVars.Compiler.IsClang())
			{
				Arguments.Add("/experimental:deterministic");
			}
		}

		private VCCompileAction CreateBaseCompileAction(CppCompileEnvironment compileEnvironment)
		{
			VCCompileAction baseCompileAction = new(EnvVars);

			// TODO: Revisit this code. We want to use d1trimfile to make outputs machine independent.
			// but want to make sure we're not causing any frustration for devs (since __FILE__ will show a relative path with lines below)
			// Also need to find the equivalent for clang
#if false
			if (!Target.WindowsPlatform.Compiler.IsClang())
			{
				foreach (DirectoryItem rootPath in rootPaths)
				{
					string pathName = rootPath.FullName;
					if (pathName.Contains(' '))
						BaseCompileAction.Arguments.Add($"\"/d1trimfile:{pathName}\\\"");
					else
						BaseCompileAction.Arguments.Add($"/d1trimfile:{pathName}\\");
				}
			}
#endif
			baseCompileAction.RootPaths = compileEnvironment.RootPaths;

			// Add additional response files
			baseCompileAction.AdditionalResponseFiles.AddRange(compileEnvironment.AdditionalResponseFiles);

			baseCompileAction.bIsAnalyzing = Target.StaticAnalyzer != StaticAnalyzer.None && !compileEnvironment.bDisableStaticAnalysis && !(Target.WindowsPlatform.Compiler.IsClang() && compileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create);
			baseCompileAction.bWarningsAsErrors = compileEnvironment.bWarningsAsErrors;

			// Add include paths to the argument list.
			baseCompileAction.IncludePaths.AddRange(compileEnvironment.UserIncludePaths);
			baseCompileAction.SystemIncludePaths.AddRange(compileEnvironment.SystemIncludePaths);

			if (!compileEnvironment.bHasSharedResponseFile)
			{
				AppendCLArguments_Global(compileEnvironment, baseCompileAction.Arguments);
				baseCompileAction.SystemIncludePaths.AddRange(EnvVars.IncludePaths);
			}
			else
			{
				// /nologo in the shared file doesn't work to suppress logging.
				baseCompileAction.Arguments.Add("/nologo");

				// Nor does /analyze enable static analysis, although the other /analyze: options in the shared file apply once it is enabled.
				if (!Target.WindowsPlatform.Compiler.IsClang() && Target.StaticAnalyzer == StaticAnalyzer.Default && !compileEnvironment.bDisableStaticAnalysis)
				{
					baseCompileAction.Arguments.Add("/analyze");
				}

				// Nor does /dynamicdeopt enable dynamic debugging
				if (IsDynamicDebuggingEnabled)
				{
					baseCompileAction.Arguments.Add("/dynamicdeopt");
				}
			}

			// Remember the architecture
			baseCompileAction.Architecture = compileEnvironment.Architecture;

			// Add preprocessor definitions to the argument list.
			baseCompileAction.Definitions.AddRange(compileEnvironment.Definitions);

			// Add the force included headers
			baseCompileAction.ForceIncludeFiles.AddRange(compileEnvironment.ForceIncludeFiles);

			// If we're using precompiled headers, set that up now
			if (compileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Include)
			{
				FileItem includeHeader = FileItem.GetItemByFileReference(compileEnvironment.PrecompiledHeaderIncludeFilename!);
				baseCompileAction.ForceIncludeFiles.Insert(0, includeHeader);

				baseCompileAction.UsingPchFile = compileEnvironment.PrecompiledHeaderFile;
				baseCompileAction.PchThroughHeaderFile = includeHeader;

				if (Target.WindowsPlatform.Compiler.IsMSVC() && compileEnvironment.PrecompiledHeaderFile != null && !compileEnvironment.bUseHeaderUnitsForPch && Target.StaticAnalyzer == StaticAnalyzer.Default && !compileEnvironment.bDisableStaticAnalysis)
				{
					baseCompileAction.AdditionalPrerequisiteItems.Add(FileItem.GetItemByFileReference(new FileReference(compileEnvironment.PrecompiledHeaderFile.FullName + "ast")));
				}
			}

			if (EnvVars.Compiler.IsClang() && compileEnvironment.bPGOOptimize)
			{
				baseCompileAction.AdditionalPrerequisiteItems.Add(FileItem.GetItemByFileReference(compileEnvironment.PGOProfileFile));
			}

			// Generate the timing info
			if (compileEnvironment.bPrintTimingInfo && Target.WindowsPlatform.Compiler.IsMSVC())
			{
				baseCompileAction.Arguments.Add("/Bt+ /d2cgsummary");
				baseCompileAction.Arguments.Add("/d1reportTime");
			}

			// MSVC uses multiple threads when compiling CPP files, so the "weight" is more than 1
			if (Target.WindowsPlatform.Compiler.IsMSVC())
			{
				// If deterministic is enabled, MSVC does not use multiple threads
				if (!compileEnvironment.bDeterministic && !compileEnvironment.bPreprocessOnly)
				{
					baseCompileAction.Weight = Target.MSVCCompileActionWeight;

					// If we are building without unity files the multithread part balances out with the start/exit of all the actions
					if (!compileEnvironment.bUseUnity)
					{
						// This is a very lightweight build. no pch or debug info. I/O is also low. Set weight to 1.0f
						if (compileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.None && !compileEnvironment.bCreateDebugInfo)
						{
							baseCompileAction.Weight = 1.0f;
						}
						else
						{
							baseCompileAction.Weight = 1.0f + (baseCompileAction.Weight - 1.0f) * 0.5f;
						}
					}
				}
			}
			else if (Target.WindowsPlatform.Compiler.IsClang())
			{
				baseCompileAction.Weight = Target.ClangCompileActionWeight;
			}

			// Don't farm out creation of precompiled headers as it is the critical path task.
			baseCompileAction.bCanExecuteRemotely =
				compileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.Create ||
				compileEnvironment.bAllowRemotelyCompiledPCHs
				;

			// When compiling with SN-DBS, modules that contain a #import must be built locally
			baseCompileAction.bCanExecuteRemotelyWithSNDBS = baseCompileAction.bCanExecuteRemotely && !compileEnvironment.bBuildLocallyWithSNDBS;

			if (Target.bAllowUbaCompression)
			{
				baseCompileAction.CompilerVersion = $"{baseCompileAction.CompilerVersion} Compressed";
			}

			// Calculate cache bucket. We want to use as few buckets as possible per build but we also
			// want to make sure that the buckets are not getting too big.
			baseCompileAction.CacheBucket = GetCacheBucket(Target, compileEnvironment);

			return baseCompileAction;
		}

		public override FileItem? CopyDebuggerVisualizer(FileItem SourceFile, DirectoryReference IntermediateDirectory, IActionGraphBuilder Graph)
		{
			if (SourceFile.HasExtension(".natvis") || SourceFile.HasExtension(".natstepfilter") || SourceFile.HasExtension(".natjmc"))
			{
				FileReference intermediateFile = FileReference.Combine(IntermediateDirectory, SourceFile.Name);
				if (!Unreal.IsFileInstalled(intermediateFile))
				{
					FileItem item = FileItem.GetItemByFileReference(intermediateFile);
					Graph.CreateCopyAction(SourceFile, item);
					return item; // Only return the item if we are responsible for copying it, for addition to makefile/manifests
				}
			}
			return null;
		}

		public override FileItem? LinkDebuggerVisualizer(FileItem SourceFile, DirectoryReference IntermediateDirectory)
		{
			if (SourceFile.HasExtension(".natvis") || SourceFile.HasExtension(".natstepfilter") || SourceFile.HasExtension(".natjmc"))
			{
				FileItem intermediateFile = FileItem.GetItemByFileReference(FileReference.Combine(IntermediateDirectory, SourceFile.Name));
				return intermediateFile;
			}
			return null;
		}

		protected override CPPOutput CompileCPPFiles(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, string ModuleName, IActionGraphBuilder Graph)
		{
			CPPOutput result = new();

			if (Target.StaticAnalyzer != StaticAnalyzer.None && CompileEnvironment.bDisableStaticAnalysis)
			{
				return result;
			}

			VCCompileAction baseCompileAction = CreateBaseCompileAction(CompileEnvironment);

			// Create a compile action for each source file.
			List<VCCompileAction> actions = [];
			foreach (FileItem sourceFile in InputFiles)
			{
				VCCompileAction compileAction = new(baseCompileAction);
				compileAction.SourceFile = sourceFile;

				bool bIsPlainCFile = Path.GetExtension(sourceFile.AbsolutePath).ToUpperInvariant() == ".C";
				bool bIsHeaderFile = Path.GetExtension(sourceFile.AbsolutePath).ToUpperInvariant() == ".H";

				if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create)
				{
					// Generate a CPP File that just includes the precompiled header.
					string precompiledHeaderIncludeFilenameString = CompileEnvironment.PrecompiledHeaderIncludeFilename!.GetFileName();
					List<string> pchCppFileContents = [
						"// Generated by UnrealBuildTool (VCToolChain.cs)",
						$"// Compiler: {(EnvVars.Compiler.IsMSVC() ? $"MSVC {EnvVars.CompilerVersion}" : $"{EnvVars.Compiler} {EnvVars.CompilerVersion}, MSVC {EnvVars.ToolChainVersion}")}",
						$"#include \"{precompiledHeaderIncludeFilenameString}\""
					];
					compileAction.SourceFile = FileItem.GetItemByFileReference(CompileEnvironment.PrecompiledHeaderIncludeFilename!.ChangeExtension(".cpp"));
					Graph.CreateIntermediateTextFile(compileAction.SourceFile, pchCppFileContents);

					// Add the precompiled header file to the produced items list.
					string pchExtension = CompileEnvironment.bUseHeaderUnitsForPch ? ".ifc" : ".pch";
					compileAction.CreatePchFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, sourceFile.Location.GetFileName() + pchExtension));
					compileAction.PchThroughHeaderFile = FileItem.GetItemByFileReference(CompileEnvironment.PrecompiledHeaderIncludeFilename);

					if (Target.WindowsPlatform.Compiler.IsMSVC() && !CompileEnvironment.bUseHeaderUnitsForPch && Target.StaticAnalyzer == StaticAnalyzer.Default && !CompileEnvironment.bDisableStaticAnalysis)
					{
						compileAction.AdditionalProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, sourceFile.Location.GetFileName() + pchExtension + "ast")));
					}

					// If we're creating a PCH that will be used to compile source files for a library, we need
					// the compiled modules to retain a reference to PCH's module, so that debugging information
					// will be included in the library.  This is also required to avoid linker warning "LNK4206"
					// when linking an application that uses this library.
					if (CompileEnvironment.bIsBuildingLibrary)
					{
						// NOTE: The symbol name we use here is arbitrary, and all that matters is that it is
						// unique per PCH module used in our library
						string fakeUniquePCHSymbolName = CompileEnvironment.PrecompiledHeaderIncludeFilename.GetFileNameWithoutExtension();
						compileAction.Arguments.Add($"/Yl{fakeUniquePCHSymbolName}");
					}

					if (CompileEnvironment.bUseHeaderUnitsForPch)
					{
						string ifcPath = NormalizeCommandLinePath(CompileEnvironment.PrecompiledHeaderIncludeFilename!, CompileEnvironment.RootPaths);
						string tomlString =
							$"[[header-unit]]\r\n" +
							$"name = [\"quote\", '{ifcPath.Replace('/', '\\')}']\r\n" +
							$"ifc = \"{CompileEnvironment.PrecompiledHeaderIncludeFilename!.FullName.Replace('\\', '/') + ".ifc"}\"\r\n";
						FileReference tomlFileRef = FileReference.Combine(OutputDir, sourceFile.Location.GetFileName() + ".toml");
						FileItem tomlFile = Graph.CreateIntermediateTextFile(tomlFileRef, tomlString);
						compileAction.AdditionalPrerequisiteItems.Add(tomlFile);
						result.ObjectFiles.Add(tomlFile);
					}
				}

				string fileName = sourceFile.Name;
				if (CompileEnvironment.CollidingNames != null && CompileEnvironment.CollidingNames.Contains(sourceFile))
				{
					string hashString = ContentHash.MD5(sourceFile.AbsolutePath.Substring(Unreal.RootDirectory.FullName.Length)).GetHashCode().ToString("X4");
					fileName = Path.GetFileNameWithoutExtension(fileName) + "_" + hashString + Path.GetExtension(fileName);
				}

				if (CompileEnvironment.bPreprocessOnly)
				{
					compileAction.PreprocessedFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, fileName + ".i"));
					compileAction.ResponseFile = FileItem.GetItemByFileReference(GetResponseFileName(compileAction.PreprocessedFile));
				}
				else if (Target.WindowsPlatform.Compiler.IsClang() && Target.StaticAnalyzer == StaticAnalyzer.Default && CompileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.Create)
				{
					// Clang analysis does not actually create an object, use the dependency list as the response filename
					string dependencyListFilename = fileName + ".d";
					FileItem dependencyListFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, dependencyListFilename));
					compileAction.ResponseFile = FileItem.GetItemByFileReference(GetResponseFileName(dependencyListFile));
				}
				else
				{
					// Add the object file to the produced item list.
					string objectLeafFilename = fileName + ".obj";
					FileItem objectFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, objectLeafFilename));

					compileAction.ObjectFile = objectFile;
					compileAction.ResponseFile = FileItem.GetItemByFileReference(GetResponseFileName(objectFile));

					if (Target.WindowsPlatform.ObjSrcMapFile != null)
					{
						using (StreamWriter writer = File.AppendText(Target.WindowsPlatform.ObjSrcMapFile))
						{
							writer.WriteLine($"\"{objectLeafFilename}\" -> \"{sourceFile.AbsolutePath}\"");
						}
					}

					if (IsDynamicDebuggingEnabled)
					{
						compileAction.AdditionalProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, fileName + ".alt.obj")));
					}

					if (Target.WindowsPlatform.Compiler.IsMSVC() && CompileEnvironment.bWithAssembly && sourceFile.HasExtension(".cpp"))
					{
						compileAction.AssemblyFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, fileName + ".asm"));
					}

					// Experimental: support for JSON output of timing data
					if (Target.WindowsPlatform.Compiler.IsClang() && CompileEnvironment.bPrintTimingInfo)
					{
						compileAction.Arguments.Add("-ftime-trace");
						compileAction.AdditionalProducedItems.Add(FileItem.GetItemByFileReference(objectFile.Location.ChangeExtension(".json")));
					}
				}

				{
					compileAction.ArtifactMode = ArtifactMode.Enabled;

					if (CompileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.None)
					{
						if (!Target.bUseVFS)
						{
							// Unfortunately we require matching absolute paths for pch to be cached if not using vfs
							compileAction.ArtifactMode |= ArtifactMode.AbsolutePath;
						}

						if (Target.WindowsPlatform.Compiler.IsClang())
						{
							compileAction.Arguments.Add("-Xclang -fno-pch-timestamp"); // This is needed to prevent check on timestamp stored inside pch
							compileAction.Arguments.Add("-Xclang -fvalidate-ast-input-files-content"); // Validate PCH inputs by content if mtime check fails
						}
					}
				}

				// Create PDB files if we were configured to do that.
				if (CompileEnvironment.bUsePDBFiles || CompileEnvironment.bSupportEditAndContinue)
				{
					FileReference pdbLocation;
					if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Include)
					{
						// All files using the same PCH are required to share the same PDB that was used when compiling the PCH
						pdbLocation = CompileEnvironment.PrecompiledHeaderFile!.Location.ChangeExtension(".pdb");

						// Enable synchronous file writes, since we'll be modifying the existing PDB
						compileAction.Arguments.Add("/FS");
					}
					else if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create)
					{
						// Files creating a PCH use a PDB per file.
						pdbLocation = FileReference.Combine(OutputDir, CompileEnvironment.PrecompiledHeaderIncludeFilename!.GetFileName() + ".pdb");

						// Enable synchronous file writes, since we'll be modifying the existing PDB
						compileAction.Arguments.Add("/FS");
					}
					else if (!bIsPlainCFile)
					{
						// Ungrouped C++ files use a PDB per file.
						pdbLocation = FileReference.Combine(OutputDir, fileName + ".pdb");
					}
					else
					{
						// Group all plain C files that doesn't use PCH into the same PDB
						pdbLocation = FileReference.Combine(OutputDir, "MiscPlainC.pdb");
					}

					// Specify the PDB file that the compiler should write to.
					compileAction.Arguments.Add($"/Fd\"{NormalizeCommandLinePath(pdbLocation, CompileEnvironment.RootPaths)}\"");

					// Don't allow remote execution when PDB files are enabled; we need to modify the same files. XGE works around this by generating separate
					// PDB files per agent, but this functionality is only available with the Visual C++ extension package (via the VCCompiler=true tool option).
					compileAction.bCanExecuteRemotely = false;
				}

				// Add C or C++ specific compiler arguments.
				if (bIsPlainCFile)
				{
					AppendCLArguments_C(CompileEnvironment, compileAction.Arguments);
				}
				else if (bIsHeaderFile)
				{
					AppendCLArguments_H(CompileEnvironment, compileAction.Arguments);
				}
				else
				{
					AppendCLArguments_CPP(CompileEnvironment, compileAction.Arguments);
				}

				// Add additional arguments to the argument list, must be the final arguments added
				if (!String.IsNullOrEmpty(CompileEnvironment.AdditionalArguments))
				{
					compileAction.Arguments.Add(CompileEnvironment.AdditionalArguments);
				}

				AddAutoRTFMArguments(CompileEnvironment, compileAction);

				if (CompileEnvironment.FileInlineSourceMap.TryGetValue(sourceFile, out HashSet<FileItem>? inlinedFiles))
				{
					compileAction.AdditionalPrerequisiteItems.AddRange(inlinedFiles);
				}

				compileAction.AdditionalPrerequisiteItems.AddRange(CompileEnvironment.AdditionalPrerequisites);

				if (sourceFile.HasExtension(".ixx"))
				{
					FileItem ifcFile = FileItem.GetItemByFileReference(FileReference.Combine(GetModuleInterfaceDir(OutputDir), sourceFile.Location.ChangeExtension(".ifc").GetFileName()));
					DirectoryReference.CreateDirectory(ifcFile.Directory.Location);
					compileAction.Arguments.Add("/interface");
					compileAction.Arguments.Add($"/ifcOutput \"{ifcFile.Location}\"");
					compileAction.CompiledModuleInterfaceFile = ifcFile;

					FileItem ifcDepsFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, fileName + ".md.json"));

					VCCompileAction compileDepsAction = new(compileAction);
					compileDepsAction.ActionType = ActionType.GatherModuleDependencies;
					compileDepsAction.ResponseFile = FileItem.GetItemByFileReference(GetResponseFileName(ifcDepsFile));
					compileDepsAction.ObjectFile = null;
					compileDepsAction.DependencyListFile = ifcDepsFile;
					compileDepsAction.Arguments.Add($"/sourceDependencies:directives \"{ifcDepsFile.Location}\"");
					compileDepsAction.AdditionalPrerequisiteItems.Add(sourceFile);
					compileDepsAction.AdditionalPrerequisiteItems.AddRange(CompileEnvironment.AdditionalPrerequisites);
					compileDepsAction.AdditionalProducedItems.Add(ifcDepsFile);
					Graph.AddAction(compileDepsAction);

					if (!ProjectFileGenerator.bGenerateProjectFiles)
					{
						compileDepsAction.WriteResponseFile(Graph);
					}

					compileAction.ActionType = ActionType.CompileModuleInterface;
					compileAction.AdditionalPrerequisiteItems.Add(ifcDepsFile); // Force the dependencies file into the action graph
					compileAction.AdditionalProducedItems.Add(ifcFile);
					compileAction.CompiledModuleInterfaceFile = ifcFile;
				}

				if (CompileEnvironment.bPrintTimingInfo && Target.WindowsPlatform.Compiler.IsMSVC())
				{
					compileAction.TimingFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, $"{fileName}.timing"));
					GenerateParseTimingInfoAction(sourceFile, compileAction.TimingFile, Graph);
				}

				if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					compileAction.DependencyListFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, $"{fileName}.dep.json"));
				}
				else if (Target.WindowsPlatform.Compiler.IsClang())
				{
					compileAction.DependencyListFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, $"{fileName}.d"));
				}

				// Write cl errors and warnings to a file
				if (Target.WindowsPlatform.Compiler.IsMSVC() && Target.WindowsPlatform.bWriteSarif)
				{
					if (Target.StaticAnalyzer == StaticAnalyzer.Default && !CompileEnvironment.bDisableStaticAnalysis)
					{
						compileAction.AnalyzeLogFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, $"{fileName}.sa.sarif"));
					}

					compileAction.ExperimentalLogFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, $"{fileName}.sarif"));
				}

				// Pch are not compatible between different architectures (msvc pch is just a memory dump)
				if (Target.WindowsPlatform.Compiler.IsMSVC() && CompileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.None)
				{
					compileAction.bCanExecuteInUBACrossArchitecture = false;
				}

				// Allow derived toolchains to make further changes
				ModifyFinalCompileAction(compileAction, CompileEnvironment, sourceFile, OutputDir, ModuleName);

				if (!ProjectFileGenerator.bGenerateProjectFiles)
				{
					compileAction.WriteResponseFile(Graph);
				}

				// Must be added after the response file is created so it remains on the command line.
				if (Target.WindowsPlatform.bAllowRadObj)
				{
					compileAction.Arguments.Add("/radobj");
				}

				// Must be added after response file is created just to make sure it ends up on the command line and not in the response file
				if (Target.bMergeModules)
				{
					compileAction.Arguments.Add(MergeModulesAdditionalOptions);
					FileItem symFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, fileName + ".exi"));
					compileAction.AdditionalProducedItems.Add(symFile);
				}

				compileAction.bIsAnalyzing = Target.StaticAnalyzer != StaticAnalyzer.None && !CompileEnvironment.bDisableStaticAnalysis && !(Target.WindowsPlatform.Compiler.IsClang() && CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create);
				compileAction.bWarningsAsErrors = CompileEnvironment.bWarningsAsErrors;

				// Update the output
				Graph.AddAction(compileAction);
				actions.Add(compileAction);
			}

			result.ObjectFiles.AddRange(actions.Where(x => x.ObjectFile != null || x.PreprocessedFile != null).Select(x => x.ObjectFile != null ? x.ObjectFile! : x.PreprocessedFile!));
			// Clang static analysis doesn't create object files, so treat the dependency list file as the output
			if (Target.WindowsPlatform.Compiler.IsClang() && Target.StaticAnalyzer == StaticAnalyzer.Default)
			{
				result.ObjectFiles.AddRange(actions.Where(x => x.DependencyListFile != null).Select(x => x.DependencyListFile!));
			}
			result.CompiledModuleInterfaces.AddRange(actions.Where(x => x.CompiledModuleInterfaceFile != null).Select(x => x.CompiledModuleInterfaceFile!));
			result.PrecompiledHeaderFile = actions.Select(x => x.CreatePchFile).Where(x => x != null).FirstOrDefault();
			return result;
		}

		/// <summary>
		/// Adds the AutoRTFM compiler arguments and prerequisites to a compile action. Every compile action that can run
		/// with the AutoRTFM compiler needs these, because without the module defaults file every unannotated declaration
		/// takes the overall default mode, and without the external mapping files mapped functions appear to have no
		/// closed variant.
		/// </summary>
		private void AddAutoRTFMArguments(CppCompileEnvironment compileEnvironment, VCCompileAction compileAction)
		{
			if (!Target.WindowsPlatform.Compiler.IsClang() || !compileEnvironment.bUseAutoRTFMCompiler)
			{
				return;
			}

			// If we are using the AutoRTFM compiler, we make the compile action depend on the version of the compiler itself.
			// This lets us update the compiler (which might not cause a version update of the compiler, which instead tracks
			// the LLVM versioning scheme that Clang uses), but ensure that we rebuild the source if the compiler has changed.
			// AutoRTFM also depends on external mapping files, which requires a full rebuild when changed.
			FileReference? compilerPath = GetCppCompilerPath();
			if (null != compilerPath)
			{
				compileAction.AdditionalPrerequisiteItems.Add(FileItem.GetItemByFileReference(compilerPath));
				foreach (FileItem file in compileEnvironment.AutoRTFMExternalMappingFiles)
				{
					compileAction.AdditionalPrerequisiteItems.Add(file);
				}

				if (compileEnvironment.AutoRTFMModuleDefaultsFile != null)
				{
					compileAction.AdditionalPrerequisiteItems.Add(compileEnvironment.AutoRTFMModuleDefaultsFile);
				}

				// The shared response file carries the arguments when there is one
				if (!compileEnvironment.bHasSharedResponseFile)
				{
					AppendCLArguments_AutoRTFM(compileEnvironment, compileAction.Arguments);
				}
			}
		}

		/// <summary>
		/// Adds the AutoRTFM arguments, which are the same for every file compiled with the environment. They go in the
		/// shared response file when there is one, rather than being repeated in every action's arguments.
		/// </summary>
		private void AppendCLArguments_AutoRTFM(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (!Target.WindowsPlatform.Compiler.IsClang() || !compileEnvironment.bUseAutoRTFMCompiler || GetCppCompilerPath() == null)
			{
				return;
			}

			foreach (FileItem file in compileEnvironment.AutoRTFMExternalMappingFiles)
			{
				arguments.Add($"-Xclang -autortfm-mappings -Xclang \"{NormalizeCommandLinePath(file.Location, compileEnvironment.RootPaths)}\"");
			}

			if (compileEnvironment.AutoRTFMModuleDefaultsFile != null)
			{
				arguments.Add($"-Xclang -autortfm-module-defaults -Xclang \"{NormalizeCommandLinePath(compileEnvironment.AutoRTFMModuleDefaultsFile.Location, compileEnvironment.RootPaths)}\"");
			}
		}

		protected virtual void ModifyFinalCompileAction(VCCompileAction CompileAction, CppCompileEnvironment CompileEnvironment, FileItem SourceFile, DirectoryReference OutputDir, string ModuleName)
		{
		}

		private static Action GenerateParseTimingInfoAction(FileItem sourceFile, FileItem timingFile, IActionGraphBuilder graph)
		{
			FileItem timingJsonFile = FileItem.GetItemByPath(Path.ChangeExtension(timingFile.AbsolutePath, ".cta"));

			string parseTimingArguments = $"-TimingFile=\"{timingFile}\" -Tracing";

			Action parseTimingInfoAction = graph.CreateRecursiveAction<ParseMsvcTimingInfoMode>(ActionType.ParseTimingInfo, parseTimingArguments);
			parseTimingInfoAction.StatusDescription = Path.GetFileName(timingFile.AbsolutePath);
			parseTimingInfoAction.bCanExecuteRemotely = true;
			parseTimingInfoAction.bCanExecuteRemotelyWithSNDBS = true;
			parseTimingInfoAction.PrerequisiteItems.Add(sourceFile);
			parseTimingInfoAction.PrerequisiteItems.Add(timingFile);
			parseTimingInfoAction.ProducedItems.Add(timingJsonFile);
			return parseTimingInfoAction;
		}

		public override void FinalizeOutput(ReadOnlyTargetRules Target, TargetMakefileBuilder MakefileBuilder, DirectoryReference ExeDir)
		{
			base.FinalizeOutput(Target, MakefileBuilder, ExeDir);

			if (Target.bPGOOptimize && Target.PGOProfileDataFiles is { Count: > 0 } profileData)
			{
				profileData.ForEach(x => MakefileBuilder.AddInternalDependency(FileItem.GetItemByFileReference(x)));
				FileReference compilerInfoFile = WindowsPGOMetadata.GetCompilerInfoFileForRead(profileData.First());
				MakefileBuilder.AddInternalDependency(FileItem.GetItemByFileReference(compilerInfoFile));
			}

			if (Target.bPrintToolChainTimingInfo)
			{
				TargetMakefile makefile = MakefileBuilder.Makefile;

				List<FileItem> timingJsonFiles = [];

				if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					List<IExternalAction> parseTimingActions = [.. makefile.Actions.Where(x => x.ActionType == ActionType.ParseTimingInfo)];
					timingJsonFiles = [.. parseTimingActions.SelectMany(a => a.ProducedItems.Where(i => i.HasExtension(".cta")))];
				}
				else if (Target.WindowsPlatform.Compiler.IsClang())
				{
					List<IExternalAction> compileActions = [.. makefile.Actions.Where(x => x.ActionType == ActionType.Compile && x.ProducedItems.Any(i => i.HasExtension(".json")))];
					timingJsonFiles = [.. compileActions.SelectMany(a => a.ProducedItems.Where(i => i.HasExtension(".json")))];
				}

				makefile.OutputItems.AddRange(timingJsonFiles);

				// Handing generating aggregate timing information if we compiled more than one file.
				if (timingJsonFiles.Count > 1)
				{
					// Generate the file manifest for the aggregator.
					if (!DirectoryReference.Exists(makefile.ProjectIntermediateDirectory))
					{
						DirectoryReference.CreateDirectory(makefile.ProjectIntermediateDirectory);
					}

					if (Target.WindowsPlatform.Compiler.IsMSVC())
					{
						FileReference manifestFile = FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}TimingManifest.txt");
						File.WriteAllLines(manifestFile.FullName, timingJsonFiles.Select(f => f.AbsolutePath));

						FileReference expectedCompileTimeFile = new(Path.Combine(makefile.ProjectIntermediateDirectory.FullName, $"{Target.Name}.json"));
						List<string> actionArgs =
						[
							$"-Name={Target.Name}",
							$"-ManifestFile={manifestFile.FullName}",
							$"-CompileTimingFile={expectedCompileTimeFile}",
						];

						Action aggregateTimingInfoAction = MakefileBuilder.CreateRecursiveAction<AggregateParsedTimingInfo>(ActionType.ParseTimingInfo, String.Join(" ", actionArgs));
						aggregateTimingInfoAction.StatusDescription = $"Aggregating {timingJsonFiles.Count} Timing File(s)";
						aggregateTimingInfoAction.PrerequisiteItems.UnionWith(timingJsonFiles);

						FileItem aggregateOutputFile = FileItem.GetItemByFileReference(FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}.cta"));
						aggregateTimingInfoAction.ProducedItems.Add(aggregateOutputFile);
						makefile.OutputItems.Add(aggregateOutputFile);
					}
					else if (Target.WindowsPlatform.Compiler.IsClang())
					{
						FileReference manifestFile = FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}TimingManifest.csv");
						File.WriteAllLines(manifestFile.FullName, timingJsonFiles.Select(f => f.FullName.Remove(f.FullName.Length - ".json".Length)));

						FileItem aggregateOutputFile = FileItem.GetItemByFileReference(FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}.trace.csv"));
						FileItem headersOutputFile = FileItem.GetItemByFileReference(FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}.headers.csv"));
						List<string> aggregateActionArgs =
						[
							$"-ManifestFile={manifestFile.FullName}",
							$"-AggregateFile={aggregateOutputFile.FullName}",
							$"-HeadersFile={headersOutputFile.FullName}",
						];

						Action aggregateTimingInfoAction = MakefileBuilder.CreateRecursiveAction<AggregateClangTimingInfo>(ActionType.ParseTimingInfo, String.Join(" ", aggregateActionArgs));
						aggregateTimingInfoAction.StatusDescription = $"Aggregating {timingJsonFiles.Count} Timing File(s)";
						aggregateTimingInfoAction.PrerequisiteItems.UnionWith(timingJsonFiles);

						aggregateTimingInfoAction.ProducedItems.Add(aggregateOutputFile);
						aggregateTimingInfoAction.ProducedItems.Add(headersOutputFile);
						makefile.OutputItems.AddRange(aggregateTimingInfoAction.ProducedItems);

						FileItem archiveOutputFile = FileItem.GetItemByFileReference(FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}.traces.zip"));
						List<string> archiveActionArgs =
						[
							$"-ManifestFile={manifestFile.FullName}",
							$"-ArchiveFile={archiveOutputFile.FullName}",
						];

						Action archiveTimingInfoAction = MakefileBuilder.CreateRecursiveAction<AggregateClangTimingInfo>(ActionType.ParseTimingInfo, String.Join(" ", archiveActionArgs));
						archiveTimingInfoAction.StatusDescription = $"Archiving {timingJsonFiles.Count} Timing File(s)";
						archiveTimingInfoAction.PrerequisiteItems.UnionWith(timingJsonFiles);

						archiveTimingInfoAction.ProducedItems.Add(archiveOutputFile);
						makefile.OutputItems.AddRange(archiveTimingInfoAction.ProducedItems);

						// Extract CompileScore data from traces
						FileReference scoreDataExtractor = FileReference.Combine(Unreal.RootDirectory, "Engine", "Extras", "ThirdPartyNotUE", "CompileScore", "ScoreDataExtractor.exe");
						if (OperatingSystem.IsWindows() && FileReference.Exists(scoreDataExtractor))
						{
							FileItem compileScoreOutput = FileItem.GetItemByFileReference(FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}.scor"));

							Action compileScoreExtractorAction = MakefileBuilder.CreateAction(ActionType.ParseTimingInfo);
							compileScoreExtractorAction.WorkingDirectory = Unreal.EngineSourceDirectory;
							compileScoreExtractorAction.StatusDescription = $"Extracting CompileScore";
							compileScoreExtractorAction.bCanExecuteRemotely = false;
							compileScoreExtractorAction.bCanExecuteRemotelyWithSNDBS = false;
							compileScoreExtractorAction.bCanExecuteInUBA = false; // TODO: Unknown if supported
							compileScoreExtractorAction.PrerequisiteItems.UnionWith(timingJsonFiles);
							compileScoreExtractorAction.CommandPath = scoreDataExtractor;
							compileScoreExtractorAction.CommandArguments = $"-clang -verbosity 0 -timelinepack 1000000 -extract -i \"{NormalizeCommandLinePath(makefile.ProjectIntermediateDirectory)}\" -o \"{NormalizeCommandLinePath(compileScoreOutput)}\"";

							compileScoreExtractorAction.ProducedItems.Add(compileScoreOutput);
							compileScoreExtractorAction.ProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}.scor.gbl")));
							compileScoreExtractorAction.ProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}.scor.incl")));
							compileScoreExtractorAction.ProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}.scor.t0000")));
							makefile.OutputItems.AddRange(compileScoreExtractorAction.ProducedItems);
						}
					}
				}
			}

			OptionalUpdateSxSManifest(Target, MakefileBuilder, ExeDir);
		}

		private static readonly ConcurrentDictionary<FileReference, Lock> s_manifestLocks = [];

		protected static void OptionalUpdateSxSManifest(ReadOnlyTargetRules target, TargetMakefileBuilder makefileBuilder, DirectoryReference exeDir)
		{
			if (target.WindowsPlatform.ManifestFile != null && !target.bShouldCompileAsDLL && !target.Architecture.bIsX64)
			{
#pragma warning disable CA1308 // Normalize strings to uppercase - file path should use the correct case
				string assemblyName = target.Architecture.ToString().ToLowerInvariant();
#pragma warning restore CA1308

				// collect the DLLs that should be included in the SxS manifest
				DirectoryReference manifestDir = DirectoryReference.Combine(makefileBuilder.Makefile.ExecutableFile.Directory, assemblyName);
				IEnumerable<FileItem> dlls = makefileBuilder.Makefile.OutputItems.Where( item =>
					item.HasExtension(".dll") &&
					item.Location.IsUnderDirectory(manifestDir)
				)
				.Distinct();

				// load or create the intermediate SxS manifest
				bool bDirty = false;
				FileReference intermediateManifest = GetSxSIntermediateManifest(target, exeDir);
				FileReference templateManifest = FileReference.Combine(Unreal.EngineDirectory, "Build", "Windows", "Resources", assemblyName, assemblyName + ".manifest");

				Lock Lock = s_manifestLocks.GetOrAdd(intermediateManifest, _ => new());
				lock (Lock)
				{
					XDocument xmlManifest;

					if (FileReference.Exists(intermediateManifest))
					{
						xmlManifest = XDocument.Load(intermediateManifest.FullName);
					}
					else
					{
						xmlManifest = XDocument.Load(templateManifest.FullName);
						bDirty = true;
					}

					// update & save the intermediate SxS manifest
					if (xmlManifest.Root != null && xmlManifest.Root.Name.LocalName == "assembly")
					{
						XNamespace xmlNs = xmlManifest.Root.Name.Namespace;
						HashSet<string> existingDLLNames = [.. xmlManifest.Root.Elements(xmlNs + "file").Select(x => x.Attribute("name")!.Value)];

						foreach (FileItem dll in dlls)
						{
							string dllName = dll.Location.MakeRelativeTo(manifestDir);
							if (!existingDLLNames.Contains(dllName))
							{
								xmlManifest.Root.Add(new XElement(xmlNs + "file", new XAttribute("name", dllName)));
								bDirty = true;
							}
						}
					}
					if (bDirty)
					{
						DirectoryReference.CreateDirectory(intermediateManifest.Directory);
						xmlManifest.Save(intermediateManifest.FullName);
					}
				}
				// include the intermediate SxS manifest as a dependency
				makefileBuilder.Makefile.InternalDependencies.Add( FileItem.GetItemByFileReference(intermediateManifest) );
			}
		}

		public override void PrepareRuntimeDependencies(List<RuntimeDependency> RuntimeDependencies, Dictionary<FileReference, FileReference> TargetFileToSourceFile, DirectoryReference ExeDir)
		{
			// If ASan is enabled we need to copy the companion helper libraries from the MSVC tools bin folder to the
			// target executable folder.
			if (Target.WindowsPlatform.bEnableAddressSanitizer)
			{
				DirectoryReference asanRuntimeDir;
				string asanArchSuffix;
				if (EnvVars.Architecture == UnrealArch.X64)
				{
					if (Target.WindowsPlatform.Compiler.IsClang())
					{
						asanRuntimeDir = EnvVars.ClangWindowsRuntimeDir;
					}
					else
					{
						asanRuntimeDir = DirectoryReference.Combine(EnvVars.ToolChainDir, "bin", "Hostx64", "x64");
					}
					// EpicClang ships un-suffixed runtimes (per-target layout); upstream Clang and MSVC keep the -<arch> suffix.
					asanArchSuffix = Target.WindowsPlatform.Compiler == WindowsCompiler.EpicClang ? "" : "-x86_64";
				}
				else
				{
					throw new BuildException("Unsupported build architecture for Address Sanitizer");
				}

				string asanRuntimeDLL = $"clang_rt.asan_dynamic{asanArchSuffix}.dll";
				string asanDebugRuntimeDLL = $"clang_rt.asan_dbg_dynamic{asanArchSuffix}.dll";

				RuntimeDependencies.Add(new RuntimeDependency(FileReference.Combine(ExeDir, asanRuntimeDLL), StagedFileType.NonUFS));
				TargetFileToSourceFile[FileReference.Combine(ExeDir, asanRuntimeDLL)] = FileReference.Combine(asanRuntimeDir, asanRuntimeDLL);
				if (Target.bDebugBuildsActuallyUseDebugCRT)
				{
					RuntimeDependencies.Add(new RuntimeDependency(FileReference.Combine(ExeDir, asanDebugRuntimeDLL), StagedFileType.NonUFS));
					TargetFileToSourceFile[FileReference.Combine(ExeDir, asanDebugRuntimeDLL)] = FileReference.Combine(asanRuntimeDir, asanDebugRuntimeDLL);
				}
			}

			// copy PGO support binaries for Windows from $(VC_PGO_RunTime_Dir)
			if (Target.bPGOProfile && Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) && !Target.WindowsPlatform.Compiler.IsClang())
			{
				// Both ARM64 and ARM64EC use the same files. This requires the DLLs are all built as ARM64X.
				string[] pgoFiles = [
					"pgort140.dll",
					"pgosweep.exe",
				];

				// Non-x64 files are placed in sub-directories. A manifest is used to load DLLs from this directory,
				// and the EXEs just need to not stomp each other when building multiple architectures at once.
				DirectoryReference dstDir = ExeDir;
				if (!Target.Architecture.bIsX64)
				{
					dstDir = DirectoryReference.Combine(ExeDir, Target.Architecture.ToString());
				}

				foreach (string pgoFile in pgoFiles)
				{
					FileReference srcFile = EnvVars.Architecture.bIsX64
						? FileReference.Combine(EnvVars.ToolChainDir, "bin", "Hostx64", "x64", pgoFile)
						: FileReference.Combine(EnvVars.ToolChainDir, "bin", "arm64", pgoFile);
					FileReference dstFile = FileReference.Combine(dstDir, pgoFile);
					TargetFileToSourceFile[dstFile] = srcFile;
					RuntimeDependencies.Add(new RuntimeDependency(dstFile, StagedFileType.NonUFS));
				}
			}

			// add a dependency on the SxS manifest
			if (Target.WindowsPlatform.ManifestFile != null && !Target.bShouldCompileAsDLL && !Target.Architecture.bIsX64)
			{
#pragma warning disable CA1308 // Normalize strings to uppercase - file path should use the correct case
				string assemblyName = Target.Architecture.ToString().ToLowerInvariant();
#pragma warning restore CA1308
				FileReference srcFile = GetSxSIntermediateManifest(Target, ExeDir);
				FileReference dstFile = FileReference.Combine(ExeDir, assemblyName, assemblyName + ".manifest");

				TargetFileToSourceFile[dstFile] = srcFile;
				RuntimeDependencies.Add(new RuntimeDependency(dstFile, StagedFileType.NonUFS));
			}

			if (Target.WindowsPlatform.Compiler.IsIntel())
			{
				FileReference srcFile = FileReference.Combine(EnvVars.CompilerDir, "bin", "libmmd.dll");
				FileReference dstFile = FileReference.Combine(ExeDir, "libmmd.dll");

				TargetFileToSourceFile[dstFile] = srcFile;
				RuntimeDependencies.Add(new RuntimeDependency(dstFile, StagedFileType.NonUFS));
			}
		}

		public virtual FileReference GetApplicationIcon(FileReference? ProjectFile)
		{
			if (Target.WindowsPlatform.ApplicationIcon != null)
			{
				return new FileReference(Target.WindowsPlatform.ApplicationIcon);
			}
			return WindowsPlatform.GetWindowsApplicationIcon(ProjectFile);
		}

		protected virtual bool UseWindowsArchitecture(UnrealTargetPlatform Platform)
		{
			return Platform.IsInGroup(UnrealPlatformGroup.Windows);
		}

		public override CPPOutput CompileRCFiles(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, IActionGraphBuilder Graph)
		{
			if (!InputFiles.Any())
			{
				return new();
			}

			CPPOutput result = new();
			CppRootPaths rootPaths = CompileEnvironment.RootPaths;

			foreach (FileItem rcFile in InputFiles)
			{
				Action compileAction = Graph.CreateAction(ActionType.Compile);
				compileAction.RootPaths = CompileEnvironment.RootPaths;
				compileAction.CommandDescription = $"Compile Resource [{CompileEnvironment.Architecture.WindowsName}]";
				compileAction.WorkingDirectory = Unreal.EngineSourceDirectory;
				compileAction.CommandPath = EnvVars.ResourceCompilerPath;
				compileAction.StatusDescription = Path.GetFileName(rcFile.AbsolutePath);
				compileAction.PrerequisiteItems.UnionWith([
					.. CompileEnvironment.ForceIncludeFiles,
					.. CompileEnvironment.AdditionalPrerequisites,
					// track known included headers as resource compiler does not support writing input dependencies to a file
					FileItem.GetItemByFileReference(FileReference.Combine(Unreal.EngineSourceDirectory, "Runtime", "Core", "Public", "HAL", "PreprocessorHelpers.h")),
					FileItem.GetItemByFileReference(FileReference.Combine(Unreal.EngineSourceDirectory, "Runtime", "Launch", "Resources", "Windows", "resource.h")),
					FileItem.GetItemByFileReference(FileReference.Combine(Unreal.EngineSourceDirectory, "Runtime", "Launch", "Resources", "Version.h")),
				]);
				compileAction.PrerequisiteItems.UnionWith(CompileEnvironment.AdditionalPrerequisites);
				compileAction.ArtifactMode = ArtifactMode.Enabled;
				compileAction.CacheBucket = GetCacheBucket(Target, CompileEnvironment);

				// Resource tool can run remotely if possible
				compileAction.bCanExecuteRemotely = true;
				compileAction.bCanExecuteRemotelyWithSNDBS = false; // no tool template for SN-DBS results in warnings

				List<string> arguments = [];

				// Suppress header spew
				arguments.Add("/nologo");

				// If we're compiling for 64-bit Windows, also add the _WIN64 definition to the resource
				// compiler so that we can switch on that in the .rc file using #ifdef.
				AddDefinition(arguments, "_WIN64");

				// Language
				arguments.Add("/l 0x409");

				// Include paths. Don't use AddIncludePath() here, since it uses the full path and exceeds the max command line length.
				foreach (DirectoryReference includePath in CompileEnvironment.UserIncludePaths)
				{
					arguments.Add($"/I \"{NormalizeCommandLinePath(includePath, rootPaths)}\"");
				}

				// System include paths.
				foreach (DirectoryReference systemIncludePath in CompileEnvironment.SystemIncludePaths)
				{
					arguments.Add($"/I \"{NormalizeCommandLinePath(systemIncludePath, rootPaths)}\"");
				}
				foreach (DirectoryReference systemIncludePath in EnvVars.IncludePaths)
				{
					arguments.Add($"/I \"{NormalizeCommandLinePath(systemIncludePath, rootPaths)}\"");
				}

				// Preprocessor definitions.
				foreach (string definition in CompileEnvironment.Definitions)
				{
					if (!definition.Contains("_API", StringComparison.Ordinal))
					{
						AddDefinition(arguments, definition);
					}
				}

				// Set the other version fields if requested
				if (Target.WindowsPlatform.bSetResourceVersions)
				{
					if (Target.Version.Changelist != 0)
					{
						AddDefinition(arguments, $"BUILT_FROM_CHANGELIST={Target.Version.Changelist}");
					}
					if (!String.IsNullOrEmpty(Target.Version.BranchName))
					{
						AddDefinition(arguments, $"BRANCH_NAME={Target.Version.BranchName}");
					}
					if (!String.IsNullOrEmpty(Target.BuildVersion))
					{
						AddDefinition(arguments, $"BUILD_VERSION={Target.BuildVersion}");
					}
				}

				if (Target.WindowsPlatform.bDefineIconResource)
				{
					// Figure the icon to use. We can only use a custom icon when compiling to a project-specific intermediate directory (and not for the shared editor executable, for example).
					FileItem iconFile = FileItem.GetItemByFileReference(GetApplicationIcon(!CompileEnvironment.bUseSharedBuildEnvironment ? Target.ProjectFile : null));
					compileAction.PrerequisiteItems.Add(iconFile);

					// Setup the compile environment, setting the icon to use via a macro. This is used in Default.rc2.
					AddDefinition(arguments, $"BUILD_ICON_FILE_NAME=\"\\\"{NormalizeCommandLinePath(iconFile, rootPaths).Replace("/", "\\\\", StringComparison.Ordinal)}\\\"\"");
				}

				// Apply the target settings for the resources
				if (!CompileEnvironment.bUseSharedBuildEnvironment)
				{
					if (!String.IsNullOrEmpty(Target.WindowsPlatform.CompanyName))
					{
						AddDefinition(arguments, $"PROJECT_COMPANY_NAME={SanitizeMacroValue(Target.WindowsPlatform.CompanyName)}");
					}

					if (!String.IsNullOrEmpty(Target.WindowsPlatform.CopyrightNotice))
					{
						AddDefinition(arguments, $"PROJECT_COPYRIGHT_STRING={SanitizeMacroValue(Target.WindowsPlatform.CopyrightNotice)}");
					}

					if (!String.IsNullOrEmpty(Target.WindowsPlatform.ProductName))
					{
						AddDefinition(arguments, $"PROJECT_PRODUCT_NAME={SanitizeMacroValue(Target.WindowsPlatform.ProductName)}");
					}

					if (Target.ProjectFile != null)
					{
						AddDefinition(arguments, $"PROJECT_PRODUCT_IDENTIFIER={SanitizeMacroValue(Target.ProjectFile.GetFileNameWithoutExtension())}");
					}
				}

				// Add the RES file to the produced item list.
				FileItem compiledResourceFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, $"{Path.GetFileName(rcFile.AbsolutePath)}.res"));
				compileAction.ProducedItems.Add(compiledResourceFile);
				arguments.Add($"/fo \"{NormalizeCommandLinePath(compiledResourceFile, rootPaths)}\"");
				result.ObjectFiles.Add(compiledResourceFile);

				// Add the RC file as a prerequisite of the action.
				arguments.Add($"\"{NormalizeCommandLinePath(rcFile, rootPaths)}\"");

				// Create a response file for the resource compilier for informational purposes as it cannot be used
				FileItem responseFile = FileItem.GetItemByFileReference(GetResponseFileName(compiledResourceFile));
				Graph.CreateIntermediateTextFile(responseFile, arguments);
				compileAction.PrerequisiteItems.Add(responseFile);

				compileAction.CommandArguments = String.Join(' ', arguments);

				// Add the C++ source file and its included files to the prerequisite item list.
				compileAction.PrerequisiteItems.Add(rcFile);
			}

			return result;
		}

		public override CPPOutput ConvertRCFiles(LinkEnvironment LinkEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, IActionGraphBuilder Graph)
		{
			CPPOutput result = new();

			// Do not convert resource files if the input list is empty, compiling an application, or of shared resource files are not in use
			// Converting resource files to objects when using the clang linker is not supported
			if (!InputFiles.Any()
				|| !(LinkEnvironment.bIsBuildingDLL || LinkEnvironment.bIsBuildingLibrary)
				|| !Target.WindowsPlatform.bSharedResourceFiles
				|| EnvVars.Compiler.IsClang())
			{
				result.ObjectFiles.AddRange(InputFiles);
				return result;
			}

			FileItem convertedResourceObjectFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, $"{InputFiles.First().Name}.obj"));

			List<string> convertArguments = [
				"/nologo",
				"/folddups",
				$"/machine:{LinkEnvironment.Architecture.WindowsName}",
				$"/out:\"{NormalizeCommandLinePath(convertedResourceObjectFile, LinkEnvironment.RootPaths)}\"",
				.. InputFiles.Select(x => $"\"{NormalizeCommandLinePath(x, LinkEnvironment.RootPaths)}\"")
			];

			Action convertAction = Graph.CreateAction(ActionType.Compile);
			convertAction.RootPaths = LinkEnvironment.RootPaths;
			convertAction.CommandDescription = $"Convert Resource [{LinkEnvironment.Architecture.WindowsName}]";
			convertAction.WorkingDirectory = Unreal.EngineSourceDirectory;
			convertAction.CommandPath = EnvVars.ResourceToObjectConverterPath;
			convertAction.CommandArguments = String.Join(' ', convertArguments);
			convertAction.StatusDescription = Path.GetFileName(InputFiles.First().AbsolutePath);
			convertAction.PrerequisiteItems.UnionWith(InputFiles);
			convertAction.ProducedItems.Add(convertedResourceObjectFile);
			convertAction.ArtifactMode = ArtifactMode.Enabled;
			convertAction.CacheBucket = GetCacheBucket(Target, LinkEnvironment);

			// Convert Resource tool can run remotely if possible
			convertAction.bCanExecuteRemotely = true;
			convertAction.bCanExecuteRemotelyWithSNDBS = false; // no tool template for SN-DBS results in warnings

			// Create a response file for the resource converter arguments for informational purposes as it cannot be used
			FileItem responseFile = FileItem.GetItemByFileReference(GetResponseFileName(LinkEnvironment, convertedResourceObjectFile));
			Graph.CreateIntermediateTextFile(responseFile, convertArguments);
			convertAction.PrerequisiteItems.Add(responseFile);

			result.ObjectFiles.Add(convertedResourceObjectFile);
			return result;
		}

		public override void GenerateTypeLibraryHeader(CppCompileEnvironment CompileEnvironment, ModuleRules.TypeLibrary TypeLibrary, FileReference OutputFile, FileReference? OutputHeader, IActionGraphBuilder Graph)
		{
			CppRootPaths rootPaths = CompileEnvironment.RootPaths;

			FileItem typeLibraryFile = FileItem.GetItemByPath(TypeLibrary.FileName);

			// Create the input file
			StringBuilder contents = new();
			contents.AppendLine("#include <windows.h>");
			contents.AppendLine("#include <unknwn.h>");
			contents.AppendLine();

			contents.AppendFormat("#import \"{0}\"", NormalizeCommandLinePath(typeLibraryFile, rootPaths).Replace('\\', '/'));
			if (!String.IsNullOrEmpty(TypeLibrary.Attributes))
			{
				contents.Append(' ');
				contents.Append(TypeLibrary.Attributes);
			}
			contents.AppendLine();

			FileItem inputFile = Graph.CreateIntermediateTextFile(OutputFile.ChangeExtension(".cpp"), contents.ToString(), false);

			// Build the argument list for the compiler
			FileItem objectFile = FileItem.GetItemByFileReference(OutputFile.ChangeExtension(".obj"));

			List<string> arguments =
			[
				$"\"{NormalizeCommandLinePath(inputFile, rootPaths)}\"",
				"/c",
				"/nologo",
				$"/Fo\"{NormalizeCommandLinePath(objectFile, rootPaths)}\""
			];

			AddIncludePathArguments(CompileEnvironment, EnvVars.ToolChain, arguments);

			// Create the batch file action that will compile then touch the output file
			Action compileAction = Graph.CreateAction(ActionType.Compile);
			compileAction.ResponseFileContents = [.. arguments];
			FileItem responseFile = Graph.CreateIntermediateTextFile(OutputFile.ChangeExtension(ResponseExt), compileAction.ResponseFileContents, false);

			// Build the command for touching the output file(s) to update the time stamp
			string outfileTlhFullName = NormalizeCommandLinePath(OutputFile, rootPaths).Replace('/', '\\'); // Must be backward slash
			string touchTlhActionCommand = $"if exist \"{outfileTlhFullName}\" ( copy /b \"{outfileTlhFullName}\" + NUL \"{outfileTlhFullName}\">nul )";
			string outfileTliFullName = NormalizeCommandLinePath(OutputFile.ChangeExtension(".tli"), rootPaths).Replace('/', '\\'); // Must be backward slash
			string touchTliActionCommand = $"if exist \"{outfileTliFullName}\" ( copy /b \"{outfileTliFullName}\" + NUL \"{outfileTliFullName}\">nul )";

			// Build the batch file
			StringBuilder batchFileContents = new();
			batchFileContents.AppendLine("@echo off");
			batchFileContents.AppendLine($"\"{NormalizeCommandLinePath(EnvVars.ToolchainCompilerPath, rootPaths)}\" @\"{NormalizeCommandLinePath(responseFile, rootPaths)}\"");
			batchFileContents.AppendLine(touchTlhActionCommand);
			batchFileContents.AppendLine(touchTliActionCommand);

			FileItem batchFile = Graph.CreateIntermediateTextFile(OutputFile.ChangeExtension(".bat"), batchFileContents.ToString(), false);

			compileAction.CommandDescription = "GenerateTLH";
			compileAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(EnvVars.ToolchainCompilerPath));
			compileAction.PrerequisiteItems.Add(typeLibraryFile);
			compileAction.PrerequisiteItems.Add(inputFile);
			compileAction.PrerequisiteItems.Add(responseFile);
			compileAction.PrerequisiteItems.Add(batchFile);
			compileAction.ProducedItems.Add(objectFile);
			compileAction.ProducedItems.Add(FileItem.GetItemByFileReference(OutputFile));
			if (OutputHeader != null)
			{
				compileAction.ProducedItems.Add(FileItem.GetItemByFileReference(OutputHeader));
			}

			compileAction.DeleteItems.Add(FileItem.GetItemByFileReference(OutputFile));
			compileAction.DeleteItems.Add(FileItem.GetItemByFileReference(OutputFile.ChangeExtension(".tli"))); // May not be created, depending on Attributes
			compileAction.StatusDescription = TypeLibrary.Header;
			compileAction.WorkingDirectory = Unreal.EngineSourceDirectory;
			compileAction.CommandPath = BuildHostPlatform.Current.Shell;
			compileAction.CommandArguments = $"/C \"{batchFile}\"";
			compileAction.CommandVersion = EnvVars.ToolChainVersion.ToString();
			if (Target.bAllowUbaCompression)
			{
				compileAction.CommandVersion = $"{compileAction.CommandVersion} Compressed";
			}
			compileAction.bShouldOutputStatusDescription = false;
			compileAction.bCanExecuteRemotely = false; // Incompatible with remote distribution
			compileAction.RootPaths = CompileEnvironment.RootPaths;
			compileAction.ArtifactMode = ArtifactMode.Enabled;
			compileAction.CacheBucket = GetCacheBucket(Target, CompileEnvironment);
		}

		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			List<string> arguments = [];
			
			AppendCLArguments_Global(new(CompileEnvironment), arguments);
			return arguments;
		}

		public override IEnumerable<string> GetCPPCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			List<string> arguments = [];

			AppendCLArguments_CPP(CompileEnvironment, arguments);

			return arguments;
		}

		public override IEnumerable<string> GetCCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			List<string> arguments = [];

			AppendCLArguments_C(CompileEnvironment, arguments);
			return arguments;
		}

		public override CppCompileEnvironment CreateSharedResponseFile(CppCompileEnvironment CompileEnvironment, FileReference OutResponseFile, IActionGraphBuilder Graph)
		{
			CppCompileEnvironment newCompileEnvironment = new(CompileEnvironment);
			List<string> arguments = [];

			AppendCLArguments_Global(newCompileEnvironment, arguments);
			AddIncludePathArguments(newCompileEnvironment, Target.WindowsPlatform.Compiler, arguments);
			AppendCLArguments_AutoRTFM(newCompileEnvironment, arguments);

			// Stash shared include paths for validation purposes
			newCompileEnvironment.SharedUserIncludePaths = [.. newCompileEnvironment.UserIncludePaths];
			newCompileEnvironment.SharedSystemIncludePaths = [.. newCompileEnvironment.SystemIncludePaths];
			newCompileEnvironment.SharedSystemIncludePaths.UnionWith(EnvVars.IncludePaths);

			newCompileEnvironment.UserIncludePaths.Clear();
			newCompileEnvironment.SystemIncludePaths.Clear();

			FileItem fileItem = FileItem.GetItemByFileReference(OutResponseFile);
			Graph.CreateIntermediateTextFile(fileItem, arguments);

			newCompileEnvironment.AdditionalResponseFiles.Add(fileItem);
			newCompileEnvironment.bHasSharedResponseFile = true;

			return newCompileEnvironment;
		}

		public override void CreateSpecificFileAction(CppCompileEnvironment CompileEnvironment, DirectoryReference SourceDir, DirectoryReference OutputDir, IActionGraphBuilder Graph)
		{
			// This is not supported for now.. If someone wants it we can implement it
			if (CompileEnvironment.Architectures.bIsMultiArch)
			{
				return;
			}

			VCCompileAction baseCompileAction = CreateBaseCompileAction(CompileEnvironment);
			AppendCLArguments_CPP(CompileEnvironment, baseCompileAction.Arguments);
			AddAutoRTFMArguments(CompileEnvironment, baseCompileAction);
			baseCompileAction.AdditionalPrerequisiteItems.AddRange(CompileEnvironment.AdditionalPrerequisites); // Primarily for ispc.generated.h files
			Graph.AddAction(new VcSpecificFileAction(SourceDir, OutputDir, baseCompileAction, CompileEnvironment));
		}

		/// <summary>
		/// Macros passed via the command line have their quotes stripped, and are tokenized before being re-stringized by the compiler. This conversion
		/// back and forth is normally ok, but certain characters such as single quotes must always be paired. Remove any such characters here.
		/// </summary>
		/// <param name="value">The macro value</param>
		/// <returns>The sanitized value</returns>
		static string SanitizeMacroValue(string value)
		{
			StringBuilder result = new(value.Length);
			for (int idx = 0; idx < value.Length; idx++)
			{
				if (value[idx] != '\'' && value[idx] != '\"')
				{
					result.Append(value[idx]);
				}
			}
			return result.ToString();
		}

		public override FileItem[] LinkImportLibrary(LinkEnvironment LinkEnvironment, IActionGraphBuilder Graph)
		{
			if (Target.bMergeModules) // export action in merged modules writes import lib too
			{
				return [];
			}

			if (LinkEnvironment.bIsCrossReferenced)
			{
				// Windows Resource files can be excluded from import libraries
				LinkEnvironment crossReferencedLinkEnvironment = new(LinkEnvironment);
				crossReferencedLinkEnvironment.InputFiles.RemoveAll(x => x.Name.EndsWith(".res", StringComparison.OrdinalIgnoreCase) || x.Name.EndsWith(".res.obj", StringComparison.OrdinalIgnoreCase));
				return LinkAllFiles(crossReferencedLinkEnvironment, true, Graph);
			}
			// by default do nothing
			return [];
		}

		public override FileItem LinkFiles(LinkEnvironment LinkEnvironment, bool bBuildImportLibraryOnly, IActionGraphBuilder Graph)
		{
			CppRootPaths rootPaths = LinkEnvironment.RootPaths;

			if (LinkEnvironment.bIsBuildingDotNetAssembly)
			{
				return FileItem.GetItemByFileReference(LinkEnvironment.OutputFilePath);
			}

			bool bIsBuildingLibraryOrImportLibrary = LinkEnvironment.bIsBuildingLibrary || bBuildImportLibraryOnly;

			// Get link arguments.
			List<string> arguments = [];
			if (bIsBuildingLibraryOrImportLibrary)
			{
				AppendLibArguments(LinkEnvironment, arguments);
			}
			else
			{
				AppendLinkArguments(LinkEnvironment, arguments);
			}

			if (Target.WindowsPlatform.Compiler.IsMSVC() && LinkEnvironment.bPrintTimingInfo)
			{
				arguments.Add("/time+");
			}

			if (IsDynamicDebuggingEnabled)
			{
				arguments.Add("/dynamicdeopt");
			}

			// Rad linker should not be used for import libs
			if (Target.WindowsPlatform.bAllowRadLinker && !bBuildImportLibraryOnly)
			{
				// Saves space in type table in pdb
				arguments.Add("/RAD_PDB_HASH_TYPE_NAMES:lenient");

				// Make radlinkers aware of each other to not over saturate with threads
				arguments.Add("/RAD_SHARED_THREAD_POOL");

				if (Target.WindowsPlatform.bAllowRadObj)
				{
					arguments.Add("/RAD_COBJ_ONE_SHOT:NO"); // This often actually makes it take longer to shutdown because of kernel releasing mappings etc
				}

				// Speeds up linking. We don't want this enabled on shipping since it will affect security
				if (!LinkEnvironment.bIsBuildingDLL && !LinkEnvironment.bIsBuildingLibrary && LinkEnvironment.Configuration != CppConfiguration.Shipping)
				{
					arguments.Add("/fixed");
				}
			}

			// If we're only building an import library, add the '/DEF' option that tells the LIB utility
			// to simply create a .LIB file and .EXP file, and don't bother validating imports
			if (bBuildImportLibraryOnly)
			{
				arguments.Add("/DEF");

				// Ensure that the import library references the correct filename for the linked binary.
				arguments.Add($"/NAME:\"{LinkEnvironment.OutputFilePath.GetFileName()}\"");

				// Ignore warnings about object files with no public symbols.
				arguments.Add("/IGNORE:4221");
			}

			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				arguments.Add("/IGNORE:importeddllmain");
			}

			if (!bIsBuildingLibraryOrImportLibrary)
			{
				// Delay-load these DLLs.
				foreach (string delayLoadDLLName in LinkEnvironment.DelayLoadDLLs.Select(x => Path.GetFileName(x)).Distinct())
				{
					arguments.Add($"/DELAYLOAD:\"{delayLoadDLLName}\"");
				}

				// Pass the module definition file to the linker if we have one
				if (LinkEnvironment.ModuleDefinitionFile != null && LinkEnvironment.ModuleDefinitionFile.Length > 0)
				{
					arguments.Add($"/DEF:\"{LinkEnvironment.ModuleDefinitionFile}\"");
				}
			}

			// Set up the library paths for linking this binary
			if (bBuildImportLibraryOnly)
			{
				// When building an import library, ignore all the libraries included via embedded #pragma lib declarations.
				// We shouldn't need them to generate exports.
				arguments.Add("/NODEFAULTLIB");
			}
			else if (!LinkEnvironment.bIsBuildingLibrary)
			{
				// Add the library paths to the argument list.
				foreach (DirectoryReference libraryPath in LinkEnvironment.SystemLibraryPaths)
				{
					arguments.Add($"/LIBPATH:\"{NormalizeCommandLinePath(libraryPath, rootPaths)}\"");
				}
				foreach (DirectoryReference libraryPath in EnvVars.LibraryPaths)
				{
					arguments.Add($"/LIBPATH:\"{NormalizeCommandLinePath(libraryPath, rootPaths)}\"");
				}

				// Add the excluded default libraries to the argument list.
				foreach (string excludedLibrary in LinkEnvironment.ExcludedLibraries)
				{
					arguments.Add($"/NODEFAULTLIB:\"{excludedLibrary}\"");
				}
			}

			// Enable function level hot-patching
			if (!bBuildImportLibraryOnly && Target.WindowsPlatform.bCreateHotpatchableImage)
			{
				arguments.Add("/FUNCTIONPADMIN:6"); // For some reason, not providing the number causes full linking to happen all the time
			}

			// For targets that are cross-referenced, we don't want to write a LIB file during the link step as that
			// file will clobber the import library we went out of our way to generate during an earlier step.  This
			// file is not needed for our builds, but there is no way to prevent MSVC from generating it when
			// linking targets that have exports.  We don't want this to clobber our LIB file and invalidate the
			// existing timstamp, so instead we simply emit it with a different name
			// With -MergeModules the import library (and .exp) for a DLL is produced by the GenerateExports pass
			// (UbaObjTool /L, same path via GetMergedModulesImportLibPath), so the main link step must not also
			// emit it - otherwise two actions produce the same .lib and the action graph is invalid. Treat it like
			// the cross-referenced case here and suppress the link step's import lib output.
			bool bMergedModulesOwnsImportLib = Target.bMergeModules && LinkEnvironment.bIsBuildingDLL && !bBuildImportLibraryOnly;

			FileReference? importLibraryFilePath = null;
			if ((LinkEnvironment.bIsCrossReferenced || bMergedModulesOwnsImportLib) && !bBuildImportLibraryOnly)
			{
				arguments.Add("/NOIMPLIB");
				if (!Target.WindowsPlatform.Compiler.IsClang())
				{
					arguments.Add("/NOEXP"); // This compiler flag does not exist on lld-link.exe.. it skips the writing of the .exp file
				}
			}
			else if (Target.bShouldCompileAsDLL)
			{
				importLibraryFilePath = FileReference.Combine(LinkEnvironment.OutputDirectory!, LinkEnvironment.OutputFilePath.GetFileNameWithoutExtension() + ".lib");
			}
			else
			{
				importLibraryFilePath = FileReference.Combine(LinkEnvironment.IntermediateDirectory!, LinkEnvironment.OutputFilePath.GetFileNameWithoutExtension() + ".lib");
			}

			FileItem outputFile;
			if (bBuildImportLibraryOnly)
			{
				outputFile = FileItem.GetItemByFileReference(importLibraryFilePath!);
			}
			else
			{
				outputFile = FileItem.GetItemByFileReference(LinkEnvironment.OutputFilePath);
			}

			List<FileItem> producedItems = [outputFile];

			List<FileItem> prerequisiteItems = [];

			// Add the input files to a response file, and pass the response file on the command-line.
			List<string> inputFileNames = [];
			foreach (FileItem inputFile in LinkEnvironment.InputFiles)
			{
				if (inputFile.HasExtension(".toml"))
				{
					// We don't want the toml file for import lib creation
					if (!LinkEnvironment.bIsBuildingDLL || !bIsBuildingLibraryOrImportLibrary)
					{
						arguments.Add("/ifcDebugRecords");
						arguments.Add($"/ifcMap:\"{NormalizeCommandLinePath(inputFile, rootPaths)}\"");
						prerequisiteItems.Add(inputFile);
					}
				}
				else
				{
					inputFileNames.Add($"\"{NormalizeCommandLinePath(inputFile, rootPaths)}\"");
					prerequisiteItems.Add(inputFile);
				}
			}

			if (!bIsBuildingLibraryOrImportLibrary)
			{
				foreach (FileReference library in LinkEnvironment.Libraries)
				{
					inputFileNames.Add($"\"{NormalizeCommandLinePath(library, rootPaths)}\"");
					prerequisiteItems.Add(FileItem.GetItemByFileReference(library));
				}
				foreach (string systemLibrary in LinkEnvironment.SystemLibraries)
				{
					if (Path.IsPathFullyQualified(systemLibrary))
					{
						FileItem systemLibraryItem = FileItem.GetItemByPath(systemLibrary);
						inputFileNames.Add($"\"{NormalizeCommandLinePath(systemLibraryItem, rootPaths)}\"");
						prerequisiteItems.Add(systemLibraryItem);
					}
					else
					{
						inputFileNames.Add($"\"{systemLibrary}\"");
					}
				}

				foreach (FileItem natvisFile in LinkEnvironment.DebuggerVisualizerFiles)
				{
					prerequisiteItems.Add(natvisFile);
					arguments.Add($"/NATVIS:\"{NormalizeCommandLinePath(natvisFile, rootPaths)}\"");
				}

				if (Target.WindowsPlatform.ManifestFile != null && !LinkEnvironment.bIsBuildingDLL)
				{
					prerequisiteItems.Add(FileItem.GetItemByPath(Target.WindowsPlatform.ManifestFile));
				}
			}

			arguments.AddRange(inputFileNames);

			// Add the output file to the command-line.
			arguments.Add($"/OUT:\"{NormalizeCommandLinePath(outputFile, rootPaths)}\"");

			if (!bIsBuildingLibraryOrImportLibrary)
			{
				// There is anything to export
				if (LinkEnvironment.bHasExports && !LinkEnvironment.bIsBuildingLibrary && !LinkEnvironment.bIsCrossReferenced && !bMergedModulesOwnsImportLib)
				{
					// Write the import library to the output directory for nFringe support.
					FileItem importLibraryFile = FileItem.GetItemByFileReference(importLibraryFilePath!);
					arguments.Add($"/IMPLIB:\"{NormalizeCommandLinePath(importLibraryFilePath!, rootPaths!)}\"");

					// Like the export file above, don't add the import library as a produced item when it's cross referenced.
					if (!LinkEnvironment.bIsCrossReferenced)
					{
						producedItems.Add(importLibraryFile);
					}
				}

				if (LinkEnvironment.bCreateDebugInfo)
				{
					// Write the PDB file to the output directory.
					if (!UseDwarf(LinkEnvironment))
					{
						FileReference? pdbFilePath = FileReference.Combine(LinkEnvironment.OutputDirectory!, Path.GetFileNameWithoutExtension(outputFile.AbsolutePath) + ".pdb");

						// If stripping private symbols, write the full pdb as .full.pdb
						if (Target.WindowsPlatform.bStripPrivateSymbols)
						{
							FileItem strippedPDBFile = FileItem.GetItemByFileReference(pdbFilePath);
							arguments.Add($"/PDBSTRIPPED:\"{NormalizeCommandLinePath(strippedPDBFile, rootPaths)}\"");
							producedItems.Add(strippedPDBFile);

							pdbFilePath = FileReference.Combine(LinkEnvironment.OutputDirectory!, Path.GetFileNameWithoutExtension(outputFile.AbsolutePath) + ".full.pdb");
						}

						FileItem pdbFile = FileItem.GetItemByFileReference(pdbFilePath);
						arguments.Add($"/PDB:\"{NormalizeCommandLinePath(pdbFilePath, rootPaths)}\"");
						producedItems.Add(pdbFile);
					}

					// Write the MAP file to the output directory.
					if (LinkEnvironment.bCreateMapFile)
					{
						FileReference mapFilePath = FileReference.Combine(LinkEnvironment.OutputDirectory!, Path.GetFileNameWithoutExtension(outputFile.AbsolutePath) + ".map");
						FileItem mapFile = FileItem.GetItemByFileReference(mapFilePath);
						arguments.Add($"/MAP:\"{NormalizeCommandLinePath(mapFilePath, rootPaths)}\"");
						producedItems.Add(mapFile);

						// Export a list of object file paths, so we can locate the object files referenced by the map file
						ExportObjectFilePaths(LinkEnvironment, Path.ChangeExtension(mapFilePath.FullName, ".objpaths"), EnvVars);
					}
				}

				// Add the additional arguments specified by the environment.
				if (!String.IsNullOrEmpty(LinkEnvironment.AdditionalArguments))
				{
					arguments.Add(LinkEnvironment.AdditionalArguments.Trim());
				}
			}

			// Add any forced references to functions
			foreach (string includeFunction in LinkEnvironment.IncludeFunctions)
			{
				arguments.Add($"/INCLUDE:{includeFunction}");
			}

			// Allow the toolchain to adjust/process the link arguments
			ModifyFinalLinkArguments(LinkEnvironment, arguments, bBuildImportLibraryOnly);

			// Stage the MSVC PGO training data (.pgd + .pgc) into the link output dir
			if (EnvVars.Compiler.IsMSVC() && LinkEnvironment.bPGOOptimize && LinkEnvironment.OutputFilePath.FullName.EndsWith(".exe", StringComparison.Ordinal))
			{
				string outBase = LinkEnvironment.OutputFilePath.GetFileNameWithoutExtension();
				int pgcIndex = 0;
				foreach (FileReference src in LinkEnvironment.PGOProfileData)
				{
					FileReference dest = src.HasExtension(".pgd")
						? FileReference.Combine(LinkEnvironment.OutputDirectory!, $"{outBase}.pgd")
						: FileReference.Combine(LinkEnvironment.OutputDirectory!, $"{outBase}!{++pgcIndex}.pgc");
					prerequisiteItems.Add(Graph.CreateCopyAction(src, dest));
				}
			}

			if (EnvVars.Compiler.IsMSVC() && LinkEnvironment.bPGOProfile && LinkEnvironment.OutputFilePath.FullName.EndsWith(".exe", StringComparison.Ordinal))
			{
				producedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(LinkEnvironment.OutputDirectory!, $"{LinkEnvironment.OutputFilePath.GetFileNameWithoutExtension()}.pgd")));
			}

			if (IsDynamicDebuggingEnabled)
			{
				HashSet<string> exts = [".dll", ".exe", ".exp", ".lib", ".map", ".pdb"];
				List<FileItem> additional = [.. producedItems.Where(x => exts.Contains(x.Location.GetExtension()))
					.Select(x => FileItem.GetItemByFileReference(x.Location.ChangeExtension($".alt{x.Location.GetExtension()}")))
				];
				producedItems.AddRange(additional);
			}

			// Create an action that invokes the linker.
			Action linkAction = Graph.CreateAction(ActionType.Link);

			// Create a response file for the linker, unless we're generating IntelliSense data
			FileReference responseFileName = GetResponseFileName(LinkEnvironment, outputFile);
			if (!ProjectFileGenerator.bGenerateProjectFiles)
			{
				linkAction.ResponseFileContents = [.. arguments];
				FileItem responseFile = Graph.CreateIntermediateTextFile(responseFileName, linkAction.ResponseFileContents);
				prerequisiteItems.Add(responseFile);
			}

			linkAction.RootPaths = LinkEnvironment.RootPaths;
			string readableArch = UnrealArchitectureConfig.ForPlatform(LinkEnvironment.Platform).ConvertToReadableArchitecture(LinkEnvironment.Architecture);
			linkAction.CommandDescription += $"Link [{readableArch}]";
			linkAction.WorkingDirectory = Unreal.EngineSourceDirectory;
			if (bIsBuildingLibraryOrImportLibrary)
			{
				linkAction.CommandPath = EnvVars.LibraryManagerPath;
				linkAction.CommandArguments = $"/LIB @\"{NormalizeCommandLinePath(responseFileName, rootPaths)}\"";
			}
			else
			{
				linkAction.CommandPath = EnvVars.LinkerPath;
				linkAction.CommandArguments = $"@\"{NormalizeCommandLinePath(responseFileName, rootPaths)}\"";
			}

			linkAction.CommandVersion = EnvVars.Compiler.IsMSVC() ? EnvVars.CompilerVersion.ToString() : $"{EnvVars.Compiler} {EnvVars.CompilerVersion} MSVC {EnvVars.ToolChainVersion}";
			linkAction.ProducedItems.UnionWith(producedItems);
			linkAction.PrerequisiteItems.UnionWith(prerequisiteItems);
			linkAction.StatusDescription = Path.GetFileName(outputFile.AbsolutePath);
			linkAction.ArtifactMode = ArtifactMode.Enabled;

			// VS 15.3+ does not touch lib files if they do not contain any modifications, but we need to ensure the timestamps are updated to avoid repeatedly building them.
			if (bBuildImportLibraryOnly || (LinkEnvironment.bHasExports && !bIsBuildingLibraryOrImportLibrary))
			{
				linkAction.DeleteItems.UnionWith(linkAction.ProducedItems.Where(x => x.Location.HasExtension(".lib") || x.Location.HasExtension(".exp")));
			}

			// Delete PDB files for all produced items, since incremental updates are slower than full ones.
			if (!LinkEnvironment.bUseIncrementalLinking)
			{
				linkAction.DeleteItems.UnionWith(linkAction.ProducedItems.Where(x => x.Location.HasExtension(".pdb") || x.Location.HasExtension(".full.pdb")));
			}

			// Tell the action that we're building an import library here and it should conditionally be
			// ignored as a prerequisite for other actions
			linkAction.bProducesImportLibrary = bBuildImportLibraryOnly || LinkEnvironment.bIsBuildingDLL;

			// Allow remote linking. Note that this may be overriden by the executor (eg. XGE.bAllowRemoteLinking)
			if (linkAction.bProducesImportLibrary || LinkEnvironment.bIsBuildingDLL)
			{
				linkAction.bCanExecuteRemotely = true;
			}

			if (Target.WindowsPlatform.Compiler.IsClang() &&
				(Target.LinkType == TargetLinkType.Monolithic) &&
				(Unreal.IsBuildMachine() || LinkEnvironment.bAllowLTCG || LinkEnvironment.bPGOOptimize || LinkEnvironment.bPGOProfile))
			{
				// Set the weight to number of logical cores as lld can max out the available cores
				linkAction.Weight = SystemUtils.GetLogicalProcessorCount();

				// Disallow remote to prevent this long running action from running on an agent if remote linking is enabled
				linkAction.bCanExecuteRemotely = false;
			}

			if (EnvVars.Compiler.IsClang() && Target.WindowsPlatform.bSampleBasedPGO && LinkEnvironment.bPGOOptimize)
			{
				linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(LinkEnvironment.PGOProfileFile));
			}

			// Create link repro if requested, this argument is intentionally not added to the response file
			if (Target.WindowsPlatform.LinkReproDir != null)
			{
				DirectoryReference linkReproRoot = new(Target.WindowsPlatform.LinkReproDir);
				DirectoryReference linkReproPath = DirectoryReference.Combine(linkReproRoot, outputFile.Name);
				DirectoryReference.CreateDirectory(linkReproPath);
				linkAction.CommandArguments = $"{linkAction.CommandArguments} /LINKREPRO:{Utils.MakePathSafeToUseWithCommandLine(NormalizeCommandLinePath(linkReproPath, rootPaths))}";

				linkAction.ArtifactMode = ArtifactMode.None;
				linkAction.bCanExecuteRemotely = false;
			}

			if (Target.bAllowUbaCompression)
			{
				linkAction.CommandVersion = $"{linkAction.CommandVersion} Compressed";
			}

			linkAction.CacheBucket = GetCacheBucket(Target, LinkEnvironment);

			return outputFile;
		}

		static readonly string[] s_pgoIgnoredLinkerSwitch =
		[
			"/USEPROFILE",
			"/GENPROFILE",
			"/FASTGENPROFILE",
			"/OUT:",
			"/PDB:",
			"/PDBSTRIPPED:",
			"/NOLOGO",
			"/LIBPATH:",
			"/errorReport:",
			"/d2:",
			"/NATVIS:",
			"/LINKREPRO:",
			"/experimental:deterministic"
		];
		private static IEnumerable<string> RemovePGOIgnoredSwitches(IEnumerable<string> sourceArguments)
		{
			return sourceArguments.Where(argument => argument.StartsWith('/') && !s_pgoIgnoredLinkerSwitch.Any(Switch => argument.StartsWith(Switch, StringComparison.OrdinalIgnoreCase)));
		}

		// PGO metadata sidecars are shared by every binary linked against the same profile, and binaries are linked in parallel
		// (e.g. merged modules), so writes must be serialized.
		// TODO: Each binary still redundantly rewrites the same sidecars; this is cheap for monolithic and merged-module builds but
		// scales with binary count for fully modular builds. Consider writing them once per target instead.
		private static readonly Lock s_pgoMetadataLock = new();

		protected virtual void AddPGOLinkArguments(LinkEnvironment LinkEnvironment, List<string> Arguments)
		{
			bool bPGOOptimize = LinkEnvironment.bPGOOptimize;
			bool bPGOProfile = LinkEnvironment.bPGOProfile;

			// Write the compiler and version used to generate the PGO profile data
			// We may want to use this to ensure compatibility
			if (bPGOProfile)
			{
				VersionNumber compilerVersion = EnvVars.Compiler.IsIntel() ? MicrosoftPlatformSDK.GetClangVersionForIntelCompiler(EnvVars.CompilerPath) : EnvVars.CompilerVersion;
				string[] compilerVersionLines = [EnvVars.Compiler.ToString(), compilerVersion.ToString()];
				FileReference compilerVersionFile = WindowsPGOMetadata.GetCompilerInfoFile(LinkEnvironment.PGOProfileFile);
				lock (s_pgoMetadataLock)
				{
					Utils.WriteFileIfChanged(compilerVersionFile, compilerVersionLines, Logger);
				}
			}

			if (Target.WindowsPlatform.Compiler.IsMSVC())
			{
				if (bPGOOptimize || bPGOProfile)
				{
					// serialize the linker arguments for comparing /USEPROFILE and /GENPROFILE
					IEnumerable<string> pgoArguments = RemovePGOIgnoredSwitches(Arguments);
					FileReference pgoProfileLinkArgsFile = bPGOProfile
						? WindowsPGOMetadata.GetLinkArgsFile(LinkEnvironment.PGOProfileFile)
						: WindowsPGOMetadata.GetLinkArgsFileForRead(LinkEnvironment.PGOProfileFile);

					if (bPGOProfile)
					{
						// save the latest linker arguments for /GENPROFILE alongside the PGO data
						lock (s_pgoMetadataLock)
						{
							Utils.WriteFileIfChanged(pgoProfileLinkArgsFile, pgoArguments, Logger);
						}
					}
					else if (bPGOOptimize && Target.WindowsPlatform.bIgnoreStalePGOData && FileReference.Exists(pgoProfileLinkArgsFile))
					{
						// compare latest linker arguments for /USEPROFILE to the last known /GENPROFILE and disable /USEPROFILE if they are different to avoid LNK1268
						IEnumerable<string> pgoProfileLinkArgs = RemovePGOIgnoredSwitches(FileReference.ReadAllLines(pgoProfileLinkArgsFile));
						IEnumerable<string> addedPGOArgs = pgoArguments.Except(pgoProfileLinkArgs);
						IEnumerable<string> removedPGOArgs = pgoProfileLinkArgs.Except(pgoArguments);

						if (addedPGOArgs.Any() || removedPGOArgs.Any())
						{
							Logger.LogWarning("PGO Profile and PGO Optimize linker arguments do not match. Profile Guided Optimization will be disabled for {Config} until new PGO Profile data is generated.", Target.Configuration.ToString());
							bPGOOptimize = false;

							if (addedPGOArgs.Any())
							{
								Logger.LogInformation("Added PGO args:");
								foreach (string arg in addedPGOArgs)
								{
									Logger.LogInformation("  {Arg}", arg);
								}
							}
							if (removedPGOArgs.Any())
							{
								Logger.LogInformation("Removed PGO args:");
								foreach (string arg in removedPGOArgs)
								{
									Logger.LogInformation("  {Arg}", arg);
								}
							}
						}
					}
				}

				// If PGO was requested, apply Link-time code generation even if PGO was disabled due to mismatched args
				if (LinkEnvironment.bPGOOptimize || LinkEnvironment.bPGOProfile)
				{
					if (!Arguments.Contains("/LTCG"))
					{
						Arguments.Add("/LTCG");
					}
				}

				if (bPGOOptimize)
				{
					Arguments.Add("/USEPROFILE");
				}
				else if (bPGOProfile)
				{
					if (Target.WindowsPlatform.bUseFastGenProfile)
					{
						Arguments.Add("/FASTGENPROFILE");
					}
					else
					{
						if (Target.WindowsPlatform.bPGONoExtraCounters)
						{
							Arguments.Add("/GENPROFILE:NOTRACKEH");
						}
						else
						{
							Arguments.Add("/GENPROFILE");
						}
					}
				}
			}
			else // Clang
			{
				if (LinkEnvironment.bAllowLTCG || bPGOProfile || bPGOOptimize)
				{
					// lld should consider logical cores when determining how many threads to use
					Arguments.Add("/opt:lldltojobs=all");

					// we build everything with the same toolchain, so we don't want to upgrade debug info because it runs validation and is expensive
					Arguments.Add("-mllvm:-disable-auto-upgrade-debug-info");

					// ThinLTO incremental cache
					DirectoryReference? thinLTOCacheDir = DirectoryReference.FromString(LinkEnvironment.ThinLTOCacheDirectory);
					if (thinLTOCacheDir != null)
					{
						Arguments.Add($"/lldltocache:\"{thinLTOCacheDir}\"");
						string? thinLTOCachePruningArgs = LinkEnvironment.ThinLTOCachePruningArguments;
						if (thinLTOCachePruningArgs != null)
						{
							Arguments.Add($"/lldltocachepolicy:{thinLTOCachePruningArgs}");
						}
					}

					if (Target.bThinLTODistributed)
					{
						if (EnvVars.ClangVersion >= new VersionNumber(22))
						{
							// Match lld's default -O2; size intent remains in bitcode optsize/minsize attributes.
							// clang-cl's /O2, /Ox and /Ot select -O3, so use the clang spelling.
							// Restore function/data sections: clang-cl ignores lld's GCC spellings.
							// TODO: Remove -Wno-unknown-argument after llvm/llvm-project#220379 is fixed.
							List<string> remoteCompilerArguments = ["/clang:-O2", "/Gy", "/Gw", "-Wno-unknown-argument"];
							if (EnvVars.ClangVersion >= new VersionNumber(23))
							{
								// lld only requests loop interchange from LLVM 23, where the pipeline enables it by default.
								remoteCompilerArguments.Add("/clang:-floop-interchange");
							}
							AddThinLTODistributorArguments(Arguments, EnvVars.CompilerPath, LinkEnvironment.RootPaths, bLldLink: true, remoteCompilerArguments);

							if (Target.bMergeModules)
							{
								// DTLTO backends keep dllimport (__imp_) references to symbols that resolve within the merged
								// image, and lld-link /OPT:REF strips such locally-imported definitions, zeroing their import
								// slots. The last /OPT wins, so this overrides the /OPT:REF added earlier.
								Arguments.Add("/OPT:NOREF");
								Arguments.Add("/ignore:4217"); // locally defined symbol imported
							}
						}
						else
						{
							Logger.LogWarning("Distributed ThinLTO requested but Clang {Version} does not support it; linking ThinLTO in-process", EnvVars.ClangVersion);
						}
					}
				}

				// Link arguments used for PGO on Clang/Intel compiler
				if (bPGOOptimize)
				{
					if (Target.WindowsPlatform.bSampleBasedPGO)
					{
						Arguments.Add($"/dwodir:\"{LinkEnvironment.PGOProfileFile.Directory}\"");

						if (LinkEnvironment.bAllowLTCG)
						{
							// Use a merged profdata file.
							Arguments.Add($"/lto-sample-profile:\"{LinkEnvironment.PGOProfileFile}\"");
						}

						if (Target.WindowsPlatform.Compiler.IsIntel())
						{
							Arguments.Add($"-fprofile-sample-use=\"{LinkEnvironment.PGOProfileFile}\"");
						}
					}
				}
				else if (bPGOProfile)
				{
					if (Target.WindowsPlatform.bSampleBasedPGO)
					{
						if (Target.WindowsPlatform.Compiler.IsIntel())
						{
							Arguments.Add("-profile-sample-generate");
						}

						Arguments.Add($"/dwodir:\"{LinkEnvironment.PGOProfileFile.Directory}\"");
					}
				}
			}
		}

		protected virtual void ModifyFinalLinkArguments(LinkEnvironment LinkEnvironment, List<string> Arguments, bool bBuildImportLibraryOnly)
		{
			// do not strip the PDB path from the executable if we want to remotely debug it (otherwise VS can't find the symbols)
			if (LinkEnvironment.bCreateDebugInfo &&
				Target.Type != TargetType.Editor &&
				Target.Configuration != UnrealTargetConfiguration.Shipping &&
				Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				Arguments.Remove("/PDBALTPATH:%_PDB%");
			}

			// IMPLEMENT_MODULE_ is not required - it only exists to ensure developers add an IMPLEMENT_MODULE() declaration in code. These are always removed for PGO so that adding/removing a module won't invalidate PGC data.
			Arguments.RemoveAll(argument => argument.StartsWith("/INCLUDE:IMPLEMENT_MODULE_", StringComparison.Ordinal));

			AddPGOLinkArguments(LinkEnvironment, Arguments);
		}

		private static void ExportObjectFilePaths(LinkEnvironment linkEnvironment, string fileName, VCEnvironment envVars)
		{
			// Write the list of object file directories
			HashSet<DirectoryReference> objectFileDirectories = [];
			foreach (FileItem inputFile in linkEnvironment.InputFiles)
			{
				objectFileDirectories.Add(inputFile.Location.Directory);
			}
			foreach (FileReference library in linkEnvironment.Libraries)
			{
				objectFileDirectories.Add(library.Directory);
			}
			foreach (DirectoryReference libraryPath in linkEnvironment.SystemLibraryPaths)
			{
				objectFileDirectories.Add(libraryPath);
			}
			foreach (string libraryPath in (Environment.GetEnvironmentVariable("LIB") ?? "").Split([';'], StringSplitOptions.RemoveEmptyEntries))
			{
				objectFileDirectories.Add(new DirectoryReference(libraryPath));
			}
			foreach (DirectoryReference libraryPath in envVars.LibraryPaths)
			{
				objectFileDirectories.Add(libraryPath);
			}
			Directory.CreateDirectory(Path.GetDirectoryName(fileName)!);
			File.WriteAllLines(fileName, [.. objectFileDirectories.Select(x => x.FullName).OrderBy(x => x)]);
		}

		/// <summary>
		/// Gets the default include paths for the given platform.
		/// </summary>
		[SupportedOSPlatform("windows")]
		public static string GetVCIncludePaths(UnrealTargetPlatform platform, WindowsCompiler compiler, WindowsCompiler toolChain, string? compilerVersion, string? toolchainVersion, ILogger logger)
		{
			// Make sure we've got the environment variables set up for this target
			VCEnvironment envVars = VCEnvironment.Create(compiler, toolChain, platform, UnrealArch.X64, compilerVersion, toolchainVersion, null, null, false, false, false, logger);

			// Also add any include paths from the INCLUDE environment variable.  MSVC is not necessarily running with an environment that
			// matches what UBT extracted from the vcvars*.bat using SetEnvironmentVariablesFromBatchFile().  We'll use the variables we
			// extracted to populate the project file's list of include paths
			// @todo projectfiles: Should we only do this for VC++ platforms?
			StringBuilder includePaths = new();
			foreach (DirectoryReference includePath in envVars.IncludePaths)
			{
				includePaths.AppendFormat("{0};", includePath);
			}
			return includePaths.ToString();
		}

		public override string GetExtraLinkFileExtension()
		{
			return "obj";
		}

		public override FileReference? GetMergedModulesImportLibPath(DirectoryReference intermediateDirectory, FileReference output)
		{
			return FileReference.Combine(intermediateDirectory, $"{output.GetFileNameWithoutExtension()}.lib");
		}

		public override bool ShouldEnableAutoRTFM(ReadOnlyTargetRules Target)
		{
			return Target.bUseAutoRTFMCompiler && EnvVars.Compiler == WindowsCompiler.EpicClang;
		}

		public override void SetUpGlobalEnvironment(ReadOnlyTargetRules Target, CppCompileEnvironment GlobalCompileEnvironment, LinkEnvironment GlobalLinkEnvironment)
		{
			base.SetUpGlobalEnvironment(Target, GlobalCompileEnvironment, GlobalLinkEnvironment);

			GlobalCompileEnvironment.RootPaths.AddFolderName(CppRootPathFolder.Compiler, EnvVars.Compiler.IsMSVC() ? "MSVC" : EnvVars.Compiler.ToString());
			GlobalLinkEnvironment.RootPaths.AddFolderName(CppRootPathFolder.Compiler, EnvVars.Compiler.IsMSVC() ? "MSVC" : EnvVars.Compiler.ToString());

			GlobalCompileEnvironment.RootPaths[CppRootPathFolder.Compiler] = EnvVars.CompilerDir;
			GlobalLinkEnvironment.RootPaths[CppRootPathFolder.Compiler] = EnvVars.CompilerDir;
			if (EnvVars.CompilerDir != EnvVars.ToolChainDir)
			{
				GlobalCompileEnvironment.RootPaths.AddFolderName(CppRootPathFolder.Toolchain, EnvVars.ToolChain.IsMSVC() ? "MSVC" : EnvVars.ToolChain.ToString());
				GlobalLinkEnvironment.RootPaths.AddFolderName(CppRootPathFolder.Toolchain, EnvVars.ToolChain.IsMSVC() ? "MSVC" : EnvVars.ToolChain.ToString());

				GlobalCompileEnvironment.RootPaths[CppRootPathFolder.Toolchain] = EnvVars.ToolChainDir;
				GlobalLinkEnvironment.RootPaths[CppRootPathFolder.Toolchain] = EnvVars.ToolChainDir;
			}
			GlobalCompileEnvironment.RootPaths[CppRootPathFolder.WinSDK] = EnvVars.WindowsSdkDir;
			GlobalLinkEnvironment.RootPaths[CppRootPathFolder.WinSDK] = EnvVars.WindowsSdkDir;

			if (Target.WindowsPlatform.LinkReproDir != null)
			{
				DirectoryReference linkReproRoot = new(Target.WindowsPlatform.LinkReproDir);
				GlobalLinkEnvironment.RootPaths.AddExtraPath(("LinkRepro", linkReproRoot.FullName));
			}

			// This is used by uba to create one input key for all files under dirs
			EpicGames.UBA.Utils.RegisterPathHash(EnvVars.WindowsSdkDir, EnvVars.WindowsSdkVersion.ToString());
			EpicGames.UBA.Utils.RegisterPathHash(EnvVars.CompilerDir, EnvVars.CompilerVersionString);
			if (EnvVars.Compiler != EnvVars.ToolChain)
			{
				EpicGames.UBA.Utils.RegisterPathHash(EnvVars.ToolChainDir, EnvVars.ToolChainVersion.ToString());
			}

			if (!String.IsNullOrEmpty(Target.WindowsPlatform.DiaSdkDir))
			{
				EpicGames.UBA.Utils.RegisterPathHash(new(Target.WindowsPlatform.DiaSdkDir), EnvVars.ToolChainVersion.ToString());
			}
		}

		public override void ModifyBuildProducts(ReadOnlyTargetRules Target, UEBuildBinary Binary, IEnumerable<string> Libraries, IEnumerable<UEBuildBundleResource> BundleResources, Dictionary<FileReference, BuildProductType> BuildProducts)
		{
			if (Binary.Type == UEBuildBinaryType.DynamicLinkLibrary)
			{
				if (Target.bShouldCompileAsDLL)
				{
					BuildProducts.Add(FileReference.Combine(Binary.OutputDir, Binary.OutputFilePath.GetFileNameWithoutExtension() + ".lib"), BuildProductType.SymbolFile);
					if (Target.WindowsPlatform.Compiler.IsMSVC() && !Target.WindowsPlatform.bAllowRadLinker)
					{
						BuildProducts.Add(FileReference.Combine(Binary.OutputDir, Binary.OutputFilePath.GetFileNameWithoutExtension() + ".exp"), BuildProductType.SymbolFile);
					}
				}
				else
				{
					BuildProducts.Add(FileReference.Combine(Binary.IntermediateDirectory, Binary.OutputFilePath.GetFileNameWithoutExtension() + ".lib"), BuildProductType.BuildResource);
				}
			}
			if (Binary.Type == UEBuildBinaryType.Executable && Target.bCreateMapFile)
			{
				foreach (FileReference outputFilePath in Binary.OutputFilePaths)
				{
					BuildProducts.Add(FileReference.Combine(outputFilePath.Directory, outputFilePath.GetFileNameWithoutExtension() + ".map"), BuildProductType.MapFile);
					BuildProducts.Add(FileReference.Combine(outputFilePath.Directory, outputFilePath.GetFileNameWithoutExtension() + ".objpaths"), BuildProductType.MapFile);
				}
			}

			if (IsDynamicDebuggingEnabled)
			{
				foreach (KeyValuePair<FileReference, BuildProductType> item in BuildProducts.ToList())
				{
					BuildProducts.Add(item.Key.ChangeExtension($".alt{item.Key.GetExtension()}"), item.Value);
				}
			}

			if (Target.WindowsPlatform.ManifestFile != null && Binary.Type == UEBuildBinaryType.Executable && !Target.Architecture.bIsX64)
			{
				FileReference intermediateManifest = GetSxSIntermediateManifest(Target, Binary.OutputDir);
				BuildProducts.TryAdd(intermediateManifest, BuildProductType.BuildResource);
			}
		}

		/// <summary>
		/// Get the intermediate location to store the side-by-side assembly manifest file for the given target.
		/// </summary>
		/// <see href="https://learn.microsoft.com/en-us/windows/win32/SbsCs/about-private-assemblies-" />
		/// <remarks>
		/// In theory, each target could have different dependencies, so ideally each target would have their own private
		/// assembly with its own copy of the dependencies. Unfortunately, the destination of the dependencies is scattered
		/// across various different build files (e.g. `Engine/Source/ThirdParty/Intel/TBB/IntelTBB.Build.cs`) which each
		/// specify that the dependencies should be output to a folder named for the target architecture. This means that
		/// it's impractical to output a unique assembly per target.
		/// 
		/// Instead, we can have binaries that are output to the same directory share a manifest, which ensures that all of
		/// all dependencies will be satisfied (though each application may get a few extra DLLs that they don't load).
		/// We only ever add to the manifests, because it's not safe to delete things - we can't force all targets sharing an
		/// output directory to build at the same time, and if targets A and B share an output directory, A has dep A' and
		/// B has dep B', then we would make the manifest unusable for B if we cleared it of B' when building A and not B.
		/// This does mean that we never remove dependencies that have been removed from the targets, but this is the safer
		/// end of the compromise.
		/// </remarks>
		private static FileReference GetSxSIntermediateManifest(ReadOnlyTargetRules target, DirectoryReference exeDirectory)
		{
			DirectoryReference baseDirectory = target.ProjectFile?.Directory ?? Unreal.EngineDirectory;
			DirectoryReference rootManifestDirectory = DirectoryReference.Combine(baseDirectory, "Intermediate", "SxSManifest");

			string relativeOutputDirectory = exeDirectory.MakeRelativeTo(baseDirectory);
			DirectoryReference manifestDirectory = DirectoryReference.Combine(rootManifestDirectory, relativeOutputDirectory);

			string manifestName = $"{target.Architecture}.manifest";
			return FileReference.Combine(manifestDirectory, manifestName);
		}
	}
}
