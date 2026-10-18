// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class LinuxToolChain : ClangToolChain
	{
		protected class LinuxToolChainInfo : ClangToolChainInfo
		{
			// cache the location of NDK tools
			public bool bIsCrossCompiling { get; init; }
			public DirectoryReference? BaseLinuxPath { get; init; }
			public DirectoryReference? MultiArchRoot { get; init; }

			public FileReference Objcopy { get; init; }
			public FileReference DumpSyms { get; init; }
			public FileReference BreakpadEncoder { get; init; }

			public LinuxToolChainInfo(DirectoryReference? baseLinuxPath, DirectoryReference? multiArchRoot, FileReference clang, FileReference archiver, FileReference objcopy, ILogger logger)
				: base(baseLinuxPath, clang, archiver, logger)
			{
				BaseLinuxPath = baseLinuxPath;
				MultiArchRoot = multiArchRoot;
				Objcopy = objcopy;
				// these are supplied by the engine and do not change depending on the circumstances
				string hostToolSuffix = OperatingSystem.IsMacOS() ? "_mac" : BuildHostPlatform.Current.BinarySuffix;
				DumpSyms = FileReference.Combine(Unreal.EngineDirectory, "Binaries", "Linux", $"dump_syms{hostToolSuffix}");
				BreakpadEncoder = FileReference.Combine(Unreal.EngineDirectory, "Binaries", "Linux", $"BreakpadSymbolEncoder{hostToolSuffix}");
			}
		}

		/** Flavor of the current build (will map to target triplet)*/
		UnrealArch _architecture;

		/** Pass --gdb-index option to linker to generate .gdb_index section. */
		protected bool bGdbIndexSection = true;

		/** Allows you to override the maximum binary size allowed to be passed to objcopy.exe when cross building on Windows. */
		/** Max value is 2GB, due to bat file limitation */
		protected ulong MaxBinarySizeOverrideForObjcopy = 0;

		/** Platform SDK to use */
		protected LinuxPlatformSDK PlatformSDK;

		protected LinuxToolChainInfo LinuxInfo => (Info as LinuxToolChainInfo)!;

		public LinuxToolChain(UnrealArch inArchitecture, LinuxPlatformSDK inSDK, ClangToolChainOptions inOptions, ILogger inLogger)
			: base(inOptions, inLogger)
		{
			_architecture = inArchitecture;
			PlatformSDK = inSDK;

			// prevent unknown clangs since the build is likely to fail on too old or too new compilers
			if ((CompilerVersionLessThan(20, 0, 0) || CompilerVersionGreaterOrEqual(21, 0, 0)) && !Options.HasFlag(ClangToolChainOptions.UseAutoRTFMCompiler))
			{
				throw new BuildLogEventException("This version of the Unreal Engine can only be compiled with clang 20.x. clang {Version} may not build it - please use a different version.", Info.ClangVersion);
			}
		}

		/// <inheritdoc/>
		public override void GetVersionInfo(List<string> Lines)
		{
			base.GetVersionInfo(Lines);
			Lines.Add($"Using {(LinuxInfo.BaseLinuxPath == null ? "system toolchain" : $"toolchain located at '{LinuxInfo.BaseLinuxPath}'")}");
			Lines.Add($"Using {(ShouldUseLibcxx() ? "bundled libc++" : "compiler default (most likely libstdc++)")} standard C++ library.");
			if (TargetRules != null)
			{
				if (TargetRules.Architecture == UnrealArch.X64 && TargetRules.MinCpuArchX64 > MinimumCpuArchitectureX64.None)
				{
					Lines.Add($"Targeted minimum X64 CPU architecture: {TargetRules.MinCpuArchX64}");
				}
				else if (TargetRules.Architecture == UnrealArch.Arm64 && TargetRules.MinArm64CpuTarget > Arm64TargetCpuType.Default)
				{
					Lines.Add($"Targeted minimum ARM64 CPU architecture: {TargetRules.MinArm64CpuTarget}");
				}
				if (TargetRules.bCodeCoverage)
				{
					Lines.Add("Using --coverage build flag");
				}
				if (TargetRules.bEnablePIE)
				{
					Lines.Add("Using position independent executables (PIE)");
				}
				if (TargetRules.bEnableStackProtection)
				{
					Lines.Add("Using stack protection");
				}
			}
			if (Options.HasFlag(ClangToolChainOptions.CompressDebugFile))
			{
				Lines.Add("Compressing debug files");
			}
		}

		protected override ClangToolChainInfo GetToolChainInfo()
		{
			DirectoryReference? multiArchRoot = PlatformSDK.GetSDKLocation();
			DirectoryReference? baseLinuxPath = PlatformSDK.GetBaseLinuxPathForArchitecture(_architecture);

			bool bForceUseSystemCompiler = PlatformSDK.ForceUseSystemCompiler();

			if (bForceUseSystemCompiler)
			{
				// use native linux toolchain
				FileReference? clangPath = FileReference.FromString(LinuxCommon.WhichClang(Logger));
				FileReference? llvmArPath = FileReference.FromString(LinuxCommon.Which("llvm-ar", Logger));
				FileReference? objcopyPath = FileReference.FromString(LinuxCommon.Which("llvm-objcopy", Logger));

				if (clangPath == null)
				{
					throw new BuildException("Unable to find system clang; cannot instantiate Linux toolchain");
				}
				else if (llvmArPath == null)
				{
					throw new BuildException("Unable to find system llvm-ar; cannot instantiate Linux toolchain");
				}
				else if (objcopyPath == null)
				{
					throw new BuildException("Unable to find system llvm-objcopy; cannot instantiate Linux toolchain");
				}

				bIsCrossCompiling = false;

				return new LinuxToolChainInfo(null, null, clangPath, llvmArPath, objcopyPath, Logger);
			}
			else
			{
				if (baseLinuxPath == null)
				{
					throw new BuildException("LINUX_MULTIARCH_ROOT environment variable is not set; cannot instantiate Linux toolchain");
				}
				if (multiArchRoot == null)
				{
					multiArchRoot = baseLinuxPath;
					Logger.LogInformation("Using LINUX_ROOT (deprecated, consider LINUX_MULTIARCH_ROOT)");
				}

				// set up the path to our toolchain
				FileReference clangPath = FileReference.Combine(baseLinuxPath, "bin", $"clang++{BuildHostPlatform.Current.BinarySuffix}");
				FileReference llvmArPath = FileReference.Combine(baseLinuxPath, "bin", $"llvm-ar{BuildHostPlatform.Current.BinarySuffix}");
				FileReference objcopyPath = FileReference.Combine(baseLinuxPath, "bin", $"llvm-objcopy{BuildHostPlatform.Current.BinarySuffix}");

				// if we have RTFMCompiler enabled switch the compiler but leave the sysroot to use our toolchain
				// this *shouldnt* cause issues as these compiler should ideally be the same version
				DirectoryReference? epicClangVersionDir = null;
				if (Options.HasFlag(ClangToolChainOptions.UseAutoRTFMCompiler))
				{
					// Use the same clang version as the regular non-instrumented compiler.
					LinuxToolChainInfo regularClang = new(baseLinuxPath, multiArchRoot, clangPath, llvmArPath, objcopyPath, Logger);
					string majorVersion = regularClang.ClangVersion.Major.ToString();
					// EpicClang lays its host binaries out under <version>/bin/<hostArch>,
					// where hostArch is the running host's architecture ("x64" / "arm64").
					string hostArch = UnrealArch.Host.Value.bIsX64 ? "x64" : "arm64";
					DirectoryReference epicClangRoot = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), "EpicClang", majorVersion);
					epicClangVersionDir = epicClangRoot;
					DirectoryReference epicClangDir = DirectoryReference.Combine(epicClangRoot, "bin", hostArch);
					if (!DirectoryReference.Exists(epicClangDir))
					{
						// Fall back to the x64 host binaries (which any host can execute)
						// when the running host's native binaries are not deployed.
						epicClangDir = DirectoryReference.Combine(epicClangRoot, "bin", "x64");
					}

					// set up the path to our toolchain
					if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
					{
						clangPath = FileReference.Combine(epicClangDir, $"EpicClang++{BuildHostPlatform.Current.BinarySuffix}");
					}
					else
					{
						// We use EpicClang-cl when the host is Windows just to keep the number of compilers deployed to a minimum.
						clangPath = FileReference.Combine(epicClangDir, $"EpicClang-cl{BuildHostPlatform.Current.BinarySuffix}");
					}
				}

				if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
				{
					Environment.SetEnvironmentVariable("LC_ALL", "C");
				}

				bIsCrossCompiling = true;

				LinuxToolChainInfo toolChainInfo = new(baseLinuxPath, multiArchRoot, clangPath, llvmArPath, objcopyPath, Logger);
				if (epicClangVersionDir != null)
				{
					toolChainInfo.CompilerBuildId = EpicClangVersion.TryReadBuildId(epicClangVersionDir, toolChainInfo.ClangVersion.ToString(), "EpicClang", Logger);
				}
				return toolChainInfo;
			}
		}

		protected virtual bool CrossCompiling()
		{
			return bIsCrossCompiling;
		}

		protected internal virtual string GetDumpEncodeDebugCommand(LinkEnvironment LinkEnvironment, FileItem OutputFile, Action action)
		{
			bool bUseCmdExe = BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64;
			string dumpCommand = bUseCmdExe ? "\"{0}\" \"{1}\" \"{2}\" 2>NUL" : "\"{0}\" -c -o \"{2}\" \"{1}\"";

			string NormalizeFileRef(FileSystemReference file)
			{
				string normalized = NormalizeCommandLinePath(file, LinkEnvironment.RootPaths);
				return bUseCmdExe ? normalized.Replace('/', '\\') : normalized;
			}

			string NormalizeFile(FileItem file) => NormalizeFileRef(file.Location);

			string DeleteCommand(FileItem file)
			{
				string fileName = NormalizeFile(file);
				return bUseCmdExe ? $"if exist \"{fileName}\" del /F \"{fileName}\"" : $"rm \"{fileName}\"";
			}

			FileItem encodedBinarySymbolsFile = FileItem.GetItemByPath(Path.Combine(LinkEnvironment.OutputDirectory!.FullName, OutputFile.Location.GetFileNameWithoutExtension() + ".sym"));
			FileItem symbolsFile = FileItem.GetItemByPath(Path.Combine(LinkEnvironment.IntermediateDirectory!.FullName, OutputFile.Location.GetFileName() + ".psym"));
			FileItem strippedFile = FileItem.GetItemByPath(Path.Combine(LinkEnvironment.IntermediateDirectory.FullName, OutputFile.Location.GetFileName() + "_nodebug"));
			FileItem debugFile = FileItem.GetItemByPath(Path.Combine(LinkEnvironment.OutputDirectory.FullName, OutputFile.Location.GetFileNameWithoutExtension() + ".debug"));

			bool preservePsym = Options.HasFlag(ClangToolChainOptions.PreservePSYM);
			if (preservePsym)
			{
				symbolsFile = FileItem.GetItemByPath(Path.Combine(LinkEnvironment.OutputDirectory.FullName, OutputFile.Location.GetFileNameWithoutExtension() + ".psym"));
			}

			StringWriter Out = new()
			{
				NewLine = bUseCmdExe ? "\r\n" : "\n"
			};

			if (!Options.HasFlag(ClangToolChainOptions.DisableDumpSyms) || Options.HasFlag(ClangToolChainOptions.PreservePSYM))
			{
				// dump_syms
				Out.WriteLine(dumpCommand,
					NormalizeFileRef(LinuxInfo.DumpSyms),
					NormalizeFile(OutputFile),
					NormalizeFile(symbolsFile)
				);

				// encode breakpad symbols
				Out.WriteLine($"\"{NormalizeFileRef(LinuxInfo.BreakpadEncoder)}\" \"{NormalizeFile(symbolsFile)}\" \"{NormalizeFile(encodedBinarySymbolsFile)}\"");

				if (preservePsym)
				{
					action.ProducedItems.Add(symbolsFile);
				}
				else
				{
					Out.WriteLine(DeleteCommand(symbolsFile));
				}
			}
			else
			{
				// we have to create dummy files to prevent packaging errors
				Out.WriteLine($"echo DummySyms> \"{NormalizeFile(encodedBinarySymbolsFile)}\"");
			}

			action.ProducedItems.Add(encodedBinarySymbolsFile);

			if (LinkEnvironment.bCreateDebugInfo && !Options.HasFlag(ClangToolChainOptions.DisableStripSymbols))
			{
				if (MaxBinarySizeOverrideForObjcopy > 0 && bUseCmdExe)
				{
					Out.WriteLine($"for /F \"tokens=*\" %%F in (\"{NormalizeFile(OutputFile)}\") DO set size=%%~zF");

					Out.WriteLine($"if %size% LSS {MaxBinarySizeOverrideForObjcopy} (");
				}

				// objcopy stripped file
				Out.WriteLine($"\"{NormalizeFileRef(LinuxInfo.Objcopy)}\" --strip-all \"{NormalizeFile(OutputFile)}\" \"{NormalizeFile(strippedFile)}\"");

				// objcopy debug file
				Out.WriteLine($"\"{NormalizeFileRef(LinuxInfo.Objcopy)}\" --only-keep-debug \"{NormalizeFile(OutputFile)}\" \"{NormalizeFile(debugFile)}\"");

				// objcopy link debug file to final so
				Out.WriteLine($"\"{NormalizeFileRef(LinuxInfo.Objcopy)}\" --add-gnu-debuglink=\"{NormalizeFile(debugFile)}\" \"{NormalizeFile(strippedFile)}\" \"{NormalizeFile(OutputFile)}\"");

				Out.WriteLine(DeleteCommand(strippedFile));

				if (bUseCmdExe)
				{
					if (MaxBinarySizeOverrideForObjcopy > 0)
					{
						// If we have an override size, then we need to create a dummy file if that size is exceeded
						Out.WriteLine(") ELSE (");
						Out.WriteLine($"echo DummyDebug > \"{NormalizeFile(debugFile)}\"");
						Out.WriteLine(")");
					}
				}
				else
				{
					// Change the debug file to normal permissions. It was taking on the +x rights from the output file
					Out.WriteLine($"chmod 644 \"{NormalizeFile(debugFile)}\"");
				}
			}
			else
			{
				// If we have disabled objcopy then we need to create a dummy debug file
				Out.WriteLine($"echo DummyDebug > \"{NormalizeFile(debugFile)}\"");
			}

			action.ProducedItems.Add(debugFile);

			return Out.ToString();
		}

		private static bool ShouldUseLibcxx()
		{
			// set UE_LINUX_USE_LIBCXX to either 0 or 1. If unset, defaults to 1.
			string? useLibcxxEnvVarOverride = Environment.GetEnvironmentVariable("UE_LINUX_USE_LIBCXX");
			if (String.IsNullOrEmpty(useLibcxxEnvVarOverride) || useLibcxxEnvVarOverride == "1")
			{
				return true;
			}
			return false;
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_WarningsAndErrors(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompileArguments_WarningsAndErrors(CompileEnvironment, Arguments);

			Arguments.Add("-Wno-undefined-bool-conversion"); // hides checking if 'this' pointer is null
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Optimizations(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompileArguments_Optimizations(CompileEnvironment, Arguments);

			if (CompileEnvironment.bCodeCoverage)
			{
				Arguments.Add("-O0");
				if (ShouldUseLibcxx())
				{
					Arguments.Add("--coverage"); // gcov
				}
				else
				{
					Arguments.Add("-fprofile-instr-generate -fcoverage-mapping"); // llvm-cov
				}
			}
			else if (!CompileEnvironment.bOptimizeCode) // optimization level
			{
				Arguments.Add("-O0");
			}
			else
			{
				// Don't over optimise if using Address/MemorySanitizer or you'll get false positive errors due to erroneous optimisation of necessary Address/MemorySanitizer instrumentation.
				if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer) || Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer))
				{
					Arguments.Add("-O1 -g");

					// This enables __asan_default_options() in UnixCommonStartup.h which disables the leak detector
					Arguments.Add("-DDISABLE_ASAN_LEAK_DETECTOR=1");
				}
				else if (Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer))
				{
					Arguments.Add("-O1 -g");
				}
				else
				{
					if (CompileEnvironment.OptimizationLevel == OptimizationMode.Size)
					{
						Arguments.Add("-Oz");
					}
					else if (CompileEnvironment.OptimizationLevel == OptimizationMode.SizeAndSpeed)
					{
						Arguments.Add("-Os");
					}
					else
					{
						if (CompileEnvironment.bPGOOptimize || CompileEnvironment.bPGOProfile)
						{
							// -Os tends to be both faster and smaller than -O3 when PGO is enabled
							Arguments.Add("-Os");
						}
						else
						{
							Arguments.Add("-O3");
						}
					}
				}
			}

			bool bRetainFramePointers = CompileEnvironment.bRetainFramePointers
				|| Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer) || Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer) || Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer)
				|| CompileEnvironment.Configuration == CppConfiguration.Debug;

			if (CompileEnvironment.Configuration == CppConfiguration.Shipping)
			{

				if (!bRetainFramePointers)
				{
					Arguments.Add("-fomit-frame-pointer");
				}
			}
			// switches to help debugging
			else if (CompileEnvironment.Configuration == CppConfiguration.Debug)
			{
				Arguments.Add("-fno-inline");                   // disable inlining for better debuggability (e.g. callstacks, "skip file" in gdb)
				Arguments.Add("-fstack-protector");             // detect stack smashing
			}

			if (bRetainFramePointers)
			{
				Arguments.Add("-fno-optimize-sibling-calls");
				Arguments.Add("-fno-omit-frame-pointer");
			}
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Debugging(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompileArguments_Debugging(CompileEnvironment, Arguments);

			// debug info
			// bCreateDebugInfo is normally set for all configurations, including Shipping - this is needed to enable callstack in Shipping builds (proper resolution: UEPLAT-205, separate files with debug info)
			if (CompileEnvironment.bCreateDebugInfo)
			{
				Arguments.Add("-gdwarf-4");

				if (bGdbIndexSection)
				{
					// Generate .debug_pubnames and .debug_pubtypes sections in a format suitable for conversion into a
					// GDB index. This option is only useful with a linker that can produce GDB index version 7.
					Arguments.Add("-ggnu-pubnames");
				}

				if (Options.HasFlag(ClangToolChainOptions.TuneDebugInfoForLLDB))
				{
					Arguments.Add("-glldb");
				}

				if (CompileEnvironment.bDebugLineTablesOnly)
				{
					Arguments.Add("-gline-tables-only");
				}
			}

			if (CompileEnvironment.bHideSymbolsByDefault)
			{
				// With merge modules we use version-script to control visibility instead.
				if (!bMergeModules)
				{
					if (CompileEnvironment.bIsBuildingDLL)
					{
						Arguments.Add("-fvisibility-ms-compat");
					}
					else
					{
						// This is a *fun* one, but if we aren't building a DLL lets just mark
						// all symbols hidden. This avoids us putting symbols into symbol tables
						// when the only symbol that matters for monolithic is main!
						Arguments.Add("-fvisibility=hidden");
					}
				}

				Arguments.Add("-fvisibility-inlines-hidden");
			}
		}

		/// <inheritdoc/>
		protected override void GetCompilerArguments_Sanitizers(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompilerArguments_Sanitizers(CompileEnvironment, Arguments);

			// UBSan
			if (Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer))
			{
				Arguments.Add("-fno-sanitize=vptr");
			}

			// MSan
			if (Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer))
			{
				// Force using the ANSI allocator if MSan is enabled
				// -fsanitize-memory-track-origins adds a 1.5x-2.5x slow down ontop of MSan normal amount of overhead
				// -fsanitize-memory-track-origins=1 is faster but collects only allocation points but not intermediate stores
				Arguments.Add("-fsanitize-memory-track-origins");
			}
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Global(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			// build up the commandline common to C and C++

			// These aren't supported on Linux at this time
			Arguments.Add("-DUSE_EVENT_LOGGING=0");

			// always select the driver g++ in-case we are using a different binary for clang, such as clang/clang-cl
			Arguments.Add("--driver-mode=g++");

			if (Options.HasFlag(ClangToolChainOptions.CompressDebugFile))
			{
				Arguments.Add("-gz=zlib");
			}

			if (ShouldUseLibcxx())
			{
				Arguments.Add("-nostdinc++");
				// LinuxInfo.BaseLinuxPath should only be null in the case that we've been forced to use the system compiler.
				// In that case, project build.cs files should be adjusted to include the relevant directories to the system include paths
				if (!PlatformSDK.ForceUseSystemCompiler() && LinuxInfo.BaseLinuxPath != null)
				{
					Arguments.Add(GetSystemIncludePathArgument(DirectoryReference.Combine(LinuxInfo.BaseLinuxPath, "include"), CompileEnvironment));
					Arguments.Add(GetSystemIncludePathArgument(DirectoryReference.Combine(LinuxInfo.BaseLinuxPath, "include", "c++", "v1"), CompileEnvironment));
				}
			}

			Arguments.Add("-fbinutils-version=2.36");

			if (CompileEnvironment.Architecture == UnrealArch.Arm64)
			{
				Arguments.Add("-funwind-tables");               // generate unwind tables as they are needed for backtrace (on x86(64) they are generated implicitly)
			}

			Arguments.Add("-fno-math-errno");               // do not assume that math ops have side effects

			Arguments.Add(GetRTTIFlag(CompileEnvironment)); // flag for run-time type info

			if (CompileEnvironment.Architecture == UnrealArch.X64)
			{
				Arguments.Add("-mssse3"); // enable ssse3 by default for x86. This is default on for MSVC so lets reflect that here
			}

			//Arguments.Add("-DOPERATOR_NEW_INLINE=FORCENOINLINE");

			if (CompileEnvironment.bIsBuildingDLL)
			{
				Arguments.Add("-fPIC");
				// Use local-dynamic TLS model. This generates less efficient runtime code for __thread variables, but avoids problems of running into
				// glibc/ld.so limit (DTV_SURPLUS) for number of dlopen()'ed DSOs with static TLS (see e.g. https://www.cygwin.com/ml/libc-help/2013-11/msg00033.html)
				Arguments.Add("-ftls-model=local-dynamic");
			}
			else
			{
				Arguments.Add("-ffunction-sections");
				Arguments.Add("-fdata-sections");
			}

			// only suppress if happen to be using a system compiler and we have not explicitly requested pie
			if (!CompileEnvironment.bIsBuildingDLL)
			{
				if (CompileEnvironment.bUsePIE)
				{
					Arguments.Add("-fPIE");
				}
				else
				{
					// Compiling with -fno-PIE will cause functions implemented
					// in shared libraries to be declared as dso_local, which
					// results in function addresses in the main executable
					// resolving to PLT stubs instead of the address of the true
					// function. This breaks function pointer equality.
					if (!bMergeModules)
					{
						Arguments.Add("-fno-PIE");
					}
				}
			}

			if (CompileEnvironment.bUseStackProtection)
			{
				Arguments.Add("-fstack-protector");
			}

			if (PlatformSDK.bVerboseCompiler)
			{
				Arguments.Add("-v");                            // for better error diagnosis
			}

			if (CrossCompiling())
			{
				Arguments.Add($"-target {CompileEnvironment.Architecture.LinuxName}");        // Set target triple
				Arguments.Add($"--sysroot=\"{NormalizeCommandLinePath(LinuxInfo.BaseLinuxPath!, CompileEnvironment.RootPaths)}\"");

				if (Options.HasFlag(ClangToolChainOptions.UseAutoRTFMCompiler))
				{
					Arguments.Add($"-resource-dir=\"{NormalizeCommandLinePath(GetResourceDir(CompileEnvironment), CompileEnvironment.RootPaths)}\"");
				}
			}

			base.GetCompileArguments_Global(CompileEnvironment, Arguments);
		}

		/// <inheritdoc/>
		protected override string EscapePreprocessorDefinition(string Definition)
		{
			string[] splitData = Definition.Split('=');
			string? key = splitData.ElementAtOrDefault(0);
			string? value = splitData.ElementAtOrDefault(1);

			if (String.IsNullOrEmpty(key))
			{
				return "";
			}
			if (!String.IsNullOrEmpty(value))
			{
				if (!value.StartsWith('\"') && (value.Contains(' ', StringComparison.Ordinal) || value.Contains('$', StringComparison.Ordinal)))
				{
					value = value.Trim('\"');       // trim any leading or trailing quotes
					value = "\"" + value + "\"";    // ensure wrap string with double quotes
				}

				// replace double quotes to escaped double quotes if exists
				value = value.Replace("\"", "\\\"", StringComparison.Ordinal);
			}

			return value == null
				? $"{key}"
				: $"{key}={value}";
		}

		public override void PrepareRuntimeDependencies(List<RuntimeDependency> RuntimeDependencies, Dictionary<FileReference, FileReference> TargetFileToSourceFile, DirectoryReference ExeDir)
		{
			// If ASan is enabled we need to copy the companion helper libraries from the MSVC tools bin folder to the
			// target executable folder.
			if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableLibFuzzer))
			{
				bool bInternalBuild = false;
				if (BuildVersion.TryRead(BuildVersion.GetDefaultFileName(), out BuildVersion? version))
				{
					bInternalBuild = !version.IsLicenseeVersion;
				}

				if (bInternalBuild)
				{
					string? internalSdkPath = UEBuildPlatform.GetSDK(UnrealTargetPlatform.Linux)!.GetInternalSDKPath();
					if (internalSdkPath != null)
					{
						DirectoryReference internalSdkPathRef = new(internalSdkPath);

						FileReference symbolizerSourcePath = FileReference.Combine(internalSdkPathRef, "bin/llvm-symbolizer");
						FileReference symbolizerTargetPath = FileReference.Combine(ExeDir, "llvm-symbolizer");

						RuntimeDependencies.Add(new RuntimeDependency(symbolizerTargetPath, StagedFileType.NonUFS));
						TargetFileToSourceFile[symbolizerTargetPath] = symbolizerSourcePath;
					}
				}

				// Stage the sanitizer runtime .so next to the binary for shared-libsan builds.
				if (Options.HasFlag(ClangToolChainOptions.EnableSharedSanitizer) && LinuxInfo.BaseLinuxPath != null)
				{
					string archSubDir = _architecture == UnrealArch.Arm64
						? "linux"
						: "x86_64-unknown-linux-gnu";
					string archSuffix = _architecture == UnrealArch.Arm64
						? "aarch64"
						: "x86_64";

					DirectoryReference runtimeDir = DirectoryReference.Combine(
						LinuxInfo.BaseLinuxPath, "lib", "clang",
						Info.ClangVersion.Major.ToString(), "lib", archSubDir);

					List<string> sanitizerNames = [];
					if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer))
					{
						sanitizerNames.Add("asan");
					}
					if (Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer))
					{
						sanitizerNames.Add("ubsan_standalone");
					}

					foreach (string sanitizer in sanitizerNames)
					{
						// Source may live under either layout; prefer the arch-suffixed name when present.
						FileReference archSuffixedSource = FileReference.Combine(runtimeDir, $"libclang_rt.{sanitizer}-{archSuffix}.so");
						FileReference unsuffixedSource = FileReference.Combine(runtimeDir, $"libclang_rt.{sanitizer}.so");
						FileReference? sourceLib = FileReference.Exists(archSuffixedSource) ? archSuffixedSource
							: FileReference.Exists(unsuffixedSource) ? unsuffixedSource
							: null;

						if (sourceLib != null)
						{
							FileReference targetLib = FileReference.Combine(ExeDir, sourceLib.GetFileName());
							RuntimeDependencies.Add(new RuntimeDependency(targetLib, StagedFileType.NonUFS));
							TargetFileToSourceFile[targetLib] = sourceLib;
						}
						else
						{
							Logger.LogWarning("Sanitizer runtime {Lib1} or {Lib2} not found in {Dir} - deployed binary will fail to load", archSuffixedSource.GetFileName(), unsuffixedSource.GetFileName(), runtimeDir);
						}
					}
				}
			}
		}

		protected override void GetLinkArguments_Optimizations(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.GetLinkArguments_Optimizations(linkEnvironment, arguments);

			if (Options.HasFlag(ClangToolChainOptions.EnableLinkTimeOptimization) && Options.HasFlag(ClangToolChainOptions.EnableThinLTO))
			{
				arguments.Add("-Wl,-mllvm,-enable-ext-tsp-block-placement=1");
			}
		}

		protected override void GetLinkArguments_Sanitizers(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.GetLinkArguments_Sanitizers(linkEnvironment, arguments);

			if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableLibFuzzer))
			{
				arguments.Add("-g");

				if (Options.HasFlag(ClangToolChainOptions.EnableSharedSanitizer))
				{
					arguments.Add("-shared-libsan");

					// LLVM 15 compiler-rt introduced a new bug causing ASan to crash when going over net code
					// https://github.com/llvm/llvm-project/issues/59007
					// adding this fixes it, may be required now?
					arguments.Add("-lresolv");
				}

				if (Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer))
				{
					// -fsanitize-memory-track-origins adds a 1.5x-2.5x slow ontop of MSan normal amount of overhead
					// -fsanitize-memory-track-origins=1 is faster but collects only allocation points but not intermediate stores
					arguments.Add("-fsanitize-memory-track-origins");
				}

				if (CrossCompiling())
				{
					// x64 only replaced the linux folder with arch, while on arm64 its still linux
					if (linkEnvironment.Architecture == UnrealArch.Arm64)
					{
						arguments.Add($"-Wl,-rpath=\"{LinuxInfo.BaseLinuxPath}/lib/clang/{Info.ClangVersion.Major}/lib/linux\"");
					}
					else
					{
						arguments.Add($"-Wl,-rpath=\"{LinuxInfo.BaseLinuxPath}/lib/clang/{Info.ClangVersion.Major}/lib/x86_64-unknown-linux-gnu\"");
					}
				}
			}
		}

		protected override void GetLinkArguments_Global(LinkEnvironment LinkEnvironment, List<string> Arguments)
		{
			base.GetLinkArguments_Global(LinkEnvironment, Arguments);

			// always select the driver g++ in-case we are using a different binary for clang, such as clang/clang-cl
			Arguments.Add("--driver-mode=g++");
			Arguments.Add((BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64) ? "-fuse-ld=lld.exe" : "-fuse-ld=lld");

			if (Options.HasFlag(ClangToolChainOptions.CompressDebugFile))
			{
				Arguments.Add("-gz=zlib");
			}

			// debugging symbols
			// Applying to all configurations @FIXME: temporary hack for FN to enable callstack in Shipping builds (proper resolution: UEPLAT-205)
			Arguments.Add("-rdynamic");   // needed for backtrace_symbols()...

			if (LinkEnvironment.bIsBuildingDLL)
			{
				Arguments.Add("-shared");
			}
			else
			{
				// ignore unresolved symbols in shared libs
				Arguments.Add("-Wl,--unresolved-symbols=ignore-in-shared-libs");
			}

			if (LinkEnvironment.bCreateDebugInfo && bGdbIndexSection)
			{
				// Generate .gdb_index section. On my machine, this cuts symbol loading time (breaking at main) from 45
				// seconds to 17 seconds (with gdb v8.3.1).
				Arguments.Add("-Wl,--gdb-index");
			}

			if (LinkEnvironment.bCodeCoverage)
			{
				// Unreal Separates the linking phase and the compilation phase.
				// We pass to clang the flag `--coverage` during the compile time
				// And we link the correct compiler-rt library (shipped by UE, and part of the LLVM toolchain)
				// to every binary produced.
				if (ShouldUseLibcxx())
				{
					Arguments.Add("--coverage"); // gcov
				}
				else
				{
					Arguments.Add("-fprofile-instr-generate"); // llvm-cov
				}
			}
			// RPATH for third party libs
			Arguments.Add("-Wl,-rpath=${ORIGIN}");
			Arguments.Add("-Wl,-rpath-link=${ORIGIN}");
			Arguments.Add("-Wl,-rpath=${ORIGIN}/..");   // for modules that are in sub-folders of the main Engine/Binary/Linux folder
			Arguments.Add("-Wl,-rpath=${ORIGIN}/NotForLicensees");   // a common subfolder
			if (LinkEnvironment.Architecture == UnrealArch.X64)
			{
				Arguments.Add("-Wl,-rpath=${ORIGIN}/../../../Engine/Binaries/ThirdParty/Qualcomm/Linux");
			}
			else
			{
				// x86_64 is now using updated ICU that doesn't need extra .so
				Arguments.Add($"-Wl,-rpath=${{ORIGIN}}/../../../Engine/Binaries/ThirdParty/ICU/icu4c-53_1/Unix/{LinkEnvironment.Architecture.LinuxName}");
			}

			// @FIXME: Workaround for generating RPATHs for launching on devices UE-54136
			Arguments.Add("-Wl,-rpath=${ORIGIN}/../../../Engine/Binaries/ThirdParty/PhysX3/Unix/x86_64-unknown-linux-gnu");

			// Some OS ship ld with new ELF dynamic tags, which use DT_RUNPATH vs DT_RPATH. Since DT_RUNPATH do not propagate to dlopen()ed DSOs,
			// this breaks the editor on such systems. See https://kenai.com/projects/maxine/lists/users/archive/2011-01/message/12 for details
			Arguments.Add("-Wl,--disable-new-dtags");

			// This severely improves runtime linker performance. Without using FixDeps the impact on link time is not as big.
			Arguments.Add("-Wl,--as-needed");

			// Additionally speeds up editor startup by 1-2s
			Arguments.Add("-Wl,--hash-style=gnu");

			// This apparently can help LLDB speed up symbol lookups
			Arguments.Add("-Wl,--build-id");
			if (!LinkEnvironment.bIsBuildingDLL)
			{
				Arguments.Add("-Wl,--gc-sections");

				if (LinkEnvironment.bUsePIE)
				{
					Arguments.Add("-pie");
				}
				else
				{
					Arguments.Add("-Wl,-no-pie");
				}
			}

			if (CrossCompiling())
			{
				Arguments.Add($"-target {LinkEnvironment.Architecture.LinuxName}");        // Set target triple
				DirectoryReference sysRootPath = LinuxInfo.BaseLinuxPath!;
				Arguments.Add($"--sysroot=\"{NormalizeCommandLinePath(sysRootPath, LinkEnvironment.RootPaths)}\"");

				if (Options.HasFlag(ClangToolChainOptions.UseAutoRTFMCompiler))
				{
					DirectoryReference resourceDir = DirectoryReference.Combine(sysRootPath, "lib", "clang", Info.ClangVersion.Major.ToString());
					Arguments.Add($"-resource-dir=\"{NormalizeCommandLinePath(resourceDir, LinkEnvironment.RootPaths)}\"");
				}

				// Linking with the toolchain on linux appears to not search usr/
				if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
				{
					Arguments.Add($"-B\"{NormalizeCommandLinePath(DirectoryReference.Combine(sysRootPath, "usr", "lib"), LinkEnvironment.RootPaths)}\"");
					Arguments.Add($"-B\"{NormalizeCommandLinePath(DirectoryReference.Combine(sysRootPath, "usr", "lib64"), LinkEnvironment.RootPaths)}\"");
					Arguments.Add($"-L\"{NormalizeCommandLinePath(DirectoryReference.Combine(sysRootPath, "usr", "lib"), LinkEnvironment.RootPaths)}\"");
					Arguments.Add($"-L\"{NormalizeCommandLinePath(DirectoryReference.Combine(sysRootPath, "usr", "lib64"), LinkEnvironment.RootPaths)}\"");
				}
			}

			if (TargetRules?.bIdenticalCodeFolding == true)
			{
				Arguments.Add("-Wl,--icf=all");
			}

			if (LinkEnvironment.Configuration == CppConfiguration.Shipping)
			{
				Arguments.Add("-Wl,-O3");
			}
		}

		static string GetArchiveArguments()
		{
			return " rcs";
		}

		// cache the location of NDK tools
		protected bool bIsCrossCompiling;

		/// <summary>
		/// Maps a cross-referenced DLL's real output .so to its import-library stub .so, which dependents link against.
		/// </summary>
		private readonly Dictionary<FileItem, FileItem> _linkToImportStubFileList = [];

		protected override CPPOutput CompileCPPFiles(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, string ModuleName, IActionGraphBuilder Graph)
		{
			if (ShouldSkipCompile(CompileEnvironment))
			{
				return new CPPOutput();
			}

			List<string> globalArguments = [];
			GetCompileArguments_Global(CompileEnvironment, globalArguments);

			//UEBuildPlatform BuildPlatform = UEBuildPlatform.GetBuildPlatform(CompileEnvironment.Platform);

			// Create a compile action for each source file.
			CPPOutput result = new();
			foreach (FileItem sourceFile in InputFiles)
			{
				CompileCPPFile(CompileEnvironment, sourceFile, OutputDir, ModuleName, Graph, globalArguments, result);
			}

			return result;
		}

		public static FileItem GetImportStubOutput(DirectoryReference intermediateDir, FileItem output)
		{
			// Check if output is the exe. If so, format import stub to use lib<output>.so format to ensure correct bindings
			// for dependants upon module load.
			string stubName = output.HasExtension(".so") ? output.Name : GetCrossRefExeStubName(output);
			return FileItem.GetItemByFileReference(FileReference.Combine(intermediateDir, "ImportLib", stubName));
		}
		
		public static string GetCrossRefExeStubName(FileItem output)
		{
			return $"lib{output.Name}.so";
		}
		
		static FileReference GetUbaObjToolHostPath()
		{
			if (OperatingSystem.IsWindows())
			{
				string arch = System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture == System.Runtime.InteropServices.Architecture.Arm64 ? "arm64" : "x64";
				return FileReference.Combine(Unreal.EngineDirectory, "Binaries", "Win64", "UnrealBuildAccelerator", arch, "UbaObjTool.exe");
			}
			if (OperatingSystem.IsMacOS())
			{
				return FileReference.Combine(Unreal.EngineDirectory, "Binaries", "Mac", "UnrealBuildAccelerator", "UbaObjTool");
			}
			string hostDir = System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture == System.Runtime.InteropServices.Architecture.Arm64 ? "LinuxArm64" : "Linux";
			return FileReference.Combine(Unreal.EngineDirectory, "Binaries", hostDir, "UnrealBuildAccelerator", "UbaObjTool");
		}

		/// <summary>
		/// Creates an action to archive all the .o files into single .a file
		/// </summary>
		public FileItem CreateArchiveAndIndex(LinkEnvironment linkEnvironment, IActionGraphBuilder graph)
		{
			// Create an archive action
			Action archiveAction = graph.CreateAction(ActionType.Link);
			archiveAction.WorkingDirectory = Unreal.EngineSourceDirectory;
			archiveAction.CommandPath = Info.Archiver;

			archiveAction.bCanExecuteInUBA = OperatingSystem.IsWindows(); // Linker on native linux uses vfork/exec which is not handled in uba right now

			// this will produce a final library
			archiveAction.bProducesImportLibrary = true;

			// Add the output file as a production of the link action.
			FileItem outputFile = FileItem.GetItemByFileReference(linkEnvironment.OutputFilePath);
			archiveAction.ProducedItems.Add(outputFile);
			archiveAction.CommandDescription = "Archive";
			archiveAction.StatusDescription = Path.GetFileName(outputFile.AbsolutePath);
			archiveAction.CommandArguments += $"{GetArchiveArguments()} \"{outputFile.AbsolutePath}\"";

			// Add the input files to a response file, and pass the response file on the command-line.
			List<string> inputFileNames = [];
			foreach (FileItem inputFile in linkEnvironment.InputFiles)
			{
				string inputAbsolutePath = inputFile.AbsolutePath.Replace("\\", "/", StringComparison.Ordinal);
				inputFileNames.Add($"\"{inputAbsolutePath}\"");
				archiveAction.PrerequisiteItems.Add(inputFile);
			}

			// this won't stomp linker's response (which is not used when compiling static libraries)
			FileReference responsePath = GetResponseFileName(linkEnvironment, outputFile);
			if (!ProjectFileGenerator.bGenerateProjectFiles)
			{
				archiveAction.ResponseFileContents = [.. inputFileNames];
				FileItem responseFileItem = graph.CreateIntermediateTextFile(responsePath, archiveAction.ResponseFileContents);
				archiveAction.PrerequisiteItems.Add(responseFileItem);
			}
			archiveAction.CommandArguments += $" @\"{responsePath.FullName}\"";

			// Add the additional arguments specified by the environment.
			archiveAction.CommandArguments += linkEnvironment.AdditionalArguments;
			archiveAction.CommandArguments = archiveAction.CommandArguments.Replace("\\", "/", StringComparison.Ordinal);

			if (BuildHostPlatform.Current.ShellType == ShellType.Sh)
			{
				archiveAction.CommandArguments += "'";
			}
			else
			{
				archiveAction.CommandArguments += "\"";
			}

			// Only execute linking on the local PC.
			archiveAction.bCanExecuteRemotely = false;

			return outputFile;
		}

		public override FileItem[] LinkImportLibrary(LinkEnvironment LinkEnvironment, IActionGraphBuilder Graph)
		{
			// With -MergeModules the stub is produced by the merge exports pass (UbaObjTool /L, same ImportLib/ path
			// via GetMergedModulesImportLibPath), so skip here to avoid two actions producing the same file.
			if (TargetRules?.bMergeModules == true)
			{
				return [];
			}

			if (LinkEnvironment.bIsBuildingDLL && LinkEnvironment.bIsCrossReferenced)
			{
				// Routed through LinkAllFiles to match the other toolchains, and so the stub is returned as one of
				// the binary's output files. Hot reload renames a module's output files as a matched set; a stub
				// that is not one gets its response file path suffixed but the file itself written un-suffixed.
				return LinkAllFiles(LinkEnvironment, true, Graph);
			}

			return [];
		}

		// Generates a cross-referenced DLL's import-library stub .so from its objects so dependents can link against
		// it directly. Dependents pick it up via LinkToImportStubFileList in LinkFiles().
		private FileItem CreateImportStub(LinkEnvironment linkEnvironment, IActionGraphBuilder graph)
		{
			// LinkFiles() does the same for the main link: the stub runs locally, so a Mac host needs real paths
			// rather than VFS ones. This has to happen before anything normalizes a path against RootPaths.
			if (OperatingSystem.IsMacOS())
			{
				linkEnvironment.RootPaths.bUseVfs = false;
			}

			FileItem realOutputFile = FileItem.GetItemByFileReference(linkEnvironment.OutputFilePath);
			FileItem stubFile = GetImportStubOutput(linkEnvironment.IntermediateDirectory!, realOutputFile);
			DirectoryReference.CreateDirectory(stubFile.Location.Directory);

			Action stubAction = graph.CreateAction(ActionType.Link);
			stubAction.RootPaths = linkEnvironment.RootPaths;
			stubAction.WorkingDirectory = Unreal.EngineSourceDirectory;
			stubAction.CommandPath = GetUbaObjToolHostPath();
			stubAction.CommandDescription = "Stub";
			stubAction.StatusDescription = stubFile.Location.GetFileName();
			stubAction.bCanExecuteRemotely = false;
			stubAction.bProducesImportLibrary = true;
			stubAction.ProducedItems.Add(stubFile);

			List<string> args =
			[
				$"-writeimplib={NormalizeCommandLinePath(stubFile, linkEnvironment.RootPaths)}",
				$"/T:{linkEnvironment.Platform}",
			];
			foreach (FileItem inputFile in linkEnvironment.InputFiles)
			{
				if (!inputFile.HasExtension(".o"))
				{
					continue;
				}
				args.Add(NormalizeCommandLinePath(inputFile, linkEnvironment.RootPaths));
				stubAction.PrerequisiteItems.Add(inputFile);
			}

			FileReference stubRsp = FileReference.Combine(linkEnvironment.IntermediateDirectory!, $"{realOutputFile.Location.GetFileName()}.importstub.rsp");
			stubAction.ResponseFileContents = [.. args];
			FileItem stubRspItem = graph.CreateIntermediateTextFile(stubRsp, stubAction.ResponseFileContents);
			stubAction.PrerequisiteItems.Add(stubRspItem);
			stubAction.CommandArguments = $"@\"{NormalizeCommandLinePath(stubRsp, linkEnvironment.RootPaths)}\"";

			return stubFile;
		}

		public override FileItem LinkFiles(LinkEnvironment LinkEnvironment, bool bBuildImportLibraryOnly, IActionGraphBuilder Graph)
		{
			if (bBuildImportLibraryOnly)
			{
				return CreateImportStub(LinkEnvironment, Graph);
			}

			List<string> rpaths = [];

			if (LinkEnvironment.bIsBuildingLibrary)
			{
				return CreateArchiveAndIndex(LinkEnvironment, Graph);
			}

			if (OperatingSystem.IsMacOS())
			{
				LinkEnvironment.RootPaths.bUseVfs = false;
			}

			// Create an action that invokes the linker.
			Action linkAction = Graph.CreateAction(ActionType.Link);
			linkAction.RootPaths = LinkEnvironment.RootPaths;
			linkAction.WorkingDirectory = Unreal.EngineSourceDirectory;

			List<string> linkArguments = [];

			// Get link arguments.
			GetLinkArguments_Global(LinkEnvironment, linkArguments);

			// Mark DLL links so a dependent whose only dependency here is the import library can conditionally ignore
			// this action being out of date (see IsImportLibraryDependency).
			linkAction.bProducesImportLibrary = LinkEnvironment.bIsBuildingDLL;

			// Add profdata as a prerequisite for pgo optimize
			if (LinkEnvironment.bPGOOptimize)
			{
				linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(LinkEnvironment.PGOProfileFile));
			}

			FileItem realOutputFile = FileItem.GetItemByFileReference(LinkEnvironment.OutputFilePath);
			FileItem outputFile = realOutputFile;

			// Add the output file as a production of the link action.
			linkAction.ProducedItems.Add(outputFile);

			// LTO/PGO can take a lot of time, make it clear for the user
			if (LinkEnvironment.bPGOProfile)
			{
				linkAction.CommandDescription = "Link-PGI";
			}
			else if (LinkEnvironment.bPGOOptimize)
			{
				linkAction.CommandDescription = "Link-PGO";
			}
			else if (LinkEnvironment.bAllowLTCG)
			{
				linkAction.CommandDescription = "Link-LTO";
			}
			else
			{
				linkAction.CommandDescription = "Link";
			}

			if (Options.HasFlag(ClangToolChainOptions.EnableLinkTimeOptimization) && Options.HasFlag(ClangToolChainOptions.EnableThinLTO))
			{
				// Set the weight to number of logical cores as lld can max out the available cores
				linkAction.Weight = SystemUtils.GetLogicalProcessorCount();

				// Disallow remote to prevent this long running action from running on an agent if remote linking is enabled
				linkAction.bCanExecuteRemotely = false;
			}

			// because the logic choosing between lld and ld is somewhat messy atm (lld fails to link .DSO due to bugs), make the name of the linker clear
			linkAction.CommandVersion = Info.CompilerBuildId != null ? $"{Info.ClangVersionString} {Info.CompilerBuildId}" : Info.ClangVersionString;
			linkAction.StatusDescription = outputFile.Location.GetFileName();
			linkAction.CacheBucket = GetCacheBucket(TargetRules, LinkEnvironment);
			linkAction.ArtifactMode = ArtifactMode.Enabled;

			// Add the output file to the command-line.
			linkArguments.Add($"-o \"{NormalizeCommandLinePath(outputFile, LinkEnvironment.RootPaths)}\"");

			// Add the input files to a response file, and pass the response file on the command-line.
			List<string> responseLines = [];
			foreach (FileItem inputFile in LinkEnvironment.InputFiles)
			{
				if (inputFile.HasExtension(".ldscript"))
				{
					responseLines.Add($"--version-script=\"{NormalizeCommandLinePath(inputFile, LinkEnvironment.RootPaths)}\"");
				}
				else
				{
					responseLines.Add($"\"{NormalizeCommandLinePath(inputFile, LinkEnvironment.RootPaths)}\"");
				}
				linkAction.PrerequisiteItems.Add(inputFile);
			}

			if (LinkEnvironment.bIsBuildingDLL)
			{
				responseLines.Add($"-soname=\"{outputFile.Location.GetFileName()}\"");
			}
			else if (LinkEnvironment.bIsCrossReferenced && TargetRules?.bMergeModules == true)
			{
				// Add executable SO name in order for merged modules to bind main exe dependents upon module load. 
				responseLines.Add($"-soname=\"{GetCrossRefExeStubName(outputFile)}\"");
			}

			// Start with the configured LibraryPaths and also add paths to any libraries that
			// we depend on (libraries that we've build ourselves).
			List<DirectoryReference> allLibraryPaths = LinkEnvironment.SystemLibraryPaths;

			IEnumerable<string> additionalLibraries = Enumerable.Concat(LinkEnvironment.SystemLibraries, LinkEnvironment.Libraries.Select(x => x.FullName));
			foreach (string additionalLibrary in additionalLibraries)
			{
				string? pathToLib = Path.GetDirectoryName(additionalLibrary);
				if (!String.IsNullOrEmpty(pathToLib))
				{
					DirectoryReference pathToLibDirectory = new(pathToLib);
					if (!allLibraryPaths.Contains(pathToLibDirectory))
					{
						allLibraryPaths.Add(pathToLibDirectory);
					}
				}

				if ((
						additionalLibrary.Contains("Plugins", StringComparison.Ordinal) ||
						additionalLibrary.Contains("Binaries/", StringComparison.Ordinal) ||
						additionalLibrary.Contains("Binaries\\", StringComparison.Ordinal)
					) &&
					Path.GetDirectoryName(additionalLibrary) != Path.GetDirectoryName(realOutputFile.AbsolutePath))
				{
					string relativePath = new FileReference(additionalLibrary).Directory.MakeRelativeTo(realOutputFile.Location.Directory);

					if (LinkEnvironment.bIsBuildingDLL)
					{
						// Remove the root Unreal.RootDirectory from the RuntimeLibaryPath
						string additionalLibraryRootPath = new FileReference(additionalLibrary).Directory.MakeRelativeTo(Unreal.RootDirectory);

						// Figure out how many dirs we need to go back
						string relativeRootPath = Unreal.RootDirectory.MakeRelativeTo(realOutputFile.Location.Directory);

						// Combine the two together ie. number of ../ + the path after the root
						relativePath = Path.Combine(relativeRootPath, additionalLibraryRootPath);
					}

					// On Windows, MakeRelativeTo can silently fail if the engine and the project are located on different drives
					if (CrossCompiling() && relativePath.StartsWith(Unreal.RootDirectory.FullName, StringComparison.Ordinal))
					{
						// do not replace directly, but take care to avoid potential double slashes or missed slashes
						string pathFromRootDir = relativePath.Replace(Unreal.RootDirectory.FullName, "", StringComparison.Ordinal);
						// Path.Combine doesn't combine these properly
						relativePath = ((pathFromRootDir.StartsWith('\\') || pathFromRootDir.StartsWith('/')) ? "..\\..\\.." : "..\\..\\..\\") + pathFromRootDir;
					}

					if (!rpaths.Contains(relativePath))
					{
						rpaths.Add(relativePath);
						responseLines.Add($"-rpath=\"${{ORIGIN}}/{relativePath.Replace('\\', '/')}\"");
					}
				}
			}

			foreach (string runtimeLibaryPath in LinkEnvironment.RuntimeLibraryPaths)
			{
				string relativePath = runtimeLibaryPath;

				if (!relativePath.StartsWith('$'))
				{
					if (LinkEnvironment.bIsBuildingDLL)
					{
						// Remove the root Unreal.RootDirectory from the RuntimeLibaryPath
						string runtimeLibraryRootPath = new DirectoryReference(runtimeLibaryPath).MakeRelativeTo(Unreal.RootDirectory);

						// Figure out how many dirs we need to go back
						string relativeRootPath = Unreal.RootDirectory.MakeRelativeTo(realOutputFile.Location.Directory);

						// Combine the two together ie. number of ../ + the path after the root
						relativePath = Path.Combine(relativeRootPath, runtimeLibraryRootPath);
					}
					else
					{
						string relativeRootPath = new DirectoryReference(runtimeLibaryPath).MakeRelativeTo(Unreal.RootDirectory);

						// We're assuming that the binary will be placed according to our ProjectName/Binaries/Platform scheme
						relativePath = Path.Combine("..", "..", "..", relativeRootPath);
					}
				}

				// On Windows, MakeRelativeTo can silently fail if the engine and the project are located on different drives
				if (CrossCompiling() && relativePath.StartsWith(Unreal.RootDirectory.FullName, StringComparison.Ordinal))
				{
					// do not replace directly, but take care to avoid potential double slashes or missed slashes
					string pathFromRootDir = relativePath.Replace(Unreal.RootDirectory.FullName, "", StringComparison.Ordinal);
					// Path.Combine doesn't combine these properly
					relativePath = ((pathFromRootDir.StartsWith('\\') || pathFromRootDir.StartsWith('/')) ? "..\\..\\.." : "..\\..\\..\\") + pathFromRootDir;
				}

				if (!rpaths.Contains(relativePath))
				{
					rpaths.Add(relativePath);
					responseLines.Add($"-rpath=\"${{ORIGIN}}/{relativePath.Replace('\\', '/')}\"");
				}
			}

			responseLines.Add($"-rpath-link=\"{(LinkEnvironment.RootPaths.bUseVfs ? NormalizeCommandLinePath(realOutputFile.Directory.Location, LinkEnvironment.RootPaths) :  realOutputFile.Directory.FullName)}\"");

			// Add the library paths to the argument list.
			foreach (DirectoryReference libraryPath in allLibraryPaths)
			{
				responseLines.Add($"-L\"{NormalizeCommandLinePath(libraryPath, LinkEnvironment.RootPaths)}\"");
			}

			// Pre-2.25 ld has symbol resolution problems when .so are mixed with .a in a single --start-group/--end-group
			// when linking with --as-needed.
			// Move external libraries to a separate --start-group/--end-group to fix it (and also make groups smaller and faster to link).
			// See https://github.com/EpicGames/UnrealEngine/pull/2778 and https://github.com/EpicGames/UnrealEngine/pull/2793 for discussion
			List<string> externalLibraries = [];

			// libcrypto.a and libssl.a share one version script per link; only handle the first of them.
			bool bOpenSSLIsolationHandled = false;

			// add libraries in a library group
			responseLines.Add(String.Format("--start-group"));

			foreach (string additionalLibrary in additionalLibraries)
			{
				if (String.IsNullOrEmpty(Path.GetDirectoryName(additionalLibrary)))
				{
					// library was passed just like "jemalloc", turn it into -ljemalloc
					externalLibraries.Add($"-l{additionalLibrary}");
				}
				else if (Path.GetExtension(additionalLibrary) == ".a")
				{
					// static library passed in
					FileReference additionalLibraryReference = new(additionalLibrary);

					// libcrypto/libssl contain number of functions that are being used in different DSOs. FIXME: generalize?
					if (LinkEnvironment.bIsBuildingDLL && (additionalLibraryReference.FullName.Contains("libcrypto", StringComparison.Ordinal) || additionalLibraryReference.FullName.Contains("libssl", StringComparison.Ordinal)))
					{
						responseLines.Add($"--whole-archive \"{NormalizeCommandLinePath(additionalLibraryReference, LinkEnvironment.RootPaths)}\" --no-whole-archive");

						// Version-namespace the bundled OpenSSL so a host process' system libcrypto/libssl can't
						// interpose it (and vice versa). Not --exclude-libs: that would confine an OpenSSL instance (with its state) to each DSO.
						// Skip for MergeModules since it already hides OpenSSL via its own "local: *;" script and this would
						// override that (exact match beats "*"), which is likely not desirable.
						if (!bOpenSSLIsolationHandled && TargetRules?.bMergeModules != true)
						{
							FileReference openSSLVersionScript = FileReference.Combine(additionalLibraryReference.Directory, "UE_OpenSSL.ver");
							if (FileReference.Exists(openSSLVersionScript))
							{
								responseLines.Add("--undefined-version");
								responseLines.Add($"--version-script=\"{NormalizeCommandLinePath(openSSLVersionScript, LinkEnvironment.RootPaths)}\"");
								linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(openSSLVersionScript));
							}
							else
							{
								// Missing .ver means this link keeps unversioned OpenSSL symbols and stays exposed to
								// interposition by a system libcrypto/libssl. Regenerate with GenerateLinuxVersionScript.py.
								Logger.LogWarning("{Output}: no UE_OpenSSL.ver next to {Archive} - linking bundled OpenSSL without symbol isolation. Regenerate with GenerateLinuxVersionScript.py", outputFile.Location.GetFileName(), additionalLibraryReference.FullName);
							}
							bOpenSSLIsolationHandled = true;
						}
					}
					else
					{
						responseLines.Add($"\"{NormalizeCommandLinePath(additionalLibraryReference, LinkEnvironment.RootPaths)}\"");
					}

					linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(additionalLibraryReference));
				}
				else
				{
					// Skip over full-pathed library dependencies when building DLLs to avoid circular
					// dependencies.
					FileItem libraryDependency = FileItem.GetItemByPath(additionalLibrary);

					if (_linkToImportStubFileList.TryGetValue(libraryDependency, out FileItem? stubItem))
					{
						// Link single-pass against the import stub .so by full path (so it wins over the real lib's -L dir).
						// Its DT_SONAME == the real lib's filename, so the dependent's DT_NEEDED still names the real lib.
						responseLines.Add($"\"{NormalizeCommandLinePath(stubItem, LinkEnvironment.RootPaths)}\"");
						linkAction.PrerequisiteItems.Add(stubItem);
						continue;
					}

					string libName = Path.GetFileNameWithoutExtension(additionalLibrary);
					if (libName.StartsWith("lib", StringComparison.Ordinal))
					{
						// Remove lib prefix
						libName = libName[3..];
					}
					else if (libraryDependency.Exists)
					{
						// The library exists, but it is not prefixed with "lib", so force the
						// linker to find it without that prefix by prepending a colon to
						// the file name.
						libName = $":{libraryDependency.Name}";
					}
					string libLinkFlag = $"-l{libName}";

					linkAction.PrerequisiteItems.Add(libraryDependency);
					externalLibraries.Add(libLinkFlag);
				}
			}

			responseLines.Add("--end-group");

			FileReference responseFileName = GetResponseFileName(LinkEnvironment, outputFile);
			linkAction.ResponseFileContents = [.. responseLines];
			FileItem responseFileItem = Graph.CreateIntermediateTextFile(responseFileName, linkAction.ResponseFileContents);

			linkArguments.Add($"-Wl,@\"{NormalizeCommandLinePath(responseFileName, LinkEnvironment.RootPaths)}\"");
			linkAction.PrerequisiteItems.Add(responseFileItem);

			linkArguments.Add("-Wl,--start-group");
			linkArguments.AddRange(externalLibraries);

			// Make unresolved symbols an error unless the module opted out.
			if (!LinkEnvironment.bIgnoreUnresolvedSymbols)
			{
				// Report undefined symbols in the current module, but ignore them in the dependent DSOs.
				linkArguments.Add("-Wl,--unresolved-symbols=ignore-in-shared-libs");
			}
			linkArguments.Add("-Wl,--end-group");

			linkArguments.Add("-lrt"); // needed for clock_gettime()
			linkArguments.Add("-lm"); // math

			if (ShouldUseLibcxx())
			{
				// libc++ and its abi lib
				linkArguments.Add("-nodefaultlibs");
				DirectoryReference libCxxLibDir = DirectoryReference.Combine(LinuxInfo.BaseLinuxPath!, "lib64");
				linkArguments.Add($"\"{NormalizeCommandLinePath(FileReference.Combine(libCxxLibDir, "libc++.a"), LinkEnvironment.RootPaths)}\"");
				linkArguments.Add($"\"{NormalizeCommandLinePath(FileReference.Combine(libCxxLibDir, "libc++abi.a"), LinkEnvironment.RootPaths)}\"");
				linkArguments.Add("-lm");
				linkArguments.Add("-lc");
				linkArguments.Add("-lpthread"); // pthread_mutex_trylock is missing from libc stubs
				linkArguments.Add(LinkEnvironment.bUseStaticCRT ? "-lgcc_eh" : "-lgcc_s"); // -nodefaultlibs bypasses the driver's static-runtime selection.
				linkArguments.Add("-lgcc");
			}

			// these can be helpful for understanding the order of libraries or library search directories
			if (PlatformSDK.bVerboseLinker)
			{
				linkArguments.Add("-Wl,--verbose");
				linkArguments.Add("-Wl,--trace");
				linkArguments.Add("-v");
			}

			// Add the additional arguments specified by the environment.
			linkArguments.Add(LinkEnvironment.AdditionalArguments);
			linkArguments = [.. linkArguments.Select(x => x.Replace("\\\\", "/", StringComparison.Ordinal))];
			linkArguments = [.. linkArguments.Select(x => x.Replace("\\", "/", StringComparison.Ordinal))];

			bool bUseCmdExe = BuildHostPlatform.Current.ShellType == ShellType.Cmd;
			FileReference shellBinary = BuildHostPlatform.Current.Shell;
			string executeSwitch = bUseCmdExe ? " /C" : ""; // avoid -c so scripts don't need +x

			// Linux has issues with scripts and parameter expansion from curely brakets
			if (!bUseCmdExe)
			{
				linkArguments = [.. linkArguments.Select(x => x.Replace("{", "'{", StringComparison.Ordinal))];
				linkArguments = [.. linkArguments.Select(x => x.Replace("}", "}'", StringComparison.Ordinal))];
				linkArguments = [.. linkArguments.Select(x => x.Replace("$'{", "'${", StringComparison.Ordinal))]; // fixing $'{ORIGIN}' to be '${ORIGIN}'
			}

			string linkScriptName = String.Format((bUseCmdExe ? "Link-{0}.bat" : "Link-{0}.sh"), outputFile.Location.GetFileName());
			FileReference linkScriptFullPath = FileReference.Combine(LinkEnvironment.IntermediateDirectory!, linkScriptName);

			linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(linkScriptFullPath));

			{
				FileReference linkResponseFileName = GetResponseFileName(LinkEnvironment, FileItem.GetItemByFileReference(FileReference.Combine(outputFile.Location.Directory, $"{outputFile.Name}.link")));
				linkAction.ResponseFileContents = [.. linkArguments];
				FileItem linkResponseFileItem = Graph.CreateIntermediateTextFile(linkResponseFileName, linkAction.ResponseFileContents);
				linkAction.PrerequisiteItems.Add(linkResponseFileItem);

				StringWriter linkWriter = new();
				if (bUseCmdExe)
				{
					linkWriter.NewLine = "\r\n";
					linkWriter.WriteLine("@echo off");
					linkWriter.WriteLine("rem Automatically generated by UnrealBuildTool");
					linkWriter.WriteLine("rem *DO NOT EDIT*");
					linkWriter.WriteLine();
					linkWriter.WriteLine($"\"{NormalizeCommandLinePath(Info.Clang, LinkEnvironment.RootPaths).Replace('/', '\\')}\" @\"{NormalizeCommandLinePath(linkResponseFileItem, LinkEnvironment.RootPaths).Replace('/', '\\')}\"");
					linkWriter.WriteLine("if %errorlevel% neq 0 exit 1");
					linkWriter.WriteLine(GetDumpEncodeDebugCommand(LinkEnvironment, outputFile, linkAction));
					linkWriter.WriteLine("exit 0");
				}
				else
				{
					linkWriter.NewLine = "\n";
					linkWriter.WriteLine("#!/bin/sh");
					linkWriter.WriteLine("# Automatically generated by UnrealBuildTool");
					linkWriter.WriteLine("# *DO NOT EDIT*");
					linkWriter.WriteLine();
					linkWriter.WriteLine("set -o errexit");
					linkWriter.WriteLine($"\"{NormalizeCommandLinePath(Info.Clang, LinkEnvironment.RootPaths)}\" @\"{NormalizeCommandLinePath(linkResponseFileItem, LinkEnvironment.RootPaths)}\"");
					linkWriter.WriteLine(GetDumpEncodeDebugCommand(LinkEnvironment, outputFile, linkAction));
				}
				Directory.CreateDirectory(Path.GetDirectoryName(linkScriptFullPath.FullName)!);
				Graph.CreateIntermediateTextFile(linkScriptFullPath, linkWriter.ToString());
			}

			linkAction.CommandPath = shellBinary;

			// This must maintain the quotes around the LinkScriptFullPath
			linkAction.CommandArguments = executeSwitch + " \"" + linkScriptFullPath.FullName + "\"";

			// Only execute linking on the local PC.
			linkAction.bCanExecuteRemotely = false;

			return realOutputFile;
		}

		public override void SetupBundleDependencies(ReadOnlyTargetRules Target, IEnumerable<UEBuildBinary> Binaries, string GameName)
		{
			// Populate the lookup table from real output to its import-library stub
			lock (_linkToImportStubFileList)
			{
				foreach (UEBuildBinary binary in Binaries)
				{
					if (binary.bCreateImportLibrarySeparately)
					{
						// Precompiled binaries produce no import-library stub, so dependents link the real .so.
						if (binary.bUsePrecompiled)
						{
							continue;
						}

						FileItem output = FileItem.GetItemByFileReference(binary.OutputFilePath);
						_linkToImportStubFileList.Add(output, GetImportStubOutput(binary.IntermediateDirectory, output));
					}
				}
			}
		}

		public void StripSymbols(FileReference sourceFile, FileReference targetFile, ILogger logger)
		{
			if (sourceFile != targetFile)
			{
				// Strip command only works in place so we need to copy original if target is different
				File.Copy(sourceFile.FullName, targetFile.FullName, true);
			}

			ProcessStartInfo startInfo = new()
			{
				FileName = LinuxInfo.Objcopy.FullName,
				Arguments = "--strip-debug \"" + targetFile.FullName + "\"",
				UseShellExecute = false,
				CreateNoWindow = true
			};
			Utils.RunLocalProcessAndLogOutput(startInfo, logger);
		}

		public override void AddExtraToolArguments(IList<string> ExtraArguments)
		{
			// We explicitly include the clang include directories so tools like IWYU can run outside of the clang directory.
			// More info: https://github.com/include-what-you-use/include-what-you-use#how-to-install
			string? internalSdkPath = UEBuildPlatform.GetSDK(UnrealTargetPlatform.Linux)!.GetInternalSDKPath();
			if (internalSdkPath != null)
			{
				ExtraArguments.Add($"-isystem {System.IO.Path.Combine(internalSdkPath, "lib", "clang", Info.ClangVersion.Major.ToString(), "include").Replace("\\", "/", StringComparison.Ordinal)}");
				ExtraArguments.Add($"-isystem {System.IO.Path.Combine(internalSdkPath, "usr", "include").Replace("\\", "/", StringComparison.Ordinal)}");
			}
		}

		public override string GetExtraLinkFileExtension()
		{
			return "ldscript";
		}

		public override FileReference? GetMergedModulesImportLibPath(DirectoryReference intermediateDirectory, FileReference output)
		{
			return GetImportStubOutput(intermediateDirectory, FileItem.GetItemByFileReference(output)).Location;
		}

		public override IEnumerable<string> GetExtraLinkFileAdditionalSymbols(UEBuildBinaryType binaryType)
		{
			// A merged modules .so file that's dynamically loaded on demand using FUnixPlatformProcess::GetDllHandle
			// checks for the "ThisIsAnUnrealEngineModule" symbol (originally defined in PerModuleInline.inl). This,
			// however, is stripped during dynamically library link due to it being unused. In this case, force
			// add the symbol into the extra exports list.
			if (binaryType == UEBuildBinaryType.DynamicLinkLibrary)
			{
				return ["ThisIsAnUnrealEngineModule"];
			}
			
			// The sanitizer runtime resolves __asan_default_options() by dynamic symbol lookup during its own init.
			// But with a -MergedModules build, the definition for __asan_default_options is moved out into the Engine
			// module. The executable is first in the loader's global scope, so with -shared-libsan a definition exported
			// from the Engine module loses to the runtime's own weak stub. Without forcing it into the exports list, the
			// version script denies it root status and --gc-sections strips it.
			if (binaryType == UEBuildBinaryType.Executable && Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer))
			{
				return ["__asan_default_options*"];
			}

			return base.GetExtraLinkFileAdditionalSymbols(binaryType);
		}
	}
}
