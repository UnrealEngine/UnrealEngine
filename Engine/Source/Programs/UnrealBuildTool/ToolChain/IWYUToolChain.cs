// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class IWYUToolChain : ClangToolChain
	{
		private readonly List<string> _crossCompilingArguments = [];
		private readonly string _iwyuMappingFile;
		private readonly FileItem _iwyuMappingFileItem;
		private readonly UnrealTargetPlatform _targetPlatform;
		private readonly ISPCToolChain _innerToolChain;

		// WhyInclude analyzes every action and writes the .wio IWYUMode reads (and the .d). It lives in Engine/Binaries/<HostPlatform>/WhyInclude;
		// IWYUMode reads the .wio through Engine/Extras/WhyInclude/WhyInclude.Ubt.dll (see Modes/WhyIncludeLibrary.cs).
		private static readonly FileReference s_whyIncludePath = FileReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), "WhyInclude", $"WhyInclude{BuildHostPlatform.Current.BinarySuffix}");
		internal static DirectoryReference WhyIncludeDirectory => s_whyIncludePath.Directory;
		private static readonly FileReference s_whyIncludeLibraryPath = FileReference.Combine(Unreal.EngineDirectory, "Extras", "WhyInclude", WhyIncludeLibrary.FileName);

		/// <summary>
		/// Throws a BuildException unless WhyInclude and WhyInclude.Ubt.dll are both usable, loading the dll
		/// </summary>
		internal static void LoadWhyInclude()
		{
			if (!FileReference.Exists(s_whyIncludePath))
			{
				throw new BuildException($"Can't find WhyInclude at {s_whyIncludePath}");
			}
			if (!WhyIncludeLibrary.TryLoad(s_whyIncludeLibraryPath.FullName))
			{
				throw new BuildException($"Can't use {s_whyIncludeLibraryPath}: {WhyIncludeLibrary.LoadError}");
			}
		}

		// The .wio format version WhyInclude is asked to write (also stated in the target's WhyInclude.json)
		internal const int WioFormatVersion = 5;

		public static void ValidateTarget(TargetRules target)
		{
			target.DebugInfo = DebugInfoMode.None;
			target.bDisableLinking = true;
			target.bUsePCHFiles = false;
			target.bUseSharedPCHs = false;
			target.bUseUnityBuild = false;
			target.bCompileISPC = false;
		}

		public IWYUToolChain(ReadOnlyTargetRules target, ISPCToolChain internalToolChain, ILogger inLogger) : base(ClangToolChainOptions.None, inLogger)
		{
			if (target.Platform == UnrealTargetPlatform.Win64)
			{
				// Win64 compile arguments come from VCToolChain, which needs a Windows host
				if (!OperatingSystem.IsWindows())
				{
					throw new BuildException("IWYU for win64 targets only works on a win64 host");
				}
			}
			else if (target.Platform == UnrealTargetPlatform.Mac || target.Platform == UnrealTargetPlatform.IOS)
			{
				// Apple compile arguments come from MacToolChain/IOSToolChain, which need Xcode and so a Mac host
				if (!OperatingSystem.IsMacOS())
				{
					throw new BuildException($"IWYU for {target.Platform} targets only works on a Mac host");
				}
			}
			else if (target.Platform != UnrealTargetPlatform.Linux)
			{
				throw new BuildException($"IWYU does not support {target.Platform} targets. Supported targets are Win64, Linux, Mac and IOS");
			}

			_targetPlatform = target.Platform;
			_innerToolChain = internalToolChain;

			FileReference iwyuMappingFileLocation = FileReference.Combine(s_whyIncludePath.Directory, "ue_mapping.imp");
			_iwyuMappingFileItem = FileItem.GetItemByFileReference(iwyuMappingFileLocation);
			_iwyuMappingFile = iwyuMappingFileLocation.ToNormalizedPath();
		}

		private bool IsAppleTarget => _targetPlatform == UnrealTargetPlatform.Mac || _targetPlatform == UnrealTargetPlatform.IOS;
		private AppleToolChain AppleInnerToolChain => (AppleToolChain)_innerToolChain;

		public override void SetUpGlobalEnvironment(ReadOnlyTargetRules Target, CppCompileEnvironment GlobalCompileEnvironment, LinkEnvironment GlobalLinkEnvironment)
		{
			base.SetUpGlobalEnvironment(Target, GlobalCompileEnvironment, GlobalLinkEnvironment);
			if (IsAppleTarget)
			{
				// The Apple toolchain builds the compile arguments, so it needs its own global state too (and registers the Xcode root path)
				_innerToolChain.SetUpGlobalEnvironment(Target, GlobalCompileEnvironment, GlobalLinkEnvironment);
			}
		}

		public override CppCompileEnvironment CreateSharedResponseFile(CppCompileEnvironment CompileEnvironment, FileReference OutResponseFile, IActionGraphBuilder Graph)
		{
			// Apple compiles each architecture separately below this point, so the per-architecture -arch/-target/-isysroot
			// can't go in a shared file (and building them for a multi-architecture environment throws)
			if (IsAppleTarget && CompileEnvironment.Architectures.bIsMultiArch)
			{
				return CompileEnvironment;
			}
			return base.CreateSharedResponseFile(CompileEnvironment, OutResponseFile, Graph);
		}

		protected override CPPOutput CompileCPPFiles(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, string ModuleName, IActionGraphBuilder Graph)
		{
			if (!IsAppleTarget)
			{
				return base.CompileCPPFiles(CompileEnvironment, InputFiles, OutputDir, ModuleName, Graph);
			}

			// Zipped frameworks (MarketplaceKit's, for one) must be extracted before anything compiles against their headers
			List<FileItem> frameworkTokenFiles = AppleInnerToolChain.ExtractZippedFrameworksIWYU(CompileEnvironment, Graph);
			CppCompileEnvironment appleCompileEnvironment = new(CompileEnvironment);
			appleCompileEnvironment.AdditionalPrerequisites.AddRange(frameworkTokenFiles);

			// WhyInclude has nothing to analyze in Swift and would read it as C++, but the module's C++ includes the
			// <Module>-Swift.h that swiftc generates from it, so only that header is generated
			List<FileItem> swiftFiles = [.. InputFiles.Where(x => x.HasExtension(".swift"))];
			CPPOutput result = base.CompileCPPFiles(appleCompileEnvironment, InputFiles.Where(x => !x.HasExtension(".swift")), OutputDir, ModuleName, Graph);
			if (swiftFiles.Count > 0)
			{
				AppleInnerToolChain.GenerateSwiftBridgingHeaderIWYU(CompileEnvironment, swiftFiles, frameworkTokenFiles, OutputDir, ModuleName, Graph, result);
			}
			return result;
		}

		protected override ClangToolChainInfo GetToolChainInfo()
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				LinuxPlatformSDK platformSDK = new(Logger);
				DirectoryReference? baseLinuxPath = platformSDK.GetBaseLinuxPathForArchitecture(LinuxPlatform.DefaultHostArchitecture);
				if (baseLinuxPath == null)
				{
					// WhyInclude needs the toolchain's sysroot and clang resource headers, so the system compiler is not enough
					throw new BuildException("IWYU for Linux targets needs the engine Linux toolchain. Set LINUX_MULTIARCH_ROOT or install the Linux SDK");
				}

				SourceFileMetadataCache metadataCache = SourceFileMetadataCache.CreateHierarchy(null, Logger);
				CppCompileEnvironment crossCompileEnvironment = new(UnrealTargetPlatform.Linux, CppConfiguration.Development, new(LinuxPlatform.DefaultHostArchitecture), metadataCache);

				_crossCompilingArguments.Add($"--sysroot=\"{NormalizeCommandLinePath(baseLinuxPath, crossCompileEnvironment.RootPaths)}\"");

				FileReference clangPath = FileReference.Combine(baseLinuxPath, "bin", $"clang++{BuildHostPlatform.Current.BinarySuffix}");
				ClangToolChainInfo compilerToolChainInfo = new(baseLinuxPath, clangPath, null!, Logger);

				DirectoryReference systemPath = DirectoryReference.Combine(baseLinuxPath, "lib", "clang", compilerToolChainInfo.ClangVersion.Major.ToString(), "include");
				_crossCompilingArguments.Add(GetSystemIncludePathArgument(systemPath, crossCompileEnvironment));
			}

			if (!FileReference.Exists(s_whyIncludePath))
			{
				throw new BuildException($"Can't find WhyInclude at {s_whyIncludePath}");
			}
			return new ClangToolChainInfo(s_whyIncludePath.Directory, s_whyIncludePath, s_whyIncludePath, Logger);
		}

		protected override bool TrackCompilerAsPrerequisite(CppCompileEnvironment CompileEnvironment)
		{
			return true;
		}

		protected override string GetFileNameFromExtension(string AbsolutePath, string Extension)
		{
			string fileName = Path.GetFileName(AbsolutePath);

			if (Extension == ".o")
			{
				// WhyInclude writes a .wio record (read through Modes/WhyIncludeLibrary.cs)
				Extension = ".wio";
			}

			return fileName + Extension;
		}

        /// <inheritdoc/>
        public override string NormalizeCommandLinePath(FileSystemReference Reference, CppRootPaths RootPath)
		{
			if (RootPath.GetVfsOverlayPath(Reference, out string? vfsPath))
			{
				return vfsPath;
			}
			return Reference.FullName.Replace('\\', '/');
		}

		/// <inheritdoc/>
		public override string NormalizeCommandLinePath(FileItem Item, CppRootPaths RootPath)
		{
			return NormalizeCommandLinePath(Item.Location, RootPath);
		}

		// Code below here is mostly copy-pasted from LinuxToolChain.
		// We didn't inherit from LinuxToolChain on purpose in order to be able to add support for running WhyInclude against other clang platforms than linux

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

		protected override void GetCompileArguments_Global(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (CompileEnvironment.HasSharedResponseFile)
			{
				return;
			}

			Arguments.Add(GetPreprocessorDefinitionArgument("UE_DIRECT_HEADER_COMPILE=1"));
			Arguments.Add(GetPreprocessorDefinitionArgument("PLATFORM_COMPILER_IWYU=1"));

			Arguments.Add("-Xiwyu --mapping_file=" + _iwyuMappingFile);
			Arguments.Add("-Xiwyu --no_default_mappings");
			Arguments.Add("-Xiwyu --prefix_header_includes=keep");
			Arguments.Add("-Xiwyu --cxx17ns");
			Arguments.Add("-Xiwyu --expand_reasons");
			// The .wio carries the service-level data WhyIncludeService reads besides what IWYUMode reads; its reasons are
			// filtered to the ones the service shows. --project_options goes per action (GetCompileArguments_FileType).
			Arguments.Add("-Xiwyu --service_data");
			Arguments.Add("-Xiwyu --reason_filter=service");
			Arguments.Add($"-Xiwyu --wio_format={WioFormatVersion}");

			CompileEnvironment.CppCompileWarnings.UnusedWarningLevel = WarningLevel.Off;

			Arguments.Add("-Wno-delete-incomplete");
			Arguments.Add("-Wno-unknown-warning-option");

			// clang's MSVC driver only suppresses its default -fdelayed-template-parsing when /std: is spelled exactly like an
			// entry in its HaveCxx20 list, which has "c++23" but not the "c++23preview" that Cpp23 emits. Delayed parsing leaves
			// the body of any template this translation unit never instantiates unparsed, so WhyInclude cannot see the uses inside it
			// and will not count them towards keeping an include.
			// Drop this once the driver recognises the spelling (Clang 22+), or once Cpp23 stops emitting the preview form.
			Arguments.Add("-fno-delayed-template-parsing");

			if (_targetPlatform == UnrealTargetPlatform.Win64)
			{
				Arguments.Add("--driver-mode=cl");
				VCToolChain vcToolChain = (VCToolChain)_innerToolChain;
				vcToolChain.AppendCLArguments_GlobalIWYU(CompileEnvironment, Arguments);
			}
			else if (IsAppleTarget)
			{
				// Everything an Apple compile gets (includes, definitions, warnings, exceptions, target triple, -isysroot, -F),
				// built by the Apple toolchain itself so it can't drift from a real build
				CompileEnvironment.CppCompileWarnings.ShadowVariableWarningLevel = WarningLevel.Off;
				// Unreachable code says nothing about includes, and IOS-only paths after noreturn calls trip it
				CompileEnvironment.CppCompileWarnings.UnreachableCodeWarningLevel = WarningLevel.Off;
				AppleInnerToolChain.AppendCompileArguments_GlobalIWYU(CompileEnvironment, Arguments);
				Arguments.Add("-Wno-undefined-bool-conversion");
				Arguments.Add("-Wno-deprecated-anon-enum-enum-conversion");
				Arguments.Add("-Wno-ambiguous-reversed-operator");
				// Headers are compiled through .h.cpp wrappers, which take the .cpp arguments, so add these globally as Linux does
				ClangWarnings.GetHeaderDisabledWarnings(Arguments);

				// The driver picks its mode from the executable name, which WhyInclude doesn't map to one
				Arguments.Add("--driver-mode=g++");

				// WhyInclude stops after analysis, so -c and friends would warn on every action
				Arguments.Add("-Qunused-arguments");
			}
			else
			{
				base.GetCompileArguments_Global(CompileEnvironment, Arguments);

				if (_targetPlatform == UnrealTargetPlatform.Linux)
				{
					Arguments.Add("-DUSE_EVENT_LOGGING=0");

					// The driver picks its mode from the executable name, which WhyInclude doesn't map to one
					Arguments.Add("--driver-mode=g++");

					// WhyInclude stops after analysis, so -c and friends would warn on every action
					Arguments.Add("-Qunused-arguments");

					if (CompileEnvironment.Architecture == UnrealArch.X64)
					{
						Arguments.Add("-mssse3");
					}

					if (ShouldUseLibcxx())
					{
						Arguments.Add("-nostdinc++");

						LinuxPlatformSDK platformSDK = new(Logger);
						DirectoryReference? baseLinuxPath = platformSDK.GetBaseLinuxPathForArchitecture(CompileEnvironment.Architecture);
						if (baseLinuxPath != null)
						{
							Arguments.Add(GetSystemIncludePathArgument(DirectoryReference.Combine(baseLinuxPath, "include"), CompileEnvironment));
							Arguments.Add(GetSystemIncludePathArgument(DirectoryReference.Combine(baseLinuxPath, "include", "c++", "v1"), CompileEnvironment));
						}
					}

					Arguments.Add("-fno-math-errno");               // do not assume that math ops have side effects

					Arguments.Add(GetRTTIFlag(CompileEnvironment)); // flag for run-time type info

					if (true)//CrossCompiling())
					{
						Arguments.Add($"-target {CompileEnvironment.Architecture.LinuxName}");        // Set target triple
						Arguments.AddRange(_crossCompilingArguments);
					}

					if (CompileEnvironment.HideSymbolsByDefault)
					{
						Arguments.Add("-fvisibility-ms-compat");
						Arguments.Add("-fvisibility-inlines-hidden");
					}
				}
			}
		}

		protected override void GetCompileArguments_WarningsAndErrors(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				CompileEnvironment.CppCompileWarnings.ShadowVariableWarningLevel = WarningLevel.Off;
				base.GetCompileArguments_WarningsAndErrors(CompileEnvironment, Arguments);
				Arguments.Add("-Wno-undefined-bool-conversion");
				Arguments.Add("-Wno-deprecated-anon-enum-enum-conversion");
				Arguments.Add("-Wno-ambiguous-reversed-operator");
				ClangWarnings.GetHeaderDisabledWarnings(Arguments);
			}
		}

		// IWYU can't link
		public override FileItem LinkFiles(LinkEnvironment LinkEnvironment, bool buildImportLibraryOnly, IActionGraphBuilder Graph)
		{
			throw new BuildException("Unable to link with IWYU toolchain.");
		}

		protected override void GetCompileArguments_H(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				base.GetCompileArguments_H(CompileEnvironment, Arguments);
			}
			else if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_HIWYU(CompileEnvironment, Arguments);
			}
			else
			{
				((VCToolChain)_innerToolChain).AppendCLArguments_H(CompileEnvironment, Arguments);
			}
		}

		protected override void GetCompileArguments_CPP(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				base.GetCompileArguments_CPP(CompileEnvironment, Arguments);
			}
			else if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_CPPIWYU(CompileEnvironment, Arguments);
			}
			else
			{
				((VCToolChain)_innerToolChain).AppendCLArguments_CPP(CompileEnvironment, Arguments);
			}
		}

		protected override void GetCompileArguments_C(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				base.GetCompileArguments_C(CompileEnvironment, Arguments);
			}
			else if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_CIWYU(CompileEnvironment, Arguments);
			}
			else
			{
				((VCToolChain)_innerToolChain).AppendCLArguments_C(CompileEnvironment, Arguments);
			}
		}

		protected override void GetCompileArguments_MM(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_MMIWYU(CompileEnvironment, Arguments);
			}
			else
			{
				base.GetCompileArguments_MM(CompileEnvironment, Arguments);
			}
		}

		protected override void GetCompileArguments_M(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_MIWYU(CompileEnvironment, Arguments);
			}
			else
			{
				base.GetCompileArguments_M(CompileEnvironment, Arguments);
			}
		}

		protected override void GetCompileArguments_AdditionalArgs(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (IsAppleTarget)
			{
				// MacToolChain re-quotes -D values in the module's additional arguments, so the Apple toolchain builds these too
				AppleInnerToolChain.AppendCompileArguments_AdditionalArgsIWYU(CompileEnvironment, Arguments);
			}
			else
			{
				base.GetCompileArguments_AdditionalArgs(CompileEnvironment, Arguments);
			}
		}

		protected override string GetForceIncludeFileArgument(FileReference ForceIncludeFile, CppCompileEnvironment CompileEnvironment)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux || IsAppleTarget)
			{
				return base.GetForceIncludeFileArgument(ForceIncludeFile, CompileEnvironment);
			}
			else
			{
				return $"/FI\"{NormalizeCommandLinePath(ForceIncludeFile, CompileEnvironment.RootPaths)}\"";
			}
		}

		protected override FileItem GetCompileArguments_FileType(CppCompileEnvironment CompileEnvironment, FileItem SourceFile, DirectoryReference OutputDir, List<string> Arguments, Action CompileAction, CPPOutput CompileResult)
		{
			FileItem fileItem = base.GetCompileArguments_FileType(CompileEnvironment, SourceFile, OutputDir, Arguments, CompileAction, CompileResult);

			CompileAction.PrerequisiteItems.Add(_iwyuMappingFileItem);

			Arguments.Add($"-Xiwyu --write_json_path=\"{fileItem.AbsolutePath.Replace('\\', '/')}\"");
			// Per action, not in the shared response file, so tools that rewrite an action's response file see it
			Arguments.Add("-Xiwyu --project_options=whyinclude:unreal.json");
			bool isHeaderCpp = SourceFile.HasExtension(".cpp") && SourceFile.Name.EndsWith(".h.cpp", StringComparison.Ordinal);
			if (SourceFile.HasExtension(".cpp") && !isHeaderCpp)
			{
				if (CompileEnvironment.FileInlineSourceMap.TryGetValue(SourceFile, out HashSet<FileItem>? inlinedFiles))
				{
					foreach (FileItem inlinedFile in inlinedFiles)
					{
						Arguments.Add($"-Xiwyu --check_also=\"{inlinedFile.FullName.Replace('\\', '/')}\"");
					}
				}

				// Module.<Module>.gen.<N>.cpp unity blobs are written asynchronously while the makefile is
				// still being created, so reading their includes here can throw FileNotFoundException.
				// Skipping them costs nothing: every include in such a blob is itself a .gen.cpp.
				bool isUnityFile = SourceFile.Name.StartsWith(Unity.ModulePrefix, StringComparison.Ordinal);
				if (SourceFile.Name != "SingleFile.cpp" && !isUnityFile && !SourceFile.Name.EndsWith(".gen.cpp", StringComparison.Ordinal))
				{
					foreach (string include in CompileEnvironment.MetadataCache.GetHeaderIncludes(SourceFile))
					{
						if (include.EndsWith(".ipp", StringComparison.Ordinal))
						{
							Arguments.Add($"-Xiwyu --check_also=*/{include.Replace('\\', '/')}");
						}
					}
				}
			}
			else
			{
				// We want to build header files (and .h.cpp wrappers) first
				CompileAction.bIsHighPriority = true;
				Arguments.Add($"-Xiwyu --check_also=*/{SourceFile.Location.GetFileNameWithoutAnyExtensions()}.generated.h");
				if (CompileEnvironment.HeaderCppGeneratedCppMap != null && CompileEnvironment.HeaderCppGeneratedCppMap.TryGetValue(SourceFile, out FileItem? generatedCppFile))
				{
					Arguments.Add($"-Xiwyu --include_for=\"{generatedCppFile.FullName.Replace('\\', '/')}\"");
				}
			}
			// The returned item only names the response file (<X>.iwyu.rsp); the output is <X>.wio
			return FileItem.GetItemByFileReference(fileItem.Location.ChangeExtension(".iwyu"));
		}

		protected override string GetDepencenciesListFileArgument(FileItem DependencyListFile, CppCompileEnvironment CompileEnvironment)
		{
			string result = base.GetDepencenciesListFileArgument(DependencyListFile, CompileEnvironment);

			if (_targetPlatform == UnrealTargetPlatform.Win64)
			{
				result = result.Replace("-MD", "/clang:-MD", StringComparison.Ordinal).Replace("-MF", "/clang:-MF", StringComparison.Ordinal);
			}
			return result;
		}

		public override void SetEnvironmentVariables() => _innerToolChain.SetEnvironmentVariables();
		public override void GenerateTypeLibraryHeader(CppCompileEnvironment CompileEnvironment, ModuleRules.TypeLibrary TypeLibrary, FileReference OutputFile, FileReference? OutputHeader, IActionGraphBuilder Graph) => _innerToolChain.GenerateTypeLibraryHeader(CompileEnvironment, TypeLibrary, OutputFile, OutputHeader, Graph);
		public override List<string> GetISPCCompileTargets(UnrealTargetPlatform Platform, UnrealArch Arch) => _innerToolChain.GetISPCCompileTargets(Platform, Arch);
		public override string GetISPCOSTarget(UnrealTargetPlatform Platform) => _innerToolChain.GetISPCOSTarget(Platform);
		public override string GetISPCArchTarget(UnrealTargetPlatform Platform, UnrealArch Arch) => _innerToolChain.GetISPCArchTarget(Platform, Arch);
		public override string? GetISPCCpuTarget(UnrealTargetPlatform Platform) => _innerToolChain.GetISPCCpuTarget(Platform);
		public override string GetISPCObjectFileFormat(UnrealTargetPlatform Platform) => _innerToolChain.GetISPCObjectFileFormat(Platform);
		public override string GetISPCObjectFileSuffix(UnrealTargetPlatform Platform) => _innerToolChain.GetISPCObjectFileSuffix(Platform);
		public override string GetExtraLinkFileExtension() => _innerToolChain.GetExtraLinkFileExtension();
	}
}
