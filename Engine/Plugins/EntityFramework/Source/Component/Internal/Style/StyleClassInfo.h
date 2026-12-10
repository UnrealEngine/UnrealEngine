// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class FProperty;
class UClass;

namespace UE::SceneGraph::Style
{

/** Style metadata of one UClass, computed once per class and kept until the next garbage collection. */
struct FStyleClassInfo
{
	/** Implements has_cascading_style, the root of every cascading interface, user-defined ones included. */
	bool bIsStyleObject = false;
	/** Is a style_scope_component. */
	bool bIsScope = false;
};

/** Safe inside AutoRTFM transactions; the cache is filled in the open, so an abort keeps what it computed. */
COMPONENT_API const FStyleClassInfo& GetStyleClassInfo(const UClass& Class);

/** Drops every class info and property lookup; classes can die or be reinstanced, and their metadata with them. */
COMPONENT_API void ResetStyleClassInfoCache();

/** Finds a property of Class by its Verse name, which is case-sensitive and may be mangled in the FProperty name. */
COMPONENT_API const FProperty* FindVerseProperty(const UClass& Class, const TCHAR* VerseName);

/**
 * Finds the property of Class for the field VerseName that Interface declares. Verse names an interface field after a CRC
 * of its qualified name, so a class implementing several interfaces with fields of the same name has one property per
 * interface, and the unqualified lookup above can return any of them.
 */
COMPONENT_API const FProperty* FindVerseProperty(const UClass& Class, const UClass& Interface, const TCHAR* VerseName);

#if WITH_DEV_AUTOMATION_TESTS
/** Whether the class info of Class is cached. */
COMPONENT_API bool IsStyleClassInfoCached(const UClass& Class);
#endif

} // namespace UE::SceneGraph::Style
