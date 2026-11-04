// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "UObject/ObjectPtr.h"
#include "VerseVM/VVMNameValueMap.h"
#include "uLang/CompilerPasses/IAssemblerPass.h"

namespace Verse
{
struct VPackage;
struct FVmCodeGeneratorConfig;
} // namespace Verse

class AUTORTFM_DISABLE FVerseVmAssembler : public uLang::IAssemblerPass
{
public:
	//~ Begin uLang::IAssemblerPass interface
	VERSEVMCODEGEN_API virtual void TranslateExpressions(const uLang::TSRef<uLang::CSemanticProgram>& SemanticResult,
		const uLang::SBuildContext& BuildContext,
		const uLang::SProgramContext& ProgramContext) const override;
	VERSEVMCODEGEN_API virtual uLang::ELinkerResult Link(const uLang::SBuildContext& BuildContext,
		const uLang::SProgramContext& ProgramContext) const override;
	//~ End uLang::IAssemblerPass interface

private:
	VERSEVMCODEGEN_API void GenerateDigestForPackage(const Verse::FVmCodeGeneratorConfig& Config, const uLang::CAstPackage& Package, Verse::VPackage& Scope) const;
};

namespace Verse
{
AUTORTFM_DISABLE VERSEVMCODEGEN_API void NotifyCompiledPackage(Verse::VPackage* VersePackage, UPackage* Package, TArrayView<TObjectPtr<UObject>> Roots);

/**
 * Renames a default subobject that the cook excludes from saves, freeing its name under its outer. Archetypes of instance
 * subobjects are found by name under the outer's archetype, so those lookups resolve as they would once GC collected the
 * object, instead of to an object that is no longer saved.
 */
AUTORTFM_DISABLE VERSEVMCODEGEN_API void RenameExcludedDefaultSubobject(UObject* Object);
} // namespace Verse
