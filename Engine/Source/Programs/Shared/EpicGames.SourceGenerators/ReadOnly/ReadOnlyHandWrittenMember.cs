// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.SourceGenerators.ReadOnly;

/// <summary>
/// A property the user has written by hand on the wrapper's partial. It is not re-generated, but it is
/// surfaced on the read-only interface (and implemented on the mutable class when possible).
/// </summary>
internal record ReadOnlyHandWrittenMember(
	string Name,
	string Type,
	bool IsObsolete,
	string? ObsoleteMessage,
	bool ObsoleteIsError,
	bool MutableClassHasMatchingMember,
	string? Documentation);
