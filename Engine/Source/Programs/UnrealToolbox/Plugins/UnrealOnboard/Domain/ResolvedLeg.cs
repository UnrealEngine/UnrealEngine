// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>A declared leg and its registered executor. Editable form state belongs to presentation.</summary>
record ResolvedLeg(DeclaredLeg Declaration, ILeg Instance)
{
	/// <summary>Copies mutable declaration data and retains the registered executor.</summary>
	public ResolvedLeg Copy() => this with
	{
		Declaration = Declaration with
		{
			DependsOn = Array.AsReadOnly(Declaration.DependsOn.ToArray()),
			Config = Declaration.Config?.DeepClone(),
		},
	};
}
