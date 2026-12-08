// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	internal enum WasmDebugInfoLevel : int
	{
		None = -1,
		Level0 = 0,
		Level1 = 1,
		Level2 = 2,
		Level3 = 3
	}

	internal enum WasmMemoryMode
	{
		Default = 0,
		Memory64 = 1,
		Memory64Emulated = 2
	}

	class WasmToolChain : ClangToolChain
	{
		private string DebugLevelArg
		{
			get
			{
				switch (_debugInfo)
				{
					case WasmDebugInfoLevel.Level0: return "-g0";
					case WasmDebugInfoLevel.Level1: return "-g1";
					case WasmDebugInfoLevel.Level2: return "-g2";
					case WasmDebugInfoLevel.Level3: return "-g3";
					case WasmDebugInfoLevel.None:
					default:
						return String.Empty;
				}
			}
		}

		private string MemoryModeArg
		{
			get
			{
				switch (_memoryMode)
				{
					case WasmMemoryMode.Memory64: return "-sMEMORY64=1";
					case WasmMemoryMode.Memory64Emulated: return "-sMEMORY64=2";
					case WasmMemoryMode.Default:
					default:
						return "-sMEMORY64=0";
				}
			}
		}

		protected static string? ClangPath;
		protected static string? ArPath;

		public static string LibExt = ".wasm";  // experimental - LLVMWasmBackend

		public bool EnableSIMD = false;
		public bool EnableMultithreading = true;
		public bool UseLLVMwasmBackend = false; // experimental
		public bool EnableTracing = false; // Debug option
		public bool Multithreading_UseOffscreenCanvas = true; // else use Offscreen_Framebuffer
		public bool EnableWebGPUDevTools = false;
		public bool Verbose = false;
		public bool EnableMinimalRuntime = false;
		private readonly bool _separateDebugFile = true;
		private readonly bool _enableEmdawnWebGPU = true;

		private readonly WasmDebugInfoLevel _debugInfo = WasmDebugInfoLevel.Level3;
		private readonly WasmMemoryMode _memoryMode = WasmMemoryMode.Memory64;
		private readonly string _overrideOptimizationLevel = String.Empty;

		/// <inheritdoc/>
		protected override int? DwarfVersion => 5;

		// verbose feedback
		delegate void VerbosePrint(CppConfiguration configuration, bool optimizeForSize, ILogger logger);  
		static VerbosePrint s_printOnce = new(PrintOnceOn); 
		static void PrintOnceOff(CppConfiguration configuration, bool optimizeForSize, ILogger logger) { }

		static void PrintOnceOn(CppConfiguration configuration, bool optimizeForSize, ILogger logger)
		{
			if (configuration == CppConfiguration.Debug)
			{
				logger.LogInformation("WasmToolChain: {Configuration} -O0 faster compile time", configuration);
			}
			else if (optimizeForSize)
			{
				logger.LogInformation("WasmToolChain: {Configuration} -Oz favor size over speed", configuration);
			}
			else if (configuration == CppConfiguration.Development)
			{
				logger.LogInformation("WasmToolChain: {Configuration} -O2 aggressive size and speed optimization", configuration);
			}
			else if (configuration == CppConfiguration.Shipping)
			{
				logger.LogInformation("WasmToolChain: {Configuration} -O3 favor speed over size", configuration);
			}

			s_printOnce = new VerbosePrint(PrintOnceOff); // clear
		}

		public WasmToolChain(FileReference? inProjectFile, ClangToolChainOptions toolchainOptions, ILogger inLogger)
			: base(toolchainOptions, inLogger)
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, inProjectFile?.Directory, UnrealTargetPlatform.Wasm);
			
			ini.GetBool("/Script/WasmPlatformEditor.WasmTargetSettings", "EnableSIMD", out EnableSIMD);
			ini.GetBool("/Script/WasmPlatformEditor.WasmTargetSettings", "EnableMultithreading", out EnableMultithreading);
			ini.GetBool("/Script/WasmPlatformEditor.WasmTargetSettings", "OffscreenCanvas", out Multithreading_UseOffscreenCanvas);
			ini.GetBool("/Script/WasmPlatformEditor.WasmTargetSettings", "LLVMWasmBackend", out UseLLVMwasmBackend);
			ini.GetBool("/Script/WasmPlatformEditor.WasmTargetSettings", "EnableTracing", out EnableTracing);
			ini.GetBool("/Script/WasmPlatformEditor.WasmTargetSettings", "Verbose", out Verbose);

			int debugInfoLevelVal = (int)_debugInfo;
			if (ini.GetInt32("/Script/WasmPlatformEditor.WasmTargetSettings", "DebugInfoLevel", out debugInfoLevelVal))
			{
				_debugInfo = (WasmDebugInfoLevel)debugInfoLevelVal;
			}

			int memoryModeVal = (int)_memoryMode;
			if (ini.GetInt32("/Script/WasmPlatformEditor.WasmTargetSettings", "MemoryMode", out memoryModeVal))
			{
				_memoryMode = (WasmMemoryMode)memoryModeVal;
			}

			if (UseLLVMwasmBackend)
			{
				LibExt = ".a";  // experimental - LLVMWasmBackend
			}

			Logger.LogInformation("WasmToolChain: EnableSIMD {EnableSIMD}", EnableSIMD);
			Logger.LogInformation("WasmToolChain: EnableMultithreading {EnableMultithreading}", EnableMultithreading);
			Logger.LogInformation("WasmToolChain: OffscreenCanvas {OffScreenCanvas}", Multithreading_UseOffscreenCanvas);
			Logger.LogInformation("WasmToolChain: LLVMWasmBackend {LLVMWasmBackend}", UseLLVMwasmBackend);
			Logger.LogInformation("WasmToolChain: EnableTracing {EnableTracing}", EnableTracing);
			Logger.LogInformation("WasmToolChain: MemoryMode {MemoryMode}", _memoryMode);
			Logger.LogInformation("WasmToolChain: DebugLevel {DebugLevel}", DebugLevelArg);

			s_printOnce = new VerbosePrint(PrintOnceOn); // reset
			//string TempDir = WasmSDKInfo.SetupEmscriptenTemp();
			//WasmSDKInfo.SetUpEmscriptenConfigFile();

			if (Environment.GetEnvironmentVariable("EMSDK") == null) // If EMSDK is present, Emscripten is already configured by the developer
			{
				// If not using preset emsdk, configure our generated .emscripten config, instead of autogenerating one in the user's home directory.
				//Environment.SetEnvironmentVariable("EM_CONFIG", WasmSDKInfo.DOT_EMSCRIPTEN);
				//Environment.SetEnvironmentVariable("EM_CACHE", WasmSDKInfo.EMSCRIPTEN_CACHE);
				//Environment.SetEnvironmentVariable("EMCC_TEMP_DIR", TempDir);
			}

			Logger.LogInformation("Setting Emscripten SDK: located in {SDKBasePath}", WasmSDKInfo.SDKBasePath);

			WasmPlatformSDK sdk = (WasmPlatformSDK)UEBuildPlatformSDK.GetSDKForPlatform("Wasm")!;
			ClangPath = WasmPlatformSDK.GetClangPath();
			ArPath = WasmPlatformSDK.GetArPath();

			Logger.LogInformation("*** Emscripten Config File: {ConfigFilePath}", Environment.GetEnvironmentVariable("EM_CONFIG"));
		}

		class WasmToolChainInfo : ClangToolChainInfo
		{
			public WasmToolChainInfo(FileReference clang, FileReference archiver, ILogger logger)
				: base(new DirectoryReference(WasmPlatformSDK.GetEMSDKRoot()!), clang, archiver, logger)
			{ }
			protected override string QueryClangVersionString() => Utils.RunLocalProcessAndReturnStdOut(Clang.FullName, "-v", null);
			protected override string QueryArchiverVersionString() => Utils.RunLocalProcessAndReturnStdOut(Archiver.FullName, "-v", null);
		}

		protected override ClangToolChainInfo GetToolChainInfo()
		{
			return new WasmToolChainInfo(new(ClangPath!), new(ArPath!), Logger);
		}

		public override CppCompileEnvironment CreateSharedResponseFile(CppCompileEnvironment compileEnvironment, FileReference outResponseFile, IActionGraphBuilder graph)
		{
			// Seems like Wasm clang toolchain does not handle response files including response files
			return compileEnvironment;
		}

		protected override FileItem GetCompileArguments_FileType(CppCompileEnvironment compileEnvironment, FileItem sourceFile, DirectoryReference outputDir, List<string> arguments, Action compileAction, CPPOutput compileResult)
		{
			compileAction.CanExecuteRemotelyWithXGE = false;
			compileAction.CanExecuteInUBA = false;
			return base.GetCompileArguments_FileType(compileEnvironment, sourceFile, outputDir, arguments, compileAction, compileResult);
		}

		protected override void GetCompileArguments_WarningsAndErrors(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_WarningsAndErrors(compileEnvironment, arguments);

			// it seems like no other platform gets these, but there are a LOT
			arguments.Add("-Wno-shorten-64-to-32");

			// Some metasound code is tripping this
			arguments.Add("-Wno-extra-qualification");

			// Debug build tripped this
			arguments.Add("-Wno-ignored-attributes");
			arguments.Add("-Wno-vla-cxx-extension");

			arguments.Add("-Wno-deprecated-literal-operator");
			arguments.Add("-Wno-unused-result");
			arguments.Add("-Wno-unused-value");
			arguments.Add("-Wno-nontrivial-memcall");
			arguments.Add("-Wno-unknown-warning-option");
			arguments.Add("-Wno-character-conversion");
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Debugging(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_Debugging(compileEnvironment, arguments);

			if (!String.IsNullOrEmpty(DebugLevelArg))
			{
				arguments.Remove("-g");
				arguments.Remove("-gline-tables-only");
				arguments.Add(DebugLevelArg);
			}
		}

		protected override void GetCompileArguments_Global(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_Global(compileEnvironment, arguments);

			arguments.Add("-sDISABLE_EXCEPTION_CATCHING=1");
			arguments.Add("-sDISABLE_EXCEPTION_THROWING=1");
			arguments.Add("-sWASM_OBJECT_FILES=1");
			arguments.Add("-DWASMFS=1");

			bool optimizeForSize = false;
			s_printOnce(compileEnvironment.Configuration, optimizeForSize, Logger);

			AddCommonCompileAndLinkArguments(arguments);
			
			if (EnableTracing)
			{
				arguments.Add("-D__EMSCRIPTEN_TRACING__");
			}
		}

		protected override void GetCompileArguments_Optimizations(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_Optimizations(compileEnvironment, arguments);

			string optimizationLevel;
			if (compileEnvironment.OptimizeCode)
			{
				switch(compileEnvironment.OptimizationLevel)
				{
					case OptimizationMode.Size:
						optimizationLevel = "-Oz";
						break;
					case OptimizationMode.SizeAndSpeed:
						optimizationLevel = "-O3";
						break;
					case OptimizationMode.Speed:
						optimizationLevel = "-O2";
						break;
					default:
						optimizationLevel = "-O1";
						break;
				}
			}
			else
			{
				optimizationLevel = "-O0";
			}

			if (!String.IsNullOrEmpty(_overrideOptimizationLevel))
			{
				optimizationLevel = $"-{_overrideOptimizationLevel}";
			}

			if (!String.IsNullOrEmpty(optimizationLevel))
			{
				arguments.Add(optimizationLevel);
			}
		}

		protected void AddCommonCompileAndLinkArguments(List<string> arguments)
		{
			arguments.Add(MemoryModeArg);
			arguments.Add("-Wno-experimental");

			if(_enableEmdawnWebGPU && TargetRules != null)
			{
				//FileReference PortPath = FileReference.Combine(new DirectoryReference(TargetRules.WasmPlatform.PlatformThirdPartySourceDirectory), "Dawn", "emdawnwebgpu_pkg", "emdawnwebgpu.port.py");
				//Arguments.Add($"--use-port=emdawnwebgpu");
			}

			if (_separateDebugFile)
			{
				arguments.Add("-gsplit-dwarf");
				arguments.Add("-gseparate-dwarf");
			}

			if (EnableSIMD)
			{
				// JavaScript option overrides (see src/settings.js)
				arguments.Add("-msimd128");
				arguments.Add("-DPLATFORM_ENABLE_VECTORINTRINSICS=1");
				arguments.Add("-msse2");
				arguments.Add("-msse3");
				arguments.Add("-mssse3");
				arguments.Add("-msse4.1");
				arguments.Add("-msse4.2");
				arguments.Add("-mrelaxed-simd");
			}
			else
			{
				arguments.Add("-DPLATFORM_ENABLE_VECTORINTRINSICS=0");
			}

			if (EnableWebGPUDevTools)
			{
				arguments.Add("-DENABLE_WEBGPU_DEVTOOLS=1");
			}

			if (EnableMultithreading)
			{
				arguments.Add("-sUSE_PTHREADS=1");
				arguments.Add("-DEXPERIMENTAL_OPENGL_RHITHREAD=0");
			}
			else
			{
				arguments.Add("-sUSE_PTHREADS=0");
			}

			// Expect that Emscripten SDK has been properly set up ahead in time (with emsdk and prebundled toolchains this is always the case)
			// This speeds up builds a tiny bit.
			Environment.SetEnvironmentVariable("EMCC_SKIP_SANITY_CHECK", "1");

			// enable verbose mode
			if (Verbose)
			{
				arguments.Add("-v"); // useful for path hunting issues
				arguments.Add("-DVERBOSE=1");
			}
		}

		private enum WasmRuntimeStreamingType
		{
			None = 0,
			StreamingCompilation,
			StreamingInstantiation
		}

		protected override void GetLinkArguments_Optimizations(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.GetLinkArguments_Optimizations(linkEnvironment, arguments);

			arguments.Remove("-Wl,--icf=all"); // unsupported by wasm-ld
		}

		protected override void GetLinkArguments_Debugging(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.GetLinkArguments_Debugging(linkEnvironment, arguments);

			bool isDebugOrDevelopment = linkEnvironment.Configuration == CppConfiguration.Debug || linkEnvironment.Configuration == CppConfiguration.Development;

			if (isDebugOrDevelopment)
			{
				// As a lightweight alternative, just retain function names in output.
				arguments.Add("--profiling-funcs");
			}

			// Emit a .symbols map file of the minified function names. (on -g2 builds this has no effect)
			arguments.Add("--emit-symbol-map");

			// <Game>.js.symbols is redundant if -g2 is passed (i.e. --emit-symbol-map gets ignored)
			if (linkEnvironment.CreateDebugInfo || !String.IsNullOrEmpty(DebugLevelArg))
			{
				const string DefaultDebugInfoLevel = "-g";
				string arg = String.IsNullOrEmpty(DebugLevelArg) ? DefaultDebugInfoLevel : DebugLevelArg;
				arguments.Add(arg);
			}

			if (isDebugOrDevelopment)
			{
				arguments.Add("-gsource-map");
			}
		}

		protected override void GetLinkArguments_Global(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.GetLinkArguments_Global(linkEnvironment, arguments);
			AddCommonCompileAndLinkArguments(arguments);

			// If enabled - uses minimal sized runtime without POSIX features, Module, preRun/preInit/etc.,
			// Emscripten built-in XHR loading or library_browser.js. Enable this setting to target the
			// smallest code size possible.
			// Not too useful in scope of UE5 for now, but adding option anyway. 
			if (EnableMinimalRuntime)
			{
				arguments.Add("-sMINIMAL_RUNTIME=1");
				const WasmRuntimeStreamingType DefaultMinimalStreamType = WasmRuntimeStreamingType.StreamingInstantiation;
				WasmRuntimeStreamingType streamType = DefaultMinimalStreamType;
				switch (streamType)
				{
					case WasmRuntimeStreamingType.StreamingCompilation:
						arguments.Add("-sMINIMAL_RUNTIME_STREAMING_WASM_COMPILATION");
						break;
					case WasmRuntimeStreamingType.StreamingInstantiation:
						arguments.Add("-sMINIMAL_RUNTIME_STREAMING_WASM_INSTANTIATION");
						break;
					case WasmRuntimeStreamingType.None:
					default:
						break;
				}
			}

			//Arguments.Add("-sLOAD_SOURCE_MAP");
			
			if (EnableTracing)
			{
				arguments.Add("--tracing");
				arguments.Add("-D__EMSCRIPTEN_TRACING__");
			}

			arguments.Add("-sWASM=1");
			arguments.Add("--no-wasm-opt");

			if (linkEnvironment.Configuration == CppConfiguration.Debug)
			{
				arguments.Add("-sASSERTIONS=1");
			}

			if (linkEnvironment.Configuration == CppConfiguration.Debug || linkEnvironment.Configuration == CppConfiguration.Development)
			{
				// In non-shipping builds, don't run ctol evaller, it can take a bit of extra time.
				arguments.Add("-sEVAL_CTORS=0");
			}

			// emscripten memory
			arguments.Add("-sALLOW_MEMORY_GROWTH=1");
			arguments.Add("-sMAXIMUM_MEMORY=10737418240");
			arguments.Add("-sMIN_NODE_VERSION=230000");
			arguments.Add("-sINITIAL_MEMORY=81920000");
			arguments.Add("-sENVIRONMENT=web,webview,worker,node");

			if (EnableMultithreading)
			{
				// NOTE: browsers needs to temporarly have some flags set:
				//  https://github.com/kripken/emscripten/wiki/Pthreads-with-WebAssembly
				//  https://kripken.github.io/emscripten-site/docs/porting/pthreads.html
				arguments.Add("-pthread");
				arguments.Add("-sPTHREAD_POOL_SIZE=16");
				arguments.Add("-sSTACK_SIZE=2MB");
				arguments.Add("-sDEFAULT_PTHREAD_STACK_SIZE=1MB");
				if (!EnableWebGPUDevTools)
				{
					arguments.Add("-sPROXY_TO_PTHREAD=1");
				}
			}

			// Embind
			arguments.Add("-lembind");

			// WebGPU
			if(_enableEmdawnWebGPU)
			{
				// If using WebGPU port like emdawn,
				// we need to disable Emscripten's WebGPU
				//Arguments.Add("-sUSE_WEBGPU=0"); 
			}
			else
			{
				//Arguments.Add("-sUSE_WEBGPU=0");
			}

			arguments.Add("-sOFFSCREENCANVAS_SUPPORT=1");
			arguments.Add("-sOFFSCREENCANVASES_TO_PTHREAD='#canvas'");
			arguments.Add("-sEXPORTED_FUNCTIONS=\"['_main', '_on_fatal', '_UE_ConsoleCommand']\""); // Export console command handler. Export main func too because default exports ( e.g Main ) are overridden if we use custom exported functions.
			arguments.Add("-sEXPORTED_RUNTIME_METHODS=\"['ccall', 'writeAsciiToMemory', 'stackTrace']\"");
			arguments.Add("-sERROR_ON_UNDEFINED_SYMBOLS=0");
			arguments.Add("-s NO_EXIT_RUNTIME=1");

			// Emscripten Filesystem
			arguments.Add("-sCASE_INSENSITIVE_FS=1");
			arguments.Add("-sFORCE_FILESYSTEM=1");
			arguments.Add("-sWASMFS=1");
			arguments.Add("-lwasmfs");
			arguments.Add("-lopfs.js"); // Links to OPFS lib
			arguments.Add("-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE='$stringToUTF8OnStack'");
			arguments.Add($"--post-js {Unreal.EngineDirectory.FullName.Replace("\\", "/", StringComparison.Ordinal)}/Platforms/Wasm/Build/TemplateFiles/UE_FunctionFixup.js");

			// needed this with ue5 era em
			//Arguments.Add("-sUSE_OFFSET_CONVERTER");
			arguments.Add("-Wl,--error-limit=0");
		}

		string GetLinkArguments(LinkEnvironment linkEnvironment)
		{
			string result = "";

			List<string> globalArguments = [];
			GetLinkArguments_Global(linkEnvironment, globalArguments);
			if (globalArguments.Count > 0)
			{
				result += " ";
				result += String.Join(' ', globalArguments);
			}

			return result;
		}

		public override FileItem LinkFiles(LinkEnvironment linkEnvironment, bool buildImportLibraryOnly, IActionGraphBuilder graph)
		{
			FileItem outputFile;
			FileReference toolPath = (linkEnvironment.IsBuildingLibrary) ? Info.Archiver : Info.Clang;
			string toolVersion = (linkEnvironment.IsBuildingLibrary) ? Info.ArchiverVersionString : Info.ClangVersionString;

			Action linkAction = graph.CreateAction(ActionType.Link);

			// response file contents
			List<string> responseLines = [ GetLinkArguments(linkEnvironment) ];

			outputFile = FileItem.GetItemByFileReference(linkEnvironment.OutputFilePath);
			linkAction.ProducedItems.Add(outputFile);
			responseLines.Add(String.Format(" -o \"{0}\"", outputFile.AbsolutePath));
			Logger.LogInformation("XXX: -o {OutputPath}", outputFile.AbsolutePath);

			linkAction.CommandDescription = "Link";
			linkAction.WorkingDirectory = Unreal.EngineSourceDirectory;
			linkAction.CommandPath = toolPath;
			linkAction.CommandVersion = toolVersion;
			linkAction.CommandArguments = "-v";

			// Disable UBA
			linkAction.CanExecuteRemotelyWithXGE = false;
			linkAction.CanExecuteInUBA = false;

			foreach (FileItem inputFile in linkEnvironment.InputFiles)
			{
				responseLines.Add($" \"{inputFile}\"");
				linkAction.PrerequisiteItems.Add(inputFile);
			}
			foreach (FileReference inputFile in linkEnvironment.Libraries)
			{
				Logger.LogInformation("XXX: lib {LibraryPath}", inputFile);
				if (inputFile.HasExtension(".js"))
				{
					if (!inputFile.FullName.EndsWith("-externs.js", StringComparison.Ordinal))
					{
						responseLines.Add($" --js-library \"{inputFile}\"");
					}
					else
					{
						linkEnvironment.AdditionalArguments += $" --closure-args=--externs=\"{inputFile}\"";
					}
				}
				else
				{
					responseLines.Add($" \"{inputFile}\"");
				}
				linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(inputFile));
			}

			linkAction.StatusDescription = Path.GetFileName(outputFile.AbsolutePath);

			FileReference responseFileName = GetResponseFileName(linkEnvironment, outputFile);

			// this is needed when using EMCC_DEBUG_SAVE
			if (!FileReference.Exists(responseFileName))
			{
				DirectoryReference.CreateDirectory(responseFileName.Directory);
			}
			linkAction.ResponseFileContents = [.. responseLines];
			FileItem responseFileItem = graph.CreateIntermediateTextFile(responseFileName, linkAction.ResponseFileContents);

			linkAction.CommandArguments += $" @\"{responseFileName}\"";
			linkAction.PrerequisiteItems.Add(responseFileItem);
			return outputFile;
		}

		public override void ModifyBuildProducts(ReadOnlyTargetRules target, UEBuildBinary binary, IEnumerable<string> libraries, IEnumerable<UEBuildBundleResource> bundleResources, Dictionary<FileReference, BuildProductType> buildProducts)
		{
			base.ModifyBuildProducts(target, binary, libraries, bundleResources, buildProducts);

			// we need to include the generated .mem and .symbols file.
			if (binary.Type != UEBuildBinaryType.StaticLibrary)
			{
				buildProducts.Add(binary.OutputFilePath.ChangeExtension("wasm"), BuildProductType.RequiredResource);
				//if ( enableMultithreading )
				//{
				//	BuildProducts.Add(Binary.OutputFilePath + ".mem", BuildProductType.RequiredResource);
				//}
				buildProducts.Add(binary.OutputFilePath + ".symbols", BuildProductType.RequiredResource);
			}
		}
	};
}
