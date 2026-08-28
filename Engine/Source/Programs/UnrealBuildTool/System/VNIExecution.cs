// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using UnrealBuildBase;
using EpicGames.LogMatchers;
using OpenTelemetry.Trace;

namespace UnrealBuildTool
{
	/// <summary>
	/// Information about a module that needs to be passed to the Verse VNI tool for code generation
	/// </summary>
	class VNIModuleInfo
	{
		/// <summary>
		/// Module name
		/// </summary>
		public string ModuleName;
		
		/// <summary>
		/// Build-unique name that will be visible to end-users in public contexts.
		/// </summary>
		public string PublicName;

		/// <summary>
		/// Name of plugin this module belongs to, "Engine" or "Game"
		/// </summary>
		public string MountPointName;

		/// <summary>
		/// Verse path of the root Verse module associated with this build module
		/// </summary>
		public string VersePath;

		/// <summary>
		/// If Verse code associated with this module is allowed to be seen by users outside of Epic
		/// </summary>
		public VerseScope VerseScope;

		/// <summary>
		/// Path to the module rules file
		/// </summary>
		public FileReference ModuleRulesFile;

		/// <summary>
		/// Directory where the Verse package is located
		/// </summary>
		public DirectoryReference VerseDirectory => DirectoryReference.Combine(ModuleRulesFile.Directory, "Verse");

		/// <summary>
		/// Names of modules with Verse code that this module's Verse code depends on
		/// </summary>
		public List<string> VerseDependencies;

		/// <summary>
		/// Directory containing generated code
		/// </summary>
		public DirectoryItem GeneratedCodeDirectory;

		/// <summary>
		/// If true, non-imported native types need VNI generated code.  Otherwise UHT generated code is used.
		/// </summary>
		public bool EnableVNI;

		public VNIModuleInfo(
			string ModuleName,
			string PublicName,
			string MountPointName,
			string VersePath,
			VerseScope VerseScope,
			FileReference ModuleRulesFile,
			List<string> VerseDependencies,
			DirectoryItem GeneratedCodeDirectory,
			bool EnableVNI)
		{
			this.ModuleName = ModuleName;
			this.PublicName = PublicName;
			this.MountPointName = MountPointName;
			this.VersePath = VersePath;
			this.VerseScope = VerseScope;
			this.ModuleRulesFile = ModuleRulesFile;
			this.VerseDependencies = VerseDependencies;
			this.GeneratedCodeDirectory = GeneratedCodeDirectory;
			this.EnableVNI = EnableVNI;
		}

		public VNIModuleInfo(BinaryArchiveReader Reader)
		{
			ModuleName = Reader.ReadString()!;
			PublicName = Reader.ReadString()!;
			MountPointName = Reader.ReadString()!;
			VersePath = Reader.ReadString()!;
			VerseScope = (VerseScope)Reader.ReadInt()!;
			ModuleRulesFile = Reader.ReadFileReference();
			GeneratedCodeDirectory = Reader.ReadDirectoryItem()!;
			EnableVNI = Reader.ReadBool();
			VerseDependencies = Reader.ReadList(() => Reader.ReadString())!;
		}

		public void Write(BinaryArchiveWriter Writer)
		{
			Writer.WriteString(ModuleName);
			Writer.WriteString(PublicName);
			Writer.WriteString(MountPointName);
			Writer.WriteString(VersePath);
			Writer.WriteInt((int)VerseScope);
			Writer.WriteFileReference(ModuleRulesFile);
			Writer.WriteDirectoryItem(GeneratedCodeDirectory);
			Writer.WriteBool(EnableVNI);
			Writer.WriteList(VerseDependencies, x => Writer.WriteString(x));
		}

		public override string ToString()
		{
			return ModuleName;
		}
	}

	/// <summary>
	/// This handles all running of the VNI tool
	/// </summary>
	class VNIExecution
	{
		// Temporary data structure to build the VNI module dependency tree
		class GatheredModule
		{
			public GatheredModule(UEBuildModule Module, string MountPointName)
			{
				this.Module = Module;
				this.MountPointName = MountPointName;
			}

			public UEBuildModule Module;
			public string MountPointName;

