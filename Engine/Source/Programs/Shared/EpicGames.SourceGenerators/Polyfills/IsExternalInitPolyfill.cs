// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace System.Runtime.CompilerServices;

/// <summary>
/// Polyfill so <c>record</c> / <c>init</c> accessors compile against netstandard2.0, which does not ship
/// this type. Required by the Roslyn-targeting (netstandard2.0) generator project.
/// </summary>
internal static class IsExternalInit
{
}
