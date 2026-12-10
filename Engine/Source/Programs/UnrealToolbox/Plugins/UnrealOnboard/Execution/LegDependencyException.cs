// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A journey's declared legs form no runnable order: a cycle in <see cref="DeclaredLeg.DependsOn"/>, a dependency on an
/// id the package declares no leg with, or two legs sharing an id. The message names the entries involved, so the
/// journey fails on the authoring mistake (D-A-18) instead of hanging or running a partial order.
/// </summary>
sealed class LegDependencyException : Exception
{
	public LegDependencyException(string message) : base(message) { }
}
