// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Microsoft.Extensions.DependencyModel;

namespace UnrealBuildBase.PluginAssemblies;

/// <summary>
/// A managed assembly a dependency context supplies, with the library that supplies it.
/// </summary>
/// <param name="SimpleName">Simple name of the assembly</param>
/// <param name="AssemblyVersion">Version of the assembly, or null if the dependency context recorded none</param>
/// <param name="Library">The library that supplies it</param>
internal readonly record struct RuntimeAssembly(string SimpleName, Version? AssemblyVersion, RuntimeLibrary Library);
