// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox;

/// <summary>
/// Thin delegator to each launch block's own strategy — deliberately minimal. The value is the seam,
/// not the body: it is the injectable point that lets process-running be mocked in unit tests (no real
/// process spawned), and the single chokepoint every started process flows through — the natural home
/// if the host later grows central process management (a running-process registry, teardown on shutdown).
/// </summary>
sealed class ProcessRunner : IProcessRunner
{
	public void Start(ILaunchBlock launch) => launch.Launch();

	public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => launch.Launch();
}
