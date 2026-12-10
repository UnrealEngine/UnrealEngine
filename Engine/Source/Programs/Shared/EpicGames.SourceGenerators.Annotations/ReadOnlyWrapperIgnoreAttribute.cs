// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.SourceGenerators.Annotations;

/// <summary>
/// Applied to a public instance property of a <see cref="ReadOnlyWrapperAttribute"/>-marked class to
/// exclude it from the generated read-only wrapper and interface.
/// </summary>
[AttributeUsage(AttributeTargets.Property)]
public sealed class ReadOnlyWrapperIgnoreAttribute : Attribute
{
}
