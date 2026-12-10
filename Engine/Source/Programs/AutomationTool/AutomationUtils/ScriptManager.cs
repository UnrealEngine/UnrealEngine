// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase.PluginAssemblies;

namespace AutomationTool
{
	/// <summary>
	/// Compiles and loads script assemblies.
	/// </summary>
	public static class ScriptManager
	{
		private static Dictionary<string, Type> ScriptCommands;
		public static readonly HashSet<Assembly> AllScriptAssemblies = new HashSet<Assembly>();
		public static HashSet<FileReference> BuildProducts { get; private set; } = new HashSet<FileReference>();

		/// <summary>
		/// Populates ScriptCommands
		/// </summary>
		static void EnumerateScriptCommands(ILogger Logger)
		{
			ScriptCommands = new Dictionary<string, Type>(StringComparer.InvariantCultureIgnoreCase);
			foreach (Assembly CompiledScripts in AllScriptAssemblies)
			{
				try
				{
					foreach (Type ClassType in CompiledScripts.GetTypes())
					{
						if (ClassType.IsSubclassOf(typeof(BuildCommand)) && ClassType.IsAbstract == false)
						{
							if (ScriptCommands.ContainsKey(ClassType.Name) == false)
							{
								ScriptCommands.Add(ClassType.Name, ClassType);
							}
							else
							{
								bool IsSame = string.Equals(ClassType.AssemblyQualifiedName, ScriptCommands[ClassType.Name].AssemblyQualifiedName);

								if (IsSame == false)
								{
									Logger.LogWarning("Unable to add command {ClassName} twice. Previous: {OldQualifiedName}, Current: {NewQualifiedName}", ClassType.Name,
										ClassType.AssemblyQualifiedName, ScriptCommands[ClassType.Name].AssemblyQualifiedName);
								}
							}
						}
					}
				}
				catch (ReflectionTypeLoadException LoadEx)
				{
					foreach (Exception SubEx in LoadEx.LoaderExceptions)
					{
						Logger.LogWarning(SubEx, "Got type loader exception: {SubEx}", SubEx.ToString());
					}
					throw new AutomationException("Failed to add commands from {0}. {1}", CompiledScripts, LoadEx);
				}
				catch (Exception Ex)
				{
					throw new AutomationException("Failed to add commands from {0}. {1}", CompiledScripts, Ex);
				}
			}

		}

		/// <summary>
		/// Enumerate the contents of the output directories
		/// </summary>
		static void EnumerateBuildProducts()
		{
			BuildProducts = new HashSet<FileReference>();

			HashSet<DirectoryReference> OutputDirs = new HashSet<DirectoryReference>();

			foreach (Assembly CompiledAssembly in AllScriptAssemblies)
			{
				if (string.IsNullOrWhiteSpace(CompiledAssembly.Location))
				{
					continue;
				}

				DirectoryReference AssemblyDirectory = new FileReference(CompiledAssembly.Location).Directory;
				AssemblyDirectory = DirectoryReference.FindCorrectCase(AssemblyDirectory);

				if (OutputDirs.Add(AssemblyDirectory))
				{
					BuildProducts.UnionWith(DirectoryReference.EnumerateFiles(AssemblyDirectory));

					// If there's "runtimes" sub-directory, include all the files contained therein
					foreach (DirectoryReference SubDir in DirectoryReference.EnumerateDirectories(AssemblyDirectory))
					{
						if (String.Equals(SubDir.GetDirectoryName(), "runtimes"))
						{
							BuildProducts.UnionWith(DirectoryReference.EnumerateFiles(SubDir, "*", SearchOption.AllDirectories));
						}
					}
				}
			}
		}

		/// <summary>
		/// Loads the given script module assemblies, then initializes the platforms, commands and build products they provide.
		/// </summary>
		/// <param name="AssemblyPaths">The script assemblies to load and initialize</param>
		/// <param name="Logger">Logger for output</param>
		/// <param name="Tracer">Tracer for the run</param>
		internal static void LoadScriptAssemblies(IReadOnlyCollection<FileReference> AssemblyPaths, ILogger Logger, Tracer Tracer)
		{
			ScriptModuleLoader Loader = ScriptModuleLoader.Create(AssemblyPaths, Logger, Tracer);
			foreach (FileReference AssemblyLocation in AssemblyPaths)
			{
				Logger.LogDebug("Loading script DLL: {AssemblyLocation}", AssemblyLocation);
				try
				{
					AllScriptAssemblies.Add(Loader.Load(AssemblyLocation));
				}
				catch (Exception Ex)
				{
					throw new AutomationException("Failed to load script DLL: {0}: {1}", AssemblyLocation, Ex.Message);
				}
			}

			Platform.InitializePlatforms(AllScriptAssemblies);

			EnumerateScriptCommands(Logger);

			EnumerateBuildProducts();
		}

		/// <summary>
		/// Reports which of the given script modules' dependencies are shared and which each module loads privately
		/// without actually loading them.
		/// </summary>
		/// <param name="AssemblyPaths">The script assemblies to check</param>
		/// <param name="Logger">Logger for output</param>
		/// <returns>True if a script module can't load its dependencies as it was built</returns>
		public static bool CheckScriptModuleConflicts(IReadOnlyCollection<FileReference> AssemblyPaths, ILogger Logger)
		{
			PluginAssemblyGraph AssemblyGraph = ScriptModuleLoader.Analyse(AssemblyPaths);
			bool bFoundConflicts = AssemblyGraph.LogFindings(Logger, asErrors: true);
			Logger.LogInformation("\nChecked {NumModules} script modules: {NumShared} shared assemblies, {NumConflicts} conflicting, {NumPrivate} script modules loading assemblies privately.",
				AssemblyPaths.Count, AssemblyGraph.SharedAssemblies.Count, AssemblyGraph.Conflicts.Count, AssemblyGraph.PrivateAssemblies.Count);
			return bFoundConflicts;
		}

		public static Dictionary<string, Type> Commands
		{
			get { return ScriptCommands; }
		}
	}
}
