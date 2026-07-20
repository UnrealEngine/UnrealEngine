// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.SourceGenerators;

/// <summary>Resolved wrapper/interface names for a marked type.</summary>
internal record ResolvedNames(
	string WrapperNamespace,
	string WrapperName,
	string InterfaceNamespace,
	string InterfaceName);
