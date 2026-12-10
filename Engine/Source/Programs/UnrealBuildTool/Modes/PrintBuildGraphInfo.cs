// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Generate a clang compile_commands file for a target
	/// </summary>
	internal sealed class PrintBuildGraphInfo : IToolMode<PrintBuildGraphInfo>
	{
		public static string Name => "PrintBuildGraphInfo";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;

		/// <summary>
		/// Execute the command
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="logger"></param>
		public Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			arguments.ApplyTo(buildConfiguration);

			// Parse all the target descriptors
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);

			using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
			{
				// Find the compile commands for each file in the target
				Dictionary<FileReference, string> fileToCommand = [];
				foreach (TargetDescriptor targetDescriptor in targetDescriptors)
				{
					logger.LogInformation("------------------------");
					logger.LogInformation("Target: {TargetName}", targetDescriptor.Name);
					logger.LogInformation("------------------------");

					// Create a makefile for the target
					UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, logger);

					List<UEBuildModule> noUnityModules = [];
					List<UEBuildModule> notOptimizedModules = [];
					List<UEBuildModule> noPCHModules = [];
					List<UEBuildModule> privatePCHModules = [];
					List<UEBuildModule> sharedPCHWithPrivateHeaderModules = [];

					// Figure out all the modules referenced by this target. This includes all the modules that are referenced, not just the ones compiled into binaries.
					CppCompileEnvironment globalCompileEnvironment = target.CreateCompileEnvironmentForProjectFiles(logger);
					HashSet<UEBuildModule> modules = [];
					foreach (UEBuildBinary binary in target.Binaries)
					{
						CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);
						foreach (UEBuildModule module in UEBuildModule.StableTopologicalSort(binary.Modules))
						{
							if (module is UEBuildModuleCPP moduleCPP)
							{
								moduleCPP.CreateCompileEnvironmentForIntellisense(target.Rules, binaryCompileEnvironment, logger);
							}

							modules.Add(module);
						}
					}

					// Gather module info
					foreach (UEBuildModule module in modules)
					{
						if (module.Rules.PCHUsage == ModuleRules.PCHUsageMode.NoPCHs)
						{
							noPCHModules.Add(module);
						}
						else if (module.Rules.PrivatePCHHeaderFile != null && (module.Rules.PCHUsage == ModuleRules.PCHUsageMode.NoSharedPCHs || module.Rules.PCHUsage == ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs))
						{
							privatePCHModules.Add(module);
						}
						else if (module.Rules.PrivatePCHHeaderFile != null && module.Rules.PCHUsage == ModuleRules.PCHUsageMode.UseSharedPCHs)
						{
							sharedPCHWithPrivateHeaderModules.Add(module);
						}

						if (!module.Rules.bUseUnity)
						{
							noUnityModules.Add(module);
						}

						if (module.Rules.OptimizeCode == ModuleRules.CodeOptimization.Never)
						{
							notOptimizedModules.Add(module);
						}
					}

					if (noUnityModules.Count != 0)
					{
						logger.LogInformation("Modules not using unity files:");
						noUnityModules.SortBy(module => module.Name);
						foreach (UEBuildModule module in noUnityModules)
						{
							logger.LogInformation(" {ModuleName}", module.Name);
						}
					}

					if (notOptimizedModules.Count != 0)
					{
						logger.LogInformation("Modules not optimized:");
						notOptimizedModules.SortBy(module => module.Name);
						foreach (UEBuildModule module in notOptimizedModules)
						{
							logger.LogInformation(" {ModuleName}", module.Name);
						}
					}

					if (sharedPCHWithPrivateHeaderModules.Count != 0)
					{
						logger.LogInformation("Modules using a shared PCH and private PCH header:");
						logger.LogInformation(" Note these might not compile properly when PCHs are disabled.");
						sharedPCHWithPrivateHeaderModules.SortBy(module => module.Name);
						foreach (UEBuildModule module in sharedPCHWithPrivateHeaderModules)
						{
							logger.LogInformation("  {ModuleName}", module.Name);
						}
					}

					logger.LogInformation("PCH Usage:");

					if (noPCHModules.Count != 0)
					{
						logger.LogInformation(" Modules not using PCHs:");
						noPCHModules.SortBy(module => module.Name);
						foreach (UEBuildModule module in noPCHModules)
						{
							logger.LogInformation("  {ModuleName}", module.Name);
						}
					}

					if (privatePCHModules.Count != 0)
					{
						logger.LogInformation(" Modules using private PCHs:");
						privatePCHModules.SortBy(module => module.Name);
						foreach (UEBuildModule module in privatePCHModules)
						{
							logger.LogInformation("  {ModuleName}", module.Name);
						}
					}

					Dictionary<UEBuildModule, PrecompiledHeaderTemplate> modulesUsingSharedPCHs = [];
					if (globalCompileEnvironment.SharedPCHs.Count != 0)
					{
						logger.LogInformation(" Shared PCHs:");
						List<PrecompiledHeaderTemplate> sortedSharedPCHs = [.. globalCompileEnvironment.SharedPCHs];
						sortedSharedPCHs.SortBy(sharedPCH => sharedPCH.Module.Name);
						foreach (PrecompiledHeaderTemplate template in sortedSharedPCHs)
						{
							logger.LogInformation("  Module {ModuleName} - {TimesUsed} Permutations:", template.Module.Name, template.Instances.Count);
							List<PrecompiledHeaderInstance> sortedInstances = [.. template.Instances];
							sortedInstances.SortBy(instance => instance.HeaderFile.Name);
							foreach (PrecompiledHeaderInstance instance in sortedInstances)
							{
								logger.LogInformation("   {InstanceName} - Used by {TimesUsed} modules:", instance.HeaderFile, instance.Modules.Count);
								if (instance.ParentPCHInstance != null)
								{
									logger.LogInformation("    ParentPCH: {ParentInstanceName}", instance.ParentPCHInstance.HeaderFile);
								}

								List<UEBuildModuleCPP> sortedModules = [.. instance.Modules];
								sortedModules.SortBy(module => module.Name);
								foreach (UEBuildModuleCPP module in sortedModules)
								{
									logger.LogInformation("    {ModuleName}", module.Name);
									modulesUsingSharedPCHs.Add(module, template);
								}
							}
						}
					}

					logger.LogInformation("Circular Dependencies that are not declared.");
					logger.LogInformation("NOTE: Anything prefixed with a '!!!' means that the circular dependency could possibly create linker errors.");
					foreach (UEBuildModule module in modules)
					{
						List<Stack<UEBuildModule>> moduleDepStacks = [];
						FindCircularDependencyModules(module, module, [], true, new Stack<UEBuildModule>(), moduleDepStacks);
						if (moduleDepStacks.Count != 0)
						{
							bool usesSharedPCH = modulesUsingSharedPCHs.ContainsKey(module);
							logger.LogInformation(" {ModuleName} - {DepCount}", module.Name, moduleDepStacks.Count);
							foreach (Stack<UEBuildModule> depModuleStack in moduleDepStacks)
							{
								StringBuilder dependencies = new();

								if (usesSharedPCH && depModuleStack.Contains(modulesUsingSharedPCHs[module].Module))
								{
									dependencies.Append("!!! ");
								}

								UEBuildModule[] depModuleArray = [.. depModuleStack.Reverse()];
								for (int depModuleIndex = 0; depModuleIndex < depModuleArray.Length; depModuleIndex++)
								{
									dependencies.Append(depModuleArray[depModuleIndex].Name);
									if (depModuleIndex != depModuleArray.Length - 1)
									{
										dependencies.Append(" -> ");
									}
								}
								logger.LogInformation("   {Dependencies}", dependencies);
							}
						}
					}
				}
			}

			return Task.FromResult(0);
		}

		private static void FindCircularDependencyModules(UEBuildModule searchForBuildModule, UEBuildModule currentBuildModule, HashSet<UEBuildModule> ignoreReferencedModules, bool includePrivateDependencyModules, Stack<UEBuildModule> currentStack, List<Stack<UEBuildModule>> moduleDepStacks)
		{
			currentStack.Push(currentBuildModule);

			if (searchForBuildModule == currentBuildModule && currentStack.Count > 1)
			{
				moduleDepStacks.Add(new Stack<UEBuildModule>(currentStack.Reverse()));
			}

			List<UEBuildModule> allDependencyModules = new(
				((includePrivateDependencyModules && currentBuildModule.PrivateDependencyModules != null) ? currentBuildModule.PrivateDependencyModules.Count : 0) +
				(currentBuildModule.PublicDependencyModules != null ? currentBuildModule.PublicDependencyModules.Count : 0) +
				(currentBuildModule.PublicIncludePathModules != null ? currentBuildModule.PublicIncludePathModules!.Count : 0)
				);
			if (includePrivateDependencyModules && currentBuildModule.PrivateDependencyModules != null)
			{
				allDependencyModules.AddRange(currentBuildModule.PrivateDependencyModules);
			}
			if (currentBuildModule.PublicDependencyModules != null)
			{
				allDependencyModules.AddRange(currentBuildModule.PublicDependencyModules!);
			}
			if (currentBuildModule.PublicIncludePathModules != null)
			{
				allDependencyModules.AddRange(currentBuildModule.PublicIncludePathModules);
			}

			foreach (UEBuildModule dependencyModule in allDependencyModules)
			{
				// Don't follow circular back-references!
				if (!currentBuildModule.HasCircularDependencyOn(dependencyModule))
				{
					if (ignoreReferencedModules.Add(dependencyModule))
					{
						// Recurse into dependent modules
						FindCircularDependencyModules(searchForBuildModule, dependencyModule, [.. ignoreReferencedModules], false, currentStack, moduleDepStacks);
					}
				}
			}
			currentStack.Pop();
		}
	}
}
