// Copyright Epic Games, Inc. All Rights Reserved.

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
		writer.WriteValue("bCanExecuteRemotely", action.bCanExecuteRemotely);
		writer.WriteValue("bCanExecuteRemotelyWithSNDBS", action.bCanExecuteRemotelyWithSNDBS);
		writer.WriteValue("bCanExecuteRemotelyWithXGE", action.bCanExecuteRemotelyWithXGE);
		writer.WriteValue("bCanExecuteInUBA", action.bCanExecuteInUBA);
		writer.WriteValue("bCanExecuteInUBACrossArchitecture", action.bCanExecuteInUBACrossArchitecture);
		writer.WriteValue("bIsClangCompiler", action.bIsClangCompiler);
		writer.WriteValue("bDeleteProducedItemsOnError", action.bDeleteProducedItemsOnError);
		writer.WriteValue("bForceWarningsAsError", action.bForceWarningsAsError);
		if (!String.IsNullOrWhiteSpace(action.FailureOutputPattern))
		{
			writer.WriteValue("FailureOutputPattern", action.FailureOutputPattern);
		}
		writer.WriteValue("bShouldOutputStatusDescription", action.bShouldOutputStatusDescription);
		writer.WriteValue("bShouldOutputLog", action.bShouldOutputLog);
		writer.WriteValue("bProducesImportLibrary", action.bProducesImportLibrary);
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