			public HashSet<string> PublicVerseDependencies = new(); // Other modules that have Verse that this module depends on
			public HashSet<string> PrivateVerseDependencies = new(); // Other modules that have Verse that this module depends on

		};

		public static void SetupVNIModules(IEnumerable<UEBuildModuleCPP> BuildModules, out List<VNIModuleInfo> VNIModules)
		{
			Dictionary<string, GatheredModule> GatheredModules = new();

			foreach (UEBuildModule Module in BuildModules)
			{
				GatherModuleRecursively(Module, GatheredModules);
			}

			foreach (KeyValuePair<string, GatheredModule> VerseModule in GatheredModules)
			{
				if (VerseModule.Value.Module is UEBuildModuleCPP Module)
				{
					if (Module.bHasVerse)
					{
						if (!Module.Rules.bUsePrecompiled)
						{
							// Add VNI folder
							DirectoryItem GeneratedCodeDirectoryVNI = DirectoryItem.GetItemByDirectoryReference(Module.GeneratedCodeDirectoryVNI!);
							List<FileItem> GeneratedCppFiles = Module.Rules.VerseEnableVNI ? [FileItem.GetItemByFileReference(FileReference.Combine(GeneratedCodeDirectoryVNI.Location, GetGeneratedFileName(Module.Name)))] : [];

							Module.GeneratedCppDirectories ??= [];
							Module.GeneratedCppDirectories.Add(new(GeneratedCodeDirectoryVNI, GeneratedCppFiles));
						}
					}
					else
					{
						// Remove any stale generated code directory
						if (Module.GeneratedCodeDirectoryVNI != null && !Module.Rules.bUsePrecompiled)
						{
							if (DirectoryReference.Exists(Module.GeneratedCodeDirectoryVNI!))
							{
								Directory.Delete(Module.GeneratedCodeDirectoryVNI!.FullName, true);
								// Also delete parent directory if now empty
								if (!Directory.EnumerateFileSystemEntries(Module.GeneratedCodeDirectory!.FullName).Any())
								{
									Directory.Delete(Module.GeneratedCodeDirectory!.FullName, true);
								}
							}
						}
					}
				}
			}

			// Note: The cases asserted by exclamation signs below have been validated previously in GatherModuleRecursively()
			VNIModules = [.. GatheredModules
				.Where(x => x.Value.Module.bHasVerse)
				.Select(x => new VNIModuleInfo(
					x.Value.Module.Name,
					x.Value.Module.Rules.VerseModulePublicName ?? String.Empty,
					x.Value.MountPointName,
					x.Value.Module.Rules.VersePath!, // We validated this previously
					x.Value.Module.Rules.VerseScope,
					x.Value.Module.RulesFile,
					[.. x.Value.PublicVerseDependencies.Union(x.Value.PrivateVerseDependencies)],
					DirectoryItem.GetItemByDirectoryReference((x.Value.Module as UEBuildModuleCPP)!.GeneratedCodeDirectoryVNI!),
					x.Value.Module.Rules.VerseEnableVNI))];

			// Make sure this collection is stable
			foreach (VNIModuleInfo Module in VNIModules)
			{
				Module.VerseDependencies.Sort(StringComparer.Ordinal);
			}
		}

