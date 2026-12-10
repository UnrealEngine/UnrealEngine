// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.SourceGenerators;

/// <summary>Resolved wrapper/interface names for a marked type.</summary>
internal record ResolvedNames(
	string WrapperNamespace,
	string WrapperName,
	string InterfaceNamespace,
	string InterfaceName);
