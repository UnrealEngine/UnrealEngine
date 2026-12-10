// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
