// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneGraph/SceneGraphEditorTypes.h"

struct FVerseAccessSpecifier;
class UObject;

/** Verse access inspection: the specifier text a prefab or field compiles against, and where a field's access is declared. */
namespace UE::SceneGraphScripting
{
	/** The specifier text Verse sees for InSpec, as the asset-reflection digest builds it. bSet is false when no level is set. */
	FSceneGraphVerseAccess DescribeVerseAccess(const FVerseAccessSpecifier& InSpec);

	/** Read access of the Verse field that owns InObject, whether InObject declares that field, and the access resolved at the declaration. */
	void DescribeFieldAccess(const UObject* InObject, FSceneGraphVerseAccess& OutAccess, bool& bOutDeclaredHere,
		FSceneGraphFieldAccessInfo& OutInfo);
}
