// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealGameSync.P4X;

/// <summary>
/// The end of a sync of a virtual workspace by p4x
/// </summary>
/// <param name="Succeeded">Whether p4x moved the workspace to the changelist</param>
/// <param name="ExitCode">The exit code of p4x</param>
/// <param name="Message">What to tell the user of a failure, from the last lines p4x wrote; empty when it succeeded</param>
public sealed record P4XSyncResult(bool Succeeded, int ExitCode, string Message);
