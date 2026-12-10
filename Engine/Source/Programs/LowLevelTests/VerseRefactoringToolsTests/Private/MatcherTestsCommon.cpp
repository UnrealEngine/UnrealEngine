// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "MatcherTestsCommon.h"

#include "CoreMinimal.h"
#include "CoreGlobals.h"
#include "Misc/OutputDeviceRedirector.h"
#include "HAL/PlatformMisc.h"

#include "Logging/LogScopedVerbosityOverride.h"

#include <catch2/catch_test_macros.hpp>

#include "Misc/FileHelper.h"
#include "Runtime/Solaris/uLangUE/Public/ULangUEUtils.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/HostServices/ProcessUtils.h"
#include "uLang/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "uLang/SourceProject/SourceDataProject.h"
#include "uLang/Parser/ParserPass.h"
#include "uLang/Toolchain/ProgramBuildManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseMatcher, Log, All);

uLang::CUTF8String CVerseRefactoringToolsBaseTest::GetBaseResourcePath() const
{
	uLang::CUTF8String CurrentModuleFilename;
	if (uLang::GetCurrentExecutablePath(CurrentModuleFilename))
	{
		uLang::CUTF8String BaseResourceDirectory = uLang::FilePathUtils::GetDirectory(CurrentModuleFilename);
		BaseResourceDirectory = uLang::FilePathUtils::NormalizePath(BaseResourceDirectory);
		return uLang::FilePathUtils::CombinePaths(BaseResourceDirectory, "Resources");
	}
	return "";
}

uLang::CUTF8String CVerseRefactoringToolsBaseTest::GetResourcePath(const uLang::CUTF8String& FolderName, const uLang::CUTF8String& ResourceName) const
{
	const uLang::CUTF8String PlaceholdersVerseScriptPath = uLang::FilePathUtils::CombinePaths(GetBaseResourcePath(), FolderName);
	return uLang::FilePathUtils::CombinePaths(PlaceholdersVerseScriptPath, ResourceName);
}


namespace Private
{
	uLang::EErrorAction HandleAssert(uLang::EAssertSeverity Severity, const char* ExprText, const char* FileText, int32_t Line, const char* Format, ...)
	{
		va_list Args;
		va_start(Args, Format);
		uLang::CUTF8String Message(Format, Args);
		va_end(Args);

		UE_LOGF(LogVerseMatcher, Error, "%s", Message.AsCString());

		return (Severity == uLang::EAssertSeverity::Fatal || FPlatformMisc::IsDebuggerPresent())
			? uLang::EErrorAction::Break
			: uLang::EErrorAction::Continue;
	}

	void LogMessage(uLang::ELogVerbosity Verbosity, const char* Format, ...)
	{
		va_list Args;
		va_start(Args, Format);
		uLang::CUTF8String Message(Format, Args);
		va_end(Args);

		ELogVerbosity::Type UEVerbosity;
		switch (Verbosity)
		{
		case uLang::ELogVerbosity::Error:   UEVerbosity = ELogVerbosity::Error;   break;
		case uLang::ELogVerbosity::Warning: UEVerbosity = ELogVerbosity::Warning; break;
		case uLang::ELogVerbosity::Log:     UEVerbosity = ELogVerbosity::Log;     break;
		case uLang::ELogVerbosity::Verbose: UEVerbosity = ELogVerbosity::Verbose; break;
		case uLang::ELogVerbosity::Display:
		default:                            UEVerbosity = ELogVerbosity::Display; break;
		}

		FString MessageW(*Message);
		GLog->Serialize(*MessageW, UEVerbosity, LogVerseMatcher.GetCategoryName());
	}
}


CMatcherBaseTest::CMatcherBaseTest()
{
	PackageVersePath = "/UnrealEngine.com/TestCode";
	uLang::SSystemParams SystemParams = { ULANG_API_VERSION, &malloc, &realloc, &free, &Private::HandleAssert, &Private::LogMessage };
	uLang::EResult InitResult = uLang::Initialize(SystemParams);
	REQUIRE(InitResult == uLang::EResult::OK);
}

CMatcherBaseTest::~CMatcherBaseTest()
{
	BuildManagers.Empty();
	uLang::DeInitialize();
}

