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
	/// <param name="Action">The action to write</param>
	/// <param name="LinkedActionToId">Map of action to unique id</param>
	/// <param name="Writer">Writer to receive the output</param>
	public static void ExportJson(this LinkedAction Action, Dictionary<LinkedAction, int> LinkedActionToId, JsonWriter Writer)
	{
		Writer.WriteValue("Id", LinkedActionToId[Action]);
		Writer.WriteEnumValue("Type", Action.ActionType);
		Writer.WriteEnumValue("ArtifactMode", Action.ArtifactMode);
		Writer.WriteValue("WorkingDirectory", Action.WorkingDirectory.FullName);
		Writer.WriteValue("CommandPath", Action.CommandPath.FullName);
		Writer.WriteValue("CommandArguments", Action.CommandArguments);
		Writer.WriteStringArrayField("ResponseFileContents", Action.ResponseFileContents);
		Writer.WriteValue("CommandVersion", Action.CommandVersion);
		Writer.WriteValue("CommandDescription", Action.CommandDescription);
		Writer.WriteValue("StatusDescription", Action.StatusDescription);
		Writer.WriteValue("bCanExecuteRemotely", Action.bCanExecuteRemotely);
		Writer.WriteValue("bCanExecuteRemotelyWithSNDBS", Action.bCanExecuteRemotelyWithSNDBS);
		Writer.WriteValue("bCanExecuteRemotelyWithXGE", Action.bCanExecuteRemotelyWithXGE);
		Writer.WriteValue("bCanExecuteInUBA", Action.bCanExecuteInUBA);
		Writer.WriteValue("bCanExecuteInUBACrossArchitecture", Action.bCanExecuteInUBACrossArchitecture);
		Writer.WriteValue("bIsClangCompiler", Action.bIsClangCompiler);
		Writer.WriteValue("bDeleteProducedItemsOnError", Action.bDeleteProducedItemsOnError);
		Writer.WriteValue("bForceWarningsAsError", Action.bForceWarningsAsError);
		Writer.WriteValue("bShouldOutputStatusDescription", Action.bShouldOutputStatusDescription);
		Writer.WriteValue("bShouldOutputLog", Action.bShouldOutputLog);
		Writer.WriteValue("bProducesImportLibrary", Action.bProducesImportLibrary);
		Writer.WriteValue("Weight", Action.Weight);
		Writer.WriteValue("CacheBucket", Action.CacheBucket.Id);
		if (Action.CacheBucket.Key != null)
		{
			Writer.WriteValue("CacheBucketKey", Action.CacheBucket.Key);
		}

		Writer.WriteArrayStart("PrerequisiteActions");
		foreach (LinkedAction PrerequisiteAction in Action.PrerequisiteActions)
		{
			Writer.WriteValue(LinkedActionToId[PrerequisiteAction]);
		}
		Writer.WriteArrayEnd();

		Writer.WriteArrayStart("ProducedItems");
		foreach (FileItem ProducedItem in Action.ProducedItems)
		{
			Writer.WriteValue(ProducedItem.AbsolutePath);
		}
		Writer.WriteArrayEnd();

		Writer.WriteArrayStart("DeleteItems");
		foreach (FileItem DeleteItem in Action.DeleteItems)
		{
			Writer.WriteValue(DeleteItem.AbsolutePath);
		}
		Writer.WriteArrayEnd();

		Writer.WriteObjectStart("RootPaths");
		Action.RootPaths.Write(Writer);
		Writer.WriteObjectEnd();

		if (Action.DependencyListFile != null)
		{
			Writer.WriteValue("DependencyListFile", Action.DependencyListFile.AbsolutePath);
		}
	}

	/// <summary>
	/// Determine if this Action ignores output conflicts.
	/// </summary>
	/// <param name="Action"> The Action to check</param>
	/// <returns>True if conflicts are ignored, else false.</returns>
	public static bool IgnoreConflicts(this IExternalAction Action) =>
		Action.ActionType == ActionType.WriteMetadata ||
		Action.ActionType == ActionType.CreateAppBundle;
}
