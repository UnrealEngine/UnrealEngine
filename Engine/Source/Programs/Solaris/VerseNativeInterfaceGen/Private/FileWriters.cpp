// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FileWriters.h"
#include "VniManifest.h"

#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Semantics/Definition.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticScope.h"

uLang::CUTF8String GetDebugReferenceNameForIpp(const uLang::CUTF8String& IppFileName)
{
	uLang::CUTF8StringBuilder MangledCppName("__included__");
	for (int32_t Index = 0; Index < IppFileName.ByteLen(); ++Index)
	{
		uLang::UTF8Char Ch = IppFileName[Index];
		if (!uLang::CUnicode::IsAlphaASCII(Ch) && !uLang::CUnicode::IsDigitASCII(Ch))
		{
			Ch = '_';
		}
		MangledCppName.Append(Ch);
	}
	MangledCppName.Append("()");
	return MangledCppName.MoveToString();
}

//-------------------------------------------------------------------------------------------------
// FFileWriter
//-------------------------------------------------------------------------------------------------

// Purposely not indented, to take advantage of string (indention) formatting
uLang::CUTF8StringView FFileWriter::GeneratedFileHeader = R"(// Copyright Epic Games, Inc. All Rights Reserved.
/*==============================================================================
	Generated code exported by the Verse compiler.
	DO NOT modify this manually! Edit the corresponding .verse files instead!
==============================================================================*/)";

//-------------------------------------------------------------------------------------------------
FFileWriter::FFileWriter(ETarget InTarget, uLang::CUTF8String&& InHeaderName, uLang::CUTF8String&& InCppName)
	: HeaderName(uLang::Move(InHeaderName))
	, CppName(uLang::Move(InCppName))
	, HWriter(InTarget)
	, CppWriter(InTarget)
{
}

void FFileWriter::StartOutput()
{
	if (HasHeader())
	{
		HWriter.WriteLine(GeneratedFileHeader);
	}
	if (HasBody())
	{
		CppWriter.WriteLine(GeneratedFileHeader);
	}
}

void FFileWriter::EndOutput()
{
}

bool FFileWriter::SaveOutput(uLang::IFileSystem& FileSystem, FDiagnosticsProxy& Diagnostics, FVniManifest& PackageManifest)
{
	EndOutput();

	if (CommittedBlocks != 0)
	{
		if (HasHeader())
		{
			PackageManifest.SaveOutput(FileSystem, Diagnostics, HWriter.ToStringView(), HeaderName);
		}

		if (HasBody())
		{
			PackageManifest.SaveOutput(FileSystem, Diagnostics, CppWriter.ToStringView(), CppName);
		}
		return true;
	}
	return false;
}

//-------------------------------------------------------------------------------------------------
// FVniFileWriter
//-------------------------------------------------------------------------------------------------

FVniFileWriter::FVniFileWriter(uLang::CUTF8String&& InHeaderName, uLang::CUTF8String&& InCppName) 
	: FFileWriter(ETarget::VNI, uLang::Move(InHeaderName), uLang::Move(InCppName))
{
	StartOutput();
}

