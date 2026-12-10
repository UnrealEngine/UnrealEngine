// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json.Nodes;
using EpicGames.Core;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Executes one declared leg with accepted input and output from earlier legs.</summary>
interface ILeg
{
	Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct);
}

/// <summary>
/// Declares a leg type's key, read off an already-registered <see cref="ILeg"/> instance's type — the key, not the CLR
/// type name, matches a package's <see cref="DeclaredLeg.Type"/>, so renaming the class does not change what a package
/// declares. Declared once on the type, the same way <see cref="AppStorageIdAttribute"/> declares a storage id.
/// </summary>
[AttributeUsage(AttributeTargets.Class, AllowMultiple = false)]
sealed class LegTypeAttribute : Attribute
{
	/// <summary>The leg type's key. Unique across registered leg types — a duplicate is a registration bug.</summary>
	public string Type { get; }

	public LegTypeAttribute(string type) => Type = type;
}

/// <summary>
/// Receives output lines pushed by a leg executor — the host <see cref="OutputLine"/>, each tagged with its
/// source stream (stdout/stderr). Higher-level severity, if any, is derived from the line downstream (OQ-5).
/// </summary>
interface IOutputWriter
{
	void Write(OutputLine line);
}

enum LegResult { Completed, Failed, Cancelled }
