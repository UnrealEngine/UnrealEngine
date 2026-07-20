// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.SourceGenerators.Annotations;

/// <summary>
/// Applied to a public instance property of a <see cref="ReadOnlyWrapperAttribute"/>-marked class to
/// exclude it from the generated read-only wrapper and interface.
/// </summary>
[AttributeUsage(AttributeTargets.Property)]
public sealed class ReadOnlyWrapperIgnoreAttribute : Attribute
{
}