//-------------------------------------------------------------------------------------------------
void FVniFileWriter::StartOutput()
{
	// Purposely not indented, to take advantage of string (indention) formatting
	const char* const SolInteropGuard = R"(#if !defined(WITH_VERSE_NATIVE)
	static_assert(false, "This generated interop file expects to be compiled within a module which depends on the VerseNative module.");
#	define WITH_VERSE_NATIVE 0
#elif WITH_VERSE_NATIVE
#	include "VerseInteropUtils.h"
#endif
)";

	FFileWriter::StartOutput();
	if (HasHeader())
	{
		// 
		// .h file header

		HWriter.WriteLine("#pragma once");
		HWriter << SolInteropGuard << FVniBlockWriter::EndLine;

		if (HasBody())
		{
			// 
			// .cpp file header

			CppWriter.WriteFormattedLine(R"(#include "%s")", HeaderName.AsCString());

			// Dummy symbol to detect an oversight where this file was not included anywhere
			CppWriter.WriteLine("#if !UE_BUILD_SHIPPING");
			CppWriter.WriteFormattedLine("bool %s { return true; }", *GetDebugReferenceNameForIpp(CppName));
			CppWriter.WriteLine("#endif // !UE_BUILD_SHIPPING");
		}
	}
	else if (HasBody())
	{
		// 
		// .cpp file header

		// Write header code to cpp file if no header exists
		CppWriter << SolInteropGuard << FVniBlockWriter::EndLine;
	}

	if (HasBody())
	{
		// 
		// .cpp file header

		CppWriter.WriteLine("#if WITH_VERSE_NATIVE");
	}
}

//-------------------------------------------------------------------------------------------------
void FVniFileWriter::EndOutput()
{
	if (HasBody())
	{
		CppWriter.WriteLine("#endif // if WITH_VERSE_NATIVE");
	}
	FFileWriter::EndOutput();
}

//-------------------------------------------------------------------------------------------------
FVniFileWriter FVniFileWriter::MakeForDefinition(
	const uLang::CDefinition& Definition,
	const uLang::CUTF8String& DefinitionName)
{
	using namespace uLang;

	CUTF8String ScopePath = Definition._EnclosingScope.GetScopePath('.', CScope::EPathMode::PackageRelativeWithRoot);
	CUTF8String HeaderName("%s.%s.gen.h", *ScopePath, *DefinitionName);
	CUTF8String CppName("%s.%s.gen.ipp", *ScopePath, *DefinitionName);
	return FVniFileWriter(uLang::Move(HeaderName), uLang::Move(CppName));
}

//-------------------------------------------------------------------------------------------------
FVniFileWriter FVniFileWriter::MakeForPackage(
	const uLang::CUTF8String& CppModuleName)
{
	using namespace uLang;

	// Create manifest record
	CUTF8String CppName = CUTF8String("%s.package.gen.cpp", *CppModuleName);
	return FVniFileWriter(CUTF8String(), uLang::Move(CppName));
}

//-------------------------------------------------------------------------------------------------
FVniFileWriter FVniFileWriter::MakeForModule(
	const uLang::CModulePart& Part)
{
	using namespace uLang;

	uLang::CUTF8StringBuilder Result;
	if (const uLang::CAstPackage* Package = Part.GetPackage())
	{
		Result.Append(uLang::FilePathUtils::GetFileName(Package->_Name));
	}

	const uLang::CUTF8String ScopePath = Part.GetScopePath('.', uLang::CScope::EPathMode::PackageRelative);
	if (ScopePath.IsEmpty() == false)
	{
		if (Result.IsEmpty() == false)
		{
			Result.Append(".");
		}

		Result.Append(ScopePath);
	}
	
	CUTF8String CppModuleAndPathName = Result.MoveToString();
	CUTF8String HeaderName("%s.gen.h", *CppModuleAndPathName);
	CUTF8String CppName("%s.gen.ipp", *CppModuleAndPathName);
	return FVniFileWriter(uLang::Move(HeaderName), uLang::Move(CppName));
}


//-------------------------------------------------------------------------------------------------
// FUhtFileWriter
//-------------------------------------------------------------------------------------------------

FUhtFileWriter::FUhtFileWriter(uLang::CUTF8String&& InHeaderName) 
	: FFileWriter(ETarget::UHT, uLang::Move(InHeaderName), uLang::CUTF8String())
{
	StartOutput();
}

//-------------------------------------------------------------------------------------------------
void FUhtFileWriter::StartOutput()
{
	FFileWriter::StartOutput();
	HWriter.WriteLine("#error \"Sample UHT generated headers are not intended to be included\"");
	HWriter.WriteLine("");
}
