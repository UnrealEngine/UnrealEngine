// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool.Actions.ResultStore;

internal class ActionHasher
{
	/// <summary>
	/// Gets the key of an action in the action result store.
	/// </summary>
	/// <param name="action">The action to get the key of</param>
	/// <returns>Hash of the command line and the paths of the prerequisite and produced items of the action</returns>
	public static IoHash GetActionHash(LinkedAction action)
	{
		using Blake3.Hasher hasher = Blake3.Hasher.New();
		hasher.Update(action.CommandPath.FullName.AsSpan());
		hasher.Update(action.CommandArguments.AsSpan());
		hasher.Update(action.CommandVersion.AsSpan());
		foreach (FileItem prerequisiteItem in action.PrerequisiteItems)
		{
			hasher.Update(prerequisiteItem.AbsolutePath.AsSpan());
		}
		foreach (FileItem producedItem in action.ProducedItems)
		{
			hasher.Update(producedItem.AbsolutePath.AsSpan());
		}
		return IoHash.FromBlake3(hasher);
	}
}
