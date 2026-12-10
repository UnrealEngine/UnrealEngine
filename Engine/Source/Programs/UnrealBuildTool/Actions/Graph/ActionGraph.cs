// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.IO.Hashing;
using System.Runtime;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;
using UnrealBuildTool.Executors;

namespace UnrealBuildTool
{
	internal static class ActionGraph
	{
		/// <summary>
		/// Enum describing why an Action is in conflict with another Action
		/// </summary>
		[Flags]
		private enum ActionConflictReasonFlags : byte
		{
			None = 0,
			ActionType = 1 << 0,
			PrerequisiteItems = 1 << 1,
			DeleteItems = 1 << 2,
			DependencyListFile = 1 << 3,
			WorkingDirectory = 1 << 4,
			CommandPath = 1 << 5,
			CommandArguments = 1 << 6,
		};

		/// <summary>
		/// Links the actions together and sets up their dependencies
		/// </summary>
		/// <param name="actions">List of actions in the graph</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="sort">Optional sorting of actions</param>
		public static void Link(List<LinkedAction> actions, ILogger logger, bool sort = true)
		{
			using TelemetrySpan _ = UbtTracer.StartActiveSpan("LinkActions");

			// Build a map from item to its producing action
			Dictionary<FileItem, LinkedAction> itemToProducingAction = new (actions.Count * 3);
			foreach (LinkedAction action in actions)
			{
				foreach (FileItem producedItem in action.ProducedItems)
				{
					itemToProducingAction[producedItem] = action;
				}
			}

			// Check for cycles
			DetectActionGraphCycles(actions, itemToProducingAction, logger);

			// Use this map to add all the prerequisite actions
			foreach (LinkedAction action in actions)
			{
				action.PrerequisiteActions = [];
				foreach (FileItem prerequisiteItem in action.PrerequisiteItems)
				{
					if (itemToProducingAction.TryGetValue(prerequisiteItem, out LinkedAction? prerequisiteAction))
					{
						action.PrerequisiteActions.Add(prerequisiteAction);
					}
				}
			}

			// Sort the action graph
			if (sort)
			{
				SortActionList(actions);
			}
		}

		/// <summary>
		/// Checks a set of actions for conflicts (ie. different actions producing the same output items)
		/// </summary>
		/// <param name="actions">The set of actions to check</param>
		/// <param name="logger">Logger for output</param>
		public static void CheckForConflicts(IEnumerable<IExternalAction> actions, ILogger logger)
		{
			bool result = true;

			Dictionary<FileItem, IExternalAction> itemToProducingAction = [];
			foreach (IExternalAction action in actions)
			{
				HashSet<IExternalAction> conflicted = [];
				foreach (FileItem producedItem in action.ProducedItems)
				{
					if (itemToProducingAction.TryGetValue(producedItem, out IExternalAction? existingAction))
					{
						if (!conflicted.Contains(existingAction))
						{
							result &= CheckForConflicts(existingAction, action, logger);
							conflicted.Add(existingAction);
						}
					}
					else
					{
						itemToProducingAction.Add(producedItem, action);
					}
				}
			}

			if (!result)
			{
				throw new CompilationResultException(CompilationResult.ActionGraphInvalid, "Action graph is invalid; unable to continue. See log for additional details.");
			}
		}

		/// <summary>
		/// Finds conflicts between two actions, and prints them to the log
		/// </summary>
		/// <param name="a">The first action</param>
		/// <param name="b">The second action</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if no conflicts were found, false otherwise.</returns>
		private static bool CheckForConflicts(IExternalAction a, IExternalAction b, ILogger logger)
		{
			ActionConflictReasonFlags reason = ActionConflictReasonFlags.None;
			if (a.ActionType != b.ActionType)
			{
				reason |= ActionConflictReasonFlags.ActionType;
			}

			if (!a.PrerequisiteItems.SequenceEqual(b.PrerequisiteItems))
			{
				reason |= ActionConflictReasonFlags.PrerequisiteItems;
			}

			if (!a.DeleteItems.SequenceEqual(b.DeleteItems))
			{
				reason |= ActionConflictReasonFlags.DeleteItems;
			}

			if (a.DependencyListFile != b.DependencyListFile)
			{
				reason |= ActionConflictReasonFlags.DependencyListFile;
			}

			if (a.WorkingDirectory != b.WorkingDirectory)
			{
				reason |= ActionConflictReasonFlags.WorkingDirectory;
			}

			if (a.CommandPath != b.CommandPath)
			{
				reason |= ActionConflictReasonFlags.CommandPath;
			}

			if (a.CommandArguments != b.CommandArguments)
			{
				reason |= ActionConflictReasonFlags.CommandArguments;
			}

			if (reason != ActionConflictReasonFlags.None)
			{
				LogConflict(a, b, reason, logger);
				return false;
			}

			return true;
		}

		private class LogActionActionTypeConverter : JsonConverter<ActionType>
		{
			public override ActionType Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
			{
				throw new NotImplementedException();
			}

			public override void Write(Utf8JsonWriter writer, ActionType value, JsonSerializerOptions options)
			{
				writer.WriteStringValue(value.ToString());
			}
		}

		private class LogActionFileItemConverter : JsonConverter<FileItem>
		{
			public override FileItem Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
			{
				throw new NotImplementedException();
			}

			public override void Write(Utf8JsonWriter writer, FileItem value, JsonSerializerOptions options)
			{
				writer.WriteStringValue(value.FullName);
			}
		}

