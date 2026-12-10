// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool;

/// <summary>
/// A property value that differs between a target and the base target it shares build products with
/// </summary>
/// <param name="Value">Value set by the target</param>
/// <param name="BaseValue">Value declared by the base target</param>
public readonly record struct UniqueBuildEnvironmentValue(object? Value, object? BaseValue)
{
	/// <inheritdoc/>
	public override string ToString() => $"{RulesValue.Format(Value)} != {RulesValue.Format(BaseValue)}";
}
