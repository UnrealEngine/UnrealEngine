// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/SemanticAnalyzer/IRGeneratorPass.h"
#include "uLang/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "uLang/SourceProject/PackageRole.h"
#include "uLang/SourceProject/UploadedAtFNVersion.h"
#include "uLang/Toolchain/AvailableAttributeVstFilter.h"
#include "uLang/Toolchain/ModularFeatureManager.h"
#include "uLang/Toolchain/Toolchain.h"

#include <ostream>

namespace uLang
{
class CDiagnostics;
class CProgramBuildManager;
class CParserPass;

inline std::ostream& operator<<(std::ostream& OutputStream, const STextPosition& TextPosition)
{
	OutputStream << TextPosition._Row << ":" << TextPosition._Column;
	return OutputStream;
}

inline std::ostream& operator<<(std::ostream& OutputStream, const STextRange& Locus)
{
	OutputStream << "Locus(From " << Locus.GetBegin() << " , To " <<  Locus.GetEnd() << ")";
	return OutputStream;
}
inline std::ostream& operator<<(std::ostream& OutputStream, const SIdxRange& Range)
{
	OutputStream << "IdxRange(From " << Range._Begin << " , To " <<  Range._End << ")";
	return OutputStream;
}


}

namespace Verse
{
inline std::ostream& operator<<(std::ostream& OutputStream, const SLocus& Locus)
{
	OutputStream << "Locus(From " << Locus.GetBegin() << " , To " <<  Locus.GetEnd() << ")";
	return OutputStream;
}
}

class CVerseCompilerLowLevelBaseTest
{
public:
	CVerseCompilerLowLevelBaseTest() = default;
	virtual ~CVerseCompilerLowLevelBaseTest() = default;

protected:
	
	uLang::CUTF8String GetBaseResourcePath() const;
	uLang::CUTF8String GetResourcePath(const uLang::CUTF8String& FolderName, const uLang::CUTF8String& ResourceName) const;
};

class CAssistBaseTest : public CVerseCompilerLowLevelBaseTest
{
public:
	CAssistBaseTest();
	virtual ~CAssistBaseTest() override;

protected:
	
	uLang::TModularFeatureRegHandle<uLang::CParserPass> ParserPass;
	uLang::TModularFeatureRegHandle<uLang::CAvailableAttributeVstFilter> AvailableAttributeVstFilter;
	uLang::TModularFeatureRegHandle<uLang::CSemanticAnalyzerPass> SemanticAnalyzer;
	uLang::TModularFeatureRegHandle<uLang::CIrGeneratorPass> IrGenerator;
};

class CMatcherBaseTest : public CVerseCompilerLowLevelBaseTest
{
public:
	CMatcherBaseTest();
	virtual ~CMatcherBaseTest() override;

	/// One package for BuildPackagesHelper: its name, Verse path, role and snippets.
	struct STestPackage
	{
		uLang::CUTF8String Name;
		uLang::CUTF8String VersePath;
		uLang::EPackageRole Role = uLang::EPackageRole::Source;
		uLang::TArray<TPair<uLang::CUTF8String, uLang::CUTF8String>> Snippets;
	};

	uLang::TSPtr<uLang::CProgramBuildManager> CreateBuildManager();
	uLang::SBuildResults ParseSnippetMapHelper(const uLang::TArray<TPair<uLang::CUTF8String, uLang::CUTF8String>>& SnippetMapping, uLang::TSRef<uLang::CSemanticProgram>& OutProgram);
	uLang::SBuildResults ParseVerseOneFileHelper(const uLang::CUTF8String& VerseFilePath, uLang::TSRef<uLang::CSemanticProgram>& OutProgram);
	uLang::SBuildResults ParseVerseFilesHelper(const uLang::TArray<uLang::CUTF8String>& VerseFilePaths, uLang::TSRef<uLang::CSemanticProgram>& OutProgram);

	/// As ParseSnippetMapHelper, but building any number of packages with explicit roles, a chosen
	/// build UploadedAtFNVersion and a chosen CurrentFNVersion, optionally returning the build
	/// diagnostics (for tests that assert on build statistics rather than the program).
	uLang::SBuildResults BuildPackagesHelper(
		const uLang::TArray<STestPackage>& Packages,
		uLang::TSRef<uLang::CSemanticProgram>& OutProgram,
		uLang::TSPtr<uLang::CDiagnostics>* OutDiagnostics = nullptr,
		uint32_t UploadedAtFNVersion = VerseFN::UploadedAtFNVersion::Latest,
		uint32_t CurrentFNVersion = VerseFN::UploadedAtFNVersion::Latest);

protected:
	uLang::CUTF8String PackageVersePath;
	uLang::TSPtrArray<uLang::CProgramBuildManager> BuildManagers;
};