		private class LogActionDirectoryReferenceConverter : JsonConverter<DirectoryReference>
		{
			public override DirectoryReference Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
			{
				throw new NotImplementedException();
			}

			public override void Write(Utf8JsonWriter writer, DirectoryReference value, JsonSerializerOptions options)
			{
				writer.WriteStringValue(value.FullName);
			}
		}

		private class LogActionFileReferenceConverter : JsonConverter<FileReference>
		{
			public override FileReference Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
			{
				throw new NotImplementedException();
			}

			public override void Write(Utf8JsonWriter writer, FileReference value, JsonSerializerOptions options)
			{
				writer.WriteStringValue(value.FullName);
			}
		}

		/// <summary>
		/// Adds the description of a merge error to an output message
		/// </summary>
		/// <param name="a">The first action with the conflict</param>
		/// <param name="b">The second action with the conflict</param>
		/// <param name="reason">Enum flags for which properties are in conflict</param>
		/// <param name="logger">Logger for output</param>
		static void LogConflict(IExternalAction a, IExternalAction b, ActionConflictReasonFlags reason, ILogger logger)
		{
			// Convert some complex types in IExternalAction to strings when printing json
			JsonSerializerOptions options = new()
			{
				WriteIndented = true,
				DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
				Converters =
				{
					new LogActionActionTypeConverter(),
					new LogActionFileItemConverter(),
					new LogActionDirectoryReferenceConverter(),
					new LogActionFileReferenceConverter(),
				},
			};

			string jsonA = JsonSerializer.Serialize(a, options);
			string jsonB = JsonSerializer.Serialize(b, options);
			string jsonPathA = Path.Combine(Path.GetTempPath(), "UnrealBuildTool", $"{IoHash.Compute(Encoding.Default.GetBytes(jsonA)).GetHashCode():X}") + ".json";
			string jsonPathB = Path.Combine(Path.GetTempPath(), "UnrealBuildTool", $"{IoHash.Compute(Encoding.Default.GetBytes(jsonB)).GetHashCode():X}") + ".json";

			Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealBuildTool"));
			File.WriteAllText(jsonPathA, jsonA);
			File.WriteAllText(jsonPathB, jsonB);

			logger.LogError("Unable to merge actions '{StatusA}' and '{StatusB}': {Reason} are different", a.StatusDescription, b.StatusDescription, reason);
			logger.LogInformation("  First Action: {AJson}", jsonA);
			logger.LogInformation("  Second Action: {BJson}", jsonB);
			logger.LogInformation("  First Action json written to '{AJsonPath}'", jsonPathA);
			logger.LogInformation("  Second Action json written to '{BJsonPath}'", jsonPathB);
		}

		/// <summary>
		/// Builds a list of actions that need to be executed to produce the specified output items.
		/// </summary>
		public static List<LinkedAction> GetActionsToExecute(List<LinkedAction> actions,
			CppDependencyCache cppDependencies, ActionHistory history, bool ignoreOutdatedImportLibraries, ILogger logger)
		{
			using (UbtTracer.StartActiveSpan("ActionGraph.GetActionsToExecute()"))
			{
				// For all targets, build a set of all actions that are outdated.
				ConcurrentDictionary<LinkedAction, bool> outdatedActionDictionary = new();
				GatherAllOutdatedActions(actions, history, outdatedActionDictionary, cppDependencies, ignoreOutdatedImportLibraries, logger);

				// Build a list of actions that are both needed for this target and outdated.
				return [.. actions.Where(action => outdatedActionDictionary[action])];
			}
		}

		/// <summary>
		/// Checks that there aren't any intermediate files longer than the max allowed path length
		/// </summary>
		/// <param name="buildConfiguration">The build configuration</param>
		/// <param name="actions">List of actions in the graph</param>
		/// <param name="logger"></param>
		public static void CheckPathLengths(BuildConfiguration buildConfiguration, IEnumerable<IExternalAction> actions, ILogger logger)
		{
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				const int MAX_PATH = 260;

				bool ShouldFail(FileItem item)
				{
					return item.Location.FullName.Length >= MAX_PATH &&
						!(item.Location.ContainsName("Intermediate", 0) && item.Location.ContainsName("H", 1)); // Ignore -IncludeHeader items
				}

				bool ShouldWarn(FileItem item)
				{
					if (item.Location.FullName.Length <= Unreal.RootDirectory.FullName.Length + buildConfiguration.MaxNestedPathLength)
					{
						return false;
					}

					if (!item.Location.IsUnderDirectory(Unreal.RootDirectory))
					{
						return false;
					}

					if (!item.Location.FullName.Contains("/Restricted/NotForLicensees/", StringComparison.OrdinalIgnoreCase)) //Be more relaxed for internal only code
					{
						return false;
					}

					if (item.Location.FullName.Contains("/Intermediate/", StringComparison.OrdinalIgnoreCase))
					{
						if (item.Location.ContainsName("H", 1)) // Ignore -IncludeHeader items
						{
							return false;
						}

						if (item.Location.FullName.EndsWith(".i.PVS-Studio.log", StringComparison.Ordinal)) // Ignore PVS Studio intermediate items
						{
							return false;
						}
					}

					return true;
				}

				HashSet<FileReference> failPaths = [];
				HashSet<FileReference> warnPaths = [];
				foreach (IExternalAction action in actions)
				{
					foreach (FileItem prerequisiteItem in action.PrerequisiteItems)
					{
						if (ShouldFail(prerequisiteItem))
						{
							failPaths.Add(prerequisiteItem.Location);
						}

						if (ShouldWarn(prerequisiteItem))
						{
							warnPaths.Add(prerequisiteItem.Location);
						}
					}

					foreach (FileItem producedItem in action.ProducedItems)
					{
						if (ShouldFail(producedItem))
						{
							failPaths.Add(producedItem.Location);
						}

						if (ShouldWarn(producedItem))
						{
							warnPaths.Add(producedItem.Location);
						}
					}
				}

				if (failPaths.Count > 0)
				{
					StringBuilder message = new();
					message.Append($"The following action paths are longer than {MAX_PATH} characters. Please move the engine to a directory with a shorter path.");
					foreach (FileReference path in failPaths.OrderBy(x => x.FullName))
					{
						message.Append($"\n[{path.FullName.Length.ToString()} characters] {path}");
					}

					throw new BuildException(message.ToString());
				}
				if (warnPaths.Count > 0)
				{
					StringBuilder message = new();
					message.Append($"Detected paths more than {buildConfiguration.MaxNestedPathLength.ToString()} characters below UE root directory. This may cause portability issues due to the {MAX_PATH.ToString()} character maximum path length on Windows:\n");
					foreach (FileReference path in warnPaths.OrderBy(x => x.FullName))
					{
						string relativePath = path.MakeRelativeTo(Unreal.RootDirectory);
						message.Append($"\n[{relativePath.Length.ToString()} characters] {relativePath}");
					}

					message.Append($"\n\nConsider setting {nameof(ModuleRules.ShortName)} = ... in module *.Build.cs files to use alternative names for intermediate paths.");
					logger.LogWarning("{Message}", message.ToString());
				}
			}
		}

