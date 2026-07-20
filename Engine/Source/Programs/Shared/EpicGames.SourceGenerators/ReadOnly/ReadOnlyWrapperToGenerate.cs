// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.SourceGenerators.Diagnostics;

namespace EpicGames.SourceGenerators.ReadOnly;

/// <summary>
/// The fully-resolved description of one wrapper to generate. Value-equatable so the pipeline caches it.
/// </summary>
internal record ReadOnlyWrapperToGenerate(
	string HintName,
	string SourceFqn,
	string SourceNamespace,
	string SourceTypeKeyword,
	string SourceName,
	bool SourceIsPartial,
	string Accessibility,
	string WrapperNamespace,
	string WrapperName,
	string WrapperFqn,
	string InterfaceNamespace,
	string InterfaceName,
	string InterfaceFqn,
	string? BaseWrapperFqn,
	string? BaseInterfaceFqn,
	EquatableArray<ReadOnlyPropertyModel> AutoProperties,
	EquatableArray<ReadOnlyHandWrittenMember> HandWrittenMembers,
	EquatableArray<DiagnosticInfo> Diagnostics);
