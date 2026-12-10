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
	class AndroidToolChain : ClangToolChain, IAndroidToolChain
	{
		// Minimum NDK API level to allow
		public const int MinimumNDKAPILevel = 26;
		public const int MinimumBestVersion = (28 << 24) | (0 << 16) | (3 << 8);
		public const string MinimumBestVersionString = "28.0.3";
		public const string FallbackBestVersionString = "36.1.0";

		// this is architectures with the dash, which we match in filenames that have inlined arch name
		public static readonly Dictionary<UnrealArch, string> AllCpuSuffixes = new()
		{
			{ UnrealArch.Arm64, "-arm64" },
			{ UnrealArch.X64,   "-x64" },
		};

		// short names for the above suffixes
		public static readonly Dictionary<string, string> ShortArchNames = new()
		{
			{ "", "" },
			{ "-arm64", "a8" },
			{ "-x64", "x6" },
		};

		public enum ClangSanitizer
		{
			None,
			Address,
			HwAddress,
			UndefinedBehavior,
			UndefinedBehaviorMinimal,
			Thread,
		};

		public static string GetCompilerOption(ClangSanitizer sanitizer)
		{
			switch (sanitizer)
			{
				case ClangSanitizer.Address: return "address";
				case ClangSanitizer.HwAddress: return "hwaddress";
				case ClangSanitizer.UndefinedBehavior:
				case ClangSanitizer.UndefinedBehaviorMinimal: return "undefined";
				case ClangSanitizer.Thread: return "thread";
				default: return "";
			}
		}

		// Version string from the Android specific build of clang. E.g in Android (6317467 based on r365631c1) clang version 9.0.8
		// this would be 6317467)
		protected static string? AndroidClangBuild;

		// architecture paths to use for filtering include and lib paths
		private static readonly Dictionary<UnrealArch, string[]> s_allFilterArchNames = new() {
			{ UnrealArch.Arm64, new string[] { "arm64", "arm64-v8a", "arm64-android" } },
			{ UnrealArch.X64,   new string[] { "x64", "x86_64", "x64-android" } },
			// using Default as a placeholder to remove old folders for arches we no longer support, but licensees may have in their Build rules that we need to strip out
			{ UnrealArch.Deprecated  , new string[] { "armv7", "armeabi-v7a", "arm-android", "x86", "x86-android" } }
		};

		private static readonly Dictionary<UnrealArch, string[]> s_librariesToSkip = new() {
			{ UnrealArch.Arm64, new string[] { "nvToolsExt", "nvToolsExtStub", "vorbisenc", } },
			{ UnrealArch.X64,   new string[] { "nvToolsExt", "nvToolsExtStub", "oculus", "OVRPlugin", "vrapi", "ovrkernel", "systemutils", "openglloader", "ovrplatformloader", "vorbisenc", } }
		};

		private static readonly Dictionary<UnrealArch, string[]> s_modulesToSkip = new() {
			{ UnrealArch.Arm64, Array.Empty<string>() },
			{ UnrealArch.X64,   new string[] { "OnlineSubsystemOculus", "OculusHMD", "OculusMR" } }
		};

		private static readonly Dictionary<UnrealArch, string[]> s_generatedModulesToSkip = new() {
			{ UnrealArch.Arm64, Array.Empty<string>() },
			{ UnrealArch.X64,   new string[] { "OculusEntitlementCallbackProxy", "OculusCreateSessionCallbackProxy", "OculusFindSessionsCallbackProxy", "OculusIdentityCallbackProxy", "OculusNetConnection", "OculusNetDriver", "OnlineSubsystemOculus_init" } }
		};

		public static string? NDKToolchainVersion { get; private set; }
		public static ulong NDKVersionInt { get; private set; }

		private static int s_clangVersionMajor = -1;
		private static int s_clangVersionMinor = -1;
		private static int s_clangVersionPatch = -1;

		/// <inheritdoc/>
		protected override int? DwarfVersion => 4;

		public static string GetClangVersionString()
		{
			return String.Format("{0}.{1}.{2}", s_clangVersionMajor, s_clangVersionMinor, s_clangVersionPatch);
		}

		public static bool IsNewNDKModel()
		{
			// Google changed NDK structure in r22+
			return NDKVersionInt >= 220000;
		}

		public static bool HasEmbeddedHWASanSupport()
		{
			return NDKVersionInt >= 260000;
		}

		public AndroidToolChain(FileReference? inProjectFile, ILogger inLogger)
			: this(inProjectFile, ClangToolChainOptions.None, inLogger)
		{
		}

		static DirectoryReference? s_gccToolchainPath;
		static DirectoryReference? s_sysrootPath;
		static string s_exeExtension = ".exe";

		public AndroidToolChain(FileReference? inProjectFile, ClangToolChainOptions toolchainOptions, ILogger inLogger)
			: base(toolchainOptions, inLogger)
		{
			Options = toolchainOptions;
			ProjectFile = inProjectFile;
			lock (CtorLock)
			{
				StaticInit(Logger);
			}

			// NDK setup (enforce minimum API level)
			int ndkApiLevel64Int = GetNdkApiLevelInt(MinimumNDKAPILevel);

			// toolchain params (note: use ANDROID=1 same as we define it)
			ToolchainLinkParamsArm64 = " --target=aarch64-none-linux-android" + ndkApiLevel64Int + " -DANDROID=1";
			ToolchainLinkParamsx64 = " --target=x86_64-none-linux-android" + ndkApiLevel64Int + " -DANDROID=1";

			ToolchainParamsArm64 = ToolchainLinkParamsArm64;
			ToolchainParamsx64 = ToolchainLinkParamsx64;

			if (!IsNewNDKModel())
			{
				// We need to manually provide -D__ANDROID_API__ for NDK versions prior to r22 only, for newer ones, --target=aarch64-none-linux-android + NDKApiLevel64Int does it for us
				ToolchainParamsArm64 += " -D__ANDROID_API__=" + ndkApiLevel64Int;
				ToolchainParamsx64 += " -D__ANDROID_API__=" + ndkApiLevel64Int;
			}

			ReadElfPath = Path.Combine(s_ndkPath!, @"toolchains/llvm", s_architecturePath!, @"bin/llvm-readelf" + s_exeExtension);
			ObjDumpPath = Path.Combine(s_ndkPath!, @"toolchains/llvm", s_architecturePath!, @"bin/llvm-objdump" + s_exeExtension);
		}

		static string? s_ndkPath;
		static string? s_architecturePath;

		static void StaticInit(ILogger logger)
		{
			if (s_ndkPath != null)
			{
				return;
			}

			s_ndkPath = AndroidPlatformSDK.GetNDKRoot(logger);

			// don't register if we don't have an NDKROOT specified
			if (String.IsNullOrEmpty(s_ndkPath))
			{
				throw new BuildException("NDKROOT is not specified; cannot use Android toolchain.");
			}

			s_ndkPath = s_ndkPath.Replace("\"", "", StringComparison.Ordinal);

			string architecturePathWindows32 = @"prebuilt/windows";
			string architecturePathWindows64 = @"prebuilt/windows-x86_64";
			string architecturePathMac = @"prebuilt/darwin-x86_64";
			string architecturePathLinux = @"prebuilt/linux-x86_64";

			if (Directory.Exists(Path.Combine(s_ndkPath, @"toolchains/llvm", architecturePathWindows64)))
			{
				logger.LogDebug("        Found Windows 64 bit versions of toolchain");
				s_architecturePath = architecturePathWindows64;
			}
			else if (Directory.Exists(Path.Combine(s_ndkPath, @"toolchains/llvm", architecturePathWindows32)))
			{
				logger.LogDebug("        Found Windows 32 bit versions of toolchain");
				s_architecturePath = architecturePathWindows32;
			}
			else if (Directory.Exists(Path.Combine(s_ndkPath, @"toolchains/llvm", architecturePathMac)))
			{
				logger.LogDebug("        Found Mac versions of toolchain");
				s_architecturePath = architecturePathMac;
				s_exeExtension = "";
			}
			else if (Directory.Exists(Path.Combine(s_ndkPath, @"toolchains/llvm", architecturePathLinux)))
			{
				logger.LogDebug("        Found Linux versions of toolchain");
				s_architecturePath = architecturePathLinux;
				s_exeExtension = "";
			}
			else
			{
				throw new BuildException("Couldn't find 32-bit or 64-bit versions of the Android toolchain with NDKROOT: " + s_ndkPath);
			}

			// get the installed version (in the form r10e and 100500)
			UEBuildPlatformSDK sdk = UEBuildPlatform.GetSDK(UnrealTargetPlatform.Android)!;
			NDKToolchainVersion = sdk.GetInstalledVersion();
			sdk.TryConvertVersionToInt(NDKToolchainVersion, out ulong ndkVersionIntTemp);
			NDKVersionInt = ndkVersionIntTemp;

			// figure out clang version (will live in toolchains/llvm from NDK 21 forward
			if (Directory.Exists(Path.Combine(s_ndkPath, @"toolchains/llvm")))
			{
				// look for version in AndroidVersion.txt (fail if not found)
				string versionFilename = Path.Combine(s_ndkPath, @"toolchains/llvm", s_architecturePath, "AndroidVersion.txt");
				if (!File.Exists(versionFilename))
				{
					throw new BuildException("Cannot find supported Android toolchain");
				}
				string[] versionFile = File.ReadAllLines(versionFilename);
				string[] versionParts = versionFile[0].Split('.');
				s_clangVersionMajor = Int32.Parse(versionParts[0]);
				s_clangVersionMinor = (versionParts.Length > 1) ? Int32.Parse(versionParts[1]) : 0;
				s_clangVersionPatch = (versionParts.Length > 2) ? Int32.Parse(versionParts[2]) : 0;
			}
			else
			{
				throw new BuildException("Cannot find supported Android toolchain with NDKPath:" + s_ndkPath);
			}

			// set up the path to our toolchains
			ClangPath = Utils.CollapseRelativeDirectories(Path.Combine(s_ndkPath, @"toolchains/llvm", s_architecturePath, @"bin/clang++" + s_exeExtension));

			// Android (6317467 based on r365631c1) clang version 9.0.8 
			string androidClangBuildTmp = Utils.RunLocalProcessAndReturnStdOut(ClangPath, "--version", logger);
			try
			{
				AndroidClangBuild = Regex.Match(androidClangBuildTmp, @"(\w+) based on").Groups[1].ToString();
				if (String.IsNullOrEmpty(AndroidClangBuild))
				{
					AndroidClangBuild = Regex.Match(androidClangBuildTmp, @"(\w+), based on").Groups[1].ToString();
				}
			}
			catch
			{
				logger.LogWarning("Failed to retreive build version from {AndroidClangBuild}", AndroidClangBuild);
				AndroidClangBuild = "unknown";
			}

			// use lld for r21+
			ArPathArm64 = Utils.CollapseRelativeDirectories(Path.Combine(s_ndkPath, @"toolchains/llvm", s_architecturePath, @"bin/llvm-ar" + s_exeExtension));
			ArPathx64 = ArPathArm64;

			s_gccToolchainPath = DirectoryReference.FromString(Path.Combine(s_ndkPath!, @"toolchains/llvm", s_architecturePath!))!;
			s_sysrootPath = DirectoryReference.FromString(Path.Combine(s_ndkPath!, @"toolchains/llvm", s_architecturePath!, "sysroot").Replace("\\", "/", StringComparison.Ordinal))!;
		}

		public bool Equals(FileReference? inProjectFile, ILogger inLogger)
		{
			return ProjectFile == inProjectFile && Logger == inLogger;
		}

		IEnumerable<string> AdditionalPaths(CppRootPaths roots)
		{
			return
			[
				$"--gcc-toolchain=\"{NormalizeCommandLinePath(s_gccToolchainPath!, roots)}\"",
				$"--sysroot=\"{NormalizeCommandLinePath(s_sysrootPath!, roots)}\"",
			];
		}

		protected override ClangToolChainInfo GetToolChainInfo()
		{
			return new ClangToolChainInfo(DirectoryReference.FromString(AndroidPlatformSDK.GetNDKRoot(Logger)), new(ClangPath!), new(ArPathArm64!), Logger);
		}

		public static string GetGLESVersion(bool buildForES31)
		{
			string glesVersion = "0x00030000";

			if (buildForES31)
			{
				glesVersion = "0x00030002";
			}

			return glesVersion;
		}

		private bool BuildWithHiddenSymbolVisibility()
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android);
			return ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bBuildWithHiddenSymbolVisibility", out bool build) && build;
		}

		internal static bool CompressDebugSymbols(FileReference? projectFile)
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(projectFile), UnrealTargetPlatform.Android);
			return ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bCompressDebugSymbols", out bool build) && build;
		}

		internal static bool DisableFunctionDataSections(FileReference? projectFile)
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(projectFile), UnrealTargetPlatform.Android);
			return ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bDisableFunctionDataSections", out bool disableFunctionDataSections) && disableFunctionDataSections;
		}

		private bool EnableAdvancedBinaryCompression()
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android);
			return ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bEnableAdvancedBinaryCompression", out bool enableAdvancedBinaryCompression) && enableAdvancedBinaryCompression;
		}

		private bool DisableStackProtector()
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android);
			return ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bDisableStackProtector", out bool disableStackProtector) && disableStackProtector;
		}

		private bool DisableLibCppSharedDependencyValidation()
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android);
			return ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bDisableLibCppSharedDependencyValidation", out bool disableLibCppSharedDependencyValidation) && disableLibCppSharedDependencyValidation;
		}

		private static FileReference GetVersionScriptFileName(LinkEnvironment linkEnvironment)
		{
			return FileReference.Combine(linkEnvironment.IntermediateDirectory!, "ExportSymbols.ldscript");
		}

		public int GetNdkApiLevelInt(int minNdk = MinimumNDKAPILevel)
		{
			string ndkVersion = GetNdkApiLevel();
			int ndkVersionInt = minNdk;
			if (ndkVersion.Contains('-', StringComparison.Ordinal))
			{
				int version;
				if (Int32.TryParse(ndkVersion.AsSpan(ndkVersion.LastIndexOf('-') + 1), out version))
				{
					if (version > ndkVersionInt)
					{
						ndkVersionInt = version;
					}
				}
			}
			return ndkVersionInt;
		}

		public ulong GetNdkVersionInt() => NDKVersionInt;

		public static int GetClangVersionMajor() => s_clangVersionMajor;

		class MinMax
		{
			internal bool _platformsValid = false;
			internal int _minPlatform = -1;
			internal int _maxPlatform = -1;
		}
		static readonly ConcurrentDictionary<string, Lazy<MinMax>> s_cachedMinMax = [];

		private static bool ReadMinMaxPlatforms(string platformsFilename, out int minPlatform, out int maxPlatform)
		{
			MinMax minMax = s_cachedMinMax.GetOrAdd(platformsFilename, new Lazy<MinMax>(() =>
			{
				MinMax minMax = new();

				// try to read it
				try
				{
					JsonObject? platformsObj = null;
					if (JsonObject.TryRead(new FileReference(platformsFilename), out platformsObj))
					{
						minMax._platformsValid = platformsObj.TryGetIntegerField("min", out minMax._minPlatform) && platformsObj.TryGetIntegerField("max", out minMax._maxPlatform);
					}
				}
				catch (Exception)
				{
				}
				return minMax;
			})).Value;

			minPlatform = minMax._minPlatform;
			maxPlatform = minMax._maxPlatform;
			return minMax._platformsValid;
		}

		//This doesn't take into account SDK version overrides in packaging
		public int GetMinSdkVersion()
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android);
			// TODO: Should this check the return value and return `MinimumNDKAPILevel` if false?
			ini.GetInt32("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "MinSDKVersion", out int minSDKVersion);
			return minSDKVersion;
		}

		protected virtual bool ValidateNDK(string platformsFilename, string apiString)
		{
			int minPlatform, maxPlatform;
			if (!ReadMinMaxPlatforms(platformsFilename, out minPlatform, out maxPlatform))
			{
				return false;
			}

			if (apiString.Contains('-', StringComparison.Ordinal))
			{
				int version;
				if (Int32.TryParse(apiString.AsSpan(apiString.LastIndexOf('-') + 1), out version))
				{
					return (version >= minPlatform && version <= maxPlatform);
				}
			}
			return false;
		}

		public virtual string GetNdkApiLevel()
		{
			// ask the .ini system for what version to use
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android);
			string ndkLevel;
			ini.GetString("/Script/AndroidPlatformEditor.AndroidSDKSettings", "NDKAPILevel", out ndkLevel!);

			// check for project override of NDK API level
			string projectNDKLevel;
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "NDKAPILevelOverride", out projectNDKLevel!);
			projectNDKLevel = projectNDKLevel.Trim();
			if (!String.IsNullOrEmpty(projectNDKLevel))
			{
				ndkLevel = projectNDKLevel;
			}

			string platformsFilename = Environment.ExpandEnvironmentVariables("%NDKROOT%/meta/platforms.json");
			FileItem platformsJsonFile = FileItem.GetItemByPath(platformsFilename);
			if (!platformsJsonFile.Exists)
			{
				throw new BuildException("No NDK platforms found in {0}", platformsFilename);
			}

			if (ndkLevel == "latest")
			{
				if (!ReadMinMaxPlatforms(platformsFilename, out _, out int maxPlatform))
				{
					throw new BuildException("No NDK platforms found in {0}", platformsFilename);
				}

				ndkLevel = "android-" + maxPlatform.ToString();
			}

			// validate the platform NDK is installed
			if (!ValidateNDK(platformsFilename, ndkLevel))
			{
				throw new BuildException("The NDK API requested '{0}' not installed in {1}", ndkLevel, platformsFilename);
			}

			return ndkLevel;
		}

		public static string GetLargestApiLevel()
		{
			string platformsFilename = Environment.ExpandEnvironmentVariables("%NDKROOT%/meta/platforms.json");
			if (!File.Exists(platformsFilename))
			{
				throw new BuildException("No NDK platforms found in {0}", platformsFilename);
			}

			if (!ReadMinMaxPlatforms(platformsFilename, out _, out int maxPlatform))
			{
				throw new BuildException("No NDK platforms found in {0}", platformsFilename);
			}

			return "android-" + maxPlatform.ToString();
		}

		protected override void GetCompileArguments_IncludePaths(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			// Filter out paths that are not meant for this architecture
			// @todo can remove this when we only add paths properly for architecture
			foreach (DirectoryReference dir in compileEnvironment.UserIncludePaths)
			{
				if (IsDirectoryForArch(dir.FullName, compileEnvironment.Architecture))
				{
					arguments.Add(GetUserIncludePathArgument(dir, compileEnvironment));
				}
			}

			foreach (DirectoryReference dir in compileEnvironment.SystemIncludePaths)
			{
				if (IsDirectoryForArch(dir.FullName, compileEnvironment.Architecture))
				{
					arguments.Add(GetSystemIncludePathArgument(dir, compileEnvironment));
				}
			}
		}

		/// <inheritdoc/>
		protected override string EscapePreprocessorDefinition(string definition)
		{
			return definition.Contains('"', StringComparison.Ordinal) ? definition.Replace("\"", "\\\"", StringComparison.Ordinal) : definition;
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_WarningsAndErrors(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_WarningsAndErrors(compileEnvironment, arguments);

			// @todo unlikely all needed
			arguments.Add("-Wno-unknown-warning-option");   // Clang has been forked for Android - some warnings may not apply.
			arguments.Add("-Wno-local-type-template-args"); // engine triggers this
			arguments.Add("-Wno-return-type-c-linkage");    // needed for PhysX
			arguments.Add("-Wno-reorder");                  // member initialization order
			arguments.Add("-Wno-logical-op-parentheses");   // needed for external headers we can't change
			arguments.Add("-Wno-nonportable-include-path"); // not all of these are real
			arguments.Add("-Wno-extra-qualification");      // metasound DECLARE_METASOUND_xxx sometimes have redundant ::Metasound prefix
			arguments.Add("-Wno-shorten-64-to-32");         // too many right now, same on other platforms 
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Optimizations(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_Optimizations(compileEnvironment, arguments);

			// optimization level
			if (!compileEnvironment.OptimizeCode)
			{
				arguments.Add("-O0");
			}
			else
			{
				if (compileEnvironment.OptimizationLevel == OptimizationMode.Size)
				{
					arguments.Add("-Oz");
				}
				else if (compileEnvironment.OptimizationLevel == OptimizationMode.SizeAndSpeed)
				{
					arguments.Add("-Os");
				}
				else
				{
					if (compileEnvironment.PGOOptimize || compileEnvironment.PGOProfile)
					{
						// -Os tends to be both faster and smaller than -O3 when PGO is enabled
						arguments.Add("-Os");
					}
					else
					{
						arguments.Add("-O3");
						arguments.Add("-mno-outline");  // Explicitly disable functions outlining
					}
				}
			}

			arguments.Add("-fdebug-types-section");
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Architecture(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_Architecture(compileEnvironment, arguments);

			arguments.AddRange(AdditionalPaths(compileEnvironment.RootPaths));

			if (compileEnvironment.Architecture == UnrealArch.Arm64)
			{
				arguments.Add(ToolchainParamsArm64);
				arguments.Add("-D__arm64__");            // for some reason this isn't defined and needed for PhysX
				arguments.Add("-DPLATFORM_ANDROID_ARM64=1");
				arguments.Add("-march=armv8-a");
			}
			else if (compileEnvironment.Architecture == UnrealArch.X64)
			{
				arguments.Add(ToolchainParamsx64);
				arguments.Add("-DPLATFORM_ANDROID_X64=1");
				arguments.Add("-fno-omit-frame-pointer");
				arguments.Add("-march=atom");
			}
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Debugging(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_Debugging(compileEnvironment, arguments);

			if (!DisableStackProtector())
			{
				arguments.Add("-fstack-protector-strong");  // Emits extra code to check for buffer overflows
			}

			// Add flags for on-device debugging
			if (compileEnvironment.Configuration == CppConfiguration.Debug)
			{
				arguments.Add("-fno-omit-frame-pointer");   // Disable removing the save/restore frame pointer for better debugging
				arguments.Add("-fno-function-sections");    // Improve breakpoint location
			}

			// Some switches interfere with on-device debugging
			if (compileEnvironment.Configuration != CppConfiguration.Debug && !DisableFunctionDataSections(ProjectFile))
			{
				arguments.Add("-ffunction-sections");   // Places each function in its own section of the output file, linker may be able to perform opts to improve locality of reference
				arguments.Add("-fdata-sections");       // Places each data item in its own section of the output file, linker may be able to perform opts to improve locality of reference
			}
		}

		/// <inheritdoc/>
		protected override void GetCompilerArguments_Sanitizers(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			// TODO: Reconcile with base
			//base.GetCompilerArguments_Sanitizers(CompileEnvironment, Arguments);

			ClangSanitizer sanitizer = BuildWithSanitizer();
			if (sanitizer != ClangSanitizer.None)
			{
				arguments.Add("-fsanitize=" + GetCompilerOption(sanitizer));

				if (sanitizer == ClangSanitizer.Address || sanitizer == ClangSanitizer.HwAddress)
				{
					arguments.Add("-fno-omit-frame-pointer");
				}
			}

			//string? SanitizerMode = Environment.GetEnvironmentVariable("ENABLE_ADDRESS_SANITIZER");
			//if ((SanitizerMode != null && SanitizerMode == "YES") || (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer)))
			//{
			//	Arguments.Add("-fsanitize=address -fno-omit-frame-pointer");
			//}

			//string? UndefSanitizerMode = Environment.GetEnvironmentVariable("ENABLE_UNDEFINED_BEHAVIOR_SANITIZER");
			//if ((UndefSanitizerMode != null && UndefSanitizerMode == "YES") || (Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer)))
			//{
			//	Arguments.Add("-fsanitize=undefined -fno-sanitize=bounds,enum,return,float-divide-by-zero");
			//}

			//if (Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer))
			//{
			//	Arguments.Add("-fsanitize=thread");
			//}

			//if (Options.HasFlag(ClangToolChainOptions.EnableMemorySanitizer))
			//{
			//	Arguments.Add("-fsanitize=memory");
			//}
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Global(CppCompileEnvironment compileEnvironment, List<string> arguments)
		{
			base.GetCompileArguments_Global(compileEnvironment, arguments);

			// NDK setup (enforce minimum API level)
			int ndkApiLevel64Int = GetNdkApiLevelInt(21);       // deliberately use 21 minimum to force NDKApiLevel64Bit to update if below minimum
			string ndkApiLevel64Bit = GetNdkApiLevel();
			if (ndkApiLevel64Int < MinimumNDKAPILevel)
			{
				ndkApiLevel64Int = MinimumNDKAPILevel;
				ndkApiLevel64Bit = "android-" + MinimumNDKAPILevel;
			}

			Log.TraceInformationOnce("Compiling Native 64-bit code with NDK API '{0}'", ndkApiLevel64Bit);

			if (BuildWithHiddenSymbolVisibility())
			{
				arguments.Add("-fvisibility=hidden");
				arguments.Add("-fvisibility-inlines-hidden");
				//TODO: add when Android's clang will support this
				//Arguments.Add("-fvisibility-inlines-hidden-static-local-var");
			}

			arguments.Add(GetRTTIFlag(compileEnvironment));
			arguments.Add("-no-canonical-prefixes");
			arguments.Add("-fno-PIE");
			arguments.Add("-funwind-tables");           // Just generates any needed static data, affects no code
			arguments.Add("-fPIC");                     // Generates position-independent code (PIC) suitable for use in a shared library
			arguments.Add("-fno-strict-aliasing");      // Prevents unwanted or invalid optimizations that could produce incorrect code
			arguments.Add("-fno-short-enums");          // Do not allocate to an enum type only as many bytes as it needs for the declared range of possible values
			arguments.Add("-fforce-emit-vtables");      // Helps with devirtualization
			arguments.Add("-D_FORTIFY_SOURCE=2");       // FORTIFY default
			arguments.Add($"-DPLATFORM_USED_NDK_VERSION_INTEGER={ndkApiLevel64Int}");       // NDK version
		}

		/// <inheritdoc/>
		protected override FileItem GetCompileArguments_FileType(CppCompileEnvironment compileEnvironment, FileItem sourceFile, DirectoryReference outputDir, List<string> arguments, Action compileAction, CPPOutput compileResult)
		{
			FileItem targetFile = base.GetCompileArguments_FileType(compileEnvironment, sourceFile, outputDir, arguments, compileAction, compileResult);

			string extension = Path.GetExtension(sourceFile.AbsolutePath).ToUpperInvariant();
			if (extension == ".C")
			{
				// The NDK native glue is no longer force-added (engine copy in Launch exports with JNIEXPORT), so its
				// -fvisibility exception is gone.
				// remove any PCH includes - mostly for the force-added .c files in Launch as those will attempt to have the PCH used that was made with .cpp language
				arguments.RemoveAll(x => x.StartsWith("-include-pch", StringComparison.Ordinal));
			}

			return targetFile;
		}

		protected override void GetLinkArguments_Sanitizers(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			ClangSanitizer sanitizer = BuildWithSanitizer();
			if (sanitizer != ClangSanitizer.None)
			{
				arguments.Add($"-fsanitize={GetCompilerOption(sanitizer)}");
			}
		}

		protected override void GetLinkArguments_Debugging(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.GetLinkArguments_Debugging(linkEnvironment, arguments);

			if (!linkEnvironment.CreateDebugInfo)
			{
				arguments.Add("-Wl,--strip-debug");
			}
		}

		protected virtual string GetLinkArguments(LinkEnvironment linkEnvironment, UnrealArch architecture, IActionGraphBuilder graph)
		{
			string result = String.Join(' ', AdditionalPaths(linkEnvironment.RootPaths));

			//Result += " -nostdlib";
			result += " -static-libstdc++";
			result += " -no-canonical-prefixes";
			result += " -shared";
			result += " -Wl,-Bsymbolic";
			result += " -Wl,--no-undefined";

			if (architecture == UnrealArch.X64)
			{
				result += ToolchainLinkParamsx64;
				result += " -march=atom";
			}
			else // if (Architecture == UnrealArch.Arm64)
			{
				result += ToolchainLinkParamsArm64;
				result += " -march=armv8-a";
			}

			if (linkEnvironment.Configuration == CppConfiguration.Shipping)
			{
				result += " -Wl,-O3";
			}

			result += " -Wl,-no-pie";

			// use lld as linker (requires llvm-strip)
			result += " -fuse-ld=lld";

			// make sure the DT_SONAME field is set properly (or we can a warning toast at startup on new Android)
			result += " -Wl,-soname,libUnreal.so";

			if (!linkEnvironment.AdditionalArguments.Contains("--version-script", StringComparison.Ordinal))
			{
				FileReference versionScriptFileName = GetVersionScriptFileName(linkEnvironment);
				// Make all symbols hidden (except new/delete operators and ones called from Java)
				graph.CreateIntermediateTextFile(versionScriptFileName, "{ global: _Znwm*; _Znam*; _ZdlPv*; _ZdaPv*; Java_*; ANativeActivity_onCreate; JNI_OnLoad; local: *; };");
				result += " -Wl,--version-script=\"" + versionScriptFileName + "\"";
			}
			else
			{
				Logger.LogInformation("Linker version script already passed through linker environment additional arguments.");
			}

			// verbose output from the linker
			// Result += " -v";

			if (EnableAdvancedBinaryCompression())
			{
				int minSDKVersion = GetMinSdkVersion();
				if (minSDKVersion >= 28)
				{
					//Pack relocations in RELR format and Android APS2 packed format for RELA relocations if they can't be expressed in RELR
					result += " -Wl,--pack-dyn-relocs=android+relr,--use-android-relr-tags";
				}
				else if (minSDKVersion >= 23)
				{
					result += " -Wl,--pack-dyn-relocs=android";
				}

				if (minSDKVersion >= 23)
				{
					result += " -Wl,--hash-style=gnu";  // generate GNU style hashes, faster lookup and faster startup. Avoids generating old .hash section. Supported on >= Android M
				}
			}

			// Enable support for non-4k virtual page sizes
			result += " -z max-page-size=16384";

			if (linkEnvironment.PGOProfile && NDKVersionInt >= 270300)
			{
				// The NDK arm64 prebuilt profile runtime is built without atomics (verified r27c-r30), so its value profiler uses
				// non-atomic lprofPtrFetchAdd/lprofBoolCmpXchg and can self-loop (hang) under thread contention.
				// Route them to the atomic replacements in AndroidPlatformPGO.cpp.
				// Fixed upstream by https://github.com/llvm/llvm-project/pull/224681; add an upper bound once an NDK ships with it.
				result += " -Wl,--wrap=lprofPtrFetchAdd -Wl,--wrap=lprofBoolCmpXchg";
			}

			{
				List<string> globalArguments = [];
				GetLinkArguments_Global(linkEnvironment, globalArguments);
				if (globalArguments.Count > 0)
				{
					result += " ";
					result += String.Join(' ', globalArguments);
				}
			}

			return result;
		}

		static string GetArArguments()
		{
			string result = "";

			result += " -r";

			return result;
		}

		public static bool IsDirectoryForArch(string dir, UnrealArch arch)
		{
			string dir2 = dir.Replace('\\', '/');
			while (dir2.Length > 0 && dir2[^1] == '/')
			{
				dir2 = dir2[..^1];
			}

			return s_isDirectoryForArchCache.GetOrAdd((dir2, arch), key => CheckCore(key.Path, arch));
		}

		private static readonly Dictionary<UnrealArch, HashSet<string>> s_disallowedNamesByArch = BuildDisallowed();
		private static readonly ConcurrentDictionary<(string Path, UnrealArch Arch), bool> s_isDirectoryForArchCache = new();

		private static bool CheckCore(string normPath, UnrealArch arch)
		{
			HashSet<string> disallowed = s_disallowedNamesByArch[arch];

			int start = 0;
			for (int i = 0; i <= normPath.Length; i++)
			{
				if (i == normPath.Length || normPath[i] == '/')
				{
					int len = i - start;
					if (len > 0)
					{
						string segment = normPath.Substring(start, len);

						// Exact directory match with a foreign arch name?
						if (disallowed.Contains(segment))
						{
							return false;
						}

						// Match patterns like "<arch>_API<digits>_NDK<digits>"
						int us = segment.IndexOf('_', StringComparison.Ordinal);
						if (us > 0)
						{
							string baseName = segment.Substring(0, us);
							if (disallowed.Contains(baseName) && LooksLikeApiNdkSuffix(segment.AsSpan(us)))
							{
								return false;
							}
						}
					}
					start = i + 1;
				}
			}
			return true;
		}

		// Expect suffix: "_API<digits>_NDK<digits>" (case-insensitive)
		private static bool LooksLikeApiNdkSuffix(ReadOnlySpan<char> suffix)
		{
			// _API
			if (suffix.Length < 4 || !suffix.Slice(0, 4).Equals("_api".AsSpan(), StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}

			int i = 4, apiDigitCount = 0;
			while (i < suffix.Length && Char.IsDigit(suffix[i]))
			{
				i++;
				apiDigitCount++;
			}

			if (apiDigitCount == 0)
			{
				return false;
			}

			// _NDK
			if (i + 4 > suffix.Length || !suffix.Slice(i, 4).Equals("_ndk".AsSpan(), StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}
			i += 4;

			int ndkDigitCount = 0;
			while (i < suffix.Length && Char.IsDigit(suffix[i]))
			{
				i++;
				ndkDigitCount++;
			}
			return ndkDigitCount > 0 && i == suffix.Length;
		}

		private static Dictionary<UnrealArch, HashSet<string>> BuildDisallowed()
		{
			Dictionary<UnrealArch, HashSet<string>> result = [];
			foreach (UnrealArch arch in s_allFilterArchNames.Keys)
			{
				HashSet<string> set = new(StringComparer.OrdinalIgnoreCase);
				foreach (KeyValuePair<UnrealArch, string[]> kv in s_allFilterArchNames)
				{
					if (kv.Key != arch)
					{
						foreach (string name in kv.Value)
						{
							set.Add(name);
						}
					}
				}
				result[arch] = set;
			}
			return result;
		}
		
		static bool ShouldSkipModule(string moduleName, UnrealArch arch)
		{
			foreach (string modName in s_modulesToSkip[arch])
			{
				if (modName == moduleName)
				{
					return true;
				}
			}

			// if nothing was found, we are okay
			return false;
		}

		private static bool ShouldSkipLib(string fullLib, UnrealArch arch)
		{
			// strip any absolute path
			string lib = Path.GetFileNameWithoutExtension(fullLib);
			if (lib.StartsWith("lib", StringComparison.Ordinal))
			{
				lib = lib.Substring(3);
			}

			// reject any libs we outright don't want to link with
			foreach (string libName in s_librariesToSkip[arch])
			{
				if (libName == lib)
				{
					return true;
				}
			}

			// deal with .so files with wrong architecture
			if (Path.GetExtension(fullLib) == ".so")
			{
				string parentDirectory = Path.GetDirectoryName(fullLib)!;
				if (!IsDirectoryForArch(parentDirectory, arch))
				{
					return true;
				}
			}

			// apply the same directory filtering to libraries as we do to additional library paths
			if (!IsDirectoryForArch(Path.GetDirectoryName(fullLib)!, arch))
			{
				return true;
			}

			// if another architecture is in the filename, reject it
			foreach (KeyValuePair<UnrealArch, string> comboName in AllCpuSuffixes)
			{
				if (comboName.Key != arch)
				{
					string architectureName = comboName.Key.ToString();
					if (lib.EndsWith(comboName.Value, StringComparison.Ordinal) || lib.EndsWith(architectureName, StringComparison.Ordinal))
					{
						return true;
					}
				}
			}

			// if nothing was found, we are okay
			return false;
		}

		private static string GetCpuFeaturesPath()
		{
			return Environment.GetEnvironmentVariable("NDKROOT") + "/sources/android/cpufeatures/cpu-features.c";
		}

		public override CppCompileEnvironment CreateSharedResponseFile(CppCompileEnvironment compileEnvironment, FileReference outResponseFile, IActionGraphBuilder graph)
		{
			// Seems like Android clang toolchain does not handle response files including response files
			return compileEnvironment;
		}

		private static void GenerateEmptyLinkFunctionsForRemovedModules(List<FileItem> sourceFiles, UnrealArch arch, string moduleName, DirectoryReference outputDirectory, IActionGraphBuilder graph)
		{
			// Only add to Launch module
			if (!moduleName.Equals("Launch", StringComparison.Ordinal))
			{
				return;
			}

			string linkerExceptionsName = "../UELinkerExceptions";
			FileReference linkerExceptionsCPPFilename = FileReference.Combine(outputDirectory, linkerExceptionsName + ".cpp");

			List<string> result = ["#include \"CoreTypes.h\"", ""];
			if (arch == UnrealArch.X64)
			{
				result.Add("#if PLATFORM_ANDROID_X64");
			}
			else
			{
				result.Add("#if PLATFORM_ANDROID_ARM64");
			}

			foreach (string modName in s_modulesToSkip[arch])
			{
				result.Add("  void EmptyLinkFunctionForStaticInitialization" + modName + "(){}");
			}
			foreach (string modName in s_generatedModulesToSkip[arch])
			{
				result.Add("  void EmptyLinkFunctionForGeneratedCode" + modName + "(){}");
			}
			result.Add("#endif");

			graph.CreateIntermediateTextFile(linkerExceptionsCPPFilename, result);

			sourceFiles.Add(FileItem.GetItemByFileReference(linkerExceptionsCPPFilename));
		}

		// cache the location of NDK tools
		protected static Lock CtorLock = new();
		protected static string? ClangPath;
		protected static string ToolchainParamsArm64 = "";
		protected static string ToolchainParamsx64 = "";
		protected static string ToolchainLinkParamsArm64 = "";
		protected static string ToolchainLinkParamsx64 = "";
		protected static string? ArPathArm64;
		protected static string? ArPathx64;
		protected static string? ReadElfPath;
		protected static string? ObjDumpPath;

		public static string GetStripExecutablePath(UnrealArch unrealArch)
		{
			string stripPath = ArPathArm64!;
			if (unrealArch == UnrealArch.X64)
			{
				stripPath = ArPathx64!;
			}
			return stripPath.Replace("-ar", "-strip", StringComparison.Ordinal);
		}

		public static string GetReadElfExecutablePath()
		{
			return ReadElfPath!;
		}

		public static string GetObjDumpExecutablePath()
		{
			return ObjDumpPath!;
		}

		private readonly HashSet<UnrealArch> _hasHandledLaunchModule = [];
		private readonly HashSet<UnrealArch> _hasHandledCoreModule = [];

		protected override CPPOutput CompileCPPFiles(CppCompileEnvironment compileEnvironment, IEnumerable<FileItem> inputFiles, DirectoryReference outputDir, string moduleName, IActionGraphBuilder graph)
		{
			if (ShouldSkipCompile(compileEnvironment) || ShouldSkipModule(moduleName, compileEnvironment.Architecture))
			{
				return new CPPOutput();
			}

			List<FileItem> modifiedInputFiles = [.. inputFiles];

			// Deal with Launch module special if first time seen
			if (!_hasHandledLaunchModule.Contains(compileEnvironment.Architecture) && (moduleName.Equals("Launch", StringComparison.Ordinal) || moduleName.Equals("AndroidLauncher", StringComparison.Ordinal)))
			{
				// The native activity glue is engine source now (Launch/Private/Android/AndroidNativeAppGlue.cpp);
				// adding the NDK android_native_app_glue.c as well would define ANativeActivity_onCreate twice.
				// Deal with dynamic modules removed by architecture
				GenerateEmptyLinkFunctionsForRemovedModules(modifiedInputFiles, compileEnvironment.Architecture, moduleName, outputDir, graph);

				_hasHandledLaunchModule.Add(compileEnvironment.Architecture);
			}

			if (!_hasHandledCoreModule.Contains(compileEnvironment.Architecture) && moduleName.Equals("Core", StringComparison.Ordinal) && (compileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.None))
			{
				// This is used by Crypto code in Core
				modifiedInputFiles.Add(FileItem.GetItemByPath(GetCpuFeaturesPath()));
				_hasHandledCoreModule.Add(compileEnvironment.Architecture);

			}

			return base.CompileCPPFiles(compileEnvironment, modifiedInputFiles, outputDir, moduleName, graph);
		}

		public static string InlineArchName(string pathname, UnrealArch arch, bool useShortNames = false)
		{
#pragma warning disable CA1308 // Normalize strings to uppercase - file path may be case-sensitive
			string finalArch = "-" + arch.ToString().ToLowerInvariant();
#pragma warning restore CA1308
			if (useShortNames)
			{
				finalArch = ShortArchNames[finalArch];
			}
			return Path.Combine(Path.GetDirectoryName(pathname)!, Path.GetFileNameWithoutExtension(pathname) + finalArch + Path.GetExtension(pathname));
		}

		public static string RemoveArchName(string pathname)
		{
			// remove all architecture names
			foreach (string arch in AllCpuSuffixes.Values)
			{
				pathname = Path.Combine(Path.GetDirectoryName(pathname)!, Path.GetFileName(pathname).Replace(arch, "", StringComparison.Ordinal));
			}
			return pathname;
		}

		public static DirectoryReference InlineArchIncludeFolder(DirectoryReference pathRef, UnrealArch arch)
		{
			return DirectoryReference.Combine(pathRef, "include", arch.ToString());
		}

		public override FileItem? LinkFiles(LinkEnvironment linkEnvironment, bool buildImportLibraryOnly, IActionGraphBuilder graph)
		{
			UnrealArch arch = linkEnvironment.Architecture;

			// Create an action that invokes the linker.
			Action linkAction = graph.CreateAction(ActionType.Link);
			linkAction.RootPaths = linkEnvironment.RootPaths;
			linkAction.WorkingDirectory = Unreal.EngineSourceDirectory;

			if (linkEnvironment.IsBuildingLibrary)
			{
				if (arch == UnrealArch.Arm64)
				{
					linkAction.CommandPath = new FileReference(ArPathArm64!);
				}
				else
				{
					linkAction.CommandPath = new FileReference(ArPathx64!);
				}
			}
			else
			{
				linkAction.CommandPath = new FileReference(ClangPath!);
			}

			DirectoryReference linkerPath = linkAction.WorkingDirectory;

			// Get link arguments.
			linkAction.CommandArguments = linkEnvironment.IsBuildingLibrary ? GetArArguments() : GetLinkArguments(linkEnvironment, arch, graph);

			// Add the output file as a production of the link action.
			FileItem outputFile;
			outputFile = FileItem.GetItemByFileReference(linkEnvironment.OutputFilePaths.Where(x => x.FullName.Contains(linkEnvironment.Architecture.ToString(), StringComparison.InvariantCultureIgnoreCase)).First());
			linkAction.ProducedItems.Add(outputFile);
			linkAction.StatusDescription = String.Format("{0}", Path.GetFileName(outputFile.AbsolutePath));
			linkAction.CommandVersion = AndroidClangBuild!;

			// LinkAction.bPrintDebugInfo = true;

			// Add the output file to the command-line.
			if (linkEnvironment.IsBuildingLibrary)
			{
				linkAction.CommandArguments += String.Format(" \"{0}\"", outputFile.AbsolutePath);
			}
			else
			{
				linkAction.CommandArguments += String.Format(" -o \"{0}\"", outputFile.AbsolutePath);
			}

			if (linkEnvironment.AllowLTCG && Options.HasFlag(ClangToolChainOptions.EnableThinLTO))
			{
				// Set the weight to number of logical cores as lld can max out the available cores
				linkAction.Weight = SystemUtils.GetLogicalProcessorCount();

				// Disallow remote to prevent this long running action from running on an agent if remote linking is enabled
				linkAction.CanExecuteRemotely = false;
			}

			// Add the input files to a response file, and pass the response file on the command-line.
			List<string> inputFileNames = [];
			foreach (FileItem inputFile in linkEnvironment.InputFiles)
			{
				string inputPath;
				if (inputFile.Location.IsUnderDirectory(linkEnvironment.IntermediateDirectory!))
				{
					inputPath = NormalizeCommandLinePath(inputFile, linkEnvironment.RootPaths);
				}
				else
				{
					inputPath = inputFile.Location.FullName;
				}
				inputFileNames.Add(String.Format("\"{0}\"", inputPath.Replace('\\', '/')));

				linkAction.PrerequisiteItems.Add(inputFile);
			}

			string linkResponseArguments = "";

			// libs don't link in other libs
			if (!linkEnvironment.IsBuildingLibrary)
			{
				// Make a list of library paths to search
				List<string> additionalLibraryPaths = [];
				List<string> additionalLibraries = [];

				// Add the library paths to the additional path list
				foreach (DirectoryReference libraryPath in linkEnvironment.SystemLibraryPaths)
				{
					// LinkerPaths could be relative or absolute
					string absoluteLibraryPath = Utils.ExpandVariables(libraryPath.FullName);
					if (IsDirectoryForArch(absoluteLibraryPath, arch))
					{
						// environment variables aren't expanded when using the $( style
						if (Path.IsPathRooted(absoluteLibraryPath) == false)
						{
							absoluteLibraryPath = Path.Combine(linkerPath.FullName, absoluteLibraryPath);
						}
						absoluteLibraryPath = Utils.CollapseRelativeDirectories(absoluteLibraryPath);
						if (!additionalLibraryPaths.Contains(absoluteLibraryPath))
						{
							additionalLibraryPaths.Add(absoluteLibraryPath);
						}
					}
				}

				// discover additional libraries and their paths
				foreach (string systemLibrary in linkEnvironment.SystemLibraries)
				{
					if (!ShouldSkipLib(systemLibrary, arch))
					{
						if (String.IsNullOrEmpty(Path.GetDirectoryName(systemLibrary)))
						{
							if (systemLibrary.StartsWith("lib", StringComparison.Ordinal))
							{
								additionalLibraries.Add(systemLibrary);
							}
							else
							{
								additionalLibraries.Add("lib" + systemLibrary);
							}
						}
					}
				}

				bool doValidation = DisableLibCppSharedDependencyValidation() && ReadElfPath != null;
				List<FileReference> libsToCheck = [];

				foreach (FileReference library in linkEnvironment.Libraries)
				{
					if (ShouldSkipLib(library.FullName, arch))
					{
						continue;
					}
					string absoluteLibraryPath = Path.GetDirectoryName(library.FullName)!;
					linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(library));

					string lib = Path.GetFileNameWithoutExtension(library.FullName);
					if (lib.StartsWith("lib", StringComparison.Ordinal))
					{
						additionalLibraries.Add(lib);
						if (!additionalLibraryPaths.Contains(absoluteLibraryPath))
						{
							additionalLibraryPaths.Add(absoluteLibraryPath);
						}
					}
					else
					{
						additionalLibraries.Add(absoluteLibraryPath);
					}

					if (doValidation)
					{
						libsToCheck.Add(library);
					}
				}

				// Do checks in parallel because they are expensive
				Parallel2.ForEach(libsToCheck, library =>
				{
					string? output = Utils.RunLocalProcessAndReturnStdOut(ReadElfPath!, "--dynamic \"" + library.FullName + "\"");
					if (output != null)
					{
						if (output.Contains("libc++_shared.so", StringComparison.Ordinal))
						{
							if (IsNewNDKModel())
							{
								throw new BuildException("Lib {0} depends on libc++_shared.so. There are known incompatibility issues when linking libc++_shared.so with Unreal Engine built with NDK22+." +
									" Please rebuild your dependencies with static libc++!", library.GetFileNameWithoutExtension());
							}
							else
							{
								Logger.LogWarning("Lib {LibName} depends on libc++_shared.so. Unreal Engine is designed to be linked with libs that are built against static libc++ only. Please rebuild your dependencies with static libc++!", library.GetFileNameWithoutExtension());
							}
						}
					}
				});

				// add the library paths to response
				foreach (string libaryPath in additionalLibraryPaths)
				{
					linkResponseArguments += String.Format(" -L\"{0}\"", libaryPath);
				}

				// add libraries in a library group
				linkResponseArguments += String.Format(" -Wl,--start-group");
				foreach (string additionalLibrary in additionalLibraries)
				{
					if (additionalLibrary.StartsWith("lib", StringComparison.Ordinal))
					{
						linkResponseArguments += String.Format(" \"-l{0}\"", additionalLibrary.Substring(3));
					}
					else
					{
						linkResponseArguments += String.Format(" \"{0}\"", additionalLibrary);
					}
				}
				linkResponseArguments += String.Format(" -Wl,--end-group");

				// Write the MAP file to the output directory.
				if (linkEnvironment.CreateMapFile)
				{
					FileReference mapFilePath = FileReference.Combine(linkEnvironment.OutputDirectory!, Path.GetFileNameWithoutExtension(outputFile.AbsolutePath) + ".map");
					FileItem mapFile = FileItem.GetItemByFileReference(mapFilePath);
					linkResponseArguments += String.Format(" -Wl,--cref -Wl,-Map,\"{0}\"", mapFilePath);
					linkAction.ProducedItems.Add(mapFile);

					// Export a list of object file paths, so we can locate the object files referenced by the map file
					ExportObjectFilePaths(linkEnvironment, Path.ChangeExtension(mapFilePath.FullName, ".objpaths"));
				}
			}

			// Add the additional arguments specified by the environment.
			linkResponseArguments += linkEnvironment.AdditionalArguments;

			// Write out a response file
			FileReference responseFileName = GetResponseFileName(linkEnvironment, outputFile);
			inputFileNames.Add(linkResponseArguments.Replace("\\", "/", StringComparison.Ordinal));

			linkAction.ResponseFileContents = [.. inputFileNames];
			FileItem responseFileItem = graph.CreateIntermediateTextFile(responseFileName, linkAction.ResponseFileContents);

			linkAction.CommandArguments += String.Format(" @\"{0}\"", responseFileName);
			linkAction.PrerequisiteItems.Add(responseFileItem);

			// Fix up the paths in commandline
			linkAction.CommandArguments = linkAction.CommandArguments.Replace("\\", "/", StringComparison.Ordinal);

			// Only execute linking on the local PC.
			linkAction.CanExecuteRemotely = false;

			FileReference versionScriptFileName = GetVersionScriptFileName(linkEnvironment);
			linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(versionScriptFileName));

			Logger.LogInformation("Link: {LinkActionCommandPathFullName} {LinkActionCommandArguments}", linkAction.CommandPath.FullName, linkAction.CommandArguments);

			return outputFile;
		}

		private static void ExportObjectFilePaths(LinkEnvironment linkEnvironment, string fileName)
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
			Directory.CreateDirectory(Path.GetDirectoryName(fileName)!);
			File.WriteAllLines(fileName, [.. objectFileDirectories.Select(x => x.FullName).OrderBy(x => x)]);
		}

		public override void ModifyBuildProducts(ReadOnlyTargetRules target, UEBuildBinary binary, IEnumerable<string> libraries, IEnumerable<UEBuildBundleResource> bundleResources, Dictionary<FileReference, BuildProductType> buildProducts)
		{
			base.ModifyBuildProducts(target, binary, libraries, bundleResources, buildProducts);

			// only the .so needs to be in the manifest; we always have to build the apk since its contents depend on the project

			/*
			// the binary will have all of the .so's in the output files, we need to trim down to the shared apk (which is what needs to go into the manifest)
			if (Target.bDeployAfterCompile && Binary.Config.Type != UEBuildBinaryType.StaticLibrary)
			{
				foreach (FileReference BinaryPath in Binary.Config.OutputFilePaths)
				{
					FileReference ApkFile = BinaryPath.ChangeExtension(".apk");
					BuildProducts.Add(ApkFile, BuildProductType.Package);
				}
			}
			*/
		}

		public static void OutputReceivedDataEventHandler(DataReceivedEventArgs line, ILogger logger)
		{
			if ((line != null) && (line.Data != null))
			{
				logger.LogInformation("{Output}", line.Data);
			}
		}

		public static string GetStripPath(FileReference sourceFile)
		{
			string stripExe;
			if (sourceFile.FullName.Contains("-arm64", StringComparison.Ordinal))
			{
				stripExe = ArPathArm64!;
			}
			else
			if (sourceFile.FullName.Contains("-x64", StringComparison.Ordinal))
			{
				stripExe = ArPathx64!;
			}
			else
			{
				throw new BuildException("Couldn't determine Android architecture to strip symbols from {0}", sourceFile.FullName);
			}

			// fix the executable (replace the last -ar with -strip and keep any extension)
			int lastArIndex = stripExe.LastIndexOf("-ar", StringComparison.Ordinal);
			stripExe = String.Concat(stripExe.AsSpan(0, lastArIndex), "-strip", stripExe.AsSpan(lastArIndex + 3));
			return stripExe;
		}

		public string GetBuildToolsVersion()
		{
			string homePath = Environment.ExpandEnvironmentVariables("%ANDROID_HOME%");
			if (String.IsNullOrEmpty(homePath))
			{
				throw new BuildException("Failed to find %ANDROID_HOME%. Ensure environment is configured properly");
			}

			uint bestVersion = 0;
			string? bestVersionString;

			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android);
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "BuildToolsOverride", out bestVersionString);

			if (bestVersionString == null || String.IsNullOrEmpty(bestVersionString) || bestVersionString == "latest")
			{
				// get a list of the directories in build-tools.. may be more than one set installed (or none which is bad)
				string[] subdirs = Directory.GetDirectories(Path.Combine(homePath, "build-tools"));
				if (subdirs.Length == 0)
				{
					throw new BuildException("Failed to find %ANDROID_HOME%/build-tools subdirectory. Run SDK manager and install build-tools.");
				}

				// valid directories will have a source.properties with the Pkg.Revision (there is no guarantee we can use the directory name as revision)
				foreach (string candidateDir in subdirs)
				{
					string aaptFilename = Path.Combine(candidateDir, OperatingSystem.IsWindows() ? "aapt.exe" : "aapt");
					string revisionString = "";
					uint revisionValue = 0;

					if (File.Exists(aaptFilename))
					{
						string sourcePropFilename = Path.Combine(candidateDir, "source.properties");
						if (File.Exists(sourcePropFilename))
						{
							string[] propertyContents = File.ReadAllLines(sourcePropFilename);
							foreach (string propertyLine in propertyContents)
							{
								if (propertyLine.StartsWith("Pkg.Revision=", StringComparison.Ordinal))
								{
									revisionString = propertyLine.Substring(13);
									revisionValue = GetRevisionValue(revisionString);
									break;
								}
							}
						}
					}

					// remember it if newer version or haven't found one yet
					if (revisionValue > bestVersion || bestVersionString == null)
					{
						bestVersion = revisionValue;
						bestVersionString = revisionString;
					}
				}
			}

			if (bestVersionString == null)
			{
				bestVersionString = FallbackBestVersionString;
				Logger.LogWarning("Failed to find %ANDROID_HOME%/build-tools subdirectory. Will attempt to use {BestVersionString}.", bestVersionString);
			}

			bestVersion = GetRevisionValue(bestVersionString);

			// With Gradle enabled, use at least the minimum version (will be installed by Gradle if missing)
			if (bestVersion < MinimumBestVersion)
			{
				bestVersionString = MinimumBestVersionString;
			}

			return bestVersionString;
		}

		public string GetBuildToolsPath()
		{
			string homePath = Environment.ExpandEnvironmentVariables("%ANDROID_HOME%");
			return Path.Combine(homePath, "build-tools", GetBuildToolsVersion());
		}

		public static void StripSymbols(FileReference sourceFile, FileReference targetFile, UnrealArch unrealArch, ILogger logger, bool stripAll = false)
		{
			string stripPath = GetStripExecutablePath(unrealArch).Trim('"');
			StripSymbols(stripPath, sourceFile, targetFile, logger, stripAll);
		}

		public static void StripSymbols(FileReference sourceFile, FileReference targetFile, ILogger logger, bool stripAll = false)
		{
			string stripPath = GetStripPath(sourceFile).Trim('"');
			StripSymbols(stripPath, sourceFile, targetFile, logger, stripAll);
		}

		private static void StripSymbols(string stripPath, FileReference sourceFile, FileReference targetFile, ILogger logger, bool stripAll = false)
		{
			string stripCommand = stripAll ? "--strip-unneeded" : "--strip-debug";

			ProcessStartInfo startInfo = new();
			startInfo.FileName = stripPath;
			startInfo.Arguments = $"{stripCommand} -o \"{targetFile.FullName}\" \"{sourceFile.FullName}\"";
			startInfo.UseShellExecute = false;
			startInfo.CreateNoWindow = true;
			Utils.RunLocalProcessAndLogOutput(startInfo, logger);
		}

		public void SignApk(FileReference sourceApk, FileReference targetApk, bool runZipAlign = false)
		{
			string keyStore = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".android", "debug.keystore");
			string keyStorePassword = "android";
			string keyAlias = "androiddebugkey";
			string keyPassword = "android";

			SignApk(sourceApk, targetApk, keyStore, keyStorePassword, keyAlias, keyPassword, runZipAlign);
		}

		public void SignApk(FileReference sourceApk, FileReference targetApk, string keyStore, string keyStorePassword, string keyAlias, string keyPassword, bool runZipAlign = false)
		{
			ProcessStartInfo startInfo;
			string buildTools = GetBuildToolsPath();

			if (runZipAlign)
			{
				string zipAlign = Path.Combine(buildTools, "zipalign" + (OperatingSystem.IsWindows() ? ".exe" : ""));
				startInfo = new ProcessStartInfo();
				startInfo.FileName = zipAlign;
				startInfo.UseShellExecute = false;
				startInfo.WindowStyle = ProcessWindowStyle.Minimized;

				startInfo.Arguments = $"-P 16 -f -v 4 {sourceApk.FullName} {targetApk.FullName}";

				using Process zipAlignProc = new();
				zipAlignProc.StartInfo = startInfo;
				zipAlignProc.Start();
				zipAlignProc.WaitForExit();
			}

			string apkSigner = Path.Combine(buildTools, "apksigner" + (OperatingSystem.IsWindows() ? ".bat" : ""));
			startInfo = new ProcessStartInfo();
			startInfo.UseShellExecute = false;
			startInfo.WindowStyle = ProcessWindowStyle.Minimized;

			if (OperatingSystem.IsWindows())
			{
				startInfo.FileName = "cmd.exe";
				startInfo.ArgumentList.Add("/c");
				startInfo.ArgumentList.Add(apkSigner);
				startInfo.ArgumentList.Add("sign");
				startInfo.ArgumentList.Add("--ks");
				startInfo.ArgumentList.Add(keyStore);
				startInfo.ArgumentList.Add("--ks-pass");
				startInfo.ArgumentList.Add("pass:" + keyStorePassword);
				startInfo.ArgumentList.Add("--ks-key-alias");
				startInfo.ArgumentList.Add(keyAlias);
				startInfo.ArgumentList.Add("--key-pass");
				startInfo.ArgumentList.Add("pass:" + keyPassword);
				startInfo.ArgumentList.Add("--out");
				startInfo.ArgumentList.Add(targetApk.FullName);

				if (runZipAlign)
				{
					startInfo.ArgumentList.Add(targetApk.FullName);
				}
				else
				{
					startInfo.ArgumentList.Add(sourceApk.FullName);
				}
			}
			else
			{
				startInfo.FileName = "/bin/sh";
				startInfo.ArgumentList.Add("-c");
				startInfo.ArgumentList.Add("\"" + apkSigner + "\" sign --ks \"" + keyStore + "\" --ks-pass pass:" + keyStorePassword + " --ks-key-alias " + keyAlias + " --key-pass pass:" + keyPassword + " --out \"" + targetApk.FullName + "2\" \"" + sourceApk.FullName + "\"");
			}

			using Process proc = new();
			proc.StartInfo = startInfo;
			proc.Start();
			proc.WaitForExit();

			if (proc.ExitCode != 0)
			{
				string args = "";
				foreach (string arg in startInfo.ArgumentList)
				{
					args += arg + " ";
				}
				throw new BuildException("{0} failed with args {1}", startInfo.FileName, args);
			}
		}

		public ClangSanitizer BuildWithSanitizer()
		{
			if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer))
			{
				return ClangSanitizer.Address;
			}
			else if (Options.HasFlag(ClangToolChainOptions.EnableHWAddressSanitizer))
			{
				return ClangSanitizer.HwAddress;
			}
			else if (Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer))
			{
				return ClangSanitizer.Thread;
			}
			else if (Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer))
			{
				return ClangSanitizer.UndefinedBehavior;
			}
			else if (Options.HasFlag(ClangToolChainOptions.EnableMinimalUndefinedBehaviorSanitizer))
			{
				return ClangSanitizer.UndefinedBehaviorMinimal;
			}

			return ClangSanitizer.None;
		}

		public static uint GetRevisionValue(string versionString)
		{
			if (versionString == null)
			{
				return 0;
			}

			// read up to 4 sections (ie. 20.0.3.5), first section most significant
			// each section assumed to be 0 to 255 range
			uint value = 0;
			try
			{
				string[] sections = versionString.Split(".".ToCharArray());
				value |= (sections.Length > 0) ? (UInt32.Parse(sections[0]) << 24) : 0;
				value |= (sections.Length > 1) ? (UInt32.Parse(sections[1]) << 16) : 0;
				value |= (sections.Length > 2) ? (UInt32.Parse(sections[2]) << 8) : 0;
				value |= (sections.Length > 3) ? UInt32.Parse(sections[3]) : 0;
			}
			catch (Exception)
			{
				// ignore poorly formed version
			}
			return value;
		}
	};
}
