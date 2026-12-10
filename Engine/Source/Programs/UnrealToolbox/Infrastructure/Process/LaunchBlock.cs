// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox;

/// <summary>
/// A launch block — a self-contained strategy describing how a process is started. Callers hold one and
/// pass it to <see cref="IProcessRunner.Start(ILaunchBlock)"/>, which invokes the strategy.
/// <see cref="Launch"/> is internal: starting the process is the runner's to do, and a type outside this
/// assembly cannot see the member, so it cannot implement this interface.
/// </summary>
public interface ILaunchBlock
{
	/// <summary>Starts the process this block describes.</summary>
	internal void Launch();
}

/// <summary>
/// A launch block whose process is awaited for an exit code. Separate from fire-and-forget
/// <see cref="ILaunchBlock"/> so ownership of an awaited or contained process cannot be discarded.
/// </summary>
public interface IAwaitableLaunchBlock
{
	/// <summary>Starts the process this block describes and returns the handle its exit code is awaited on.</summary>
	internal IAwaitableProcessHandle Launch();
}
