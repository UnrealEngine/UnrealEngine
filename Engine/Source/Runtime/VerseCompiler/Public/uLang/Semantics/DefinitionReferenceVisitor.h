// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "Templates/Function.h"
#include "uLang/Common/Common.h"

namespace uLang
{
	class CAstPackage;
	class CDefinition;
	class CSemanticProgram;

	/// Invokes OnReference for every use of a definition in the user-scope packages of Program:
	/// each identifier that resolves to one, the module named by a `using` or `import`, and the
	/// definition a function or data member overrides. Run after SemanticPass_Code.
	AUTORTFM_DISABLE VERSECOMPILER_API void ForEachDefinitionReferenceInUserPackages(
		const CSemanticProgram& Program,
		const TFunction<void(const CAstPackage& Package, const CDefinition& Definition)>& OnReference);
}