uLang::TSPtr<uLang::CProgramBuildManager> CMatcherBaseTest::CreateBuildManager()
{
	uLang::SBuildManagerParams BuildManagerParams = {
		._ToolchainOverrides
		{
			.Parser = uLang::TSPtr<uLang::IParserPass>(uLang::TSPtr<uLang::CParserPass>::New()),
			.SemanticAnalyzer = uLang::TSPtr<uLang::ISemanticAnalyzerPass>(uLang::TSPtr<uLang::CSemanticAnalyzerPass>::New())
		}
	};


	auto NewBuildManager = uLang::TSPtr<uLang::CProgramBuildManager>::New(BuildManagerParams);
	BuildManagers.Add(NewBuildManager);
	return NewBuildManager;
}

uLang::SBuildResults CMatcherBaseTest::ParseSnippetMapHelper(const uLang::TArray<TPair<uLang::CUTF8String, uLang::CUTF8String>>& SnippetMapping,
	uLang::TSRef<uLang::CSemanticProgram>& OutProgram)
{
	return BuildPackagesHelper({{"TempPackage", PackageVersePath, uLang::EPackageRole::Source, SnippetMapping}}, OutProgram);
}

uLang::SBuildResults CMatcherBaseTest::BuildPackagesHelper(const uLang::TArray<STestPackage>& Packages,
	uLang::TSRef<uLang::CSemanticProgram>& OutProgram,
	uLang::TSPtr<uLang::CDiagnostics>* OutDiagnostics,
	uint32_t UploadedAtFNVersion)
{
	auto BuildManager = CreateBuildManager();
	uLang::TSRef<uLang::CDiagnostics> Diagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
	uLang::SBuildParams BuildParams;
	BuildParams._bSemanticAnalysisOnly = true;
	BuildParams._UploadedAtFNVersion = UploadedAtFNVersion;

	for (const STestPackage& TestPackage : Packages)
	{
		const uLang::CSourceProject::SPackage& Package = BuildManager->FindOrAddSourcePackage(TestPackage.Name, TestPackage.VersePath);
		Package._Package->SetVerseScope(uLang::EVerseScope::InternalUser);
		Package._Package->SetRole(TestPackage.Role);

		for (auto& [SnippetName, SnippetText] : TestPackage.Snippets)
		{
			uLang::TSRef<uLang::ISourceSnippet> Snippet = uLang::TSRef<uLang::CSourceDataSnippet>::New(uLang::CUTF8String{SnippetName}, uLang::CUTF8String{SnippetText});
			BuildManager->GetSourceProject()->AddSnippet(Snippet, TestPackage.Name, TestPackage.VersePath);
		}
	}

	uLang::SBuildResults Res = BuildManager->Build(BuildParams, Diagnostics);
	if (!Res.HasFailure())
	{
		OutProgram = BuildManager->GetProgramContext()._Program;
	}
	else
	{
		for (auto G : Diagnostics->GetGlitches())
		{
			UE_LOGF(LogVerseMatcher, Error, "%hs", G->AsFormattedString().AsCString());
		}
	}
	if (OutDiagnostics != nullptr)
	{
		*OutDiagnostics = Diagnostics;
	}
	return Res;
}

uLang::SBuildResults CMatcherBaseTest::ParseVerseOneFileHelper(const uLang::CUTF8String& VerseFilePath, uLang::TSRef<uLang::CSemanticProgram>& OutProgram)
{
	return ParseVerseFilesHelper({VerseFilePath}, OutProgram);
}

uLang::SBuildResults CMatcherBaseTest::ParseVerseFilesHelper(const uLang::TArray<uLang::CUTF8String>& VerseFilePaths,
	uLang::TSRef<uLang::CSemanticProgram>& OutProgram)
{
	uLang::TArray<TPair<uLang::CUTF8String, uLang::CUTF8String>> SnippetMapping;
	for (auto SnippetFileName : VerseFilePaths)
	{
		FString FilePath = FULangConversionUtils::ULangStrToFString(SnippetFileName);
		FString FileContent;
		if (!FFileHelper::LoadFileToString(FileContent, *FilePath))
		{
			// Failure: File could not be read
			UE_LOGF(LogTemp, Error, "Failed to read file at: %ls", *FilePath);
			return {._IOErrorsFound = true};
		}
		SnippetMapping.Emplace(SnippetFileName, FULangConversionUtils::FStringToULangStr(FileContent));
	}

	return ParseSnippetMapHelper(SnippetMapping, OutProgram);
}
