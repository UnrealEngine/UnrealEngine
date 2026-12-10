// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using OpenTelemetry.Trace;

namespace UnrealBuildBase;

/// <summary>
/// Helpers for using UnrealBuildTool's OpenTelemetry support.
/// 
/// Exposed here for libraries like EpicGames.UHT to use.
/// </summary>
public static class UnrealBuildToolTelemetry
{
	/// <summary>
	/// The OpenTelemetry tracer for UnrealBuildTool.
	/// </summary>
	public static Tracer UbtTracer => OpenTelemetrySupportInternal.UbtTracerProvider.GetTracer("UnrealBuildTool");
}

internal static class OpenTelemetrySupportInternal
{
	/// <summary>
	/// The tracer provider for UBT. Important: do not set this outside of UBT's Main method.
	///
	/// Initialized to a no-op tracer to allow existing calls from e.g. UAT to function without
	/// having to re-architect everything for dependency injection.
	/// </summary>
	internal static TracerProvider UbtTracerProvider { get; set; } = TracerProvider.Default;
}
