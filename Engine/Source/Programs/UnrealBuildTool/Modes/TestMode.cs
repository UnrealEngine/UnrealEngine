// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Builds low level tests on one or more targets.
	/// </summary>
	internal sealed class TestMode : IToolMode<TestMode>
	{
		public static string Name => "Test";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.ShowExecutionTime;

		private readonly string _engineModule = "Engine";
		private readonly string _applicationCoreModule = "ApplicationCore";
		private readonly string _coreUObjectModule = "CoreUObject";
		private readonly string _editorModule = "UnrealEd";

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// Whether we're building implicit tests (default is explicit)
		/// </summary>
		[CommandLine("-Implicit")]
		bool _implicit = false;

		/// <summary>
		/// Whether we're cleaning tests instead of just building
		/// </summary>
		[CommandLine("-CleanTests")]
		bool _cleanTests = false;

		/// <summary>
		/// Whether we're rebuilding tests instead of just building. -Rebuild, read by TargetDescriptor, rebuilds the targets it applies to.
		/// </summary>
		[CommandLine("-RebuildTests")]
		bool _rebuildTests = false;

		/// <summary>
		/// Updates tests' build graph metadata files for explicit tests
		/// </summary>
		[CommandLine("-GenerateMetadata")]
		bool _generateMetadata = false;

		/// <summary>
		/// Specific project file to run tests on or update test metadata
		/// </summary>
		[CommandLine("-Project")]
		FileReference? _projectFile = null;

		/// <summary>
		/// Specific modules to be selected as the only test bearers, as a comma separated string
		/// </summary>
		[CommandLine("-SelectModules")]
		string _selectModules = String.Empty;

		/// <summary>
		/// Whether this build needs code coverage. Read here too (not just via TargetRules.bCodeCoverage) so
		/// -SelectModules can scope instrumentation - see AnalyzeDependencyGraph.
		/// </summary>
		[CommandLine("-CodeCoverage", Value = "true")]
		bool _codeCoverage = false;
#pragma warning restore IDE0044

		/// <summary>
		/// A target whose tests this mode builds, with the settings worked out for it alone
		/// </summary>
		/// <param name="descriptor">Descriptor of the target</param>
		/// <param name="selectModules">Modules of -SelectModules that the target has and supports, as a comma separated string</param>
		private sealed class TestTarget(TargetDescriptor descriptor, string selectModules)
		{
			/// <summary>
			/// Descriptor of the target
			/// </summary>
			public TargetDescriptor Descriptor { get; } = descriptor;

			/// <summary>
			/// Modules of -SelectModules that the target has and supports, as a comma separated string
			/// </summary>
			public string SelectModules { get; set; } = selectModules;

			/// <summary>
			/// Set by AnalyzeDependencyGraph when -CodeCoverage and -SelectModules are both used: path to a
			/// generated filter list, re-injected into the target's arguments like SelectModules.
			/// </summary>
			public string? CodeCoverageFilterFilesListPath { get; set; }
		}

		/// <summary>
		/// Main entry point
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		/// <param name="logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			arguments.ApplyTo(buildConfiguration);
			XmlConfig.ApplyTo(buildConfiguration);

			string? generateFor;
			arguments.TryGetValue("-GenerateFor=", out generateFor);
			List<string> moduleNames = [];
			if (generateFor != null)
			{
				moduleNames = [.. generateFor!.Split(',')];
			}

			if (_generateMetadata)
			{
				logger.LogInformation("Retrieving rules...");

				RulesAssembly rulesAssembly;

				if (_projectFile != null)
				{
					rulesAssembly = RulesCompiler.CreateProjectRulesAssembly(_projectFile, buildConfiguration.UsePrecompiled, buildConfiguration.SkipRulesCompile, buildConfiguration.ForceRulesCompile, logger);
				}
				else
				{
					rulesAssembly = RulesCompiler.CreateEngineRulesAssembly(buildConfiguration.UsePrecompiled, buildConfiguration.SkipRulesCompile, buildConfiguration.ForceRulesCompile, logger);
				}
				GenerateMetadataForTestsInAssembly(rulesAssembly, moduleNames, logger);
				if (_projectFile == null && rulesAssembly.Parent != null)
				{
					// Non-program rules (includes plugins)
					GenerateMetadataForTestsInAssembly(rulesAssembly.Parent, moduleNames, logger);
				}

				return 0;
			}

			// A command line that names no platform or configuration builds the host platform in Development
			if (!arguments.HasValue("-Target=") && !arguments.HasValue("-TargetList="))
			{
				string[] names = [.. arguments.GetPositionalArguments().Select(x => x.Split('+')[0])];
				if (!names.Any(x => UnrealTargetPlatform.TryParse(x, out _)))
				{
					arguments = arguments.Append([BuildHostPlatform.Current.Platform.ToString()]);
				}
				if (!names.Any(x => Enum.TryParse(x, true, out UnrealTargetConfiguration _)))
				{
					arguments = arguments.Append([nameof(UnrealTargetConfiguration.Development)]);
				}
			}

			// Parse all the targets being built. Each one is set up on its own, then they build together and share the actions they have in common.
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);
			foreach (TargetDescriptor targetDescriptor in targetDescriptors)
			{
				PrepareTestTarget(targetDescriptor, buildConfiguration, logger);
			}

			string targetNames = String.Join(", ", targetDescriptors.Select(x => x.Name));
			using (ISourceFileWorkingSet workingSet = SourceFileWorkingSet.Create(Unreal.RootDirectory, new HashSet<DirectoryReference>(), logger))
			{
				if (_cleanTests)
				{
					logger.LogInformation("Cleaning tests for {Targets}...", targetNames);
					new CleanMode().Clean(targetDescriptors, buildConfiguration, logger);
				}
				else
				{
					// -RebuildTests rebuilds every target, -Rebuild the targets it was given to
					List<TargetDescriptor> rebuildTargets = _rebuildTests ? targetDescriptors : [.. targetDescriptors.Where(x => x.Rebuild)];
					if (rebuildTargets.Count > 0)
					{
						logger.LogInformation("Rebuilding tests for {Targets}...", String.Join(", ", rebuildTargets.Select(x => x.Name)));
						new CleanMode().Clean(rebuildTargets, buildConfiguration, logger);
					}
					if (rebuildTargets.Count < targetDescriptors.Count)
					{
						logger.LogInformation("Building tests for {Targets}...", String.Join(", ", targetDescriptors.Except(rebuildTargets).Select(x => x.Name)));
					}
					await BuildMode.BuildAsync(targetDescriptors, buildConfiguration, workingSet, BuildOptions.None, null, new(), logger);
				}
			}
			return 0;
		}

		/// <summary>
		/// Turns the descriptor of a target named on the command line into the descriptor of the test target that builds its tests
		/// </summary>
		/// <param name="targetDescriptor">Descriptor of the target, changed in place</param>
		/// <param name="buildConfiguration">Build configuration</param>
		/// <param name="logger">Logger for output</param>
		private void PrepareTestTarget(TargetDescriptor targetDescriptor, BuildConfiguration buildConfiguration, ILogger logger)
		{
			// A module name builds the tests of that module, which have no target of their own
			RulesAssembly targetRulesAssembly = RulesCompiler.CreateTargetRulesAssembly(targetDescriptor.ProjectFile, targetDescriptor.Name, buildConfiguration.SkipRulesCompile, buildConfiguration.ForceRulesCompile, buildConfiguration.UsePrecompiled, targetDescriptor.ForeignPlugin, targetDescriptor.BuildPluginAsLocal, logger);
			bool isImplicit = _implicit || (targetRulesAssembly.GetTargetFileName(targetDescriptor.Name) == null && targetRulesAssembly.GetModuleFileName(targetDescriptor.Name) != null);

			// Analyzing dependency graph before any build commands to automatically set compilation flags.
			TestTarget testTarget = new(targetDescriptor, _selectModules);
			AnalyzeDependencyGraph(testTarget, buildConfiguration, logger);

			// Reset arguments and add a dummy argument that will invalidate the makefile if a build had been done outside of test mode
			List<string> additionalArgs = [.. targetDescriptor.AdditionalArguments.AsEnumerable(), "-TestMode"];
			if (!String.IsNullOrWhiteSpace(testTarget.SelectModules))
			{
				additionalArgs.Add($"-SelectModules={testTarget.SelectModules}");
			}
			if (_codeCoverage)
			{
				// Consumed above into this mode's field, dropped from AdditionalArguments; re-inject so
				// TargetRules still sees it.
				additionalArgs.Add("-CodeCoverage");
			}
			if (!String.IsNullOrWhiteSpace(testTarget.CodeCoverageFilterFilesListPath))
			{
				additionalArgs.Add($"-CodeCoverageFilterFiles={testTarget.CodeCoverageFilterFilesListPath}");
			}
			targetDescriptor.AdditionalArguments = new([.. additionalArgs]);

			if (isImplicit)
			{
				targetDescriptor.Name += "Tests";
				targetDescriptor.IsTestsTarget = true;
			}
		}

		private static void GenerateMetadataForTestsInAssembly(RulesAssembly assembly, List<string> moduleNames, ILogger logger)
		{
			Type moduleRulesType = typeof(TestModuleRules);
			Dictionary<Type, HashSet<Type>> inheritedGroups = [];
			HashSet<Type> allTestModules;
			if (moduleNames == null || moduleNames.Count == 0)
			{
				allTestModules = [.. assembly.GetTypes()
					.Where(t => t.IsAssignableTo(moduleRulesType))];
			}
			else
			{
				allTestModules = [.. moduleNames.Select(t => assembly.GetModuleRulesType(t)).Where(t => t is not null).Select(t => t!)];
			}

			// Nothing found, look for -Target suffixed TestTargetRules
			HashSet<Type> allTestTargets = [];
			if (allTestModules.Count == 0 && (moduleNames != null && moduleNames.Count > 0))
			{
				List<string> moduleTargetNames = [.. moduleNames.Select(t => t + "Target")];
				Type targetRulesType = typeof(TestTargetRules);
				allTestTargets = [.. assembly.GetTypes()
					.Where(t => t.IsAssignableTo(targetRulesType))
					.Where(t => moduleTargetNames.Contains(t.Name))];
			}
			foreach (Type type in allTestModules)
			{
				// Find root class that's not TestModuleRules, the while loop always stops because AllTestModules contains only types that inherit from TestModuleRules
				Type? rootBaseType = type.BaseType;
				while (true)
				{
					if (rootBaseType != null)
					{
						if (rootBaseType.Name == moduleRulesType.Name)
						{
							break;
						}
						else if (rootBaseType.BaseType != null && rootBaseType.BaseType.Name != moduleRulesType.Name)
						{
							rootBaseType = rootBaseType.BaseType;
						}
						else
						{
							break;
						}
					}
					else
					{
						break;
					}
				}
				// Add to inheritance group if it's a derived class
				if (rootBaseType != null && rootBaseType.Name != type.Name && allTestModules.Contains(rootBaseType))
				{
					if (!inheritedGroups.TryGetValue(rootBaseType, out HashSet<Type>? value))
					{
						value = [];
						inheritedGroups[rootBaseType] = value;
					}

					value.Add(type);
					allTestModules.Remove(type); // Removed so that we use InheritedGroups to call static constructors of inherited types to completely initialize the TestMetadata field
				}
			}
			foreach (Type testModuleType in allTestModules)
			{
				UpdateBuildGraphMetadata(logger, inheritedGroups, testModuleType);
			}

			foreach (Type testTargetType in allTestTargets)
			{
				UpdateBuildGraphMetadata(logger, inheritedGroups, testTargetType, true);
			}
		}

		private static void UpdateBuildGraphMetadata(ILogger logger, Dictionary<Type, HashSet<Type>> inheritedGroups, Type testModuleOrTargetType, bool isTestTarget = false)
		{
			MethodInfo? updateBuildGraphMetadata = FindMethodUpwards(typeof(TestModuleRules), "UpdateBuildGraphMetadata", BindingFlags.Static | BindingFlags.NonPublic);

			// Call static constructor if exists, sets TestMetadata properties (can be set from derived module rules classes, including for NDA platforms
			if (updateBuildGraphMetadata != null && testModuleOrTargetType.TypeInitializer != null)
			{
				logger.LogInformation("Generating test metadata for module {TestModule}", testModuleOrTargetType.FullName);

				// Initialize TestMetadata in base class using static constructor
				testModuleOrTargetType.TypeInitializer.Invoke(null, null);
				if (inheritedGroups.TryGetValue(testModuleOrTargetType, out HashSet<Type>? value))
				{
					foreach (Type inheritedTestModuleType in value)
					{
						if (inheritedTestModuleType.TypeInitializer != null)
						{
							// Update TestMetadata on inherited types through static constructor.
							// UpdateBuildGraphMetadata will have a complete TestMetadata to act on.
							logger.LogInformation("Subclass found, update test metadata: {InheritedTestModule}", inheritedTestModuleType.FullName);
							inheritedTestModuleType.TypeInitializer.Invoke(null, null);
						}
					}
				}
				FieldInfo? testMetadataField = FindFieldUpwards(testModuleOrTargetType, "TestMetadata", BindingFlags.Static | BindingFlags.NonPublic);
				if (testMetadataField != null)
				{
					TestModuleRules.Metadata metadataValue = (TestModuleRules.Metadata)testMetadataField.GetValue(null)!;
					if (metadataValue != null && !String.IsNullOrEmpty(metadataValue.TestName))
					{
						updateBuildGraphMetadata.Invoke(null,
							[
									metadataValue,
									Path.GetDirectoryName(RulesCompiler.GetFileNameFromType(testModuleOrTargetType)) ?? "",
									isTestTarget ?
										(testModuleOrTargetType.FullName!.Remove(testModuleOrTargetType.FullName.Length - "Target".Length) ?? "") :
										(testModuleOrTargetType.FullName ?? ""),
									logger
							]);
					}
				}
			}
		}

		private static MethodInfo? FindMethodUpwards(Type testType, string methodName, BindingFlags flags)
		{
			Type currentLevelType = testType;
			MethodInfo? findMethod;
			while (currentLevelType != null && currentLevelType != typeof(ModuleRules))
			{
				findMethod = currentLevelType.GetMethod(methodName, flags);
				if (findMethod == null)
				{
					currentLevelType = currentLevelType.BaseType!;
				}
				else
				{
					return findMethod;
				}
			}
			return null;
		}

		private static FieldInfo? FindFieldUpwards(Type testType, string fieldName, BindingFlags flags)
		{
			Type currentLevelType = testType;
			FieldInfo? findField;
			while (currentLevelType != null && currentLevelType != typeof(ModuleRules))
			{
				findField = currentLevelType.GetField(fieldName, flags);
				if (findField == null)
				{
					currentLevelType = currentLevelType.BaseType!;
				}
				else
				{
					return findField;
				}
			}
			return null;
		}

		/// <summary>
		/// Adds the compilation flags the dependency graph of a target calls for to its descriptor, and narrows its module selection to the modules it can build
		/// </summary>
		/// <param name="testTarget">The target, changed in place</param>
		/// <param name="buildConfiguration">Build configuration</param>
		/// <param name="logger">Logger for output</param>
		private void AnalyzeDependencyGraph(TestTarget testTarget, BuildConfiguration buildConfiguration, ILogger logger)
		{
			TargetDescriptor targetDescriptor = testTarget.Descriptor;
			UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, logger);
			DirectoryReference.CreateDirectory(target.ReceiptFileName.Directory);

			HashSet<string> moduleNames = [];

			// Source dirs of the explicitly-selected modules (not dependencies) - used below to scope
			// coverage instrumentation.
			List<DirectoryReference> selectedModuleDirectories = [];

			if (testTarget.SelectModules.Length > 0)
			{
				string[] selectModulesArray = testTarget.SelectModules.Split(',');
				List<string> selectModulesArrayCopy = [.. selectModulesArray];
				moduleNames.AddRange(selectModulesArray);
				foreach (string moduleName in selectModulesArray)
				{
					UEBuildModule? module = null;
					try
					{
						module = target.GetModuleByName(moduleName);
					}
					catch (Exception)
					{
						logger.LogInformation("Module {Module} will not be selected because it could not be found for target {Target}.", moduleName, targetDescriptor.Name);
						moduleNames.Remove(moduleName);
						selectModulesArrayCopy.Remove(moduleName);
						testTarget.SelectModules = String.Join(",", selectModulesArrayCopy);
					}
					if (module != null)
					{
						List<UEBuildModule> allDependencies = [];
						string? invalidReason = String.Empty;
						bool moduleSupported = ModuleRules.IsValidForTarget(module.Rules, module.Rules.Target, out invalidReason);
						if (moduleSupported)
						{
							if (module.PrivateDependencyModules != null && module.PublicDependencyModules != null)
							{
								module.GetAllDependencyModules(allDependencies, [], false, false, false);
							}
							moduleNames.AddRange([.. allDependencies.Select(x => x.Name)]);
							selectedModuleDirectories.Add(module.ModuleDirectory);
						}
						else
						{
							if (!String.IsNullOrEmpty(invalidReason))
							{
								logger.LogInformation("Module {Module} will not be selected because it is not valid for target {Target}: {Reason}", moduleName, targetDescriptor.Name, invalidReason);
							}
							moduleNames.Remove(moduleName);
							selectModulesArrayCopy.Remove(moduleName);
							testTarget.SelectModules = String.Join(",", selectModulesArrayCopy);
						}
					}
				}
			}
			else
			{
				moduleNames = [.. target.Binaries.SelectMany(x => x.Modules).Select(x => x.Name)];
			}

			// With coverage + a module selection, restrict instrumentation to the selected module(s)' own
			// source; dependencies still compile/link, just uninstrumented.
			if (_codeCoverage && selectedModuleDirectories.Count > 0)
			{
				FileReference filterListFile = FileReference.Combine(target.ReceiptFileName.Directory, "CodeCoverageFilterFiles.txt");
				IEnumerable<string> filterLines = selectedModuleDirectories.Select(dir => $"src:{dir.FullName.Replace('\\', '/')}/*");
				FileReference.WriteAllLines(filterListFile, filterLines);
				logger.LogInformation("Restricting code coverage instrumentation to {Count} selected module(s); filter list written to {FilterListFile}", selectedModuleDirectories.Count, filterListFile);

				testTarget.CodeCoverageFilterFilesListPath = filterListFile.FullName;
			}
			
			bool updated =
				TryCompileAgainst(_engineModule, target.Rules.bCompileAgainstEngine, "-CompileAgainstEngine")
				|| TryCompileAgainst(_applicationCoreModule, target.Rules.bCompileAgainstApplicationCore, "-CompileAgainstApplicationCore")
				|| TryCompileAgainst(_coreUObjectModule, target.Rules.bCompileAgainstCoreUObject, "-CompileAgainstCoreUObject")
				|| TryCompileAgainst(_editorModule, target.Rules.bCompileAgainstEditor, "-CompileAgainstEditor")
				|| TryCompileEditorOnlyModule();

			// If a property changes scan again for additional dependencies
			if (updated)
			{
				AnalyzeDependencyGraph(testTarget, buildConfiguration, logger);
			}

			bool TryCompileAgainst(string moduleName, bool targetCompilesAgainstModule, string argument)
			{
				// Implicit tests analyze the tested target, whose flags don't apply to the test target
				if (!moduleNames.Contains(moduleName) || targetDescriptor.AdditionalArguments.HasOption(argument) || (target.Rules.IsTestTarget && targetCompilesAgainstModule))
				{
					return false;
				}

				targetDescriptor.AdditionalArguments = new([.. targetDescriptor.AdditionalArguments.AsEnumerable(), argument]);
				logger.LogInformation("{Module} module found in dependency graph, will compile against it.", moduleName);
				return true;
			}

			// A module no game target supports is editor code: its tests build as editor code even when the editor itself is not in the dependency graph
			bool TryCompileEditorOnlyModule()
			{
				const string Argument = "-CompileAgainstEditor";
				if (!target.Rules.IsModuleUnderTest || target.Rules.bCompileAgainstEditor || targetDescriptor.AdditionalArguments.HasOption(Argument))
				{
					return false;
				}

				string moduleName = target.Rules.LaunchModuleName!;
				HashSet<TargetType>? targetTypes = ModuleRules.GetSupportedTargetTypesByAttribute(target.GetModuleByName(moduleName).Rules.GetType());
				if (targetTypes == null || targetTypes.Contains(TargetType.Game))
				{
					return false;
				}

				targetDescriptor.AdditionalArguments = new([.. targetDescriptor.AdditionalArguments.AsEnumerable(), Argument]);
				logger.LogInformation("{Module} module is not supported by game targets, will compile its tests as editor code.", moduleName);
				return true;
			}
		}
	}
}

