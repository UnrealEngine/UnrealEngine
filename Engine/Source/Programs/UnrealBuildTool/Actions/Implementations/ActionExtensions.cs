// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Extension methods for action classes
/// </summary>
internal static class ActionExtensions
{
	/// <summary>
	/// Writes an action to a json file
	/// </summary>
	/// <param name="action">The action to write</param>
	/// <param name="linkedActionToId">Map of action to unique id</param>
	/// <param name="writer">Writer to receive the output</param>
	public static void ExportJson(this LinkedAction action, Dictionary<LinkedAction, int> linkedActionToId, JsonWriter writer)
	{
		writer.WriteValue("Id", linkedActionToId[action]);
		writer.WriteEnumValue("Type", action.ActionType);
		writer.WriteEnumValue("ArtifactMode", action.ArtifactMode);
		writer.WriteValue("WorkingDirectory", action.WorkingDirectory.FullName);
		writer.WriteValue("CommandPath", action.CommandPath.FullName);
		writer.WriteValue("CommandArguments", action.CommandArguments);
		writer.WriteStringArrayField("ResponseFileContents", action.ResponseFileContents);
		writer.WriteValue("CommandVersion", action.CommandVersion);
		writer.WriteValue("CommandDescription", action.CommandDescription);
		writer.WriteValue("StatusDescription", action.StatusDescription);
		writer.WriteValue("bCanExecuteRemotely", action.CanExecuteRemotely);
		writer.WriteValue("bCanExecuteRemotelyWithSNDBS", action.CanExecuteRemotelyWithSNDBS);
		writer.WriteValue("bCanExecuteRemotelyWithXGE", action.CanExecuteRemotelyWithXGE);
		writer.WriteValue("bCanExecuteInUBA", action.CanExecuteInUBA);
		writer.WriteValue("bCanExecuteInUBACrossArchitecture", action.CanExecuteInUBACrossArchitecture);
		writer.WriteValue("bUBACompressOutputs", action.UBACompressOutputs);
		writer.WriteValue("bUBANoWriteOutputs", action.UBANoWriteOutputs);
		writer.WriteValue("bIsClangCompiler", action.IsClangCompiler);
		writer.WriteValue("bDeleteProducedItemsOnError", action.DeleteProducedItemsOnError);
		writer.WriteValue("bForceWarningsAsError", action.ForceWarningsAsError);
		if (!String.IsNullOrWhiteSpace(action.FailureOutputPattern))
		{
			writer.WriteValue("FailureOutputPattern", action.FailureOutputPattern);
		}
		writer.WriteValue("bShouldOutputStatusDescription", action.ShouldOutputStatusDescription);
		writer.WriteValue("bShouldOutputLog", action.ShouldOutputLog);
		writer.WriteValue("bProducesImportLibrary", action.ProducesImportLibrary);
		writer.WriteValue("Weight", action.Weight);
		writer.WriteValue("CacheBucket", action.CacheBucket.Id);
		if (action.CacheBucket.Key != null)
		{
			writer.WriteValue("CacheBucketKey", action.CacheBucket.Key);
		}

		writer.WriteArrayStart("PrerequisiteActions");
		foreach (LinkedAction prerequisiteAction in action.PrerequisiteActions)
		{
			writer.WriteValue(linkedActionToId[prerequisiteAction]);
		}
		writer.WriteArrayEnd();

		writer.WriteArrayStart("ProducedItems");
		foreach (FileItem producedItem in action.ProducedItems)
		{
			writer.WriteValue(producedItem.AbsolutePath);
		}
		writer.WriteArrayEnd();

		writer.WriteArrayStart("DeleteItems");
		foreach (FileItem deleteItem in action.DeleteItems)
		{
			writer.WriteValue(deleteItem.AbsolutePath);
		}
		writer.WriteArrayEnd();

		writer.WriteObjectStart("RootPaths");
		action.RootPaths.Write(writer);
		writer.WriteObjectEnd();

		if (action.DependencyListFile != null)
		{
			writer.WriteValue("DependencyListFile", action.DependencyListFile.AbsolutePath);
		}
	}

	/// <summary>
	/// Determine if this Action ignores output conflicts.
	/// </summary>
	/// <param name="action"> The Action to check</param>
	/// <returns>True if conflicts are ignored, else false.</returns>
	public static bool IgnoreConflicts(this IExternalAction action) =>
		action.ActionType == ActionType.WriteMetadata ||
		action.ActionType == ActionType.CreateAppBundle;
}
