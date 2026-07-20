// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.SourceGenerators.ReadOnly;

/// <summary>
/// An auto-generated read-only property on the wrapper / interface.
/// </summary>
internal record ReadOnlyPropertyModel(
	string Name,
	string ReadOnlyType,
	string TransformFormat,
	bool NeedsExplicitImpl,
	bool EagerlyConstructed,
	bool IsObsolete,
	string? ObsoleteMessage,
	bool ObsoleteIsError,
	string? Documentation);