		/// <summary>
		/// Executes a list of actions.
		/// </summary>
		public static async Task ExecuteActionsAsync(BuildConfiguration buildConfiguration, List<LinkedAction> actionsToExecute, List<TargetDescriptor> targetDescriptors, ILogger logger, ActionExecutor? executor = null)
		{
			if (actionsToExecute.Count == 0)
			{
				logger.LogInformation("Target is up to date");

				if (executor != null)
				{
					// We still want to run the executor to give it a chance to clean up in case it has tasks running that can be cancelled
					await InternalExecuteActionsAsync(executor, actionsToExecute, logger);
				}
			}
			else
			{
				// Figure out which executor to use
				if (executor == null)
				{
					await using ActionExecutor selectedExecutor = ExecutorFactory.Instance.GetExecutor(buildConfiguration, actionsToExecute.Count, targetDescriptors, logger);
					await InternalExecuteActionsAsync(selectedExecutor, actionsToExecute, logger);
				}
				else
				{
					await InternalExecuteActionsAsync(executor, actionsToExecute, logger);
				}
			}
		}

		/// <summary>
		/// How much newer (in seconds) a prerequisite must be than the action's oldest produced item before the action is
		/// considered outdated.
		/// </summary>
		static readonly double s_prerequisiteTimestampSlopSeconds = ParsePrerequisiteTimestampSlop(Environment.GetEnvironmentVariable("UBT_PREREQUISITE_TIMESTAMP_SLOP_SECONDS"));

