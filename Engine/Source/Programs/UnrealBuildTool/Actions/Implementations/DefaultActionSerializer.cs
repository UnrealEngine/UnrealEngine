// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool;

/// <summary>
/// Default serializer for <see cref="Action"/> instances
/// </summary>
class DefaultActionSerializer : ActionSerializerBase<Action>
{
	/// <inheritdoc/>
	public override Action Read(BinaryArchiveReader reader) => new(reader);

	/// <inheritdoc/>
	public override void Write(BinaryArchiveWriter writer, Action action) => action.Write(writer);
}
