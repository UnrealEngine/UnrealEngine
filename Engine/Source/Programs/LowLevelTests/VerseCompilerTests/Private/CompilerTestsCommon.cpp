// Copyright Epic Games, Inc. All Rights Reserved.


#include "CompilerTestsCommon.h"

#include "CoreMinimal.h"
#include "CoreGlobals.h"
#include "Misc/OutputDeviceRedirector.h"
#include "HAL/PlatformMisc.h"

#include "TestCommon/Initialization.h"
#include "Logging/LogScopedVerbosityOverride.h"

#include <catch2/catch_tag_alias_autoregistrar.hpp>
#include <catch2/catch_test_macros.hpp>

#include "uLang/Common/Common.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/HostServices/CoreHelpers.h"
#include "uLang/HostServices/ProcessUtils.h"
#include "uLang/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "uLang/SourceProject/SourceDataProject.h"
#include "uLang/Parser/ParserPass.h"
#include "uLang/SemanticAnalyzer/SemanticAnalyzer.h"
#include "uLang/Toolchain/ProgramBuildManager.h"



AssistBaseTest::AssistBaseTest()
{
}

AssistBaseTest::~AssistBaseTest()
{
}

uLang::CUTF8String AssistBaseTest::GetBaseResourcePath() const
{
	uLang::CUTF8String CurrentModuleFilename;
	const bool bStat = uLang::GetCurrentExecutablePath(CurrentModuleFilename);
	uLang::CUTF8String BaseResourceDirectory = uLang::FilePathUtils::GetDirectory(CurrentModuleFilename);
	BaseResourceDirectory = uLang::FilePathUtils::NormalizePath(BaseResourceDirectory);
	return uLang::FilePathUtils::CombinePaths(BaseResourceDirectory, "Resources");
}

uLang::CUTF8String AssistBaseTest::GetResourcePath(const uLang::CUTF8String& FolderName, const uLang::CUTF8String& ResourceName) const
{
	const uLang::CUTF8String PlaceholdersVerseScriptPath = uLang::FilePathUtils::CombinePaths(GetBaseResourcePath(), FolderName);
	return uLang::FilePathUtils::CombinePaths(PlaceholdersVerseScriptPath, ResourceName);
}

