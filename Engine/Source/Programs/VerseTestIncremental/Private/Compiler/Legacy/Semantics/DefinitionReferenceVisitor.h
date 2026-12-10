// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "AutoRTFM/Defines.h"
#include "Templates/Function.h"
#include "uLang/Common/Common.h"

namespace VerseLegacy
{
	class CAstPackage;
	class CDefinition;
	class CSemanticProgram;

	/// Walks every user-scope (PublicUser/InternalUser) source package in Program after
	/// SemanticPass_Code and invokes OnReference for each use of a CDefinition: every identifier
	/// that resolves to one (functions, data, classes, interfaces, enums, type aliases, modules,
	/// module aliases, overloaded function candidates) and the module named by a `using` or
	/// `import`. Shared between the marker-attribute telemetry injections so each injection only
	/// owns its filter+append logic, not the walk.
	AUTORTFM_DISABLE void ForEachDefinitionReferenceInUserPackages(
		const CSemanticProgram& Program,
		const TFunction<void(const CAstPackage& Package, const CDefinition& Definition)>& OnReference);
}
