// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;

namespace UnrealBuildTool;

/// <summary>
/// Default serializer for <see cref="Action"/> instances
/// </summary>
class DefaultActionSerializer : ActionSerializerBase<Action>
{
	/// <inheritdoc/>
	public override Action Read(BinaryArchiveReader Reader) => new Action(Reader);

	/// <inheritdoc/>
	public override void Write(BinaryArchiveWriter Writer, Action Action) => Action.Write(Writer);
}