		static GatheredModule GatherModuleRecursively(UEBuildModule Module, Dictionary<string, GatheredModule> GatheredModules)
		{
			// If this module has associated Verse code, make sure it also specifies a Verse path
			if (Module.bHasVerse)
			{
				if (Module.Rules?.VersePath == null)
				{
					throw new BuildException("Module '{0}' has associated Verse code but does not specify a VersePath in its Build.cs file.", Module.Name);
				}

				// NOTE: (yiliang.siew) If a module is in a plugin that's marked as client-only, but also contains Verse code, that's not allowed.
				// The reason for this is that Verse is meant to be server-authoritative, and if there are client-only plugins that contain Verse
				// code, that would mean that the server would not be able to have access to that code and would not be able to compile it, nor
				// would code that relies on client-specific functionality be able to execute.
				IEnumerable<TargetType> SupportedTargetTypes = Module.Rules.GetType().GetCustomAttributes<SupportedTargetTypesAttribute>().SelectMany(x => x.TargetTypes).Distinct();
				// Account for Verse-enabled modules that are not in a plugin.
				if (SupportedTargetTypes.Any() && !SupportedTargetTypes.Contains(TargetType.Server))
				{
					throw new BuildException("Module '{0}' has associated Verse code but is marked as unsupported on the server. This is unsupported; " +
						"The reason for this is that Verse is meant to be server-authoritative and the server needs to have access to that code in order to " +
						"be able to compile it. Other Verse code that depends on the Verse APIs in this module also wouldn't be able to execute.", Module.Name);
				}
				if (Module.Rules.Plugin != null && Module.Rules.Plugin.Descriptor.Modules != null)
				{
					PluginInfo? Plugin = Module.Rules?.Plugin;
					ModuleLoadingPhase? CurrentLoadingPhase = Plugin?.Descriptor?.Modules?.FirstOrDefault(x => x.Name == Module.Name)?.LoadingPhase;
					if (IsVNIModuleInUnsupportedPhase(Module.Name, CurrentLoadingPhase ?? ModuleLoadingPhase.Default))
					{
						throw new BuildException("Module '{0}' has associated Verse code but is being loaded in an unsupported phase: {1} by plugin {2}. All Verse-enabled modules have to load after `PreDefault`.", Module.Name, CurrentLoadingPhase, Plugin?.Name);
					}
					// TODO: This seems really inefficient, but there doesn't seem to be any other way to acquire the necessary information without 
					// getting to the module descriptor.
					bool bClientOnly = Module.Rules?.Plugin.Descriptor.Modules.FirstOrDefault(x => x.Name == Module.Name)?.Type == ModuleHostType.ClientOnly;
					if (bClientOnly)
					{
						throw new BuildException("Module '{0}' has associated Verse code but its plugin: {1} is also marked as client-only. This is unsupported; " +
							"The reason for this is that Verse is meant to be server-authoritative, and if there are client-only modules that " +
							"contain Verse code, that would mean that the server would not be able to have access to that code and would not be " +
							"able to compile it, nor would code that relies on client-specific functionality be able to execute.", Module.Name, Module.Rules?.Plugin.Name);
					}
				}
			}

			string MountPointName = UHTExecution.GetVerseMountPointForModule(Module);
			string ModulePackageName = $"{MountPointName}/{Module.Name}";
			if (!GatheredModules.TryGetValue(ModulePackageName, out GatheredModule? Gathered))
			{
				Gathered = new GatheredModule(Module, MountPointName);
				GatheredModules.Add(ModulePackageName, Gathered);

				// Only recurse into this module's dependencies if it is a Verse module
				// That means that any module without Verse will stop the search
				if (Module.bHasVerse)
				{
					if (Module.PublicDependencyModules != null)
					{
						foreach (UEBuildModule PublicDependency in Module.PublicDependencyModules)
						{
							GatheredModule GatheredDependency = GatherModuleRecursively(PublicDependency, GatheredModules);
							if (GatheredDependency.Module.bHasVerse)
							{
								Gathered.PublicVerseDependencies.Add($"{GatheredDependency.MountPointName}/{PublicDependency.Name}");
							}
							Gathered.PublicVerseDependencies.UnionWith(GatheredDependency.PublicVerseDependencies);
						}
					}

					if (Module.PrivateDependencyModules != null)
					{
						foreach (UEBuildModule PrivateDependency in Module.PrivateDependencyModules)
						{
							GatheredModule GatheredDependency = GatherModuleRecursively(PrivateDependency, GatheredModules);
							if (GatheredDependency.Module.bHasVerse)
							{
								Gathered.PrivateVerseDependencies.Add($"{GatheredDependency.MountPointName}/{PrivateDependency.Name}");
							}
							Gathered.PrivateVerseDependencies.UnionWith(GatheredDependency.PublicVerseDependencies); // This is correct, private inherits public
						}
					}
				}
			}

			return Gathered;
		}

