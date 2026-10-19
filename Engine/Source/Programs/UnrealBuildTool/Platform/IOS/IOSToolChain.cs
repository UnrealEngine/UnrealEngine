// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO.Compression;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class IOSToolChain : AppleToolChain
	{
		// TODO: Should this really be static? If yes, does it need to be thread-safe?
		private static readonly List<FileItem> s_bundleDependencies = [];

		protected IOSProjectSettings ProjectSettings;

		public IOSToolChain(ReadOnlyTargetRules? target, IOSProjectSettings inProjectSettings, ClangToolChainOptions toolchainOptions, ILogger inLogger)
			: this(target, inProjectSettings, () => new IOSToolChainSettings(inProjectSettings, inLogger), toolchainOptions, inLogger)
		{
		}

		protected IOSToolChain(ReadOnlyTargetRules? target, IOSProjectSettings inProjectSettings, Func<AppleToolChainSettings> inCreateSettings, ClangToolChainOptions toolchainOptions, ILogger inLogger)
			: base(target, inCreateSettings, toolchainOptions, inLogger)
		{
			ProjectSettings = inProjectSettings;
		}

		// ***********************************************************************
		// * NOTE:
		// *  Do NOT change the defaults to set your values, instead you should set the environment variables
		// *  properly in your system, as other tools make use of them to work properly!
		// *  The defaults are there simply for examples so you know what to put in your env vars...
		// ***********************************************************************

		// If you are looking for where to change the remote compile server name, look in RemoteToolChain.cs

		/// <summary>
		/// If this is set, then we do not do any post-compile steps -- except moving the executable into the proper spot on Mac.
		/// </summary>
		[XmlConfigFile(Name = "bUseDangerouslyFastMode")]
		public static bool UseDangerouslyFastMode = false;

		/// <summary>
		/// Which compiler\linker frontend to use
		/// </summary>
		private const string IOSCompiler = "clang++";

		/// <summary>
		/// Which library archiver to use
		/// </summary>
		private const string IOSArchiver = "libtool";

		protected override string XnuPlatformDefine => "XNU_PLATFORM_iPhoneOS";

		protected override ClangToolChainInfo GetToolChainInfo()
		{
			FileReference compilerPath = FileReference.Combine(AppleToolChainSettings.ToolchainDir, IOSCompiler);
			FileReference archiverPath = FileReference.Combine(AppleToolChainSettings.ToolchainDir, IOSArchiver);
			return new AppleToolChainInfo(UnrealTargetPlatform.IOS, ApplePlatformSDK.DeveloperDir, compilerPath, archiverPath, Logger);
		}

		public override void ModifyBuildProducts(ReadOnlyTargetRules Target, UEBuildBinary Binary, IEnumerable<string> Libraries, IEnumerable<UEBuildBundleResource> BundleResources, Dictionary<FileReference, BuildProductType> BuildProducts)
		{
			base.ModifyBuildProducts(Target, Binary, Libraries, BundleResources, BuildProducts);

			if (Target.IOSPlatform.bCreateStubIPA && Binary.Type != UEBuildBinaryType.StaticLibrary)
			{
				FileReference stubFile = FileReference.Combine(Binary.OutputFilePath.Directory, Binary.OutputFilePath.GetFileNameWithoutExtension() + ".stub");
				BuildProducts.Add(stubFile, BuildProductType.Package);
			}
			if (Target.IOSPlatform.bGeneratedSYM && ProjectSettings.GenerateCrashReportSymbols && Binary.Type == UEBuildBinaryType.StaticLibrary)
			{
				FileReference debugFile = FileReference.Combine(Binary.OutputFilePath.Directory, Binary.OutputFilePath.GetFileNameWithoutExtension() + ".udebugsymbols");
				BuildProducts.Add(debugFile, BuildProductType.SymbolFile);
			}
		}

		/// <summary>
		/// Adds a build product and its associated debug file to a receipt.
		/// </summary>
		/// <param name="OutputFile">Build product to add</param>
		/// <param name="OutputType">Type of build product</param>
		public override bool ShouldAddDebugFileToReceipt(FileReference OutputFile, BuildProductType OutputType)
		{
			return OutputType == BuildProductType.Executable || OutputType == BuildProductType.DynamicLibrary;
		}

		public override FileReference GetDebugFile(FileReference OutputFile, string DebugExtension)
		{
			if (OutputFile.FullName.Contains(".framework", StringComparison.Ordinal))
			{
				// need to put the debug info outside of the framework
				return FileReference.Combine(OutputFile.Directory.ParentDirectory!, OutputFile.ChangeExtension(DebugExtension).GetFileName());
			}
			//  by default, just change the extension to the debug extension
			return OutputFile.ChangeExtension(DebugExtension);
		}

		public override ReadOnlyAppleTargetRules GetAppleTargetRules(ReadOnlyTargetRules InTarget)
		{
			return InTarget.IOSPlatform;
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_WarningsAndErrors(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompileArguments_WarningsAndErrors(CompileEnvironment, Arguments);

			// fix for Xcode 8.3 enabling nonportable include checks, but p4 has some invalid cases in it
			if (Settings.SDKVersionFloat >= 10.3)
			{
				Arguments.Add("-Wno-nonportable-include-path");
			}
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Debugging(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompileArguments_Debugging(CompileEnvironment, Arguments);

			Arguments.Add("-fvisibility=hidden");
			Arguments.Add("-fvisibility-inlines-hidden");
		}

		/// <inheritdoc/>
		protected override void GetCompilerArguments_Sanitizers(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompilerArguments_Sanitizers(CompileEnvironment, Arguments);

			if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer))
			{
				Arguments.Add("-fno-omit-frame-pointer");
			}

			if (Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer))
			{
				Arguments.Add("-fno-sanitize=bounds,enum,return,float-divide-by-zero");
			}
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Global(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			bool bIsUsingPortableSDK = false;
			GetCompileArguments_Global(CompileEnvironment, Arguments, bIsUsingPortableSDK);
		}

		private void GetCompileArguments_Global(CppCompileEnvironment compileEnvironment, List<string> arguments, bool bIsUsingPortableSDK)
		{
			base.GetCompileArguments_Global(compileEnvironment, arguments);

			CppRootPaths rootPaths = compileEnvironment.RootPaths;

			if (compileEnvironment.Configuration == CppConfiguration.Shipping)
			{
				arguments.Add("-ffunction-sections");
				arguments.Add("-fdata-sections");
				arguments.Add("-fno-unwind-tables");
				arguments.Add("-fno-asynchronous-unwind-tables");

				if (!compileEnvironment.bPGOProfile && !bMergeModules)
				{
					arguments.Add("-fno-use-cxa-atexit");
				}
			}

			// What architecture(s) to build for
			arguments.Add(FormatArchitectureArg(compileEnvironment.Architectures));

			// Clang modules depend on SDK paths unavailable on remote workers
			if (bIsUsingPortableSDK)
			{
				AddPortableToolchainIncludePaths(compileEnvironment, arguments);
			}
			else
			{
				arguments.Add($"-isysroot \"{NormalizeCommandLinePath(Settings.GetSDKPath(compileEnvironment.Architecture), rootPaths)}\"");

				// Add additional frameworks so that their headers can be found
				foreach (UEBuildFramework framework in compileEnvironment.AdditionalFrameworks)
				{
					if (framework.bLinkFramework)
					{
						DirectoryReference? frameworkDirectory = framework.GetFrameworkDirectory(compileEnvironment.Platform, compileEnvironment.Architecture, Logger);
						if (frameworkDirectory != null)
						{
							// embedded frameworks have a framework inside of this directory, so we use this directory. regular frameworks need to go one up to point to the 
							// directory containing the framework. -F gives a path to look for the -framework
							if (frameworkDirectory.FullName.EndsWith(".framework", StringComparison.Ordinal))
							{
								frameworkDirectory = frameworkDirectory.ParentDirectory;
							}
							arguments.Add($"-F \"{NormalizeCommandLinePath(frameworkDirectory!, rootPaths)}\"");
						}
					}
				}
			}
		}

		protected override void GetCompileArguments_PortableToolchain(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			bool bIsUsingPortableSDK = true;
			GetCompileArguments_Global(CompileEnvironment, Arguments, bIsUsingPortableSDK);
		}

		/// <inheritdoc/>
		protected override FileItem GetCompileArguments_FileType(CppCompileEnvironment CompileEnvironment, FileItem SourceFile, DirectoryReference OutputDir, List<string> Arguments, Action CompileAction, CPPOutput CompileResult)
		{
			FileItem targetFile = base.GetCompileArguments_FileType(CompileEnvironment, SourceFile, OutputDir, Arguments, CompileAction, CompileResult);

			string extension = Path.GetExtension(SourceFile.AbsolutePath).ToUpperInvariant();

			if (!extension.Equals(".C", StringComparison.Ordinal) && !extension.Equals(".SWIFT", StringComparison.Ordinal))
			{
				Arguments.Add(GetObjCExceptionsFlag(CompileEnvironment));
			}

			return targetFile;
		}

		// Conditionally enable (default disabled) Objective-C exceptions
		static string GetObjCExceptionsFlag(CppCompileEnvironment compileEnvironment)
		{
			string result = "";

			if (compileEnvironment.bEnableObjCExceptions)
			{
				result += "-fobjc-exceptions";
			}
			else
			{
				result += "-fno-objc-exceptions";
			}

			return result;
		}

		public string GetAdditionalLinkerFlags(CppConfiguration inConfiguration)
		{
			if (inConfiguration != CppConfiguration.Shipping)
			{
				return ProjectSettings.AdditionalLinkerFlags;
			}
			else
			{
				return ProjectSettings.AdditionalShippingLinkerFlags;
			}
		}

		protected override void GetLinkArguments_Sanitizers(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.GetLinkArguments_Sanitizers(linkEnvironment, arguments);

			if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer))
			{
				arguments.Add("-rpath \"@executable_path/Frameworks\"");
			}

			if (Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer))
			{
				arguments.Add("-rpath \"@executable_path/libclang_rt.ubsan_ios_dynamic.dylib\"");
			}

			if (Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer))
			{
				arguments.Add("-rpath \"@executable_path/libclang_rt.tsan_ios_dynamic.dylib\"");
			}
		}

		protected override void GetLinkArguments_Global(LinkEnvironment LinkEnvironment, List<string> Arguments)
		{
			base.GetLinkArguments_Global(LinkEnvironment, Arguments);

			if (!LinkEnvironment.bIsBuildingLibrary && !LinkEnvironment.bIsBuildingDLL)
			{
				// We explicitly export our operators new/delete in binaries, so
				// dynamic linker can correctly redirect those from libc++ and
				// any other dynamic library we load.
				
				// _operator new(unsigned long)
				Arguments.Add("-Wl,-exported_symbol,__Znwm");
				// _operator new(unsigned long, std::nothrow_t const&)
				Arguments.Add("-Wl,-exported_symbol,__ZnwmRKSt9nothrow_t");
				// _operator delete(void*)
				Arguments.Add("-Wl,-exported_symbol,__ZdlPv");
				// _operator delete(void*, std::nothrow_t const&)
				Arguments.Add("-Wl,-exported_symbol,__ZdlPvRKSt9nothrow_t");
				// _operator new[](unsigned long)
				Arguments.Add("-Wl,-exported_symbol,__Znam");
				// _operator new[](unsigned long, std::nothrow_t const&)
				Arguments.Add("-Wl,-exported_symbol,__ZnamRKSt9nothrow_t");
				// _operator delete[](void*)
				Arguments.Add("-Wl,-exported_symbol,__ZdaPv");
				// _operator delete[](void*, std::nothrow_t const&)		
				Arguments.Add("-Wl,-exported_symbol,__ZdaPvRKSt9nothrow_t");
			}

			Arguments.Add("-Wl-no_pie");
			Arguments.Add("-stdlib=libc++");
			Arguments.Add("-ObjC");
			// Arguments.Add("-v");

			//Arguments.Add("-Wl,-O3");

			// need to tell where to load Framework dylibs
			Arguments.Add("-rpath @executable_path/Frameworks");

			Arguments.Add(GetAdditionalLinkerFlags(LinkEnvironment.Configuration));

			// link in the frameworks
			foreach (string framework in LinkEnvironment.Frameworks)
			{
				if (framework != "ARKit" || Settings.SDKVersionFloat >= 11.0f)
				{
					Arguments.Add($"-framework {framework}");
				}
			}
			foreach (UEBuildFramework framework in LinkEnvironment.AdditionalFrameworks)
			{
				DirectoryReference? frameworkDirectory = framework.GetFrameworkDirectory(LinkEnvironment.Platform, LinkEnvironment.Architecture, Logger);
				if (frameworkDirectory != null)
				{
					// If this framework has a directory specified, we'll need to setup the path as well

					// embedded frameworks have a framework inside of this directory, so we use this directory. regular frameworks need to go one up to point to the 
					// directory containing the framework. -F gives a path to look for the -framework
					if (frameworkDirectory.FullName.EndsWith(".framework", StringComparison.Ordinal))
					{
						frameworkDirectory = frameworkDirectory.ParentDirectory!;
					}
					Arguments.Add($"-F\"{NormalizeCommandLinePath(frameworkDirectory, LinkEnvironment.RootPaths)}\"");
				}

				Arguments.Add($"-framework {framework.Name}");
			}
			foreach (string framework in LinkEnvironment.WeakFrameworks)
			{
				Arguments.Add($"-weak_framework {framework}");
			}
		}

		public override FileItem LinkFiles(LinkEnvironment LinkEnvironment, bool bBuildImportLibraryOnly, IActionGraphBuilder Graph)
		{
			FileReference linkerPath = LinkEnvironment.bIsBuildingLibrary ? Info.Archiver : Info.Clang;

			// Create an action that invokes the linker.
			Action linkAction = Graph.CreateAction(ActionType.Link);
			string arch = UnrealArchitectureConfig.ForPlatform(LinkEnvironment.Platform).ConvertToReadableArchitecture(LinkEnvironment.Architecture);
			linkAction.CommandPath = linkerPath;
			linkAction.CommandDescription = $"{(bBuildImportLibraryOnly ? "LinkStub" : "Link")} [{arch}]";
			linkAction.CommandVersion = Info.ClangVersionString;
			linkAction.bProducesImportLibrary = bBuildImportLibraryOnly || LinkEnvironment.bIsBuildingDLL;
			linkAction.bCanExecuteInUBA = true;
			linkAction.CacheBucket = GetCacheBucket(Target, LinkEnvironment);
			linkAction.ArtifactMode = ArtifactMode.Enabled;
			// Cached links restore only declared outputs, which don't include the retained LTO objects.
			if (RetainsLTOObjects(LinkEnvironment, bBuildImportLibraryOnly))
			{
				linkAction.ArtifactMode = ArtifactMode.None;
			}
			linkAction.RootPaths = LinkEnvironment.RootPaths;
			// RPC utility parameters are in terms of the Mac side
			linkAction.WorkingDirectory = GetMacDevSrcRoot();

			// build this up over the rest of the function
			List<string> linkArguments = [];
			if (LinkEnvironment.bIsBuildingLibrary)
			{
				GetArchiveArguments_Global(LinkEnvironment, linkArguments);
			}
			else
			{
				GetLinkArguments_Global(LinkEnvironment, linkArguments);
			}
			if (LinkEnvironment.bIsBuildingDLL)
			{
				// @todo roll this put into GetLinkArguments_Global
				linkArguments.Add("-dynamiclib -Xlinker -export_dynamic -Xlinker -no_deduplicate");

				string installName = LinkEnvironment.InstallName ?? $"@executable_path/Frameworks/{LinkEnvironment.OutputFilePath.MakeRelativeTo(LinkEnvironment.OutputFilePath.Directory.ParentDirectory!)}";
				linkArguments.Add($"-Xlinker -install_name -Xlinker {installName}");

				// GetLinkArguments_Global already added @executable_path/Frameworks, and a DLL is never a
				// static library, so it always runs before this.
				linkArguments.Add("-Xlinker -rpath -Xlinker @loader_path/Frameworks");
			}

			if (!LinkEnvironment.bIsBuildingLibrary)
			{
				// Add the library paths to the argument list.
				foreach (DirectoryReference libraryPath in LinkEnvironment.SystemLibraryPaths)
				{
					linkArguments.Add($"-L\"{NormalizeCommandLinePath(libraryPath, LinkEnvironment.RootPaths)}\"");
				}

				// Add the additional libraries to the argument list.
				foreach (string additionalLibrary in LinkEnvironment.SystemLibraries)
				{
					if (additionalLibrary.Contains(".framework/", StringComparison.Ordinal))
					{
						linkArguments.Add($"-l\"{NormalizeCommandLinePath(new FileReference(additionalLibrary), LinkEnvironment.RootPaths)}\"");
					}
					else if (String.IsNullOrEmpty(Path.GetDirectoryName(additionalLibrary)) && String.IsNullOrEmpty(Path.GetExtension(additionalLibrary)))
					{
						linkArguments.Add($"-l\"{additionalLibrary}\"");
					}
					else
					{
						FileReference libraryPath = new(additionalLibrary);
						linkArguments.Add($"-l\"{NormalizeCommandLinePath(libraryPath, LinkEnvironment.RootPaths)}\"");
					}
				}

				foreach (FileReference libraryPath in LinkEnvironment.Libraries)
				{
					// for absolute library paths, convert to remote filename
					// add it to the prerequisites to make sure it's built first (this should be the case of non-system libraries)
					linkAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(libraryPath));

					// and add to the commandline
					linkArguments.Add($"\"{NormalizeCommandLinePath(libraryPath, LinkEnvironment.RootPaths)}\"");
				}
			}

			// Handle additional framework assets that might need to be shadowed
			foreach (UEBuildFramework framework in LinkEnvironment.AdditionalFrameworks)
			{
				if (framework.ZipFile != null)
				{
					FileItem extractedTokenFile = ExtractFramework(framework, LinkEnvironment.RootPaths, Graph);
					linkAction.PrerequisiteItems.Add(extractedTokenFile);
				}
			}

			// Add the output file as a production of the link action.
			FileItem outputFile = FileItem.GetItemByFileReference(LinkEnvironment.OutputFilePath);
			linkAction.ProducedItems.Add(outputFile);

			// Add arguments to generate a map file too
			if ((!LinkEnvironment.bIsBuildingLibrary || LinkEnvironment.bIsBuildingDLL) && LinkEnvironment.bCreateMapFile)
			{
				FileItem mapFile = FileItem.GetItemByFileReference(new FileReference(outputFile.Location.FullName + ".map"));
				linkArguments.Add($"-Wl,-map,\"{NormalizeCommandLinePath(mapFile, LinkEnvironment.RootPaths)}\"");
				linkAction.ProducedItems.Add(mapFile);
			}

			// Add the input files to a response file, and pass the response file on the command-line.
			foreach (FileItem inputFile in LinkEnvironment.InputFiles)
			{
				linkArguments.Add($"\"{NormalizeCommandLinePath(inputFile, LinkEnvironment.RootPaths)}\"");
				linkAction.PrerequisiteItems.Add(inputFile);
			}

			GetLinkArguments_LTOObjectPath(LinkEnvironment, outputFile, bBuildImportLibraryOnly, linkArguments);

			// Add the output file to the command-line.
			linkArguments.Add($"-o \"{NormalizeCommandLinePath(outputFile, LinkEnvironment.RootPaths)}\"");

			// Add the additional arguments specified by the environment.
			linkArguments.Add(LinkEnvironment.AdditionalArguments);

			FileReference responseFileName;
			if (bBuildImportLibraryOnly)
			{
				responseFileName = new(outputFile.FullName + ResponseExt);
			}
			else
			{
				responseFileName = GetResponseFileName(LinkEnvironment, outputFile);
			}

			linkAction.ResponseFileContents = [.. linkArguments];
			FileItem responseFileItem = Graph.CreateIntermediateTextFile(responseFileName, linkAction.ResponseFileContents);
			string responseFileArgument = GetResponseFileArgument(responseFileItem, LinkEnvironment.RootPaths);

			linkAction.PrerequisiteItems.Add(responseFileItem);

			linkAction.CommandArguments = responseFileArgument;

			// Only execute linking on the local PC.
			linkAction.bCanExecuteRemotely = false;

			linkAction.StatusDescription = outputFile.Location.GetFileName();

			if (LinkEnvironment.Configuration == CppConfiguration.Shipping && Path.GetExtension(outputFile.AbsolutePath) != ".a")
			{
				// When building a shipping package, symbols are stripped from the exe as the last build step. This is a problem
				// when re-packaging and no source files change because the linker skips symbol generation and dsymutil will 
				// recreate a new .dsym file from a symboless exe file. It's just sad. To make things happy we need to delete 
				// the output file to force the linker to recreate it with symbols again.
				linkAction.DeleteItems.Add(outputFile);
			}

			return outputFile;
		}

		static string GetAppBundleName(FileReference executable)
		{
			// Get the app bundle name
			string appBundleName = executable.GetFileNameWithoutExtension();

			// Strip off any platform suffix
			int suffixIdx = appBundleName.IndexOf('-', StringComparison.Ordinal);
			if (suffixIdx != -1)
			{
				appBundleName = appBundleName.Substring(0, suffixIdx);
			}

			// Append the .app suffix
			return appBundleName + ".app";
		}

		public static FileReference GetAssetCatalogFile(UnrealTargetPlatform platform, FileReference executable)
		{
			// Get the output file
			if (platform == UnrealTargetPlatform.IOS)
			{
				return FileReference.Combine(executable.Directory, "Payload", GetAppBundleName(executable), "Assets.car");
			}
			else
			{
				return FileReference.Combine(executable.Directory, "AssetCatalog", "Assets.car");
			}
		}

		public static string GetAssetCatalogArgs(UnrealTargetPlatform platform, string inputDir, string outputDir)
		{
			StringBuilder arguments = new("actool");
			arguments.Append(" --output-format human-readable-text");
			arguments.Append(" --notices");
			arguments.Append(" --warnings");
			arguments.AppendFormat(" --output-partial-info-plist \"{0}/assetcatalog_generated_info.plist\"", inputDir);
			if (platform == UnrealTargetPlatform.TVOS)
			{
				arguments.Append(" --app-icon \"App Icon & Top Shelf Image\"");
				arguments.Append(" --launch-image \"Launch Image\"");
				arguments.Append(" --filter-for-device-model AppleTV5,3");
				arguments.Append(" --target-device tv");
				arguments.Append(" --minimum-deployment-target 15.0");
				arguments.Append(" --platform appletvos");
			}
			else
			{
				arguments.Append(" --app-icon AppIcon");
				arguments.Append(" --product-type com.apple.product-type.application");
				arguments.Append(" --target-device iphone");
				arguments.Append(" --target-device ipad");
				arguments.Append(" --minimum-deployment-target 15.0");
				arguments.Append(" --platform iphoneos");
			}
			arguments.Append(" --enable-on-demand-resources YES");
			arguments.AppendFormat(" --compile \"{0}\"", outputDir);
			arguments.AppendFormat(" \"{0}/Assets.xcassets\"", inputDir);
			return arguments.ToString();
		}

		private static bool IsCompiledAsFramework(string executablePath)
		{
			// @todo ios: Get the receipt to here which has the property
			return executablePath.Contains(".framework", StringComparison.Ordinal);
		}

		private static string GetdSYMPath(FileItem executable)
		{
			string executablePath = executable.AbsolutePath;
			// for frameworks, we want to put the .dSYM outside of the framework, and the executable is inside the .framework
			if (IsCompiledAsFramework(executablePath))
			{
				return Path.Combine(Path.GetDirectoryName(executablePath)!, "..", Path.GetFileName(executablePath) + ".dSYM");
			}

			// return standard dSYM location
			return Path.Combine(Path.GetDirectoryName(executablePath)!, Path.GetFileName(executablePath) + ".dSYM");
		}

		/// <summary>
		/// Generates debug info for a given executable
		/// </summary>
		/// <param name="executable">FileItem describing the executable to generate debug info for</param>
		/// <param name="graph">List of actions to be executed. Additional actions will be added to this list.</param>
		/// <param name="logger">Logger for output</param>
		private List<FileItem> GenerateDebugInfo(FileItem executable, IActionGraphBuilder graph, ILogger logger)
		{
			// Make a file item for the source and destination files
			string fullDestPathRoot = GetdSYMPath(executable);

			FileItem outputFile = FileItem.GetItemByPath(fullDestPathRoot);
			FileItem zipOutputFile = FileItem.GetItemByPath(fullDestPathRoot + ".zip");

			// Make the compile action
			Action genDebugAction = graph.CreateAction(ActionType.GenerateDebugInfo);

			genDebugAction.WorkingDirectory = GetMacDevSrcRoot();
			genDebugAction.CommandPath = BuildHostPlatform.Current.Shell;
			string dsymutilPath = "/usr/bin/dsymutil";
			if (ProjectSettings.GenerateDsymBundle)
			{
				genDebugAction.CommandArguments = String.Format("-c \"rm -rf \\\"{2}\\\"; \\\"{0}\\\" \\\"{1}\\\" -o \\\"{2}\\\"; cd \\\"{2}/..\\\"; zip -r -y -1 {3}.zip {3}\"",
					dsymutilPath,
					executable.AbsolutePath,
					outputFile.AbsolutePath,
					Path.GetFileName(fullDestPathRoot));
				genDebugAction.ProducedItems.Add(zipOutputFile);
				logger.LogInformation("Zip file: {File}", zipOutputFile.AbsolutePath);
			}
			else
			{
				genDebugAction.CommandArguments = String.Format("-c \"rm -rf \\\"{2}\\\"; \\\"{0}\\\" \\\"{1}\\\" -f -o \\\"{2}\\\"\"",
						dsymutilPath,
						executable.AbsolutePath,
						outputFile.AbsolutePath);
			}
			genDebugAction.PrerequisiteItems.Add(executable);
			genDebugAction.ProducedItems.Add(outputFile);
			genDebugAction.StatusDescription = genDebugAction.CommandArguments;// string.Format("Generating debug info for {0}", Path.GetFileName(Executable.AbsolutePath));
			genDebugAction.bCanExecuteRemotely = false;

			return [.. genDebugAction.ProducedItems]; // (ProjectSettings.bGeneratedSYMBundle ? ZipOutputFile : OutputFile);
		}

		/// <summary>
		/// Generates pseudo pdb info for a given executable
		/// </summary>
		/// <param name="executable">FileItem describing the executable to generate debug info for</param>
		/// <param name="graph">List of actions to be executed. Additional actions will be added to this list.</param>
		public static FileItem GeneratePseudoPDB(FileItem executable, IActionGraphBuilder graph)
		{
			// Make a file item for the source and destination files
			string fulldSYMPathRoot = GetdSYMPath(executable);
			string fullDestPathRoot = Path.ChangeExtension(fulldSYMPathRoot, ".udebugsymbols");
			string pathToDWARF = Path.Combine(fulldSYMPathRoot, "Contents", "Resources", "DWARF", Path.GetFileName(executable.AbsolutePath));

			FileItem dSYMFile = FileItem.GetItemByPath(fulldSYMPathRoot);

			FileItem dwarfFile = FileItem.GetItemByPath(pathToDWARF);

			FileItem outputFile = FileItem.GetItemByPath(fullDestPathRoot);

			// Make the compile action
			Action genDebugAction = graph.CreateAction(ActionType.GenerateDebugInfo);
			genDebugAction.WorkingDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", "Mac");

			genDebugAction.CommandPath = BuildHostPlatform.Current.Shell;
			genDebugAction.CommandArguments = String.Format("-c \"rm -rf \\\"{1}\\\"; dwarfdump --uuid \\\"{3}\\\" | cut -d\\  -f2; chmod 777 ./DsymExporter; ./DsymExporter -UUID=$(dwarfdump --uuid \\\"{3}\\\" | cut -d\\  -f2) \\\"{0}\\\" \\\"{2}\\\"\"",
					dwarfFile.AbsolutePath,
					outputFile.AbsolutePath,
					Path.GetDirectoryName(outputFile.AbsolutePath),
					dSYMFile.AbsolutePath);
			genDebugAction.PrerequisiteItems.Add(dSYMFile);
			genDebugAction.ProducedItems.Add(outputFile);
			genDebugAction.StatusDescription = genDebugAction.CommandArguments;// string.Format("Generating debug info for {0}", Path.GetFileName(Executable.AbsolutePath));
			genDebugAction.bCanExecuteRemotely = false;

			return outputFile;
		}

		public static void PackageStub(string binaryPath, string gameName, string exeName, bool bIsUsingAppleOnWindowsMode, bool bPerformDummySigning = false)
		{
			// create the ipa
			string ipaName = binaryPath + "/" + exeName + ".stub";
			// delete the old one
			if (File.Exists(ipaName))
			{
				File.Delete(ipaName);
			}

			// make the subdirectory if needed
			string destSubdir = Path.GetDirectoryName(ipaName)!;
			if (!Directory.Exists(destSubdir))
			{
				Directory.CreateDirectory(destSubdir);
			}

			// set up the directories (xcode has .app named with the config names in them, like UnrealGame-IOS-Shipping, which the ExeName will be)
			string zipWorkingDir = !bIsUsingAppleOnWindowsMode ? $"Payload/{exeName}.app/" : $"Payload/{gameName}.app/";
			string zipSourceDir = !bIsUsingAppleOnWindowsMode ? $"{binaryPath}/{exeName}.app" : $"{binaryPath}/Payload/{gameName}.app";

			if (bPerformDummySigning)
			{
				// with modern, we don't codesign when building the source .app due to keychain issues over ssh and Xcode wants provision setup, even if using the - identity
				// so, now codesign right at the end with the dummy signature so that there is signature at all, which IPP on windows will replace
				int exitCode;
				string output = Utils.RunLocalProcessAndReturnStdOut("/bin/sh", $"-c 'codesign -f -s - \"{zipSourceDir}\"", null, out exitCode);
				if (exitCode != 0)
				{
					throw new BuildException($"Failed to codesign with dummy identity, which should never happen [ExitCode = {exitCode}, output = {output}");
				}
				// also codesign the frameworks
				string frameworksDir = Path.Combine(zipSourceDir, "Frameworks");
				if (Directory.Exists(frameworksDir))
				{
					foreach (string frameworkDir in Directory.EnumerateDirectories(frameworksDir))
					{
						output = Utils.RunLocalProcessAndReturnStdOut("/bin/sh", $"-c 'codesign -f -s - \"{frameworkDir}\"", null, out exitCode);
						if (exitCode != 0)
						{
							throw new BuildException($"Failed to codesign with dummy identity, which should never happen [ExitCode = {exitCode}, output = {output}");
						}
					}
				}
			}

			// Please note this archiving code does not support Apple extended file attributes (xattrs).
			// Currently, this code is only reachable on Mac platforms - bear in mind that it may not set Unix file attribute bits correctly
			// if it is made to run from Windows, and thus may produce app packages that are not capable of running without further modification.
			using ZipArchive zip = ZipFile.Open(ipaName, ZipArchiveMode.Create);
			DirectoryReference sourceDir = new(zipSourceDir);

			foreach (string fileSystemEntryPath in Directory.EnumerateFiles(zipSourceDir, "*", SearchOption.AllDirectories))
			{
				string relativeSourcePath = new FileReference(fileSystemEntryPath).MakeRelativeTo(sourceDir);
				string destinationPath = Path.Combine(zipWorkingDir, relativeSourcePath);

				// The executable will be encrypted in the final distribution IPA and will compress very poorly, so keeping it
				// uncompressed gives a better indicator of IPA size for our distro builds
				bool bIsExecutable = Path.GetFileNameWithoutExtension(fileSystemEntryPath).Equals(gameName, StringComparison.OrdinalIgnoreCase);
				CompressionLevel compressionLevel = bIsExecutable ? CompressionLevel.NoCompression : CompressionLevel.Optimal;

				zip.CreateEntryFromFile(fileSystemEntryPath, destinationPath, compressionLevel);
			}
		}

		public static DirectoryReference GenerateAssetCatalog(FileReference? projectFile, UnrealTargetPlatform platform, ref bool bUserImagesExist)
		{
			string engineDir = Unreal.EngineDirectory.ToString();
			string buildDir = (((projectFile != null) ? projectFile.Directory.ToString() : (String.IsNullOrEmpty(UnrealBuildTool.GetRemoteIniPath()) ? Unreal.EngineDirectory.ToString() : UnrealBuildTool.GetRemoteIniPath()))) + "/Build/" + (platform == UnrealTargetPlatform.IOS ? "IOS" : "TVOS");
			string intermediateDir = (((projectFile != null) ? projectFile.Directory.ToString() : Unreal.EngineDirectory.ToString())) + "/Intermediate/" + (platform == UnrealTargetPlatform.IOS ? "IOS" : "TVOS");

			bUserImagesExist = false;

			string resourcesDir = Path.Combine(intermediateDir, "Resources");
			if (platform == UnrealTargetPlatform.TVOS)
			{
				// copy the template asset catalog to the appropriate directory
				string dir = Path.Combine(resourcesDir, "Assets.xcassets");
				if (!Directory.Exists(dir))
				{
					Directory.CreateDirectory(dir);
				}
				// create the directories
				foreach (string directory in Directory.EnumerateDirectories(Path.Combine(engineDir, "Build", "TVOS", "Resources", "Assets.xcassets"), "*", SearchOption.AllDirectories))
				{
					dir = directory.Replace(Path.Combine(engineDir, "Build", "TVOS"), intermediateDir, StringComparison.Ordinal);
					if (!Directory.Exists(dir))
					{
						Directory.CreateDirectory(dir);
					}
				}
				// copy the default files
				foreach (string file in Directory.EnumerateFiles(Path.Combine(engineDir, "Build", "TVOS", "Resources", "Assets.xcassets"), "*", SearchOption.AllDirectories))
				{
					dir = file.Replace(Path.Combine(engineDir, "Build", "TVOS"), intermediateDir, StringComparison.Ordinal);
					File.Copy(file, dir, true);
					FileInfo destFileInfo = new(dir);
					destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
				}
				// copy the icons from the game directory if it has any
				string[][] images = [
					["Icon_Large_Back-1280x768.png", "App Icon & Top Shelf Image.brandassets/App Icon - Large.imagestack/Back.imagestacklayer/Content.imageset"],
					["Icon_Large_Front-1280x768.png", "App Icon & Top Shelf Image.brandassets/App Icon - Large.imagestack/Front.imagestacklayer/Content.imageset"],
					["Icon_Large_Middle-1280x768.png", "App Icon & Top Shelf Image.brandassets/App Icon - Large.imagestack/Middle.imagestacklayer/Content.imageset"],
					["Icon_Small_Back-400x240.png", "App Icon & Top Shelf Image.brandassets/App Icon.imagestack/Back.imagestacklayer/Content.imageset"],
					["Icon_Small_Back-800x480.png", "App Icon & Top Shelf Image.brandassets/App Icon.imagestack/Back.imagestacklayer/Content.imageset"],
					["Icon_Small_Front-400x240.png", "App Icon & Top Shelf Image.brandassets/App Icon.imagestack/Front.imagestacklayer/Content.imageset"],
					["Icon_Small_Front-800x480.png", "App Icon & Top Shelf Image.brandassets/App Icon.imagestack/Front.imagestacklayer/Content.imageset"],
					["Icon_Small_Middle-400x240.png", "App Icon & Top Shelf Image.brandassets/App Icon.imagestack/Middle.imagestacklayer/Content.imageset"],
					["Icon_Small_Middle-800x480.png", "App Icon & Top Shelf Image.brandassets/App Icon.imagestack/Middle.imagestacklayer/Content.imageset"],
					["TopShelfWide-2320x720@2x.png", "App Icon & Top Shelf Image.brandassets/Top Shelf Image Wide.imageset"],
					["TopShelfWide-2320x720.png", "App Icon & Top Shelf Image.brandassets/Top Shelf Image Wide.imageset"],
				];
				dir = Path.Combine(intermediateDir, "Resources", "Assets.xcassets");

				string buildResourcesGraphicsDir = Path.Combine(buildDir, "Resources", "Assets.xcassets");
				for (int index = 0; index < images.Length; ++index)
				{
					string sourceDir = Path.Combine((Directory.Exists(buildResourcesGraphicsDir) ? (buildDir) : (Path.Combine(engineDir, "Build", "TVOS"))),
						"Resources",
						"Assets.xcassets");
					string image = Path.Combine(sourceDir, images[index][1], images[index][0]);

					if (File.Exists(image))
					{
						bUserImagesExist |= image.StartsWith(buildResourcesGraphicsDir, StringComparison.Ordinal);

						File.Copy(image, Path.Combine(dir, images[index][1], images[index][0]), true);
						FileInfo destFileInfo = new(Path.Combine(dir, images[index][1], images[index][0]));
						destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
					}
				}
			}
			else
			{
				// copy the template asset catalog to the appropriate directory
				string dir = Path.Combine(resourcesDir, "Assets.xcassets");
				if (!Directory.Exists(dir))
				{
					Directory.CreateDirectory(dir);
				}
				// create the directories
				foreach (string directory in Directory.EnumerateDirectories(Path.Combine(engineDir, "Build", "IOS", "Resources", "Assets.xcassets"), "*", SearchOption.AllDirectories))
				{
					dir = directory.Replace(Path.Combine(engineDir, "Build", "IOS"), intermediateDir, StringComparison.Ordinal);
					if (!Directory.Exists(dir))
					{
						Directory.CreateDirectory(dir);
					}
				}
				// copy the default files
				foreach (string file in Directory.EnumerateFiles(Path.Combine(engineDir, "Build", "IOS", "Resources", "Assets.xcassets"), "*", SearchOption.AllDirectories))
				{
					dir = file.Replace(Path.Combine(engineDir, "Build", "IOS"), intermediateDir, StringComparison.Ordinal);
					File.Copy(file, dir, true);
					FileInfo destFileInfo = new(dir);
					destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
				}
				// copy the icons from the game directory if it has any
				string[][] images = [
					["IPhoneIcon20@2x.png", "Icon20@2x.png"],
					["IPhoneIcon20@3x.png", "Icon20@3x.png"],
					["IPhoneIcon29@2x.png", "Icon29@2x.png"],
					["IPhoneIcon29@3x.png", "Icon29@3x.png"],
					["IPhoneIcon40@2x.png", "Icon40@2x.png"],
					["IPhoneIcon40@3x.png", "Icon40@3x.png"],
					["IPhoneIcon60@2x.png", "Icon60@2x.png"],
					["IPhoneIcon60@3x.png", "Icon60@3x.png"],
					["IPadIcon20@2x.png", "Icon20@2x.png"],
					["IPadIcon29@2x.png", "Icon29@2x.png"],
					["IPadIcon40@2x.png", "Icon40@2x.png"],
					["IPadIcon76@2x.png", "Icon76@2x.png"],
					["IPadIcon83.5@2x.png", "Icon83.5@2x.png"],
					["Icon1024.png", "Icon1024.png"],
				];
				dir = Path.Combine(intermediateDir, "Resources", "Assets.xcassets", "AppIcon.appiconset");

				string buildResourcesGraphicsDir = Path.Combine(buildDir, "Resources", "Graphics");
				for (int index = 0; index < images.Length; ++index)
				{
					string image = Path.Combine((Directory.Exists(Path.Combine(buildDir, "Resources", "Graphics")) ? (buildDir) : (Path.Combine(engineDir, "Build", "IOS"))), "Resources", "Graphics", images[index][1]);
					if (File.Exists(image))
					{
						bUserImagesExist |= image.StartsWith(buildResourcesGraphicsDir, StringComparison.Ordinal);

						File.Copy(image, Path.Combine(dir, images[index][0]), true);
						FileInfo destFileInfo = new(Path.Combine(dir, images[index][0]));
						destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
					}
				}

				StringBuilder contentsJson = new();

				contentsJson.AppendLine("{");
				contentsJson.AppendLine("\"images\" : [");
				contentsJson.AppendLine("{");
				contentsJson.AppendLine("\"size\" : \"60x60\",");
				contentsJson.AppendLine("\"idiom\" : \"iphone\",");
				contentsJson.AppendLine("\"filename\" : \"IPhoneIcon60@2x.png\",");
				contentsJson.AppendLine("\"scale\" : \"2x\"");
				contentsJson.AppendLine("},");
				contentsJson.AppendLine("{");
				contentsJson.AppendLine("\"size\" : \"76x76\",");
				contentsJson.AppendLine("\"idiom\" : \"ipad\",");
				contentsJson.AppendLine("\"filename\" : \"IPadIcon76@2x.png\",");
				contentsJson.AppendLine("\"scale\" : \"2x\"");
				contentsJson.AppendLine("},");
				contentsJson.AppendLine("{");
				contentsJson.AppendLine("\"size\" : \"83.5x83.5\",");
				contentsJson.AppendLine("\"idiom\" : \"ipad\",");
				contentsJson.AppendLine("\"filename\" : \"IPadIcon83.5@2x.png\",");
				contentsJson.AppendLine("\"scale\" : \"2x\"");
				contentsJson.AppendLine("},");
				contentsJson.AppendLine("{");
				contentsJson.AppendLine("\"size\" : \"1024x1024\",");
				contentsJson.AppendLine("\"idiom\" : \"ios-marketing\",");
				contentsJson.AppendLine("\"filename\" : \"Icon1024.png\",");
				contentsJson.AppendLine("\"scale\" : \"1x\"");
				contentsJson.AppendLine("},");

				string[][] iconsInfo = [
					["IPhoneIcon20@2x.png", "\"20x20\"", "\"iphone\"", "\"2x\""],
					["IPhoneIcon20@3x.png", "\"20x20\"", "\"iphone\"", "\"3x\""],
					["IPhoneIcon29@2x.png", "\"29x29\"", "\"iphone\"", "\"2x\""],
					["IPhoneIcon29@3x.png", "\"29x29\"", "\"iphone\"", "\"3x\""],
					["IPhoneIcon40@2x.png", "\"40x40\"", "\"iphone\"", "\"2x\""],
					["IPhoneIcon40@3x.png", "\"40x40\"", "\"iphone\"", "\"3x\""],
					["IPhoneIcon60@3x.png", "\"60x60\"", "\"iphone\"", "\"3x\""],
					["IPadIcon20@2x.png", "\"20x20\"", "\"ipad\"", "\"2x\""],
					["IPadIcon29@2x.png", "\"29x29\"", "\"ipad\"", "\"2x\""],
					["IPadIcon40@2x.png", "\"40x40\"", "\"ipad\"", "\"2x\""],
				];

				for (int index = 0; index < iconsInfo.Length; ++index)
				{
					if (File.Exists(Path.Combine(dir, iconsInfo[index][0])))
					{
						contentsJson.AppendLine("{");
						contentsJson.AppendLine("\"size\" : " + iconsInfo[index][1] + ",");
						contentsJson.AppendLine("\"idiom\" : " + iconsInfo[index][2] + ",");
						contentsJson.AppendLine("\"filename\" : \"" + iconsInfo[index][0] + "\",");
						contentsJson.AppendLine("\"scale\" : " + iconsInfo[index][3]);
						contentsJson.AppendLine("},");
					}
				}

				contentsJson.AppendLine("],");
				contentsJson.AppendLine("\"info\" : {");
				contentsJson.AppendLine("\"version\" : 1,");
				contentsJson.AppendLine("\"author\" : \"xcode\"");
				contentsJson.AppendLine("}");
				contentsJson.AppendLine("}");

				string contentsFile = Path.Combine(intermediateDir, "Resources", "Assets.xcassets", "AppIcon.appiconset", "Contents.json");
				File.WriteAllText(contentsFile, contentsJson.ToString());

			}
			return new DirectoryReference(resourcesDir);
		}

		public override ICollection<FileItem> PostBuild(ReadOnlyTargetRules Target, FileItem Executable, LinkEnvironment BinaryLinkEnvironment, IActionGraphBuilder Graph)
		{
			List<FileItem> outputFiles = [.. base.PostBuild(Target, Executable, BinaryLinkEnvironment, Graph)];

			if (BinaryLinkEnvironment.bIsBuildingLibrary)
			{
				return outputFiles;
			}

			// For IOS/tvOS, generate the dSYM file if needed or requested
			if (Target!.IOSPlatform.bGeneratedSYM)
			{
				List<FileItem> files = GenerateDebugInfo(Executable, Graph, Logger);
				foreach (FileItem item in files)
				{
					outputFiles.Add(item);
				}
				if (ProjectSettings.GenerateCrashReportSymbols)
				{
					outputFiles.Add(GeneratePseudoPDB(Executable, Graph));
				}
			}

			// The base class AppleToolchain makes the shared postbuild sync object, so we are done
			return outputFiles;
		}

		public void StripSymbols(FileReference sourceFile, FileReference targetFile)
		{
			StripSymbolsWithXcode(sourceFile, targetFile, AppleToolChainSettings.ToolchainDir);
		}

		public override void SetupBundleDependencies(ReadOnlyTargetRules Target, IEnumerable<UEBuildBinary> Binaries, string GameName)
		{
			base.SetupBundleDependencies(Target, Binaries, GameName);

			foreach (UEBuildBinary binary in Binaries)
			{
				s_bundleDependencies.Add(FileItem.GetItemByFileReference(binary.OutputFilePath));
			}
		}
	};
}
