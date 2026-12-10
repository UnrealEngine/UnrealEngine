// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.SourceGenerators.Annotations;

/// <summary>
/// Marks a <see cref="FlagsAttribute"/> enumeration whose flag testing helpers should be generated.
///
/// The generator emits a <c>public static partial class {EnumName}Extensions</c> in the enumeration's
/// namespace containing an extension block with the following members:
/// <list type="bullet">
/// <item><description><c>bool HasAnyFlags(TEnum testFlags)</c> - true if any of the flags are set</description></item>
/// <item><description><c>bool HasAllFlags(TEnum testFlags)</c> - true if all of the flags are set</description></item>
/// <item><description><c>bool HasExactFlags(TEnum testFlags, TEnum matchFlags)</c> - true if the tested flags have the given value</description></item>
/// </list>
///
/// These perform better than <see cref="Enum.HasFlag(Enum)"/>, which boxes. Since the generated class is
/// partial, additional hand-written helpers can be added to it.
/// </summary>
[AttributeUsage(AttributeTargets.Enum, Inherited = false)]
public sealed class EpicFlagsAttribute : Attribute
{
}
