// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace HordeServer.Configuration;

/// <summary>
/// Convert a string representation of a secret to a concrete value during config updates
/// </summary>
[AttributeUsage(AttributeTargets.Property)]
public sealed class ResolveSecretAttribute : Attribute;

/// <summary>
/// Marks a property whose value must not be shown outside the server, eg. through the debug endpoints. Properties with <see cref="ResolveSecretAttribute"/> are treated as sensitive too.
/// </summary>
[AttributeUsage(AttributeTargets.Property)]
public sealed class SensitiveAttribute : Attribute;
