// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// One declared leg paired with the registered <see cref="ILeg"/> its <see cref="DeclaredLeg.Type"/> names — what
/// <see cref="LegRegistry.Resolve"/> produces, and what a flight plan and its journey carry from confirm to execution.
/// <para>
/// The two halves travel together because every consumer needs both at once: the <see cref="Declaration"/> carries the
/// entry's <see cref="DeclaredLeg.Id"/>, its <see cref="DeclaredLeg.DependsOn"/> edges and its own config payload, while
/// the <see cref="Instance"/> is the form section the user edits and the executor the journey runs. Pairing them where
/// both are known — at resolution — is what keeps a consumer from re-deriving the correlation from list position.
/// </para>
/// </summary>
record ResolvedLeg(DeclaredLeg Declaration, ILeg Instance);
