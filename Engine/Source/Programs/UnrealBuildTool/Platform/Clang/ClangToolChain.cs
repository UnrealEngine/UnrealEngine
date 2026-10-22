// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Common option flags for the Clang toolchains.
	/// Usage of these flags is currently inconsistent between various toolchains.
	/// </summary>
	[Flags]
	enum ClangToolChainOptions
	{
		/// <summary>
		/// No custom options
		/// </summary>
		None = 0,

		/// <summary>
		/// Enable address sanitizer
		/// </summary>
		EnableAddressSanitizer = 1 << 0,

		/// <summary>
		/// Enable hardware address sanitizer
		/// </summary>
		EnableHWAddressSanitizer = 1 << 1,

		/// <summary>
		/// Enable thread sanitizer
		/// </summary>
		EnableThreadSanitizer = 1 << 2,

		/// <summary>
		/// Enable undefined behavior sanitizer
		/// </summary>
		EnableUndefinedBehaviorSanitizer = 1 << 3,

		/// <summary>
		/// Enable minimal undefined behavior sanitizer
		/// </summary>
		EnableMinimalUndefinedBehaviorSanitizer = 1 << 4,

		/// <summary>
		/// Enable memory sanitizer
		/// </summary>
		EnableMemorySanitizer = 1 << 5,

		/// <summary>
		/// Enable AutoRTFM sanitizer
		/// </summary>
		EnableAutoRTFMSanitizer = 1 << 6,
		
		/// <summary>
		/// Enable Shared library for the Sanitizers otherwise defaults to Statically linked
		/// </summary>
		EnableSharedSanitizer = 1 << 7,

		/// <summary>
		/// Enables link time optimization (LTO). Link times will significantly increase.
		/// </summary>
		EnableLinkTimeOptimization = 1 << 8,

		/// <summary>
		/// Enable thin LTO
		/// </summary>
		EnableThinLTO = 1 << 9,

		/// <summary>
		/// Enable thin LTO
		/// </summary>
		ThinLTODistributed = 1 << 10,

		/// <summary>
		/// Enable tuning of debug info for LLDB
		/// </summary>
		TuneDebugInfoForLLDB = 1 << 11,

		/// <summary>
		/// Whether or not to preserve the portable symbol file produced by dump_syms
		/// </summary>
		PreservePSYM = 1 << 12,

		/// <summary>
		/// (Apple toolchains) Whether we're outputting a dylib instead of an executable
		/// </summary>
		OutputDylib = 1 << 13,

		/// <summary>
		/// Enables the creation of custom symbol files used for runtime symbol resolution.
		/// </summary>
		GenerateSymbols = 1 << 14,

		/// <summary>
		/// Enables dead code/data stripping and common code folding.
		/// </summary>
		EnableDeadStripping = 1 << 15,

		/// <summary>
		/// Indicates that the target is a moduler build i.e. Target.LinkType == TargetLinkType.Modular
		/// </summary>
		ModularBuild = 1 << 16,

		/// <summary>
		/// Disable Dump Syms step for faster iteration
		/// </summary>
		DisableDumpSyms = 1 << 17,

		/// <summary>
		/// Indicates that the AutoRTFM Clang compiler should be used instead of the standard clang compiler
		/// </summary>
		UseAutoRTFMCompiler = 1 << 18,

		/// <summary>
		/// Enable LibFuzzer
		/// </summary>
		EnableLibFuzzer = 1 << 19,

		/// <summary>
		/// Modify code generation to help with debugging optimized builds e.g. by extending lifetimes of local variables.
		/// It may slightly reduce performance. Thus, it's meant to be used during development only.
		/// Supported only on some platforms.
		/// </summary>
		OptimizeForDebugging = 1 << 20,

		/// <summary>
		/// Enables compressing the debug sections if the platform supports this
		/// </summary>
		CompressDebugFile = 1 << 21,

		/// <summary>
		/// Disable Symbol stripping, for use when an external part of the build pipeline requires symbols to be present
		/// and will strip them in a later step
		/// </summary>
		DisableStripSymbols = 1 << 22,

		/// <summary>
		/// If specified along with -PGOProfile or -PGOOptimize, use sample-based PGO instead of instrumented.
		/// </summary>
		SampleBasedPGO = 1 << 23,
	}

	internal abstract partial class ClangToolChain : ISPCToolChain
	{
		protected partial class ClangToolChainInfo
		{
			protected ILogger Logger { get; init; }
			public DirectoryReference? BasePath { get; init; }
			public FileReference Clang { get; init; }
			public FileReference Archiver { get; init; }

			/// <summary>
			/// EpicClang build id that distinguishes builds reporting the same ClangVersion, folded into the cache keys, or null for other compilers.
			/// </summary>
			public string? CompilerBuildId { get; set; }

			public Version ClangVersion => _lazyClangVersion.Value;
			public string ClangVersionString => _lazyClangVersionString.Value;
			public string ArchiverVersionString => _lazyArchiverVersionString.Value;
			public HashSet<string> ValidAnalyzerCheckers => _lazyValidAnalyzerCheckers.Value;

			readonly Lazy<Version> _lazyClangVersion;
			readonly Lazy<string> _lazyClangVersionString;
			readonly Lazy<string> _lazyArchiverVersionString;
			readonly Lazy<HashSet<string>> _lazyValidAnalyzerCheckers;

			/// <summary>
			/// Constructor for ClangToolChainInfo
			/// </summary>
			/// <param name="basePath">The base path to the clang sdk root, if available</param>
			/// <param name="clang">The path to the compiler</param>
			/// <param name="archiver">The path to the archiver</param>
			/// <param name="logger">Logging interface</param>
			public ClangToolChainInfo(DirectoryReference? basePath, FileReference clang, FileReference archiver, ILogger logger)
			{
				Logger = logger;
				BasePath = basePath;
				Clang = clang;
				Archiver = archiver;

				_lazyClangVersion = new Lazy<Version>(() => QueryClangVersion());
				_lazyClangVersionString = new Lazy<string>(() => QueryClangVersionString());
				_lazyArchiverVersionString = new Lazy<string>(() => QueryArchiverVersionString());
				_lazyValidAnalyzerCheckers = new Lazy<HashSet<string>>(() => ClangWarnings.ValidAnalyzerCheckers(clang));
			}

			/// <summary>
			/// Lazily query the clang version. Will only be executed once.
			/// </summary>
			/// <returns>The version of clang</returns>
			/// <exception cref="BuildException"></exception>
			protected virtual Version QueryClangVersion()
			{
				Match matchClangVersion = ClangVersionRegex().Match(ClangVersionString);
				if (matchClangVersion.Success && Version.TryParse(matchClangVersion.Groups["full"].Value, out Version? clangVersion))
				{
					return clangVersion;
				}
				throw new BuildException($"Failed to query the Clang version number! Got: {ClangVersionString}");
			}

			/// <summary>
			/// Lazily query the clang version output. Will only be executed once.
			/// </summary>
			/// <returns>The standard output when running Clang --version</returns>
			protected virtual string QueryClangVersionString() => Utils.RunLocalProcessAndReturnStdOut(Clang.FullName, "--version", null);

			/// <summary>
			/// Lazily query the archiver version output. Will only be executed once.
			/// </summary>
			/// <returns>The standard output when running Archiver --version</returns>
			protected virtual string QueryArchiverVersionString() => Utils.RunLocalProcessAndReturnStdOut(Archiver.FullName, "--version", null);

			/// <summary>
			/// Regex to parse clang version from console output
			/// </summary>
			/// <returns></returns>
			[GeneratedRegex(@"clang version (?<full>(?<major>\d+)\.(?<minor>\d+)\.(?<patch>\d+))")]
			private static partial Regex ClangVersionRegex();
		}

		// The Clang version being used to compile
		readonly Lazy<ClangToolChainInfo> _lazyInfo;
		protected ClangToolChainInfo Info => _lazyInfo.Value;

		protected ClangToolChainOptions Options;

		protected bool OptimizeForDebugging => Options.HasFlag(ClangToolChainOptions.OptimizeForDebugging);

		// Dummy define to work around clang compilation related to the windows maximum path length limitation
		private const string DummyStart = "-D \"DUMMY_DEFINE";
		private const string DummyEnd = "\"";
		protected static readonly string ClangDummyDefine = DummyStart + "_".PadRight(ClangCmdLineMaxSize - ClangCmdlineDangerZone - DummyStart.Length - DummyEnd.Length, 'X') + DummyEnd;
		protected const int ClangCmdLineMaxSize = 32 * 1024;
		protected const int ClangCmdlineDangerZone = 30 * 1024;

		// Target settings
		protected bool ShowIncludes = false;
		protected StaticAnalyzer StaticAnalyzer = StaticAnalyzer.None;
		protected StaticAnalyzerMode StaticAnalyzerMode = StaticAnalyzerMode.Deep;
		protected StaticAnalyzerOutputType StaticAnalyzerOutputType = StaticAnalyzerOutputType.Text;
		protected bool StaticAnalyzerClangTidyFix = false;
		protected float CompileActionWeight = 1.0f;

		public ClangToolChain(ClangToolChainOptions inOptions, ILogger inLogger)
			: base(inLogger)
		{
			Options = inOptions;

			_lazyInfo = new Lazy<ClangToolChainInfo>(() => { return GetToolChainInfo(); }); // Don't change to => GetToolChainInfo().. it doesnt produce correct code
		}

		public override void GetVersionInfo(List<string> Lines)
		{
			base.GetVersionInfo(Lines);

			Lines.Add($"Using Clang compiler {Info.ClangVersion} ({Info.Clang})");
			Lines.Add($"  {Info.ClangVersionString.ReplaceLineEndings(" ")}");
			Lines.Add($"Using Clang archiver ({Info.Archiver})");
			Lines.Add($"  {Info.ArchiverVersionString.ReplaceLineEndings(" ")}");

			if (TargetRules?.bPGOOptimize == true)
			{
				Lines.Add(Options.HasFlag(ClangToolChainOptions.SampleBasedPGO)
					? "Using Sample-Based Profile Guided Optimization (PGO)"
					: "Using Profile Guided Optimization (PGO)");
				foreach (FileReference pgoInput in TargetRules?.PGOProfileDataFiles ?? [])
				{
					Lines.Add($"  {pgoInput}");
				}
			}
			else if (TargetRules?.bPGOProfile == true)
			{
				Lines.Add(Options.HasFlag(ClangToolChainOptions.SampleBasedPGO)
					? "Using Sample-Based Profile Guided Instrumentation (PGI)"
					: "Using Profile Guided Instrumentation (PGI)");
			}

			if (Options.HasFlag(ClangToolChainOptions.EnableLinkTimeOptimization))
			{
				Lines.Add(Options.HasFlag(ClangToolChainOptions.EnableThinLTO)
					? "Using Thin Link Time Optimization (ThinLTO). Linking may take a while."
					: "Using Full Link Time Optimization (LTO). Linking will take a long time.");
			}

			if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableAutoRTFMSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableLibFuzzer))
			{
				string sanitizerInfo = "Building with:";
				string staticOrShared = Options.HasFlag(ClangToolChainOptions.EnableSharedSanitizer) ? " dynamically" : " statically";

				sanitizerInfo += Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer) ? staticOrShared + " linked AddressSanitizer" : "";
				sanitizerInfo += Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer) ? staticOrShared + " linked ThreadSanitizer" : "";
				sanitizerInfo += Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer) ? staticOrShared + " linked UndefinedBehaviorSanitizer" : "";
				sanitizerInfo += Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer) ? staticOrShared + " linked MemorySanitizer" : "";
				sanitizerInfo += Options.HasFlag(ClangToolChainOptions.EnableAutoRTFMSanitizer) ? " AutoRTFMSanitizer" : "";
				sanitizerInfo += Options.HasFlag(ClangToolChainOptions.EnableLibFuzzer) ? staticOrShared + " linked LibFuzzer" : "";

				Lines.Add(sanitizerInfo);
			}
		}

		/// <inheritdoc/>
		public override void SetEnvironmentVariables()
		{
			// Don't allow the INCLUDE environment variables to propagate.
			Environment.SetEnvironmentVariable("C_INCLUDE_PATH", null);
			Environment.SetEnvironmentVariable("OBJC_INCLUDE_PATH", null);
			Environment.SetEnvironmentVariable("CPLUS_INCLUDE_PATH", null);
			Environment.SetEnvironmentVariable("OBJCPLUS_INCLUDE_PATH", null);
		}

		/// <summary>
		/// Create toolchain info. Do not call this function, use "Info" to get results
		/// </summary>
		protected abstract ClangToolChainInfo GetToolChainInfo();

		public override void GetExternalDependencies(HashSet<FileItem> ExternalDependencies)
		{
			base.GetExternalDependencies(ExternalDependencies);
			ExternalDependencies.Add(FileItem.GetItemByFileReference(Info.Clang));
			ExternalDependencies.Add(FileItem.GetItemByFileReference(Info.Archiver));
		}

		/// <summary>
		/// Whether the compiler executable should be added as an explicit prerequisite of each
		/// compile action, so that changing the compiler binary forces the source to rebuild.
		/// Needed when the compiler's reported version string doesn't change across rebuilds.
		/// </summary>
		protected virtual bool TrackCompilerAsPrerequisite(CppCompileEnvironment CompileEnvironment)
		{
			return CompileEnvironment.UseAutoRTFMCompiler;
		}

		public override FileReference? GetCppCompilerPath()
		{
			return _lazyInfo.Value.Clang;
		}

		public override void SetUpGlobalEnvironment(ReadOnlyTargetRules Target, CppCompileEnvironment GlobalCompileEnvironment, LinkEnvironment GlobalLinkEnvironment)
		{
			base.SetUpGlobalEnvironment(Target, GlobalCompileEnvironment, GlobalLinkEnvironment);

			if (Target.bAllowLTCG)
			{
				Options |= ClangToolChainOptions.EnableLinkTimeOptimization;
				if (Target.bPreferThinLTO)
				{
					Options |= ClangToolChainOptions.EnableThinLTO;
				}
			}

			if (Target.bThinLTODistributed)
			{
				Options |= ClangToolChainOptions.ThinLTODistributed;
			}

			if (_lazyInfo.Value.BasePath != null)
			{
				GlobalCompileEnvironment.RootPaths.AddFolderName(CppRootPathFolder.PlatformSDK, $"{Target.Platform}SDK");
				GlobalLinkEnvironment.RootPaths.AddFolderName(CppRootPathFolder.PlatformSDK, $"{Target.Platform}SDK");
				GlobalCompileEnvironment.RootPaths[CppRootPathFolder.PlatformSDK] = _lazyInfo.Value.BasePath;
				GlobalLinkEnvironment.RootPaths[CppRootPathFolder.PlatformSDK] = _lazyInfo.Value.BasePath;

				string sdkVersion = UEBuildPlatformSDK.GetSDKForPlatform(Target.Platform.ToString())?.GetInstalledVersion() ?? "0";
				string pathHash = $"{Target.Platform}-{sdkVersion}-{_lazyInfo.Value.ClangVersion}";
				FileReference versionFile = FileReference.Combine(_lazyInfo.Value.BasePath, "..", "Version.txt"); // Optional AutoSDK version, may not exist
				if (FileReference.Exists(versionFile))
				{
					string contents = FileReference.ReadAllText(versionFile).ReplaceLineEndings("-").Trim();
					pathHash = $"{pathHash}-{contents}";
				}
				if (_lazyInfo.Value.CompilerBuildId != null)
				{
					pathHash = $"{pathHash}-{_lazyInfo.Value.CompilerBuildId}";
				}
				EpicGames.UBA.Utils.RegisterPathHash(_lazyInfo.Value.BasePath, pathHash);
			}

			ShowIncludes = Target.bShowIncludes;
			StaticAnalyzer = Target.StaticAnalyzer;
			StaticAnalyzerMode = Target.StaticAnalyzerMode;
			StaticAnalyzerClangTidyFix = Target.StaticAnalyzerClangTidyFix;
			StaticAnalyzerOutputType = Target.StaticAnalyzerOutputType;
			CompileActionWeight = Target.ClangCompileActionWeight;
		}

		public override void FinalizeOutput(ReadOnlyTargetRules Target, TargetMakefileBuilder MakefileBuilder, DirectoryReference ExeDir)
		{
			base.FinalizeOutput(Target, MakefileBuilder, ExeDir);

			if (Target.bPGOOptimize && Target.PGOProfileDataFiles is { Count: > 0 } profileData)
			{
				Target.PGOProfileDataFiles.ForEach(x => MakefileBuilder.AddInternalDependency(FileItem.GetItemByFileReference(x)));
			}

			if (Target.bPrintToolChainTimingInfo)
			{
				TargetMakefile makefile = MakefileBuilder.Makefile;
				List<IExternalAction> compileActions = [.. makefile.Actions.Where(x => x.ActionType == ActionType.Compile && x.ProducedItems.Any(i => i.HasExtension(".json")))];
				List<FileItem> timingJsonFiles = [.. compileActions.SelectMany(a => a.ProducedItems.Where(i => i.HasExtension(".json")))];

				// Handing generating aggregate timing information if we compiled more than one file.
				if (timingJsonFiles.Count > 0)
				{
					// Generate the file manifest for the aggregator.
					FileReference manifestFile = FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{Target.Name}TimingManifest.csv");
					if (!DirectoryReference.Exists(manifestFile.Directory))
					{
						DirectoryReference.CreateDirectory(manifestFile.Directory);
					}
					File.WriteAllLines(manifestFile.FullName, timingJsonFiles.Select(f => f.FullName[..^".json".Length]));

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

		/// <summary>
		/// Sanitizes a preprocessor definition argument if needed.
		/// </summary>
		/// <param name="Definition">A string in the format "foo=bar" or "foo".</param>
		/// <returns>An escaped string</returns>
		protected virtual string EscapePreprocessorDefinition(string Definition)
		{
			// By default don't modify preprocessor definition, handle in platform overrides.
			return Definition;
		}

		/// <summary>
		/// Checks if compiler version matches the requirements
		/// </summary>
		protected bool CompilerVersionGreaterOrEqual(int major, int minor, int patch) => Info.ClangVersion >= new Version(major, minor, patch);

		/// <summary>
		/// Checks if compiler version matches the requirements
		/// </summary>
		protected bool CompilerVersionLessThan(int major, int minor, int patch) => Info.ClangVersion < new Version(major, minor, patch);

		/// <summary>
		/// Whether the linker supports the upstream distributed ThinLTO interface (--thinlto-distributor), added in LLVM 22.
		/// Platforms whose toolchain versioning diverges from upstream should override.
		/// </summary>
		protected virtual bool bSupportsThinLTODistributor => CompilerVersionGreaterOrEqual(22, 0, 0);

		protected static bool IsPreprocessing(CppCompileEnvironment compileEnvironment) =>
				compileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.Create
			&& compileEnvironment.PreprocessOnly;

		protected bool IsAnalyzing(CppCompileEnvironment compileEnvironment) =>
				StaticAnalyzer == StaticAnalyzer.Default
			&& compileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.Create
			&& !compileEnvironment.DisableStaticAnalysis;

		protected bool ShouldSkipCompile(CppCompileEnvironment compileEnvironment) =>
				StaticAnalyzer is StaticAnalyzer.Default or StaticAnalyzer.ClangTidy
			&& compileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.Create
			&& compileEnvironment.DisableStaticAnalysis;

		protected virtual void GetCppStandardCompileArgument(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// https://clang.llvm.org/cxx_status.html
			switch (CompileEnvironment.CppStandard)
			{
				case CppStandardVersion.Cpp20:
					Arguments.Add("-std=c++20");
					break;
				case CppStandardVersion.Cpp23:
					Arguments.Add("-std=c++23");
					break;
				case CppStandardVersion.Cpp26:
				case CppStandardVersion.Latest:
					Arguments.Add("-std=c++2c");
					break;
				default:
					throw new BuildException($"Unsupported C++ standard type set: {CompileEnvironment.CppStandard}");
			}

			if (CompileEnvironment.EnableCoroutines)
			{
				if (!CompileEnvironment.EnableExceptions)
				{
					Arguments.Add("-Wno-coroutine-missing-unhandled-exception");
				}
			}

			if (CompileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.None)
			{
				// Validate PCH inputs by content if mtime check fails
				Arguments.Add("-Xclang -fno-pch-timestamp"); // This is needed to prevent check on timestamp stored inside pch
				Arguments.Add("-fpch-validate-input-files-content");
			}

			if (CompileEnvironment.EnableAutoRTFMInstrumentation)
			{
				Arguments.Add("-fautortfm");

				if (CompileEnvironment.EnableAutoRTFMVerification)
				{
					Arguments.Add("-fautortfm-verify");
				}
			}

			if (CompileEnvironment.AutoRTFMVerify)
			{
				Arguments.Add("-Xclang -mllvm -Xclang -autortfm-verify");
			}

			if (CompileEnvironment.AutoRTFMClosedStaticLinkage)
			{
				Arguments.Add("-Xclang -mllvm -Xclang -autortfm-closed-static-linkage");
			}

			if (CompileEnvironment.AutoRTFMRedirectionInstrumentation)
			{
				Arguments.Add("-Xclang -mllvm -Xclang -autortfm-enable-redirection-instrumentation");
			}
		}

		protected virtual void GetCStandardCompileArgument(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			switch (CompileEnvironment.CStandard)
			{
				case CStandardVersion.None:
					break;
				case CStandardVersion.C89:
					Arguments.Add("-std=c89");
					break;
				case CStandardVersion.C99:
					Arguments.Add("-std=c99");
					break;
				case CStandardVersion.C11:
					Arguments.Add("-std=c11");
					break;
				case CStandardVersion.C17:
					Arguments.Add("-std=c17");
					break;
				case CStandardVersion.Latest:
					Arguments.Add("-std=c2x");
					break;
				default:
					throw new BuildException($"Unsupported C standard type set: {CompileEnvironment.CStandard}");
			}

			if (CompileEnvironment.EnableAutoRTFMInstrumentation)
			{
				Arguments.Add("-fautortfm");

				if (CompileEnvironment.EnableAutoRTFMVerification)
				{
					Arguments.Add("-fautortfm-verify");
				}
			}
		}

		protected virtual void GetCompileArguments_H(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			GetCompileArguments_CPP(CompileEnvironment, Arguments);
			ClangWarnings.GetHeaderDisabledWarnings(Arguments);
		}

		protected virtual void GetCompileArguments_CPP(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			Arguments.Add("-x c++");
			GetCppStandardCompileArgument(CompileEnvironment, Arguments);
		}

		protected virtual void GetCompileArguments_C(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			Arguments.Add("-x c");
			GetCStandardCompileArgument(CompileEnvironment, Arguments);
		}

		protected virtual void GetCompileArguments_MM(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			Arguments.Add("-x objective-c++");
			GetCppStandardCompileArgument(CompileEnvironment, Arguments);
		}

		protected virtual void GetCompileArguments_M(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			Arguments.Add("-x objective-c");
			GetCStandardCompileArgument(CompileEnvironment, Arguments);
		}

		protected virtual void GetCompileArguments_PCH(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			Arguments.Add("-x c++-header");
			Arguments.Add("-fpch-instantiate-templates");
			GetCppStandardCompileArgument(CompileEnvironment, Arguments);
		}

		// Conditionally enable (default disabled) generation of information about every class with virtual functions for use by the C++ runtime type identification features
		// (`dynamic_cast' and `typeid'). If you don't use those parts of the language, you can save some space by using -fno-rtti.
		// Note that exception handling uses the same information, but it will generate it as needed.
		protected virtual string GetRTTIFlag(CppCompileEnvironment CompileEnvironment)
		{
			return CompileEnvironment.UseRTTI ? "-frtti" : "-fno-rtti";
		}

		protected virtual string GetUserIncludePathArgument(DirectoryReference IncludePath, CppCompileEnvironment CompileEnvironment)
		{
			return $"-I\"{NormalizeCommandLinePath(IncludePath, CompileEnvironment.RootPaths)}\"";
		}

		protected virtual string GetSystemIncludePathArgument(DirectoryReference IncludePath, CppCompileEnvironment CompileEnvironment)
		{
			return $"-isystem\"{NormalizeCommandLinePath(IncludePath, CompileEnvironment.RootPaths)}\"";
		}

		protected virtual DirectoryReference GetResourceDir(CppCompileEnvironment CompileEnvironment)
		{
			return DirectoryReference.Combine(Info.BasePath!, "lib", "clang", Info.ClangVersion.Major.ToString());
		}

		protected virtual void GetCompileArguments_IncludePaths(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
            Arguments.AddRange(CompileEnvironment.UserIncludePaths.Select(includePath => GetUserIncludePathArgument(includePath, CompileEnvironment)));
			Arguments.AddRange(CompileEnvironment.SystemIncludePaths.Select(includePath => GetSystemIncludePathArgument(includePath, CompileEnvironment)));

			if (ShowIncludes)
			{
				Arguments.Add("-H");
			}
		}

		protected virtual string GetPreprocessorDefinitionArgument(string Definition)
		{
			return $"-D\"{EscapePreprocessorDefinition(Definition)}\"";
		}

		protected virtual void GetCompileArguments_PreprocessorDefinitions(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			Arguments.AddRange(CompileEnvironment.Definitions.Select(definition => GetPreprocessorDefinitionArgument(definition)));

			if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create && StaticAnalyzer is StaticAnalyzer.Default or StaticAnalyzer.ClangTidy)
			{
				Arguments.Add(GetPreprocessorDefinitionArgument("__clang_analyzer__"));
			}
		}

		protected virtual string GetForceIncludeFileArgument(FileReference ForceIncludeFile, CppCompileEnvironment CompileEnvironment)
		{
			return $"-include \"{NormalizeCommandLinePath(ForceIncludeFile, CompileEnvironment.RootPaths)}\"";
		}

		protected virtual string GetForceIncludeFileArgument(FileItem ForceIncludeFile, CppCompileEnvironment CompileEnvironment)
		{
			return GetForceIncludeFileArgument(ForceIncludeFile.Location, CompileEnvironment);
		}

		protected virtual string GetIncludePCHFileArgument(FileReference IncludePCHFile, CppCompileEnvironment CompileEnvironment)
		{
			return $"-include-pch \"{NormalizeCommandLinePath(IncludePCHFile, CompileEnvironment.RootPaths)}\"";
		}

		protected virtual string GetIncludePCHFileArgument(FileItem IncludePCHFile, CppCompileEnvironment CompileEnvironment)
		{
			return GetIncludePCHFileArgument(IncludePCHFile.Location, CompileEnvironment);
		}

		protected virtual void GetCompileArguments_ForceInclude(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// Add the precompiled header file's path to the force include path
			// This needs to be before the other force include paths to ensure clang uses it instead of the source header file.
			if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Include)
			{
				Arguments.Add(GetIncludePCHFileArgument(CompileEnvironment.PrecompiledHeaderFile!, CompileEnvironment));
			}
			else if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create && CompileEnvironment.ParentPCHInstance != null)
			{
				Arguments.Add(GetIncludePCHFileArgument(CompileEnvironment.ParentPrecompiledHeaderFile!, CompileEnvironment));
			}

			Arguments.AddRange(CompileEnvironment.ForceIncludeFiles.Select(forceIncludeFile => GetForceIncludeFileArgument(forceIncludeFile, CompileEnvironment)));
		}

		protected virtual string GetSourceFileArgument(FileItem SourceFile, CppCompileEnvironment CompileEnvironment)
		{
			return $"\"{NormalizeCommandLinePath(SourceFile, CompileEnvironment.RootPaths)}\"";
		}

		protected virtual string GetOutputFileArgument(FileItem OutputFile, CppRootPaths RootPaths)
		{
			return $"-o \"{NormalizeCommandLinePath(OutputFile, RootPaths)}\"";
		}

        protected virtual string GetOutputFileArgument(FileItem OutputFile, CppCompileEnvironment CompileEnvironment)
        {
            return GetOutputFileArgument(OutputFile, CompileEnvironment.RootPaths);
        }

        protected virtual string GetDepencenciesListFileArgument(FileItem DependencyListFile, CppCompileEnvironment CompileEnvironment)
		{
			if (IsTidying(CompileEnvironment))
			{
				// clang-tidy strips every argument starting with -M before running the driver, which still translates -Wp,-MD
				return $"\"-Wp,-MD,{NormalizeCommandLinePath(DependencyListFile, CompileEnvironment.RootPaths)}\"";
			}
			return $"-MD -MF\"{NormalizeCommandLinePath(DependencyListFile, CompileEnvironment.RootPaths)}\"";
		}

		protected virtual string GetPreprocessDepencenciesListFileArgument(FileItem DependencyListFile, CppCompileEnvironment CompileEnvironment)
		{
			return $"-M -MF\"{NormalizeCommandLinePath(DependencyListFile, CompileEnvironment.RootPaths)}\"";
		}

		protected virtual string GetResponseFileArgument(FileItem ResponseFile, CppRootPaths RootPaths)
		{
			return $"@\"{NormalizeCommandLinePath(ResponseFile, RootPaths)}\"";
		}

		/// <summary>
		/// Common compile arguments that control which warnings are enabled.
		/// https://clang.llvm.org/docs/DiagnosticsReference.html
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompileArguments_WarningsAndErrors(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			Arguments.Add("-Wall");                                     // https://clang.llvm.org/docs/DiagnosticsReference.html#wall
			Arguments.Add("-Werror");                                   // https://clang.llvm.org/docs/UsersManual.html#cmdoption-werror
			Arguments.Add("-ftabstop=4");                               // Clang defaults to -ftabstop=8 which can cause misleading indentation warnings if tabs and spaces are mixed

			VersionNumber clangVersionNumber = new(Info.ClangVersion.Major, Info.ClangVersion.Minor, Info.ClangVersion.Build);
			ClangWarnings.GetWarnings(CompileEnvironment, clangVersionNumber, Arguments, Info.CompilerBuildId != null);

			// always use absolute paths for errors, this can help IDEs go to the error properly
			Arguments.Add("-fdiagnostics-absolute-paths");  // https://clang.llvm.org/docs/ClangCommandLineReference.html#cmdoption-clang-fdiagnostics-absolute-paths

			// https://clang.llvm.org/docs/ClangCommandLineReference.html#cmdoption-cla-fcolor-diagnostics
			if (Log.ColorConsoleOutput)
			{
				Arguments.Add("-fdiagnostics-color");
			}

			// https://clang.llvm.org/docs/ClangCommandLineReference.html#cmdoption-clang-fdiagnostics-format
			if (OperatingSystem.IsWindows())
			{
				Arguments.Add("-fdiagnostics-format=msvc");
			}

			// Set the output directory for crashes
			// https://clang.llvm.org/docs/ClangCommandLineReference.html#cmdoption-clang-fcrash-diagnostics-dir
			DirectoryReference? crashDiagnosticDirectory = DirectoryReference.FromString(CompileEnvironment.CrashDiagnosticDirectory);
			if (crashDiagnosticDirectory != null)
			{
				if (DirectoryReference.Exists(crashDiagnosticDirectory))
				{
					Arguments.Add($"-fcrash-diagnostics-dir=\"{NormalizeCommandLinePath(crashDiagnosticDirectory, CompileEnvironment.RootPaths)}\"");
				}
				else
				{
					Log.TraceWarningOnce("CrashDiagnosticDirectory has been specified but directory \"{CrashDiagnosticDirectory}\" does not exist. Compiler argument \"-fcrash-diagnostics-dir\" has been discarded.", crashDiagnosticDirectory);
				}
			}
		}

		/// <summary>
		/// Compile arguments for FP semantics
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompileArguments_FPSemantics(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			switch (CompileEnvironment.FPSemantics)
			{
				case FPSemanticsMode.Default: // Default to precise FP semantics.
				case FPSemanticsMode.Precise:
					// Clang defaults to -ffp-contract=on, which allows fusing multiplications and additions into FMAs.
					Arguments.Add("-ffp-contract=off");
					break;
				case FPSemanticsMode.Imprecise:
					Arguments.Add("-ffast-math");
					Arguments.Add("-fhonor-infinities");
					if (Info.ClangVersion.Major >= 19)
					{
						Arguments.Add("-fhonor-nans");
					}
					Arguments.Add("-fno-reciprocal-math");
					break;
				default:
					throw new BuildException($"Unsupported FP semantics: {CompileEnvironment.FPSemantics}");
			}
		}

		/// <summary>
		/// Compile arguments for optimization settings, such as profile guided optimization and link time optimization
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompileArguments_Optimizations(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			bool ltoEnabled = Options.HasFlag(ClangToolChainOptions.EnableLinkTimeOptimization);
			bool spgoEnabled = Options.HasFlag(ClangToolChainOptions.SampleBasedPGO);

			// Link Time Optimization (LTO)
			if (ltoEnabled)
			{
				Arguments.Add(Options.HasFlag(ClangToolChainOptions.EnableThinLTO) ? "-flto=thin" : "-flto");

				if (CompileEnvironment.DevirtualizeFunctionCalls)
				{
					Arguments.Add("-fwhole-program-vtables");
					Arguments.Add("-fforce-emit-vtables");
					// do not add -fstrict-vtable-pointers here as it is known to cause various issues
				}
			}

			// Profile Guided Optimization (PGO)
			if (CompileEnvironment.PGOOptimize)
			{
				if (spgoEnabled)
				{
					Arguments.Add($"-fprofile-sample-use=\"{NormalizeCommandLinePath(CompileEnvironment.PGOProfileFile, CompileEnvironment.RootPaths)}\"");
				}
				else
				{
					Arguments.Add($"-fprofile-use=\"{NormalizeCommandLinePath(CompileEnvironment.PGOProfileFile, CompileEnvironment.RootPaths)}\"");
				}
			}
			else if (CompileEnvironment.PGOProfile)
			{
				if (spgoEnabled)
				{
					Arguments.Add("-gdwarf");
					Arguments.Add("-gsplit-dwarf");
					Arguments.Add("-gline-tables-only");
					Arguments.Add("-fdebug-info-for-profiling");
					Arguments.Add("-funique-internal-linkage-names");
				}
				else
				{
					Arguments.Add("-fprofile-generate");
				}
			}

			if (!CompileEnvironment.UseInlining)
			{
				Arguments.Add("-fno-inline-functions");
			}

			// We have 'this' vs nullptr comparisons that get optimized away for newer versions of Clang, which is undesirable until we refactor these checks.
			Arguments.Add("-fno-delete-null-pointer-checks");
		}

		/// <summary>
		/// Compile arguments for architecture specific settings
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompileArguments_Architecture(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// architecture (all but None are AVX)
			if (CompileEnvironment.Architecture == UnrealArch.X64 && CompileEnvironment.MinCpuArchX64 != MinimumCpuArchitectureX64.None)
			{
				// The binary created will be targeting AVX instructions. Machines without AVX support will crash on any AVX instructions if they run this compilation unit.
				MinimumCpuArchitectureX64 minCpuArchX64 = CompileEnvironment.MinCpuArchX64;
				VersionNumber clangVersion = new(Info.ClangVersion.Major, Info.ClangVersion.Minor, Info.ClangVersion.Build);
				// Downgrade AVX if unsupported by Clang version
				if (clangVersion < new VersionNumber(20, 1) && minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_2)
				{
					minCpuArchX64 = MinimumCpuArchitectureX64.AVX10_1;
				}
				if (clangVersion < new VersionNumber(18, 1) && minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_1)
				{
					minCpuArchX64 = MinimumCpuArchitectureX64.AVX512;
				}

				// AVX available implies sse4 and sse2 available.
				// Inform Unreal code that we have sse2, sse4, and AVX, both available to compile and available to run
				// By setting the ALWAYS_HAS defines, we we direct Unreal code to skip cpuid checks to verify that the running hardware supports sse/avx.
				Arguments.Add("-DPLATFORM_ENABLE_VECTORINTRINSICS=1");

				if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX)
				{
					// Apparently MSVC enables (a subset?) of BMI (bit manipulation instructions) when /arch:AVX is set. Some code relies on this, so mirror it by enabling BMI1
					Arguments.Add("-mavx");
					Arguments.Add("-mbmi");
					// Inform Unreal code that we have sse2, sse4, and AVX, both available to compile and available to run
					Arguments.Add("-DPLATFORM_MAYBE_HAS_AVX=1");
					// By setting the ALWAYS_HAS defines, we we direct Unreal code to skip cpuid checks to verify that the running hardware supports sse/avx.
					Arguments.Add("-DPLATFORM_ALWAYS_HAS_AVX=1");
				}

				if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX2)
				{
					Arguments.Add("-mavx2");
					Arguments.Add("-mfma"); // Matching MSVC which includes FMA with /arch:AVX2
					Arguments.Add("-DPLATFORM_ALWAYS_HAS_AVX_2=1");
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

					Arguments.Add("-DPLATFORM_ALWAYS_HAS_AVX_512=1");
				}

				if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_1)
				{
					Arguments.Add("-DPLATFORM_ALWAYS_HAS_AVX_10_1=1");
					Arguments.Add("-mavx10.1");
				}

				if (minCpuArchX64 >= MinimumCpuArchitectureX64.AVX10_2)
				{
					Arguments.Add("-DPLATFORM_ALWAYS_HAS_AVX_10_2=1");
					Arguments.Add("-mavx10.2");
				}
			}

			// Compile with support for APX on X64 architectures
			if (CompileEnvironment.Architecture == UnrealArch.X64 && CompileEnvironment.MinCpuArchAPX)
			{
				Arguments.Add("-mapxf");
			}

			// Treat chars as signed on arm64
			if (CompileEnvironment.Architecture == UnrealArch.Arm64)
			{
				Arguments.Add("-fsigned-char");

				// For the Graviton targets, desired optional features are enabled by default,
				// with the exception of crypto, which may be disabled by default due to export
				// restrictions.
				switch (CompileEnvironment.MinArm64CpuTarget)
				{
					case Arm64TargetCpuType.Graviton2:
						Arguments.Add("-march=armv8.2-a+fp16+rcpc+dotprod+crypto");
						Arguments.Add("-mtune=neoverse-n1");
						break;

					case Arm64TargetCpuType.GravitonSVE:
						Arguments.Add("-mcpu=neoverse-512tvb+crypto");
						break;

					case Arm64TargetCpuType.Graviton3:
						Arguments.Add("-mcpu=neoverse-512tvb+bf16+rng+crypto");
						Arguments.Add("-mtune=neoverse-v1");
						break;

					case Arm64TargetCpuType.Graviton4:
						Arguments.Add("-mcpu=neoverse-v2+crypto");
						break;
				}
			}
		}

		/// <summary>
		/// Compile arguments for debug settings
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompileArguments_Debugging(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// Optionally enable exception handling (off by default since it generates extra code needed to propagate exceptions)
			if (CompileEnvironment.EnableExceptions)
			{
				Arguments.Add("-fexceptions");
				Arguments.Add("-DPLATFORM_EXCEPTIONS_DISABLED=0");
			}
			else
			{
				Arguments.Add("-fno-exceptions");
				Arguments.Add("-DPLATFORM_EXCEPTIONS_DISABLED=1");
			}

			if (OptimizeForDebugging)
			{
				Arguments.Add("-fextend-lifetimes");
			}

			if (CompileEnvironment.CreateDebugInfo)
			{
				if (CompileEnvironment.DebugNoInlineLineTables)
				{
					Arguments.Add("-gno-inline-line-tables");
				}

				if (CompileEnvironment.DebugSimpleTemplateNames)
				{
					Arguments.Add("-gsimple-template-names");
				}
			}
		}

		/// <summary>
		/// Compile arguments for sanitizers
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompilerArguments_Sanitizers(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// ASan
			if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer))
			{
				Arguments.Add("-fsanitize=address");
				Arguments.Add("-fsanitize-recover=address");
			}

			// TSan
			if (Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer))
			{
				Arguments.Add("-fsanitize=thread");
			}

			// UBSan
			if (Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer))
			{
				Arguments.Add("-fsanitize=undefined");
			}

			// MSan
			if (Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer))
			{
				Arguments.Add("-fsanitize=memory");
			}

			// AutoRTFMSan
			if (Options.HasFlag(ClangToolChainOptions.EnableAutoRTFMSanitizer) &&
				CompileEnvironment.UseAutoRTFMCompiler)
			{
				Arguments.Add("-fsanitize=autortfm");
			}

			// LibFuzzer
			if (Options.HasFlag(ClangToolChainOptions.EnableLibFuzzer))
			{
				Arguments.Add("-fsanitize=fuzzer");
			}
		}

		/// <summary>
		/// Additional compile arguments.
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompileArguments_AdditionalArgs(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (!String.IsNullOrWhiteSpace(CompileEnvironment.AdditionalArguments))
			{
				Arguments.Add(CompileEnvironment.AdditionalArguments);
			}
		}

		/// <summary>
		/// Compile arguments for running clang-analyze.
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompileArguments_Analyze(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			Arguments.Add("-Wno-unused-command-line-argument");

			// Enable the static analyzer with default checks.
			Arguments.Add("--analyze");

			// Write out a pretty web page with navigation to understand how the analysis was derived if HTML is enabled.
#pragma warning disable CA1308 // Normalize strings to uppercase - Clang arg may be case-sensitive
			Arguments.Add($"-Xclang -analyzer-output={StaticAnalyzerOutputType.ToString().ToLowerInvariant()}");
#pragma warning restore CA1308

			// Needed for some of the C++ checkers.
			Arguments.Add("-Xclang -analyzer-config -Xclang aggressive-binary-operation-simplification=true");

			// If writing to HTML, use the source filename as a basis for the report filename.
			Arguments.Add("-Xclang -analyzer-config -Xclang stable-report-filename=true");
			Arguments.Add("-Xclang -analyzer-config -Xclang report-in-main-source-file=true");
			Arguments.Add("-Xclang -analyzer-config -Xclang path-diagnostics-alternate=true");

			// Run shallow analyze if requested.
			if (StaticAnalyzerMode == StaticAnalyzerMode.Shallow)
			{
				Arguments.Add("-Xclang -analyzer-config -Xclang mode=shallow");
			}

			if (CompileEnvironment.StaticAnalyzerCheckers.Count > 0)
			{
				// Disable all default checks
				Arguments.Add("--analyzer-no-default-checks");

				// Only enable specific checkers.
				foreach (string checker in CompileEnvironment.StaticAnalyzerCheckers.Where(Info.ValidAnalyzerCheckers.Contains))
				{
					Arguments.Add($"-Xclang -analyzer-checker -Xclang {checker}");
				}
			}
			else
			{
				// Disable default checks.
				foreach (string checker in CompileEnvironment.StaticAnalyzerDisabledCheckers.Where(Info.ValidAnalyzerCheckers.Contains))
				{
					Arguments.Add($"-Xclang -analyzer-disable-checker -Xclang {checker}");
				}
				// Enable additional non-default checks.
				foreach (string checker in CompileEnvironment.StaticAnalyzerAdditionalCheckers.Where(Info.ValidAnalyzerCheckers.Contains))
				{
					Arguments.Add($"-Xclang -analyzer-checker -Xclang {checker}");
				}
			}
		}

		/// <summary>
		/// Common compile arguments for all files in a module.
		/// Override and call base.GetCompileArguments_Global() in derived classes.
		/// </summary>
		///
		/// <param name="CompileEnvironment"></param>
		/// <param name="Arguments"></param>
		protected virtual void GetCompileArguments_Global(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// build up the commandline common to C and C++
			Arguments.Add("-c");
			Arguments.Add("-pipe");

			if (CompileEnvironment.Architecture.bIsX64)
			{
				// UE5 minspec is 4.2
				Arguments.Add("-msse4.2");
			}

			// Add include paths to the argument list.
			GetCompileArguments_IncludePaths(CompileEnvironment, Arguments);

			// Add preprocessor definitions to the argument list.
			GetCompileArguments_PreprocessorDefinitions(CompileEnvironment, Arguments);

			// Add warning and error flags to the argument list.
			GetCompileArguments_WarningsAndErrors(CompileEnvironment, Arguments);

			// Add FP semantics flags to the argument list.
			GetCompileArguments_FPSemantics(CompileEnvironment, Arguments);

			// Add optimization flags to the argument list.
			GetCompileArguments_Optimizations(CompileEnvironment, Arguments);

			// Add architecture flags to the argument list.
			GetCompileArguments_Architecture(CompileEnvironment, Arguments);

			// Add debugging flags to the argument list.
			GetCompileArguments_Debugging(CompileEnvironment, Arguments);

			// Add sanitizer flags to the argument list.
			GetCompilerArguments_Sanitizers(CompileEnvironment, Arguments);

			// Add analysis flags to the argument list.
			if (IsAnalyzing(CompileEnvironment))
			{
				GetCompileArguments_Analyze(CompileEnvironment, Arguments);
			}
			else if (IsTidying(CompileEnvironment))
			{
				GetCompileArguments_Tidy(CompileEnvironment, Arguments);
			}
		}

		protected virtual string GetFileNameFromExtension(string AbsolutePath, string Extension)
		{
			return Path.GetFileName(AbsolutePath) + Extension;
		}

		/// <summary>
		/// Compile arguments for specific files in a module. Also updates Action and CPPOutput results.
		/// </summary>
		/// <param name="CompileEnvironment"></param>
		/// <param name="SourceFile"></param>
		/// <param name="OutputDir"></param>
		/// <param name="Arguments"></param>
		/// <param name="CompileAction"></param>
		/// <param name="CompileResult"></param>
		/// <returns>Path to the target file (such as .o)</returns>
		protected virtual FileItem GetCompileArguments_FileType(CppCompileEnvironment CompileEnvironment, FileItem SourceFile, DirectoryReference OutputDir, List<string> Arguments, Action CompileAction, CPPOutput CompileResult)
		{
			// Add the additional response files
			foreach (FileItem additionalResponseFile in CompileEnvironment.AdditionalResponseFiles)
			{
				Arguments.Add(GetResponseFileArgument(additionalResponseFile, CompileEnvironment.RootPaths));
			}

			// Add force include paths to the argument list.
			GetCompileArguments_ForceInclude(CompileEnvironment, Arguments);

			// Add the C++ source file and its included files to the prerequisite item list.
			CompileAction.PrerequisiteItems.UnionWith(CompileEnvironment.ForceIncludeFiles);
			CompileAction.PrerequisiteItems.UnionWith(CompileEnvironment.AdditionalPrerequisites);
			CompileAction.PrerequisiteItems.Add(SourceFile);

			if (CompileEnvironment.FileInlineSourceMap.TryGetValue(SourceFile, out HashSet<FileItem>? inlinedFiles))
			{
				CompileAction.PrerequisiteItems.UnionWith(inlinedFiles);
			}

			string extension = Path.GetExtension(SourceFile.AbsolutePath).ToUpperInvariant();
			if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create)
			{
				GetCompileArguments_PCH(CompileEnvironment, Arguments);
			}
			else if (extension == ".C")
			{
				// Compile the file as C code.
				GetCompileArguments_C(CompileEnvironment, Arguments);
			}
			else if (extension == ".MM")
			{
				// Compile the file as Objective-C++ code.
				GetCompileArguments_MM(CompileEnvironment, Arguments);
			}
			else if (extension == ".M")
			{
				// Compile the file as Objective-C code.
				GetCompileArguments_M(CompileEnvironment, Arguments);
			}
			else if (extension == ".H")
			{
				// Compile the file as C++ code with some additional arguments
				GetCompileArguments_H(CompileEnvironment, Arguments);
			}
			else
			{
				// Compile the file as C++ code.
				GetCompileArguments_CPP(CompileEnvironment, Arguments);
			}

			if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Include)
			{
				CompileAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(CompileEnvironment.PrecompiledHeaderIncludeFilename!));

				PrecompiledHeaderInstance? pchInstance = CompileEnvironment.PCHInstance;
				while (pchInstance != null)
				{
					CompileAction.PrerequisiteItems.Add(pchInstance.Output.GetPrecompiledHeaderFile(CompileEnvironment.Architecture)!);
					CompileAction.PrerequisiteItems.Add(pchInstance.HeaderFile!);
					pchInstance = pchInstance.ParentPCHInstance;
				}
			}

			string fileName = SourceFile.Name;
			if (CompileEnvironment.CollidingNames != null && CompileEnvironment.CollidingNames.Contains(SourceFile))
			{
				string hashString = ContentHash.MD5(SourceFile.AbsolutePath[Unreal.RootDirectory.FullName.Length..]).GetHashCode().ToString("X4");
				fileName = Path.GetFileNameWithoutExtension(fileName) + "_" + hashString + Path.GetExtension(fileName);
			}

			FileItem outputFile;
			if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create)
			{
				outputFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, GetFileNameFromExtension(fileName, ".gch")));
				CompileResult.PrecompiledHeaderFile = outputFile;

				PrecompiledHeaderInstance? parentPCHInstance = CompileEnvironment.ParentPCHInstance;
				while (parentPCHInstance != null)
				{
					CompileAction.PrerequisiteItems.Add(parentPCHInstance.Output.GetPrecompiledHeaderFile(CompileEnvironment.Architecture)!);
					CompileAction.PrerequisiteItems.Add(parentPCHInstance.HeaderFile!);
					parentPCHInstance = parentPCHInstance.ParentPCHInstance;
				}
			}
			else if (IsPreprocessing(CompileEnvironment))
			{
				outputFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, GetFileNameFromExtension(fileName, ".i")));
				CompileResult.ObjectFiles.Add(outputFile);

				// Clang does EITHER pre-process or object file.
				Arguments.Add("-E"); // Only run the preprocessor
				Arguments.Add("-fuse-line-directives"); // Use #line in preprocessed output
			}
			else if (IsAnalyzing(CompileEnvironment) || IsTidying(CompileEnvironment))
			{
				// Clang analysis does not actually create an object, use the dependency list as the response filename
				outputFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, GetFileNameFromExtension(fileName, ".d")));
				CompileResult.ObjectFiles.Add(outputFile);
			}
			else
			{
				string objectFileExtension = (CompileEnvironment.AdditionalArguments?.Contains("-emit-llvm", StringComparison.Ordinal) ?? false) ? ".bc" : ".o";
				outputFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, GetFileNameFromExtension(fileName, objectFileExtension)));
				CompileResult.ObjectFiles.Add(outputFile);
			}

			// Add profdata as a prerequisite for pgo optimize
			if (CompileEnvironment.PGOOptimize)
			{
				CompileAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(CompileEnvironment.PGOProfileFile));
			}

			// FPassPlugin
			foreach (string fPassPlugin in CompileEnvironment.FPassPlugins)
			{
			FileReference? fPassPluginFile = FileReference.FromString(fPassPlugin);
			if (fPassPluginFile != null && FileReference.Exists(fPassPluginFile))
			{
				Arguments.Add($"-fpass-plugin=\"{NormalizeCommandLinePath(fPassPluginFile, CompileEnvironment.RootPaths)}\"");
				CompileAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(fPassPluginFile));
			}
			}

			// Add the output file to the produced item list.
			CompileAction.ProducedItems.Add(outputFile);

			// clang-tidy takes the source file ahead of the compiler arguments
			bool isTidying = IsTidying(CompileEnvironment);
			if (!isTidying)
			{
				// Add the source file path to the command-line.
				Arguments.Add(GetSourceFileArgument(SourceFile, CompileEnvironment));
			}

			// Generate the included header dependency list
			{
				FileItem dependencyListFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, GetFileNameFromExtension(fileName, ".d")));
				Arguments.Add(GetDepencenciesListFileArgument(dependencyListFile, CompileEnvironment));
				CompileAction.DependencyListFile = dependencyListFile;
				CompileAction.ProducedItems.Add(dependencyListFile);
			}

			if (!IsAnalyzing(CompileEnvironment) && !isTidying)
			{
				// Generate the timing info
				if (CompileEnvironment.PrintTimingInfo)
				{
					FileItem traceFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, GetFileNameFromExtension(fileName, ".json")));
					Arguments.Add("-ftime-trace");
					CompileAction.ProducedItems.Add(traceFile);
				}

				// Add the parameters needed to compile the output file to the command-line.
				Arguments.Add(GetOutputFileArgument(outputFile, CompileEnvironment));
			}

			// Add additional arguments to the argument list, must be the final arguments added
			GetCompileArguments_AdditionalArgs(CompileEnvironment, Arguments);

			return outputFile;
		}

		protected virtual List<string> ExpandResponseFileContents(List<string> ResponseFileContents)
		{
			// This code is optimized for the scenario where ResponseFile has no variables to expand
			List<string> newList = ResponseFileContents;
			for (int i = 0; i != newList.Count; ++i)
			{
				string line = ResponseFileContents[i];
				string newLine = Utils.ExpandVariables(line);
				if (newLine == line)
				{
					continue;
				}

				lock (ResponseFileContents)
				{
					if (newList == ResponseFileContents)
					{
						newList = [.. ResponseFileContents];
					}
				}
				newList[i] = newLine;
			}
			return newList;
		}

		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			List<string> arguments = [];
			GetCompileArguments_Global(new CppCompileEnvironment(CompileEnvironment), arguments);
			return arguments;
		}

		public override IEnumerable<string> GetCPPCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			List<string> arguments = [];
			GetCompileArguments_CPP(CompileEnvironment, arguments);
			return arguments;
		}

		public override IEnumerable<string> GetCCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			List<string> arguments = [];
			GetCompileArguments_C(CompileEnvironment, arguments);
			return arguments;
		}

		public override CppCompileEnvironment CreateSharedResponseFile(CppCompileEnvironment CompileEnvironment, FileReference OutResponseFile, IActionGraphBuilder Graph)
		{
			CppCompileEnvironment newCompileEnvironment = new(CompileEnvironment);
			List<string> arguments = [];

			GetCompileArguments_Global(CompileEnvironment, arguments);
			GetCompileArguments_AutoRTFM(CompileEnvironment, arguments);

			// Stash shared include paths for validation purposes
			newCompileEnvironment.SharedUserIncludePaths = [.. newCompileEnvironment.UserIncludePaths];
			newCompileEnvironment.SharedSystemIncludePaths = [.. newCompileEnvironment.SystemIncludePaths];

			newCompileEnvironment.UserIncludePaths.Clear();
			newCompileEnvironment.SystemIncludePaths.Clear();

			arguments = ExpandResponseFileContents(arguments);

			FileItem fileItem = FileItem.GetItemByFileReference(OutResponseFile);
			Graph.CreateIntermediateTextFile(fileItem, arguments);

			newCompileEnvironment.AdditionalPrerequisites.Add(fileItem);
			newCompileEnvironment.AdditionalResponseFiles.Add(fileItem);
			newCompileEnvironment.HasSharedResponseFile = true;

			return newCompileEnvironment;
		}

		public override void CreateSpecificFileAction(CppCompileEnvironment CompileEnvironment, DirectoryReference SourceDir, DirectoryReference OutputDir, IActionGraphBuilder Graph)
		{
			// This is not supported for now.. If someone wants it we can implement it
			if (CompileEnvironment.Architectures.bIsMultiArch)
			{
				return;
			}

			List<string> globalArguments = [];
			if (!CompileEnvironment.HasSharedResponseFile)
			{
				GetCompileArguments_Global(CompileEnvironment, globalArguments);
			}

			string dummyName = "SingleFile.cpp";
			FileItem dummyFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, dummyName));
			CPPOutput result = new();
			ClangSpecificFileActionGraphBuilder graphBuilder = new(Logger);
			Action action = CompileCPPFile(CompileEnvironment, dummyFile, OutputDir, "<Unknown>", graphBuilder, globalArguments, result);
			action.PrerequisiteItems.RemoveWhere(file => file.Name.Contains(dummyName, StringComparison.Ordinal));
			action.bCanExecuteRemotely = !(IsTidying(CompileEnvironment) && StaticAnalyzerClangTidyFix);
			action.bCanExecuteRemotelyWithSNDBS = action.bCanExecuteRemotely && !CompileEnvironment.BuildLocallyWithSNDBS;
			action.Weight = CompileActionWeight;

			Graph.AddAction(new ClangSpecificFileAction(SourceDir, OutputDir, action));
		}

		/// <summary>
		/// Adds the AutoRTFM arguments, which are the same for every file compiled with the environment. They go in the
		/// shared response file when there is one, rather than being repeated in every action's response file.
		/// </summary>
		void GetCompileArguments_AutoRTFM(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (!compileEnvironment.UseAutoRTFMCompiler)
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

		protected virtual Action CompileCPPFile(CppCompileEnvironment CompileEnvironment, FileItem SourceFile, DirectoryReference OutputDir, string ModuleName, IActionGraphBuilder Graph, IReadOnlyCollection<string> GlobalArguments, CPPOutput Result)
		{
			Action compileAction = Graph.CreateAction(ActionType.Compile);
			compileAction.RootPaths = CompileEnvironment.RootPaths;

			compileAction.Weight = CompileActionWeight;

			// copy the global arguments into the file arguments, so GetCompileArguments_FileType can remove entries if needed (special case but can be important)
			List<string> fileArguments = [.. GlobalArguments];

			// Track the compiler executable itself as a prerequisite of the compile action when its version string can't be relied on to change across rebuilds.
			if (TrackCompilerAsPrerequisite(CompileEnvironment))
			{
				compileAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(Info.Clang));
			}

			// AutoRTFM also depends on external mapping files, which requires a full rebuild when changed.
			if (CompileEnvironment.UseAutoRTFMCompiler)
			{
				foreach (FileItem file in CompileEnvironment.AutoRTFMExternalMappingFiles)
				{
					compileAction.PrerequisiteItems.Add(file);
				}

				if (CompileEnvironment.AutoRTFMModuleDefaultsFile != null)
				{
					compileAction.PrerequisiteItems.Add(CompileEnvironment.AutoRTFMModuleDefaultsFile);
				}
			}

			// The shared response file carries the AutoRTFM arguments when there is one
			if (!CompileEnvironment.HasSharedResponseFile)
			{
				GetCompileArguments_AutoRTFM(CompileEnvironment, fileArguments);
			}

			// Add C or C++ specific compiler arguments and get the target file so we can get the correct output path.
			FileItem targetFile = GetCompileArguments_FileType(CompileEnvironment, SourceFile, OutputDir, fileArguments, compileAction, Result);

			// Creates the path to the response file using the name of the output file and creates its contents.
			FileReference responseFileName = GetResponseFileName(targetFile);
			List<string> responseFileContents = ExpandResponseFileContents(fileArguments);

			if (OperatingSystem.IsWindows())
			{
				// Enables Clang Cmd Line Work Around
				// Clang reads the response file and computes the total cmd line length.
				// Depending on the length it will then use either cmd line or response file mode.
				// Clang currently underestimates the total size of the cmd line, which can trigger the following clang error in cmd line mode:
				// >>>> xxx-clang.exe': The filename or extension is too long.  (0xCE)
				// Clang processes and modifies the response file contents and this makes the final cmd line size hard for us to predict.
				// To be conservative we add a dummy define to inflate the response file size and force clang to use the response file mode when we are close to the limit.
				int cmdLineLength = Info.Clang.ToString().Length;
				foreach (string line in responseFileContents)
				{
					cmdLineLength += 1 + line.Length;
				}

				bool isInDangerZone = cmdLineLength >= ClangCmdlineDangerZone && cmdLineLength <= ClangCmdLineMaxSize;
				if (isInDangerZone)
				{
					responseFileContents.Add(ClangDummyDefine);
				}
			}

			// Adds the response file to the compiler input.
			compileAction.ResponseFileContents = [.. responseFileContents];
			FileItem compilerResponseFileItem = Graph.CreateIntermediateTextFile(responseFileName, compileAction.ResponseFileContents);
			string commandArguments = GetResponseFileArgument(compilerResponseFileItem, CompileEnvironment.RootPaths);

			bool isTidying = IsTidying(CompileEnvironment);
			if (isTidying)
			{
				List<string> tidyArguments = [];
				GetClangTidyArguments(CompileEnvironment, SourceFile, tidyArguments);
				tidyArguments.Add("--");
				tidyArguments.Add(commandArguments);
				commandArguments = String.Join(' ', tidyArguments);

				if (CompileEnvironment.StaticAnalyzerClangTidyConfigFile != null)
				{
					compileAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(CompileEnvironment.StaticAnalyzerClangTidyConfigFile));
				}
			}

			if (MergeModules && !isTidying && CompileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.Create)
			{
				commandArguments += $" {MergeModulesAdditionalOptions}";
				FileItem symFile = FileItem.GetItemByFileReference(FileReference.Combine(OutputDir, Path.GetFileName(SourceFile.AbsolutePath) + ".exi"));
				compileAction.ProducedItems.Add(symFile);
			}

			compileAction.CommandArguments = commandArguments;
			compileAction.PrerequisiteItems.Add(compilerResponseFileItem);

			compileAction.WorkingDirectory = Unreal.EngineSourceDirectory;
			compileAction.CommandPath = isTidying ? Info.ClangTidy : Info.Clang;
			compileAction.CommandVersion = Info.CompilerBuildId != null ? $"{Info.ClangVersionString} {Info.CompilerBuildId}" : Info.ClangVersionString;
			if (AllowUbaCompression)
			{
				compileAction.CommandVersion = $"{compileAction.CommandVersion} Compressed";
			}
			compileAction.CommandDescription = IsPreprocessing(CompileEnvironment) ? "Preprocess" : IsAnalyzing(CompileEnvironment) || isTidying ? "Analyze" : "Compile";
			UnrealArchitectureConfig archConfig = UnrealArchitectureConfig.ForPlatform(CompileEnvironment.Platform);
			if (archConfig.Mode != UnrealArchitectureMode.SingleArchitecture)
			{
				string readableArch = archConfig.ConvertToReadableArchitecture(CompileEnvironment.Architecture);
				compileAction.CommandDescription += $" [{readableArch}]";
			}
			compileAction.StatusDescription = Path.GetFileName(SourceFile.AbsolutePath);
			compileAction.bIsClangCompiler = true;

			// Don't farm out creation of pre-compiled headers as it is the critical path task.
			if (CompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Create)
			{
				compileAction.bCanExecuteRemotely = CompileEnvironment.AllowRemotelyCompiledPCHs;
			}
			else
			{
				// Don't farm out preprocess actions since they are more or less only IO
				compileAction.bCanExecuteRemotely = !CompileEnvironment.PreprocessOnly;
			}

			compileAction.ArtifactMode = ArtifactMode.Enabled;
			compileAction.CacheBucket = GetCacheBucket(TargetRules, CompileEnvironment);

			if (CompileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.None)
			{
				compileAction.ArtifactMode |= ArtifactMode.AbsolutePath; // Unfortunately we require matching absolute paths for pch to be cached
			}

			if (isTidying)
			{
				// clang-tidy writes the dependency file even when the action fails, which would leave the failed action up to date
				compileAction.bDeleteProducedItemsOnError = true;

				// --fix rewrites the source files, which a cache hit or a remote helper would not do to the local files
				if (StaticAnalyzerClangTidyFix)
				{
					compileAction.bCanExecuteRemotely = false;
					compileAction.ArtifactMode = ArtifactMode.None;

					// clang-tidy reports fixes it cannot write but still exits with 0
					compileAction.FailureOutputPattern = "^error: unable to overwrite file ";
				}
			}

			if ((IsAnalyzing(CompileEnvironment) || isTidying) && CompileEnvironment.WarningsAsErrors)
			{
				compileAction.bForceWarningsAsError = true;
				compileAction.bDeleteProducedItemsOnError = true;
			}

			return compileAction;
		}

		protected override CPPOutput CompileCPPFiles(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, string ModuleName, IActionGraphBuilder Graph)
		{
			if (ShouldSkipCompile(CompileEnvironment))
			{
				return new CPPOutput();
			}

			List<string> globalArguments = [];

			if (!CompileEnvironment.HasSharedResponseFile)
			{
				GetCompileArguments_Global(CompileEnvironment, globalArguments);
			}

			// Create a compile action for each source file.
			CPPOutput result = new();
			foreach (FileItem sourceFile in InputFiles)
			{
				CompileCPPFile(CompileEnvironment, sourceFile, OutputDir, ModuleName, Graph, globalArguments, result);
			}

			return result;
		}

		/// <summary>
		/// Used by other tools to get the extra arguments to run vanilla clang for a particular platform.
		/// </summary>
		/// <param name="ExtraArguments">List of extra arguments to add to.</param>
		public virtual void AddExtraToolArguments(IList<string> ExtraArguments)
		{
		}
	}
}
