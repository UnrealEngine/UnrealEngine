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
		private static readonly DirectoryReference s_iwyuDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", "ThirdParty", "IWYU");
		private readonly ISPCToolChain _innerToolChain;

		// WhyInclude runs in place of include-what-you-use and writes the .iwyu IWYUMode reads (and the .d). It lives in Engine/Binaries/<HostPlatform>/WhyInclude
		// and is used by default on hosts that have it. Set UE_IWYU_USE_INCLUDE_WHAT_YOU_USE=1 to use include-what-you-use instead.
		internal const string UseIncludeWhatYouUseEnvVar = "UE_IWYU_USE_INCLUDE_WHAT_YOU_USE";
		private static readonly FileReference s_whyIncludePath = FileReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), "WhyInclude", $"WhyInclude{BuildHostPlatform.Current.BinarySuffix}");
		internal static readonly bool s_bUseWhyInclude = Environment.GetEnvironmentVariable(UseIncludeWhatYouUseEnvVar) != "1" && FileReference.Exists(s_whyIncludePath);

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
			else if (target.Platform != UnrealTargetPlatform.Linux)
			{
				throw new BuildException($"IWYU does not support {target.Platform} targets. Supported targets are Win64 and Linux");
			}

			_targetPlatform = target.Platform;
			_innerToolChain = internalToolChain;

			// set up the path to our toolchains
			FileReference iwyuMappingFileLocation = FileReference.Combine(s_bUseWhyInclude ? s_whyIncludePath.Directory : s_iwyuDirectory, "ue_mapping.imp");
			_iwyuMappingFileItem = FileItem.GetItemByFileReference(iwyuMappingFileLocation);
			_iwyuMappingFile = iwyuMappingFileLocation.ToNormalizedPath();
			if (_iwyuMappingFile == null)
			{
				throw new BuildException("It seems you don't have access to NotForLicensees folder.\n" +
										 "IWYU is not yet released to the public." +
										 "We are working on validating so we can release the modified iwyu exe");
			}
		}

		protected override ClangToolChainInfo GetToolChainInfo()
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				LinuxPlatformSDK platformSDK = new(Logger);
				DirectoryReference? baseLinuxPath = platformSDK.GetBaseLinuxPathForArchitecture(LinuxPlatform.DefaultHostArchitecture);
				if (baseLinuxPath == null)
				{
					// iwyu needs the toolchain's sysroot and clang resource headers, so the system compiler is not enough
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

			if (s_bUseWhyInclude)
			{
				return new ClangToolChainInfo(s_whyIncludePath.Directory, s_whyIncludePath, s_whyIncludePath, Logger);
			}

			FileReference iwyuPath = GetIWYUPath();
			if (!FileReference.Exists(iwyuPath))
			{
				throw new BuildException($"Can't find include-what-you-use at {iwyuPath}. See Engine/Restricted/NotForLicensees/Source/ThirdParty/IWYU/Instructions.txt for how to build it");
			}
			return new ClangToolChainInfo(iwyuPath.Directory, iwyuPath, iwyuPath, Logger);
		}

		private static FileReference GetIWYUPath()
		{
			// The win64 binary predates the other hosts and lives directly in the IWYU directory, other hosts use a <HostPlatform> subdirectory
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				return FileReference.Combine(s_iwyuDirectory, "include-what-you-use.exe");
			}
			return FileReference.Combine(s_iwyuDirectory, BuildHostPlatform.Current.Platform.ToString(), $"include-what-you-use{BuildHostPlatform.Current.BinarySuffix}");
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
				Extension = ".iwyu";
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
		// We didn't inherit from LinuxToolChain on purpose in order to be able to add support for running iwyu against other clang platforms than linux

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
			if (CompileEnvironment.bHasSharedResponseFile)
			{
				return;
			}

			Arguments.Add(GetPreprocessorDefinitionArgument("UE_DIRECT_HEADER_COMPILE=1"));
			Arguments.Add(GetPreprocessorDefinitionArgument("PLATFORM_COMPILER_IWYU=1"));

			Arguments.Add("-Xiwyu --mapping_file=" + _iwyuMappingFile);
			Arguments.Add("-Xiwyu --no_default_mappings");
			//Arguments.Add("-Xiwyu --delayed_template_parsing");
			Arguments.Add("-Xiwyu --prefix_header_includes=keep");
			// Arguments.Add("-Xiwyu --transitive_includes_only");  // Since we are building headers separately (not together with their cpp) we don't need this
			// Arguments.Add("-Xiwyu --no_check_matching_header");
			Arguments.Add("-Xiwyu --cxx17ns");
			if (s_bUseWhyInclude)
			{
				// Only the selected set, in just the fields IWYUMode reads (no Reasons); no .wio next to it
				Arguments.Add("-Xiwyu --iwyu_output_only");
			}
			else
			{
				Arguments.Add("-Xiwyu --expand_reasons");
			}

			CompileEnvironment.CppCompileWarnings.UnusedWarningLevel = WarningLevel.Off;

			Arguments.Add("-Wno-delete-incomplete");
			Arguments.Add("-Wno-unknown-warning-option");

			// clang's MSVC driver only suppresses its default -fdelayed-template-parsing when /std: is spelled exactly like an
			// entry in its HaveCxx20 list, which has "c++23" but not the "c++23preview" that Cpp23 emits. Delayed parsing leaves
			// the body of any template this translation unit never instantiates unparsed, so iwyu cannot see the uses inside it
			// and will not count them towards keeping an include.
			// Drop this once the driver recognises the spelling (Clang 22+), or once Cpp23 stops emitting the preview form.
			Arguments.Add("-fno-delayed-template-parsing");

			if (_targetPlatform == UnrealTargetPlatform.Win64)
			{
				Arguments.Add("--driver-mode=cl");
				VCToolChain vcToolChain = (VCToolChain)_innerToolChain;
				vcToolChain.AppendCLArguments_GlobalIWYU(CompileEnvironment, Arguments);
			}
			else
			{
				base.GetCompileArguments_Global(CompileEnvironment, Arguments);

				if (_targetPlatform == UnrealTargetPlatform.Linux)
				{
					Arguments.Add("-DUSE_EVENT_LOGGING=0");

					// The driver picks its mode from the executable name, which include-what-you-use doesn't map to one
					Arguments.Add("--driver-mode=g++");

					// iwyu stops after analysis, so -c and friends would warn on every action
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

					if (CompileEnvironment.bHideSymbolsByDefault)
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
		public override FileItem LinkFiles(LinkEnvironment LinkEnvironment, bool bBuildImportLibraryOnly, IActionGraphBuilder Graph)
		{
			throw new BuildException("Unable to link with IWYU toolchain.");
		}

		protected override void GetCompileArguments_H(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
			{
				base.GetCompileArguments_H(CompileEnvironment, Arguments);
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
			else
			{
				((VCToolChain)_innerToolChain).AppendCLArguments_C(CompileEnvironment, Arguments);
			}
		}

		protected override string GetForceIncludeFileArgument(FileReference ForceIncludeFile, CppCompileEnvironment CompileEnvironment)
		{
			if (_targetPlatform == UnrealTargetPlatform.Linux)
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
			bool bIsHeaderCpp = SourceFile.HasExtension(".cpp") && SourceFile.Name.EndsWith(".h.cpp", StringComparison.Ordinal);
			if (SourceFile.HasExtension(".cpp") && !bIsHeaderCpp)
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
				bool bIsUnityFile = SourceFile.Name.StartsWith(Unity.ModulePrefix, StringComparison.Ordinal);
				if (SourceFile.Name != "SingleFile.cpp" && !bIsUnityFile && !SourceFile.Name.EndsWith(".gen.cpp", StringComparison.Ordinal))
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
			return fileItem;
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