		/// <summary>
		/// Create a Verse vproject file from a list of VNIModuleInfo
		/// </summary>
		static void WriteVNIProjectFile(FileReference FilePath, List<VNIModuleInfo> VNIModules)
		{
			// Make sure directory exists
			DirectoryReference.CreateDirectory(FilePath.Directory);

			// Generate JSON
			using (StreamWriter Writer = new(FilePath.FullName))
			{
				EpicGames.Core.JsonWriter OutJSON = new(Writer);
				OutJSON.WriteObjectStart();
				{
					OutJSON.WriteArrayStart("packages");
					{
						foreach (VNIModuleInfo Info in VNIModules)
						{
							OutJSON.WriteObjectStart();
							{
								OutJSON.WriteObjectStart("desc");
								{
									OutJSON.WriteValue("name", $"{Info.MountPointName}/{Info.ModuleName}");
									OutJSON.WriteValue("publicName", $"{Info.PublicName}");
									OutJSON.WriteValue("dirPath", Info.VerseDirectory.FullName);
									OutJSON.WriteObjectStart("settings");
									{
										OutJSON.WriteValue("versePath", Info.VersePath);
										OutJSON.WriteValue("verseScope", Info.VerseScope.ToString());
										OutJSON.WriteArrayStart("dependencyPackages");
										{
											foreach (string Dependency in Info.VerseDependencies)
											{
												OutJSON.WriteValue(Dependency);
											}
										}
										OutJSON.WriteArrayEnd();
										OutJSON.WriteValue("vniDestDir", Info.GeneratedCodeDirectory.FullName);
										OutJSON.WriteValue("enableVNI", Info.EnableVNI);
									}
									OutJSON.WriteObjectEnd();
								}
								OutJSON.WriteObjectEnd();

								OutJSON.WriteValue("readOnly", true);
							}
							OutJSON.WriteObjectEnd();
						}
					}
					OutJSON.WriteArrayEnd();
				}
				OutJSON.WriteObjectEnd();
			}
		}

