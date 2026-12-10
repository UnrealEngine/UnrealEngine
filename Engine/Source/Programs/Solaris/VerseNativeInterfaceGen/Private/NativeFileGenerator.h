// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "VniManifest.h"
#include "DiagnosticsProxy.h"

#include "uLang/Syntax/VstNode.h"
#include "uLang/Common/Text/UTF8StringView.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/HostServices/FileSystem.h"
#include "uLang/SourceProject/VerseScope.h"

/**
 * Responsible for generating files and directories for Vst snippets. 
 *
 * Utilizes FNativeInterfaceWriter, which is the one actually responsible for
 * generating each file's contents.
 */
class FNativeFileGenerator
{
public:
	/**
	 * @param  InSemProgram		Reference to the whole semantic program -- used for querying about types.
	 */
	FNativeFileGenerator(const uLang::TSRef<uLang::CSemanticProgram>& InSemProgram, const uLang::TSRef<uLang::IFileSystem>& InFileSystem, const uLang::TSRef<uLang::CDiagnostics>& OutDiagnostics);

	/**
	 * Writes a C++ .h and .ipp file for each native type and module.
	 */
	void Emit();

private:

	FVniManifest& GetPackageManifest(const Verse::Vst::TNodeRef<Verse::Vst::Package>& InVstPackage);
	void EmitVniPackageDescs();
	void EmitModule(const uLang::CModule & Module);

	uLang::TSRef<uLang::CSemanticProgram> SemProgram;
	const uLang::TSRef<uLang::IFileSystem> FileSystem;
	FDiagnosticsProxy Diagnostics;

	uLang::TMap<Verse::Vst::TNodeRef<Verse::Vst::Package>, uLang::TUPtr<FVniManifest>> PackageToManifest;
	uLang::TMap<uLang::CUTF8String, FVniManifest*> DirectoryToManifest;
	uLang::CUTF8String CompiledInBaseDirectory; // Compiled-in paths are made relative to this

	// Whether the BPVM is used to run Verse
 	bool bUseVerseBPVM = false;
};
