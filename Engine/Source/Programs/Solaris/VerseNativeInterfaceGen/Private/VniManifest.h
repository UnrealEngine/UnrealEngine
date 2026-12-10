// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "FileWriters.h"
#include "DiagnosticsProxy.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Containers/UniquePointer.h"
#include "uLang/Syntax/VstNode.h"

namespace uLang
{
class CDataDefinition;
class CDefinition;
class CFunction;
class CSnippet;
class IFileSystem;
} // uLang

/**
 * Responsible for tracking all generated files and other important data for a package.
 */
struct FVniManifest
{
	explicit FVniManifest(const Verse::Vst::TNodeRef<Verse::Vst::Package>& InVstPackage);

	/**
	 * Save the output to the destination directory
	 */
	bool SaveOutput(uLang::IFileSystem& FileSystem, FDiagnosticsProxy& Diagnostics, const uLang::CUTF8StringView& Contents, const uLang::CUTF8String& RelativeFilePath);
	
	/**
	 * Finalize any output and clear destination directory of extra files
	 */
	void FinalizeOutput(uLang::IFileSystem& FileSystem, FDiagnosticsProxy& Diagnostics);

	/**
	 * Return the directory path of the package
	 */
	uLang::CUTF8StringView GetDirectoryPath() const { return VstPackage->GetVniDestDir().GetValue(); }

	/**
	 * Given a definition, return the file writer for the UHT sample code
	 */
	FUhtFileWriter& GetUHTWriter(const uLang::CDefinition& Definition);
	FUhtFileWriter& GetUHTWriter(const uLang::TArray<uLang::CFunction*>& Functions, const uLang::TArray<uLang::CDataDefinition*>& Data);

	/**
	 * Return a collection of all output files
	 */
	const uLang::TArray<uLang::CUTF8String>& GetOutputs() const
	{
		return Outputs;
	}


	Verse::Vst::TNodeRef<Verse::Vst::Package> VstPackage;
	uLang::CUTF8String APIMacro;

private:

	FUhtFileWriter& GetUHTWriter(const uLang::CSnippet& Snippet);

	/**
	 * Delete any unexpected files in the output directory.  This removes any stale files for
	 * renamed types or eliminated types.
	 *
	 * @return The number of files deleted.
	 */
	void DeleteOutdatedGenratedFiles(uLang::IFileSystem& FileSystem);

	uLang::TArray<uLang::CUTF8String> Outputs;
	uLang::TMap<const uLang::CSnippet*, FUhtFileWriter*> SnippetToManifest;
	uLang::TMap<uLang::CUTF8String, uLang::TUPtr<FUhtFileWriter>> NameToManifests;
	uLang::TMap<uLang::CUTF8String, uLang::CUTF8String> InsensitiveToSensitiveNames;
};