		/// <summary>
		/// Gets VNI Tool binary path
		/// </summary>
		static FileReference GetVerseCompilerCmdPath()
		{
			string PlatformSubDir;
			string ExecutableName;
			if (Environment.OSVersion.Platform == PlatformID.Win32NT)
			{
				PlatformSubDir = "Win64";
				ExecutableName = "VerseCompilerCmd.exe";
			}
			else if (Environment.OSVersion.Platform == PlatformID.MacOSX ||
				RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
			{
				PlatformSubDir = "Mac";
				ExecutableName = "VerseCompilerCmd";
			}
			else if (Environment.OSVersion.Platform == PlatformID.Unix)
			{
				PlatformSubDir = "Linux";
				ExecutableName = "VerseCompilerCmd";
			}
			else
			{
				throw new BuildException("Unsupported platform {0}", Environment.OSVersion.Platform.ToString());
			}

			DirectoryReference BinariesDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries");
			return FileReference.Combine(BinariesDirectory, PlatformSubDir, ExecutableName);
		}

		/// <summary>
		/// Returns the name of the file the VNI tool will write into a module's generated code directory.
		/// </summary>
		/// <param name="ModuleName">Module to return the output file name for</param>
		static string GetGeneratedFileName(string ModuleName) => ModuleName + ".package.gen.cpp";

		public static void PrepopulateDirectoryCache(TargetMakefile Makefile)
		{
			Parallel2.ForEach(Makefile.VNIModules, mi =>
			{
				DirectoryReference.CreateDirectory(mi.GeneratedCodeDirectory.Location);
				mi.GeneratedCodeDirectory.PrepopulateCache(mi.EnableVNI ? [GetGeneratedFileName(mi.ModuleName)] : []);
			});
		}

		static void ResetCachedVNIInfo(List<VNIModuleInfo> VNIModules)
		{
			foreach (VNIModuleInfo ModuleInfo in VNIModules)
			{
				ModuleInfo.GeneratedCodeDirectory.ResetCachedInfo();
			}
		}

		public static void WaitForExecution(Task executionTask, TargetMakefile Makefile)
		{
			using TelemetrySpan _ = UbtTracer.StartActiveSpan("VNIWait");
			executionTask.Wait();
			ResetCachedVNIInfo(Makefile.VNIModules);
		}

		/// <summary>
		/// Runs the precompiled VNI tool
		/// Since the VNI tool performs extensive file date/manifest checking already we're not spending time here
		/// determining if it should be run in the first place, but run it _always_
		/// </summary>
		public static void ExecuteVNITool(TargetMakefile Makefile, TargetDescriptor TargetDescriptor, ILogger Logger, bool resetDirectoryCache = true)
		{
			using TelemetrySpan _ = UbtTracer.StartActiveSpan("VNI");

			// Write vproject file
			FileReference VNIProjectLocation = FileReference.Combine(Makefile.ProjectIntermediateDirectoryNoArch.ParentDirectory!, "VNI.vproject");
			WriteVNIProjectFile(VNIProjectLocation, Makefile.VNIModules);

			DirectoryReference BaseDir = Makefile.ExecutableFile.Directory;
			string? RelativeBaseDir = UEBuildTarget.GetRelativeBaseDir(Makefile.ExecutableFile.Directory, TargetDescriptor.Platform);
			if (RelativeBaseDir != null)
			{
				// Copy the logic from UEBuildTarget.SetupGlobalEnvironment ~ln 3645 that defines UE_RELATIVE_BASE_DIR to make the BaseDir relative to the Engine directory
				// This ensures that the source file gathering can always use FPlatformProcess:BaseDir reliably since it has UE_RELATIVE_BASE_DIR baked in
				BaseDir = DirectoryReference.Combine(Makefile.ExecutableFile.Directory, RelativeBaseDir);
			}

			// We pass BaseDir to the tool, so the directory needs to exist.
			DirectoryReference.CreateDirectory(BaseDir);

			// Invoke the VNI tool
			FileReference Path = GetVerseCompilerCmdPath();

			System.Diagnostics.Stopwatch s = new();
			s.Start();
			string UseVerseBPVMArg = Makefile.bUseVerseBPVM ? " -useVerseBPVM" : "";
			DateTime StartTimeUtc = DateTime.UtcNow;
			int Result = RunExternalNativeExecutable(Path, $"\"{VNIProjectLocation}\" -module=VerseNativeInterfaceGen -basedir=\"{BaseDir}\"{UseVerseBPVMArg} -log", Logger);
			if (Result != 0)
			{
				Logger.LogError("error: VNI code generation for {Target} failed with exit code {ExitCode} (0x{ExitCodeHex})", TargetDescriptor.Name, Result, ((uint)Result).ToString("X8"));
				// A signal exit (128+N) on Mac usually means the tool died without writing anything
				// to stdout/stderr; the system crash reporter is then the best source of a callstack.
				if (Result > 128 && RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
				{
					PrintMacCrashReports(Path, StartTimeUtc, Logger);
				}
				throw new CompilationResultException(CompilationResult.OtherCompilationError);
			}
			// We need to reset the cache of all generated VNI files to force them to update now that we're done.
			if (resetDirectoryCache)
			{
				ResetCachedVNIInfo(Makefile.VNIModules);
			}
			s.Stop();
			Logger.LogInformation("VNI code generated for {Target} in {Time} seconds", TargetDescriptor.Name, s.Elapsed.TotalSeconds);
		}

		public static Task RunVNIAsync(IEnumerable<UEBuildModuleCPP> ModulesToGenerateHeadersFor, TargetMakefile Makefile, TargetDescriptor TargetDescriptor, ILogger Logger, bool resetDirectoryCache = true)
		{
			return Task.Run(() =>
			{
				// Prepare cached data for VNI header generation
				using (UbtTracer.StartActiveSpan("UHTExecution.SetupVNIModules()"))
				{
					SetupVNIModules(ModulesToGenerateHeadersFor, out Makefile.VNIModules);
				}

				// NOTE: Even in Gather mode, we need to run VNI to make sure the files exist for the static action graph to be setup correctly.  This is because VNI generates .cpp
				// files that are injected as top level prerequisites.  If VNI only emitted included header files, we wouldn't need to run it during the Gather phase at all.
				if (Makefile.VNIModules.Count > 0)
				{
					using (UbtTracer.StartActiveSpan("ExternalExecution.ExecuteVNITool()"))
					{
						ExecuteVNITool(Makefile, TargetDescriptor, Logger, resetDirectoryCache);
					}
				}
			});
		}

		/// <summary>
		/// Echo any macOS crash reports written for the given executable since StartTimeUtc into the log.
		/// The system crash reporter writes a symbolicated report to Library/Logs/DiagnosticReports, which
		/// is often the only record of a callstack on a build machine.
		/// </summary>
		static void PrintMacCrashReports(FileReference ExePath, DateTime StartTimeUtc, ILogger Logger)
		{
			// The crash report is written asynchronously after the process dies; give it time to appear.
			Logger.LogInformation("Pausing before checking for crash reports...");
			System.Threading.Thread.Sleep(TimeSpan.FromSeconds(10));

			string ProcessName = ExePath.GetFileNameWithoutAnyExtensions();
			List<FileInfo> ReportFileInfos = MacCrashReportUtils.FindCrashReports(StartTimeUtc, ProcessName);
			if (ReportFileInfos.Count == 0)
			{
				Logger.LogInformation("No crash reports found for {ProcessName} in Library/Logs/DiagnosticReports", ProcessName);
				return;
			}

			MacCrashReportUtils.LogCrashReports(ReportFileInfos, Logger);
		}

		/// <summary>
		/// Run an external native executable (and capture the output), given the executable path and the commandline.
		/// </summary>
		public static int RunExternalNativeExecutable(FileReference ExePath, string Commandline, ILogger Logger)
		{
			Logger.LogDebug("RunExternalExecutable {ExePathFullName} {Commandline}", ExePath.FullName, Commandline);

			using LogEventParser Parser = new(Logger);
			Parser.AddMatchers(LogMatcherCollections.UBTMatchers);
			object ParserLock = new();

			void PrintProcessOutput(DataReceivedEventArgs Event)
			{
				// DataReceivedEventHandler fires with null when the stream closes; ignore those.
				if (!String.IsNullOrEmpty(Event.Data))
				{
					lock (ParserLock)
					{
						Parser.WriteLine(Event.Data);
					}
				}
			}

			using Process GameProcess = new();
			GameProcess.StartInfo.FileName = ExePath.FullName;
			GameProcess.StartInfo.Arguments = Commandline;
			GameProcess.StartInfo.UseShellExecute = false;
			GameProcess.StartInfo.RedirectStandardOutput = true;
			GameProcess.StartInfo.RedirectStandardError = true;
			GameProcess.OutputDataReceived += (s, e) => PrintProcessOutput(e);
			GameProcess.ErrorDataReceived += (s, e) => PrintProcessOutput(e);
			GameProcess.Start();
			GameProcess.BeginOutputReadLine();
			GameProcess.BeginErrorReadLine();
			GameProcess.WaitForExit();

			// Flush any buffered (e.g. incomplete multi-line match) output before the parser is disposed,
			// so crash/assert tail output from the child process is not lost.
			lock (ParserLock)
			{
				Parser.Flush();
			}

			return GameProcess.ExitCode;
		}

		/// <summary>
		/// If a module _could_ have VNI - we cannot allow it to have an earlier loading phase than `Solaris` or `VerseNative`, because 
		/// we rely on those being initialized first and having their `StartupModule` procs called so that they can correctly register and load the packages of VNI plugins.
		/// </summary>
		static bool IsVNIModuleInUnsupportedPhase(in string ModuleName, ModuleLoadingPhase Phase)
		{
			// We allow certain modules through no matter what phase they are in.
			switch (ModuleName)
			{
				case "Solaris":
				case "VerseNative":
				case "VersePredicts":
				case "SolarisRuntimeTests":
					return false;
				default:
					break;
			}

			// Note: ModuleLoadingPhase enum is not in numeric order so we must list out the invalid phases manually.
			switch (Phase)
			{
				case ModuleLoadingPhase.EarliestPossible:
				case ModuleLoadingPhase.PostConfigInit:
				case ModuleLoadingPhase.PostSplashScreen:
				case ModuleLoadingPhase.PreEarlyLoadingScreen:
				case ModuleLoadingPhase.PreLoadingScreen:
				case ModuleLoadingPhase.PreDefault:
					return true;
				default:
					return false;
			}
		}
	}
}
