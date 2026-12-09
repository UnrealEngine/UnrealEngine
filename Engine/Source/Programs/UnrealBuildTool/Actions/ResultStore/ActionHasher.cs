// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.Core;

namespace UnrealBuildTool.Actions.ResultStore;

internal class ActionHasher
{
	public static IoHash GetActionHash(LinkedAction action)
	{
		using Blake3.Hasher hasher = Blake3.Hasher.New();
		hasher.Update(action.CommandPath.FullName.AsSpan());
		hasher.Update(action.CommandArguments.AsSpan());
		hasher.Update(action.CommandVersion.AsSpan());
		return IoHash.FromBlake3(hasher);
	}
}