		static double ParsePrerequisiteTimestampSlop(string? value)
		{
			return Double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out double seconds) && seconds >= 0.0 ? seconds : 0.0;
		}

		static async Task InternalExecuteActionsAsync(ActionExecutor executor, List<LinkedAction> actionsToExecute, ILogger logger)
		{
			logger.LogInformation("Using {ExecutorName} executor to run {ActionCount} action(s)", executor.Name, actionsToExecute.Count);

			// Force an aggressive garbage collection in the background before running actions to free up as much memory as possible as compiling and linking can use a significant amount of memory.
			if (actionsToExecute.Count > 0)
			{
				Task garbageCollectionTask = Task.Run(() => {
					using TelemetrySpan _ = UbtTracer.StartActiveSpan("GarbageCollect");
					GCSettings.LargeObjectHeapCompactionMode = GCLargeObjectHeapCompactionMode.CompactOnce;
					GC.Collect(GC.MaxGeneration, GCCollectionMode.Aggressive, true, true);
				});
			}

			// Execute the build
			Stopwatch timer = Stopwatch.StartNew();
			bool result = await executor.ExecuteActionsAsync(actionsToExecute, logger);
			executor.PostTelemetryEvent();

			logger.LogInformation("Total time in {ExecutorName} executor: {TotalSeconds:0.00} seconds", executor.Name, timer.Elapsed.TotalSeconds);

			if (!result)
			{
				throw new CompilationResultException(CompilationResult.OtherCompilationError);
			}

			// Reset the file info for all the produced items
			foreach (LinkedAction buildAction in actionsToExecute)
			{
				foreach (FileItem producedItem in buildAction.ProducedItems)
				{
					producedItem.ResetCachedInfo();
				}
			}

			// Verify the link outputs were created (seems to happen with Win64 compiles)
			if (executor.VerifyOutputs)
			{
				foreach (LinkedAction buildAction in actionsToExecute)
				{
					if (buildAction.ActionType == ActionType.Link)
					{
						foreach (FileItem item in buildAction.ProducedItems)
						{
							if (!item.Exists)
							{
								throw new BuildException($"Failed to produce item: {item.AbsolutePath}");
							}
						}
					}
				}
			}
		}
		/// <summary>
		/// Sorts the action list for improved parallelism with local execution.
		/// </summary>
		static void SortActionList(List<LinkedAction> actions)
		{
			// Clear the current dependent count and SortIndex if there is any
			foreach (LinkedAction action in actions)
			{
				action.NumTotalDependentActions = 0;
				action.SortIndex = 0;
			}

			// Increment all the dependencies plus propagate high priority flag
			Parallel.ForEach(actions, (action) =>
			{
				action.IncrementDependentCount([], action.IsHighPriority);
			});

			// Use the hostname to provide a stable value for the same machine across UBT runs, so users
			// don't see the ordering of actions randomly change.
			string hostname = Unreal.MachineName;
			long seed;
			unchecked
			{
				seed = (long)XxHash3.HashToUInt64(MemoryMarshal.AsBytes(hostname.AsSpan()));
			}
			LinkedActionComparer comparer = new(seed);

			actions.Sort(comparer);

			// Now when everything is sorted we want to move link actions and actions that can't run remotely to as early as possible
			// Find the last prereq action and set the sort index to the same. since action has at least one more dependency it will end up after in the next sorting call
			int i = 0;
			foreach (LinkedAction action in actions)
			{
				action.SortIndex = ++i;
				if ((!action.CanExecuteRemotely || action.ActionType == ActionType.Link) && action.PrerequisiteActions.Count > 0)
				{
					int lastSortIndex = 0;
					foreach (LinkedAction prereq in action.PrerequisiteActions)
					{
						lastSortIndex = Math.Max(lastSortIndex, prereq.SortIndex);
					}
					action.SortIndex = lastSortIndex;
				}
			}

			// Sort again now when we have set sorting index and will put link actions earlier
			actions.Sort(comparer);
		}

		/// <summary>
		/// Checks for cycles in the action graph.
		/// </summary>
		static void DetectActionGraphCycles(List<LinkedAction> actions, Dictionary<FileItem, LinkedAction> itemToProducingAction, ILogger logger)
		{
			using TelemetrySpan _ = UbtTracer.StartActiveSpan("DetectActionGraphCycles");

			// Starting with actions that only depend on non-produced items, iteratively expand a set of actions that are only dependent on
			// non-cyclical actions.
			Dictionary<LinkedAction, bool> actionIsNonCyclical = [];
			Dictionary<LinkedAction, List<LinkedAction>> cyclicActions = [];
			while (true)
			{
				bool foundNewNonCyclicalAction = false;

				foreach (LinkedAction action in actions)
				{
					if (!actionIsNonCyclical.ContainsKey(action))
					{
						// Determine if the action depends on only actions that are already known to be non-cyclical.
						bool actionOnlyDependsOnNonCyclicalActions = true;
						foreach (FileItem prerequisiteItem in action.PrerequisiteItems)
						{
							if (itemToProducingAction.TryGetValue(prerequisiteItem, out LinkedAction? producingAction))
							{
								if (!actionIsNonCyclical.ContainsKey(producingAction))
								{
									actionOnlyDependsOnNonCyclicalActions = false;
									if (!cyclicActions.TryGetValue(action, out List<LinkedAction>? cyclicPrerequisite))
									{
										cyclicPrerequisite = [];
										cyclicActions.Add(action, cyclicPrerequisite);
									}

									if (!cyclicPrerequisite.Contains(producingAction))
									{
										cyclicPrerequisite.Add(producingAction);
									}
								}
							}
						}

						// If the action only depends on known non-cyclical actions, then add it to the set of known non-cyclical actions.
						if (actionOnlyDependsOnNonCyclicalActions)
						{
							actionIsNonCyclical.Add(action, true);
							foundNewNonCyclicalAction = true;
							cyclicActions.Remove(action);
						}
					}
				}

				// If this iteration has visited all actions without finding a new non-cyclical action, then all non-cyclical actions have
				// been found.
				if (!foundNewNonCyclicalAction)
				{
					break;
				}
			}

			// If there are any cyclical actions, throw an exception.
			if (actionIsNonCyclical.Count < actions.Count)
			{
				// Find the index of each action
				Dictionary<LinkedAction, int> actionToIndex = [];
				for (int idx = 0; idx < actions.Count; idx++)
				{
					actionToIndex[actions[idx]] = idx;
				}

				// Describe the cyclical actions.
				foreach (LinkedAction action in actions)
				{
					if (!actionIsNonCyclical.ContainsKey(action))
					{
						string cycleDescription = "";
						cycleDescription += $"Action #{actionToIndex[action]}: {action.CommandPath}\n";
						cycleDescription += $"\twith arguments: {action.CommandArguments}\n";
						foreach (FileItem prerequisiteItem in action.PrerequisiteItems)
						{
							cycleDescription += $"\tdepends on: {prerequisiteItem.AbsolutePath}\n";
						}

						foreach (FileItem producedItem in action.ProducedItems)
						{
							cycleDescription += $"\tproduces:   {producedItem.AbsolutePath}\n";
						}

						cycleDescription += "\tDepends on cyclic actions:\n";
						if (cyclicActions.TryGetValue(action, out List<LinkedAction>? value))
						{
							foreach (LinkedAction cyclicPrerequisiteAction in value)
							{
								if (cyclicActions.ContainsKey(cyclicPrerequisiteAction))
								{
									List<FileItem> cyclicProducedItems =
										[.. cyclicPrerequisiteAction.ProducedItems];
									if (cyclicProducedItems.Count == 1)
									{
										cycleDescription += $"\t\t{actionToIndex[cyclicPrerequisiteAction]} (produces: {cyclicProducedItems[0].AbsolutePath})\n";
									}
									else
									{
										cycleDescription += $"\t\t{actionToIndex[cyclicPrerequisiteAction]}\n";
										foreach (FileItem cyclicProducedItem in cyclicProducedItems)
										{
											cycleDescription += $"\t\t\tproduces:   {cyclicProducedItem.AbsolutePath}\n";
										}
									}
								}
							}

							cycleDescription += "\n";
						}
						else
						{
							cycleDescription += "\t\tNone?? Coding error!\n";
						}

						logger.LogInformation("{CycleDescription}", cycleDescription);
					}
				}

				throw new CompilationResultException(CompilationResult.ActionGraphInvalid, "Action graph contains cycle!");
			}
		}

		/// <summary>
		/// Determines the full set of actions that must be built to produce an item.
		/// </summary>
		/// <param name="actions">All the actions in the graph</param>
		/// <param name="outputItems">Set of output items to be built</param>
		/// <returns>Set of prerequisite actions</returns>
		public static List<LinkedAction> GatherPrerequisiteActions(List<LinkedAction> actions, HashSet<FileItem> outputItems)
		{
			using TelemetrySpan _ = UbtTracer.StartActiveSpan("GatherPrerequisiteActions");

			HashSet<LinkedAction> prerequisiteActions = [];
			foreach (LinkedAction action in actions)
			{
				if (action.ProducedItems.Any(outputItems.Contains))
				{
					GatherPrerequisiteActions(action, prerequisiteActions);
				}
			}

			return [.. prerequisiteActions];
		}

		/// <summary>
		/// Determines the full set of actions that must be built to produce an item.
		/// </summary>
		/// <param name="action">The root action to scan</param>
		/// <param name="prerequisiteActions">Set of prerequisite actions</param>
		private static void GatherPrerequisiteActions(LinkedAction action, HashSet<LinkedAction> prerequisiteActions)
		{
			if (prerequisiteActions.Add(action))
			{
				foreach (LinkedAction prerequisiteAction in action.PrerequisiteActions)
				{
					GatherPrerequisiteActions(prerequisiteAction, prerequisiteActions);
				}
			}
		}

		/// <summary>
		/// Determines whether an action is outdated based on the modification times for its prerequisite
		/// and produced items, without considering the full set of prerequisites.
		/// Writes to OutdatedActionDictionary iff the action is found to be outdated.
		/// Safe to run in parallel, but only with different RootActions.
		/// </summary>
		/// <param name="rootAction">- The action being considered.</param>
		/// <param name="outdatedActionDictionary">-</param>
		/// <param name="actionHistory"></param>
		/// <param name="cppDependencies"></param>
		/// <param name="ignoreOutdatedImportLibraries"></param>
		/// <param name="logger"></param>
		/// <returns>true if outdated</returns>
		private static void IsIndividualActionOutdated(LinkedAction rootAction,
			ConcurrentDictionary<LinkedAction, bool> outdatedActionDictionary,
			ActionHistory actionHistory, CppDependencyCache cppDependencies, bool ignoreOutdatedImportLibraries, ILogger logger)
		{
			// Only compute the outdated-ness for actions that don't aren't cached in the outdated action dictionary.
			// PostBuildSync feeds xcodebuild inputs UBT doesn't track, so it always runs
			bool isOutdated = rootAction.ActionType == ActionType.CreateAppBundle && rootAction.CommandDescription == ApplePostBuildSyncMode.Name;
			{
				// OutdatedActionDictionary may have already been populated for RootAction as part of a previously processed target
				if (outdatedActionDictionary.ContainsKey(rootAction))
				{
					return;
				}
			}

			// Determine the last time the action was run based on the write times of its produced files.
			DateTimeOffset lastExecutionTimeUtc = DateTimeOffset.MaxValue;
			string version = rootAction.CommandVersion;
			if (rootAction.UBACompressOutputs)
			{
				version = $"{version} {UBAExecutor.CompressedVersionMarker}";
			}
			if (rootAction.UBANoWriteOutputs)
			{
				version = $"{version} {UBAExecutor.NoWriteVersionMarker}";
			}
			string newProducingAttributes = $"{rootAction.CommandPath.FullName} {rootAction.CommandArguments} (ver {version})";

			// Hashed without the tree's root, so a copy of the tree is up to date. Post-build steps keep it, as do non-VFS actions
			// whose outputs record absolute paths (debug info, __FILE__, PCHs).
			bool keepRoot = rootAction.ActionType == ActionType.PostBuildStep
				|| (!rootAction.RootPaths.TargetUsesVfs
					&& (rootAction.ActionType == ActionType.Compile || (rootAction.ArtifactMode & ArtifactMode.AbsolutePath) != 0));
			newProducingAttributes = keepRoot
				? $"{newProducingAttributes} (root {Unreal.RootDirectory.FullName})"
				: PortableRoot.Normalize(newProducingAttributes);
			bool producesPlaceholders = rootAction.UBANoWriteOutputs;
			foreach (FileItem producedItem in rootAction.ProducedItems)
			{
				producedItem.Directory.CacheFiles();

				if (!producedItem.HasInfo)
				{
					//Console.WriteLine("HASINFO " + ProducedItem);
				}

				// Check if the command-line of the action previously used to produce the item is outdated.
				if (actionHistory.UpdateProducingAttributes(producedItem.Location, newProducingAttributes, logger) && rootAction.UseActionHistory)
				{
					if (producedItem.Exists)
					{
						logger.LogTrace("{StatusDescription}: Produced item \"{ProducedItem}\" was produced by outdated attributes.", rootAction.StatusDescription, producedItem.Location);
						logger.LogTrace("  New attributes: {NewProducingAttributes}", newProducingAttributes);
					}

					isOutdated = true;
				}

				// If the produced file doesn't exist or has zero size, consider it outdated.  The zero size check is to detect cases
				// where aborting an earlier compile produced invalid zero-sized obj files, but that may cause actions where that's
				// legitimate output to always be considered outdated.
				if (producedItem.Exists && (rootAction.ActionType != ActionType.Compile || producedItem.Length > 0 || producesPlaceholders ||
											(!producedItem.Location.HasExtension(".obj") && !producedItem.Location.HasExtension(".o"))))
				{
					// Find the newer of LastWriteTime and CreationTime, as copied files (such as from a build cache) can have a newer creation time in some cases
					DateTime executionTimeUtc = producedItem.LastWriteTimeUtc > producedItem.CreationTimeUtc ? producedItem.LastWriteTimeUtc : producedItem.CreationTimeUtc;
					// Use the oldest produced item's time as the last execution time.
					if (executionTimeUtc < lastExecutionTimeUtc)
					{
						lastExecutionTimeUtc = executionTimeUtc;
					}
				}
				else
				{
					// If any of the produced items doesn't exist, the action is outdated.
					logger.LogTrace("{StatusDescription}: Produced item \"{ProducedItem}\" doesn't exist.", rootAction.StatusDescription, producedItem.Location);
					isOutdated = true;
				}
			}

			// Check if any prerequisite item has a newer timestamp than the last execution time of this action
			if (!isOutdated)
			{
				foreach (FileItem prerequisiteItem in rootAction.PrerequisiteItems)
				{
					// Need to check for import libraries here too
					if (ignoreOutdatedImportLibraries && IsImportLibraryDependency(rootAction, prerequisiteItem))
					{
						continue;
					}

					prerequisiteItem.Directory.CacheFiles();

					if (prerequisiteItem.Exists)
					{
						TimeSpan timeDifference = prerequisiteItem.LastWriteTimeUtc - lastExecutionTimeUtc;
						bool prerequisiteItemIsNewerThanLastExecution = timeDifference.TotalSeconds > s_prerequisiteTimestampSlopSeconds;
						if (prerequisiteItemIsNewerThanLastExecution)
						{
							logger.LogTrace("{StatusDescription}: Prerequisite {PrerequisiteItem} is newer than the last execution of the action: {Message}", rootAction.StatusDescription, prerequisiteItem.Location,
									$"{prerequisiteItem.LastWriteTimeUtc.ToLocalTime().ToString(CultureInfo.CurrentCulture)} vs {lastExecutionTimeUtc.LocalDateTime.ToString(CultureInfo.CurrentCulture)}");
							isOutdated = true;
							break;
						}
					}
					else
					{
						// If the PrerequisiteItem doesn't exist, it means it's being produced right now and we need to update the ProducedItem that
						// depends on it
						logger.LogTrace("{StatusDescription}: Prerequisite {PrerequisiteItem} doesn't exist.", rootAction.StatusDescription, prerequisiteItem.Location);
						isOutdated = true;
						break;
					}
				}
			}

			// Check the dependency list
			if (!isOutdated && rootAction.DependencyListFile != null)
			{
				if (!cppDependencies.TryGetDependencies(rootAction.DependencyListFile, logger, out List<FileItem>? dependencyFiles))
				{
					logger.LogTrace("{StatusDescription}: Missing dependency list file \"{DependencyListFile}\"", rootAction.StatusDescription, rootAction.DependencyListFile);
					isOutdated = true;
				}
				else
				{
					// Same verdict as iterating DependencyFiles.Except(PrerequisiteItems), without growing a set of every
					// dependency per action: the checks below are pure, so a repeated dependency only repeats its answer.
					HashSet<FileItem> prerequisiteItemSet = [.. rootAction.PrerequisiteItems];
					foreach (FileItem dependencyFile in dependencyFiles)
					{
						if (prerequisiteItemSet.Contains(dependencyFile))
						{
							continue;
						}
						if (!dependencyFile.Exists)
						{
							logger.LogTrace("{StatusDescription}: Dependency {DependencyFile} doesn't exist", rootAction.StatusDescription, dependencyFile.AbsolutePath);
							isOutdated = true;
							break;
						}
						else if (dependencyFile.LastWriteTimeUtc > lastExecutionTimeUtc)
						{
							logger.LogTrace("{StatusDescription}: Dependency {DependencyFile} is newer than the last execution of the action: {Message}", rootAction.StatusDescription, dependencyFile.AbsolutePath,
								$"{dependencyFile.LastWriteTimeUtc.ToLocalTime().ToString(CultureInfo.CurrentCulture)} vs {lastExecutionTimeUtc.LocalDateTime.ToString(CultureInfo.CurrentCulture)}");
							isOutdated = true;
							break;
						}
					}
				}
			}

			// if the action is known to be out of date, record that fact 
			// We don't yet know that the action is up-to-date - to determine that requires traversal of the graph of prerequisites.
			if (isOutdated)
			{
				outdatedActionDictionary.TryAdd(rootAction, isOutdated);
			}
		}

		/// <summary>
		/// Determines whether an action is outdated by examining the up-to-date state of all of its prerequisites, recursively.
		/// Not thread safe. Typically very fast.
		/// </summary>
		/// <param name="rootAction">- The action being considered.</param>
		/// <param name="outdatedActionDictionary">-</param>
		/// <param name="ignoreOutdatedImportLibraries"></param>
		/// <param name="logger">Logger instance</param>
		/// <returns>true if outdated</returns>
		private static bool IsActionOutdatedDueToPrerequisites(LinkedAction rootAction, ConcurrentDictionary<LinkedAction, bool> outdatedActionDictionary, bool ignoreOutdatedImportLibraries, ILogger logger)
		{
			// Only compute the outdated-ness for actions that aren't already cached in the outdated action dictionary.
			if (outdatedActionDictionary.TryGetValue(rootAction, out bool isOutdated))
			{
				return isOutdated;
			}

			// Check if any of the prerequisite actions are out of date
			foreach (LinkedAction prerequisiteAction in rootAction.PrerequisiteActions)
			{
				if (IsActionOutdatedDueToPrerequisites(prerequisiteAction, outdatedActionDictionary, ignoreOutdatedImportLibraries, logger))
				{
					// Only check for outdated import libraries if we were configured to do so.  Often, a changed import library
					// won't affect a dependency unless a public header file was also changed, in which case we would be forced
					// to recompile anyway.  This just allows for faster iteration when working on a subsystem in a DLL, as we
					// won't have to wait for dependent targets to be relinked after each change.
					if (!ignoreOutdatedImportLibraries || !IsImportLibraryDependency(rootAction, prerequisiteAction))
					{
						logger.LogTrace("{StatusDescription}: Prerequisite {PrereqStatusDescription} is produced by outdated action.", rootAction.StatusDescription, prerequisiteAction.StatusDescription);
						isOutdated = true;
						break;
					}
				}
			}

			// Cache the outdated-ness of this action.
			outdatedActionDictionary.TryAdd(rootAction, isOutdated);

			return isOutdated;
		}

		/// <summary>
		/// Determines if the dependency between two actions is only for an import library
		/// </summary>
		/// <param name="rootAction">The action to check</param>
		/// <param name="prerequisiteAction">The action that it depends on</param>
		/// <returns>True if the only dependency between two actions is for an import library</returns>
		static bool IsImportLibraryDependency(LinkedAction rootAction, LinkedAction prerequisiteAction)
		{
			// Debug info is generated from the binary itself, which can also be its import library (.so, .dylib)
			if (rootAction.ActionType == ActionType.GenerateDebugInfo)
			{
				return false;
			}

			if (prerequisiteAction.ProducesImportLibrary)
			{
				return prerequisiteAction.ProducedItems.All(i => IsLibraryFile(i.Location) || !rootAction.PrerequisiteItems.Contains(i));
			}
			else
			{
				return false;
			}
		}

		/// <summary>
		/// Determines if the dependency on a between two actions is only for an import library
		/// </summary>
		/// <param name="rootAction">The action to check</param>
		/// <param name="prerequisiteItem">The dependency that is out of date</param>
		/// <returns>True if the only dependency between two actions is for an import library</returns>
		static bool IsImportLibraryDependency(LinkedAction rootAction, FileItem prerequisiteItem)
		{
			// Debug info is generated from the binary itself, which can also be its import library (.so, .dylib)
			if (rootAction.ActionType == ActionType.GenerateDebugInfo)
			{
				return false;
			}

			if (IsLibraryFile(prerequisiteItem.Location))
			{
				foreach (LinkedAction prerequisiteAction in rootAction.PrerequisiteActions)
				{
					if (prerequisiteAction.ProducesImportLibrary && prerequisiteAction.ProducedItems.Contains(prerequisiteItem))
					{
						return true;
					}
				}
			}

			return false;
		}

		/// <summary>
		/// Test to see if the given file is a library file (or in the case of linux/mac, a dynamic library)
		/// </summary>
		/// <param name="location">File to test</param>
		/// <returns>True if the file is a library file</returns>
		static bool IsLibraryFile(FileReference location)
		{
			return location.HasExtension(".lib") || location.HasExtension(".so") || location.HasExtension(".dylib");
		}

		/// <summary>
		/// Builds a dictionary containing the actions from AllActions that are outdated by calling
		/// IsActionOutdated.
		/// </summary>
		public static void GatherAllOutdatedActions(IReadOnlyList<LinkedAction> actions, ActionHistory actionHistory,
			ConcurrentDictionary<LinkedAction, bool> outdatedActions, CppDependencyCache cppDependencies,
			bool ignoreOutdatedImportLibraries, ILogger logger)
		{
			using TelemetrySpan __ = UbtTracer.StartActiveSpan("GatherOutdatedActions");

			using (UbtTracer.StartActiveSpan("Cache individual outdated actions"))
			{
				Parallel2.ForEach(actions,
					action => IsIndividualActionOutdated(action, outdatedActions,
						actionHistory, cppDependencies, ignoreOutdatedImportLibraries, logger));
			}

			using (UbtTracer.StartActiveSpan("Cache outdated actions based on recursive prerequisites"))
			{
				foreach (LinkedAction action in actions)
				{
					IsActionOutdatedDueToPrerequisites(action, outdatedActions, ignoreOutdatedImportLibraries, logger);
				}
			}

			if (actions.Any(x => x.UBANoWriteOutputs))
			{
				using (UbtTracer.StartActiveSpan("Restore placeholders read by outdated actions"))
				{
					foreach (LinkedAction action in actions)
					{
						if (outdatedActions.TryGetValue(action, out bool isOutdated) && isOutdated && !action.RestoresPlaceholders)
						{
							RestorePlaceholderPrerequisites(action, outdatedActions, logger);
						}
					}
				}
			}
		}

		/// <summary>
		/// Marks up-to-date no-write prerequisite actions outdated, recursively, when the action reads one of their placeholders
		/// </summary>
		/// <param name="action">The outdated action</param>
		/// <param name="outdatedActions">Outdated state of every action</param>
		/// <param name="logger">Logger for output</param>
		static void RestorePlaceholderPrerequisites(LinkedAction action, ConcurrentDictionary<LinkedAction, bool> outdatedActions, ILogger logger)
		{
			HashSet<FileItem>? prerequisiteItems = null;
			foreach (LinkedAction prerequisiteAction in action.PrerequisiteActions)
			{
				if (!prerequisiteAction.UBANoWriteOutputs || !outdatedActions.TryGetValue(prerequisiteAction, out bool isOutdated) || isOutdated)
				{
					continue;
				}

				prerequisiteItems ??= [.. action.PrerequisiteItems];
				FileItem? placeholder = prerequisiteAction.ProducedItems.FirstOrDefault(x => prerequisiteItems.Contains(x) && x.Exists && x.Length == 0);
				if (placeholder == null)
				{
					continue;
				}

				logger.LogTrace("{StatusDescription}: Placeholder {Placeholder} is read by outdated action {DependentStatusDescription}.", prerequisiteAction.StatusDescription, placeholder.Location, action.StatusDescription);
				outdatedActions[prerequisiteAction] = true;
				prerequisiteAction.RestoresPlaceholders = true;
				RestorePlaceholderPrerequisites(prerequisiteAction, outdatedActions, logger);
			}
		}

		/// <summary>
		/// Deletes all the items produced by actions in the provided outdated action dictionary.
		/// </summary>
		/// <param name="outdatedActions">List of outdated actions</param>
		/// <param name="logger">Logger for output</param>
		public static void DeleteOutdatedProducedItems(List<LinkedAction> outdatedActions, ILogger logger)
		{
			using TelemetrySpan __ = UbtTracer.StartActiveSpan("DeleteOutdatedProducedItems");

			Parallel2.ForEach(outdatedActions.SelectMany(oa => oa.DeleteItems), deleteItem =>
			{
				if (deleteItem.Exists)
				{
					logger.LogDebug("Deleting outdated item: {DeleteItem}", deleteItem.Location);
					deleteItem.Delete(logger);
				}
			});
		}

		/// <summary>
		/// Creates directories for all the items produced by actions in the provided outdated action
		/// dictionary.
		/// </summary>
		public static void CreateDirectoriesForProducedItems(List<LinkedAction> outdatedActions)
		{
			using TelemetrySpan __ = UbtTracer.StartActiveSpan("CreateDirectoriesForProducedItems");

			HashSet<DirectoryReference> outputDirectories = [];
			foreach (LinkedAction outdatedAction in outdatedActions)
			{
				foreach (FileItem producedItem in outdatedAction.ProducedItems)
				{
					outputDirectories.Add(producedItem.Location.Directory);
				}
			}

			foreach (DirectoryReference outputDirectory in outputDirectories)
			{
				if (!DirectoryReference.Exists(outputDirectory))
				{
					DirectoryReference.CreateDirectory(outputDirectory);
				}
			}
		}

		/// <summary>
		/// Imports an action graph from a JSON file
		/// </summary>
		/// <param name="inputFile">The file to read from</param>
		/// <returns>List of actions</returns>
		public static List<Action> ImportJson(FileReference inputFile)
		{
			JsonObject jsonObject = JsonObject.Read(inputFile);

			JsonObject environmentObject = jsonObject.GetObjectField("Environment");
			foreach (string keyName in environmentObject.KeyNames)
			{
				Environment.SetEnvironmentVariable(keyName, environmentObject.GetStringField(keyName));
			}

			List<Action> actions = [];
			foreach (JsonObject actionObject in jsonObject.GetObjectArrayField("Actions"))
			{
				actions.Add(Action.ImportJson(actionObject));
			}

			return actions;
		}

		/// <summary>
		/// Exports an action graph to a JSON file
		/// </summary>
		/// <param name="actions">The actions to write</param>
		/// <param name="outputFile">Output file to write the actions to</param>
		public static void ExportJson(IReadOnlyList<LinkedAction> actions, FileReference outputFile)
		{
			DirectoryReference.CreateDirectory(outputFile.Directory);
			using JsonWriter writer = new(outputFile);
			writer.WriteObjectStart();

			writer.WriteObjectStart("Environment");
			foreach (object? entry in Environment.GetEnvironmentVariables())
			{
				System.Collections.DictionaryEntry pair = (System.Collections.DictionaryEntry)entry!;
				if (!UnrealBuildTool.InitialEnvironment!.Contains(pair.Key) ||
					(string)(UnrealBuildTool.InitialEnvironment[pair.Key]!) != (string)(pair.Value!))
				{
					writer.WriteValue((string)pair.Key, (string)pair.Value!);
				}
			}

			writer.WriteObjectEnd();

			Dictionary<LinkedAction, int> actionToId = [];
			foreach (LinkedAction action in actions)
			{
				actionToId[action] = actionToId.Count;
			}

			writer.WriteArrayStart("Actions");
			foreach (LinkedAction action in actions)
			{
				writer.WriteObjectStart();
				action.ExportJson(actionToId, writer);
				writer.WriteObjectEnd();
			}

			writer.WriteArrayEnd();
			writer.WriteObjectEnd();
		}
	}
}
