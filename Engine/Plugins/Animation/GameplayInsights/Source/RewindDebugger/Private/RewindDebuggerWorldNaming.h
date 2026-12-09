// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

struct FWorldInfo;

namespace UE::RewindDebugger
{

/**
 * How much of a world's role to spell out in a qualified name.
 * A role shared by every entry in a view is noise rather than information, so callers ask only for what a reader cannot infer.
 */
enum class EWorldQualification : uint8
{
	/** Authority worlds only, for views that show one world at a time and just need server-recorded data called out. */
	ServersOnly,

	/** Authority and client worlds, for views where copies of one object from several worlds sit side by side. */
	ServersAndClients,

	/** Every world that can appear more than once, standalone instances included, for views that list worlds themselves. */
	AllInstances,
};

/**
 * Qualifies a name with the world it belongs to, so same-named copies from several worlds stay distinguishable.
 * Both server kinds render the same way, matching the authority notion the cross-world counterpart matcher uses.
 *
 * @param InName Unqualified name, returned as-is when the world adds nothing at the requested level. FObjectInfo::Name can be null; substitute a placeholder first.
 * @param InWorldInfo World the name was recorded in; null yields the unqualified name.
 * @param InQualification How much of the world's role to spell out.
 * @return The name, suffixed with the world's role where that distinguishes it.
 */
FText QualifyNameWithWorld(const FString& InName, const FWorldInfo* InWorldInfo, EWorldQualification InQualification);

} // namespace UE::RewindDebugger
