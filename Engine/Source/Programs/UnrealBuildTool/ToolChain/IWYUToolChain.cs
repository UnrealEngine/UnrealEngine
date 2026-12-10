// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class IWYUToolChain : ClangToolChain
	{
		private DirectoryReference? _linuxSysroot;
		private DirectoryReference? _linuxClangResourceIncludeDir;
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
		}

		private bool IsAppleTarget => _targetPlatform == UnrealTargetPlatform.Mac || _targetPlatform == UnrealTargetPlatform.IOS;
		private AppleToolChain AppleInnerToolChain => (AppleToolChain)_innerToolChain;

		public override void SetUpGlobalEnvironment(ReadOnlyTargetRules target, CppCompileEnvironment globalCompileEnvironment, LinkEnvironment globalLinkEnvironment)
		{
			base.SetUpGlobalEnvironment(target, globalCompileEnvironment, globalLinkEnvironment);
			if (_targetPlatform == UnrealTargetPlatform.Win64)
			{
				// The MSVC and Windows SDK include paths go through these roots like they do in a VFS clang compile
				((VCToolChain)_innerToolChain).AddToolChainRootPaths(globalCompileEnvironment.RootPaths);
			}
			else if (IsAppleTarget)
			{
				// The Apple toolchain builds the compile arguments, so it needs its own global state too (and registers the Xcode root path)
				_innerToolChain.SetUpGlobalEnvironment(target, globalCompileEnvironment, globalLinkEnvironment);
			}
		}

		public override CppCompileEnvironment CreateSharedResponseFile(CppCompileEnvironment compileEnvironment, FileReference outResponseFile, IActionGraphBuilder graph)
		{
			// Apple compiles each architecture separately below this point, so the per-architecture -arch/-target/-isysroot
			// can't go in a shared file (and building them for a multi-architecture environment throws)
			if (IsAppleTarget && compileEnvironment.Architectures.bIsMultiArch)
			{
				return compileEnvironment;
			}
			return base.CreateSharedResponseFile(compileEnvironment, outResponseFile, graph);
		}

		protected override CPPOutput CompileCPPFiles(CppCompileEnvironment compileEnvironment, IEnumerable<FileItem> inputFiles, DirectoryReference outputDir, string moduleName, IActionGraphBuilder graph)
		{
			if (!IsAppleTarget)
			{
				return base.CompileCPPFiles(compileEnvironment, inputFiles, outputDir, moduleName, graph);
			}

			// Zipped frameworks (MarketplaceKit's, for one) must be extracted before anything compiles against their headers
			List<FileItem> frameworkTokenFiles = AppleInnerToolChain.ExtractZippedFrameworksIWYU(compileEnvironment, graph);
			CppCompileEnvironment appleCompileEnvironment = new(compileEnvironment);
			appleCompileEnvironment.AdditionalPrerequisites.AddRange(frameworkTokenFiles);

			// WhyInclude has nothing to analyze in Swift and would read it as C++, but the module's C++ includes the
			// <Module>-Swift.h that swiftc generates from it, so only that header is generated
			List<FileItem> swiftFiles = [.. inputFiles.Where(x => x.HasExtension(".swift"))];
			CPPOutput result = base.CompileCPPFiles(appleCompileEnvironment, inputFiles.Where(x => !x.HasExtension(".swift")), outputDir, moduleName, graph);
			if (swiftFiles.Count > 0)
			{
				AppleInnerToolChain.GenerateSwiftBridgingHeaderIWYU(compileEnvironment, swiftFiles, frameworkTokenFiles, outputDir, moduleName, graph, result);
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

				FileReference clangPath = FileReference.Combine(baseLinuxPath, "bin", $"clang++{BuildHostPlatform.Current.BinarySuffix}");
				ClangToolChainInfo compilerToolChainInfo = new(baseLinuxPath, clangPath, null!, Logger);

				// Spelled per compile environment (GetCompileArguments_Global) so they go through its VFS roots
				_linuxSysroot = baseLinuxPath;
				_linuxClangResourceIncludeDir = DirectoryReference.Combine(baseLinuxPath, "lib", "clang", compilerToolChainInfo.ClangVersion.Major.ToString(), "include");
			}

			if (!FileReference.Exists(s_whyIncludePath))
			{
				throw new BuildException($"Can't find WhyInclude at {s_whyIncludePath}");
			}
			return new ClangToolChainInfo(s_whyIncludePath.Directory, s_whyIncludePath, s_whyIncludePath, Logger);
		}

		protected override bool TrackCompilerAsPrerequisite(CppCompileEnvironment compileEnvironment)
		{
			return true;
		}

		protected override string GetFileNameFromExtension(string absolutePath, string extension)
		{
			string fileName = Path.GetFileName(absolutePath);

			if (extension == ".o")
			{
				// WhyInclude writes a .wio record (read through Modes/WhyIncludeLibrary.cs)
				extension = ".wio";
			}

			return fileName + extension;
		}

        /// <inheritdoc/>
        public override string NormalizeCommandLinePath(FileSystemReference reference, CppRootPaths rootPath)
		{
			if (rootPath.GetVfsOverlayPath(reference, out string? vfsPath))
			{
				return vfsPath;
			}
			return reference.FullName.Replace('\\', '/');
		}

		/// <inheritdoc/>
		public override string NormalizeCommandLinePath(FileItem item, CppRootPaths rootPath)
		{
			return NormalizeCommandLinePath(item.Location, rootPath);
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

		protected override void GetCompileArguments_Global(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (compileEnvironment.HasSharedResponseFile)
			{
				return;
			}

			arguments.Add(GetPreprocessorDefinitionArgument("UE_DIRECT_HEADER_COMPILE=1"));
			arguments.Add(GetPreprocessorDefinitionArgument("PLATFORM_COMPILER_IWYU=1"));

			arguments.Add("-Xiwyu --mapping_file=" + NormalizeCommandLinePath(_iwyuMappingFileItem, compileEnvironment.RootPaths));
			arguments.Add("-Xiwyu --no_default_mappings");
			arguments.Add("-Xiwyu --prefix_header_includes=keep");
			arguments.Add("-Xiwyu --cxx17ns");
			arguments.Add("-Xiwyu --expand_reasons");
			// The .wio carries the service-level data WhyIncludeService reads besides what IWYUMode reads; its reasons are
			// filtered to the ones the service shows. --project_options goes per action (GetCompileArguments_FileType).
			arguments.Add("-Xiwyu --service_data");
			arguments.Add("-Xiwyu --reason_filter=service");
			arguments.Add($"-Xiwyu --wio_format={WioFormatVersion}");

			compileEnvironment.CppCompileWarnings.UnusedWarningLevel = WarningLevel.Off;

			arguments.Add("-Wno-delete-incomplete");
			arguments.Add("-Wno-unknown-warning-option");

			// clang's MSVC driver only suppresses its default -fdelayed-template-parsing when /std: is spelled exactly like an
			// entry in its HaveCxx20 list, which has "c++23" but not the "c++23preview" that Cpp23 emits. Delayed parsing leaves
			// the body of any template this translation unit never instantiates unparsed, so WhyInclude cannot see the uses inside it
			// and will not count them towards keeping an include.
			// Drop this once the driver recognises the spelling (Clang 22+), or once Cpp23 stops emitting the preview form.
			arguments.Add("-fno-delayed-template-parsing");

			if (_targetPlatform == UnrealTargetPlatform.Win64)
			{
				arguments.Add("--driver-mode=cl");
				VCToolChain vcToolChain = (VCToolChain)_innerToolChain;
				vcToolChain.AppendCLArguments_GlobalIWYU(compileEnvironment, arguments);
			}
			else if (IsAppleTarget)
			{
				// Everything an Apple compile gets (includes, definitions, warnings, exceptions, target triple, -isysroot, -F),
				// built by the Apple toolchain itself so it can't drift from a real build
				compileEnvironment.CppCompileWarnings.ShadowVariableWarningLevel = WarningLevel.Off;
				// Unreachable code says nothing about includes, and IOS-only paths after noreturn calls trip it
				compileEnvironment.CppCompileWarnings.UnreachableCodeWarningLevel = WarningLevel.Off;
				AppleInnerToolChain.AppendCompileArguments_GlobalIWYU(compileEnvironment, arguments);
				arguments.Add("-Wno-undefined-bool-conversion");
				arguments.Add("-Wno-deprecated-anon-enum-enum-conversion");
				arguments.Add("-Wno-ambiguous-reversed-operator");
				// Headers are compiled through .h.cpp wrappers, which take the .cpp arguments, so add these globally as Linux does
				ClangWarnings.GetHeaderDisabledWarnings(arguments);

				// The driver picks its mode from the executable name, which WhyInclude doesn't map to one
				arguments.Add("--driver-mode=g++");

				// WhyInclude stops after analysis, so -c and friends would warn on every action
				arguments.Add("-Qunused-arguments");
			}
			else
			{
				base.GetCompileArguments_Global(compileEnvironment, arguments);

				if (_targetPlatform == UnrealTargetPlatform.Linux)
				{
					arguments.Add("-DUSE_EVENT_LOGGING=0");

					// The driver picks its mode from the executable name, which WhyInclude doesn't map to one
					arguments.Add("--driver-mode=g++");

					// WhyInclude stops after analysis, so -c and friends would warn on every action
					arguments.Add("-Qunused-arguments");

					if (compileEnvironment.Architecture == UnrealArch.X64)
					{
						arguments.Add("-mssse3");
					}

					if (ShouldUseLibcxx())
					{
						arguments.Add("-nostdinc++");

						LinuxPlatformSDK platformSDK = new(Logger);
						DirectoryReference? baseLinuxPath = platformSDK.GetBaseLinuxPathForArchitecture(compileEnvironment.Architecture);
						if (baseLinuxPath != null)
						{
							arguments.Add(GetSystemIncludePathArgument(DirectoryReference.Combine(baseLinuxPath, "include"), compileEnvironment));
							arguments.Add(GetSystemIncludePathArgument(DirectoryReference.Combine(baseLinuxPath, "include", "c++", "v1"), compileEnvironment));
						}
					}

					arguments.Add("-fno-math-errno");               // do not assume that math ops have side effects

					arguments.Add(GetRTTIFlag(compileEnvironment)); // flag for run-time type info

					if (true)//CrossCompiling())
					{
						arguments.Add($"-target {compileEnvironment.Architecture.LinuxName}");        // Set target triple
						if (_linuxSysroot != null && _linuxClangResourceIncludeDir != null)
						{
							arguments.Add($"--sysroot=\"{NormalizeCommandLinePath(_linuxSysroot, compileEnvironment.RootPaths)}\"");
							arguments.Add(GetSystemIncludePathArgument(_linuxClangResourceIncludeDir, compileEnvironment));
						}
					}

					if (compileEnvironment.HideSymbolsByDefault)
					{
						arguments.Add("-fvisibility-ms-compat");
						arguments.Add("-fvisibility-inlines-hidden");
					}
				}
			}
		}

		protected override void GetCompileArguments_WarningsAndErrors(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				compileEnvironment.CppCompileWarnings.ShadowVariableWarningLevel = WarningLevel.Off;
				base.GetCompileArguments_WarningsAndErrors(compileEnvironment, arguments);
				arguments.Add("-Wno-undefined-bool-conversion");
				arguments.Add("-Wno-deprecated-anon-enum-enum-conversion");
				arguments.Add("-Wno-ambiguous-reversed-operator");
				ClangWarnings.GetHeaderDisabledWarnings(arguments);
			}
		}

		// IWYU can't link
		public override FileItem LinkFiles(LinkEnvironment linkEnvironment, bool buildImportLibraryOnly, IActionGraphBuilder graph)
		{
			throw new BuildException("Unable to link with IWYU toolchain.");
		}

		protected override void GetCompileArguments_H(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				base.GetCompileArguments_H(compileEnvironment, arguments);
			}
			else if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_HIWYU(compileEnvironment, arguments);
			}
			else
			{
				((VCToolChain)_innerToolChain).AppendCLArguments_H(compileEnvironment, arguments);
			}
		}

		protected override void GetCompileArguments_CPP(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				base.GetCompileArguments_CPP(compileEnvironment, arguments);
			}
			else if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_CPPIWYU(compileEnvironment, arguments);
			}
			else
			{
				((VCToolChain)_innerToolChain).AppendCLArguments_CPP(compileEnvironment, arguments);
			}
		}

		protected override void GetCompileArguments_C(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				base.GetCompileArguments_C(compileEnvironment, arguments);
			}
			else if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_CIWYU(compileEnvironment, arguments);
			}
			else
			{
				((VCToolChain)_innerToolChain).AppendCLArguments_C(compileEnvironment, arguments);
			}
		}

		protected override void GetCompileArguments_MM(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_MMIWYU(compileEnvironment, arguments);
			}
			else
			{
				base.GetCompileArguments_MM(compileEnvironment, arguments);
			}
		}

		protected override void GetCompileArguments_M(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (IsAppleTarget)
			{
				AppleInnerToolChain.AppendCompileArguments_MIWYU(compileEnvironment, arguments);
			}
			else
			{
				base.GetCompileArguments_M(compileEnvironment, arguments);
			}
		}

		protected override void GetCompileArguments_AdditionalArgs(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			if (IsAppleTarget)
			{
				// MacToolChain re-quotes -D values in the module's additional arguments, so the Apple toolchain builds these too
				AppleInnerToolChain.AppendCompileArguments_AdditionalArgsIWYU(compileEnvironment, arguments);
			}
			else
			{
				base.GetCompileArguments_AdditionalArgs(compileEnvironment, arguments);
			}
		}

		protected override string GetForceIncludeFileArgument(FileReference forceIncludeFile, CppCompileEnvironment compileEnvironment)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux || IsAppleTarget)
			{
				return base.GetForceIncludeFileArgument(forceIncludeFile, compileEnvironment);
			}
			else
			{
				return $"/FI\"{NormalizeCommandLinePath(forceIncludeFile, compileEnvironment.RootPaths)}\"";
			}
		}

		protected override FileItem GetCompileArguments_FileType(CppCompileEnvironment compileEnvironment, FileItem sourceFile, DirectoryReference outputDir, List<string> arguments, Action compileAction, CPPOutput compileResult)
		{
			FileItem fileItem = base.GetCompileArguments_FileType(compileEnvironment, sourceFile, outputDir, arguments, compileAction, compileResult);

			compileAction.PrerequisiteItems.Add(_iwyuMappingFileItem);

			arguments.Add($"-Xiwyu --write_json_path=\"{NormalizeCommandLinePath(fileItem, compileEnvironment.RootPaths)}\"");
			// Per action, not in the shared response file, so tools that rewrite an action's response file see it
			arguments.Add("-Xiwyu --project_options=whyinclude:unreal.json");
			bool isHeaderCpp = sourceFile.HasExtension(".cpp") && sourceFile.Name.EndsWith(".h.cpp", StringComparison.Ordinal);
			if (sourceFile.HasExtension(".cpp") && !isHeaderCpp)
			{
				if (compileEnvironment.FileInlineSourceMap.TryGetValue(sourceFile, out HashSet<FileItem>? inlinedFiles))
				{
					foreach (FileItem inlinedFile in inlinedFiles)
					{
						arguments.Add($"-Xiwyu --check_also=\"{NormalizeCommandLinePath(inlinedFile, compileEnvironment.RootPaths)}\"");
					}
				}

				// Module.<Module>.gen.<N>.cpp unity blobs are written asynchronously while the makefile is
				// still being created, so reading their includes here can throw FileNotFoundException.
				// Skipping them costs nothing: every include in such a blob is itself a .gen.cpp.
				bool isUnityFile = sourceFile.Name.StartsWith(Unity.ModulePrefix, StringComparison.Ordinal);
				if (sourceFile.Name != "SingleFile.cpp" && !isUnityFile && !sourceFile.Name.EndsWith(".gen.cpp", StringComparison.Ordinal))
				{
					foreach (string include in compileEnvironment.MetadataCache.GetHeaderIncludes(sourceFile))
					{
						if (include.EndsWith(".ipp", StringComparison.Ordinal))
						{
							arguments.Add($"-Xiwyu --check_also=*/{include.Replace('\\', '/')}");
						}
					}
				}
			}
			else
			{
				// We want to build header files (and .h.cpp wrappers) first
				compileAction.IsHighPriority = true;
				arguments.Add($"-Xiwyu --check_also=*/{sourceFile.Location.GetFileNameWithoutAnyExtensions()}.generated.h");
				if (compileEnvironment.HeaderCppGeneratedCppMap != null && compileEnvironment.HeaderCppGeneratedCppMap.TryGetValue(sourceFile, out FileItem? generatedCppFile))
				{
					arguments.Add($"-Xiwyu --include_for=\"{NormalizeCommandLinePath(generatedCppFile, compileEnvironment.RootPaths)}\"");
				}
			}
			// The returned item only names the response file (<X>.iwyu.rsp); the output is <X>.wio
			return FileItem.GetItemByFileReference(fileItem.Location.ChangeExtension(".iwyu"));
		}

		protected override string GetDepencenciesListFileArgument(FileItem dependencyListFile, CppCompileEnvironment compileEnvironment)
		{
			string result = base.GetDepencenciesListFileArgument(dependencyListFile, compileEnvironment);

			if (_targetPlatform == UnrealTargetPlatform.Win64)
			{
				result = result.Replace("-MD", "/clang:-MD", StringComparison.Ordinal).Replace("-MF", "/clang:-MF", StringComparison.Ordinal);
			}
			return result;
		}

		public override void SetEnvironmentVariables() => _innerToolChain.SetEnvironmentVariables();
		public override void GenerateTypeLibraryHeader(CppCompileEnvironment compileEnvironment, ModuleRules.TypeLibrary typeLibrary, FileReference outputFile, FileReference? outputHeader, IActionGraphBuilder graph) => _innerToolChain.GenerateTypeLibraryHeader(compileEnvironment, typeLibrary, outputFile, outputHeader, graph);
		public override List<string> GetISPCCompileTargets(UnrealTargetPlatform platform, UnrealArch arch) => _innerToolChain.GetISPCCompileTargets(platform, arch);
		public override string GetISPCOSTarget(UnrealTargetPlatform platform) => _innerToolChain.GetISPCOSTarget(platform);
		public override string GetISPCArchTarget(UnrealTargetPlatform platform, UnrealArch arch) => _innerToolChain.GetISPCArchTarget(platform, arch);
		public override string? GetISPCCpuTarget(UnrealTargetPlatform platform) => _innerToolChain.GetISPCCpuTarget(platform);
		public override string GetISPCObjectFileFormat(UnrealTargetPlatform platform) => _innerToolChain.GetISPCObjectFileFormat(platform);
		public override string GetISPCObjectFileSuffix(UnrealTargetPlatform platform) => _innerToolChain.GetISPCObjectFileSuffix(platform);
		public override string GetExtraLinkFileExtension() => _innerToolChain.GetExtraLinkFileExtension();
	}
}
