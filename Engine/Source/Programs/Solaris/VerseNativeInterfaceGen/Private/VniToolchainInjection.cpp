// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VniToolchainInjection.h"
#include "NativeFileGenerator.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Syntax/VstNode.h" // for Vst::NodeType, Vst::Snippet
#include "uLang/Diagnostics/Glitch.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Toolchain/CommandLine.h"
#include "uLang/HostServices/FileSystem.h"

/* FVerseNativeInterfaceGenerator
 *****************************************************************************/

FVerseNativeInterfaceGenerator::FVerseNativeInterfaceGenerator()
{
}

bool FVerseNativeInterfaceGenerator::Ingest(const uLang::SIntraSemInjectArgs& Args, const uLang::SProgramContext& ProgramContext, const uLang::SBuildContext& BuildContext)
{
	using namespace uLang;

	if (Args._InjectionPass == ESemanticPass::SemanticPass_Invalid)
	{
		BuildContext._Diagnostics->AppendGlitch(uLang::SGlitchResult(uLang::EDiagnostic::ErrToolchain_Internal, uLang::CUTF8String("Invalid semantic pass.")));
	}

	// Filter semantic passes. We want to run before code.
	if (Args._InjectionPass != ESemanticPass::SemanticPass_Attributes)
	{
		return false;
	}
	if (BuildContext._Diagnostics->HasErrors())
	{
		return true;
	}

	const TSRef<CFileSystem> FileSystem = TSRef<CFileSystem>::New();
	FNativeFileGenerator Gen(Args._Program, FileSystem, BuildContext._Diagnostics);
	Gen.Emit();

	// Halt compilation to avoid processing bodies
	return true;
}
