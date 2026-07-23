// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/SemanticAnalyzer/IRGeneratorPass.h"
#include "uLang/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "uLang/Toolchain/AvailableAttributeVstFilter.h"
#include "uLang/Toolchain/ModularFeatureManager.h"
#include "uLang/Toolchain/Toolchain.h"


namespace uLang
{
	class CProgramBuildManager;
	class CParserPass;
}

class AssistBaseTest
{
public:
	AssistBaseTest();
	virtual ~AssistBaseTest();

protected:
	
	uLang::CUTF8String GetBaseResourcePath() const;
	uLang::CUTF8String GetResourcePath(const uLang::CUTF8String& FolderName, const uLang::CUTF8String& ResourceName) const;
	
	uLang::TModularFeatureRegHandle<uLang::CParserPass> ParserPass;
	uLang::TModularFeatureRegHandle<uLang::CAvailableAttributeVstFilter> AvailableAttributeVstFilter;
	uLang::TModularFeatureRegHandle<uLang::CSemanticAnalyzerPass> SemanticAnalyzer;
	uLang::TModularFeatureRegHandle<uLang::CIrGeneratorPass> IrGenerator;
};

