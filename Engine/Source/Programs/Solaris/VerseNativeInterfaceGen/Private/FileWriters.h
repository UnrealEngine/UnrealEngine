// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "VniBlockWriter.h"
#include "VniFileWriterInterface.h"

#include "uLang/Common/Text/UTF8String.h"

namespace uLang
{
class CDefinition;
class CModulePart;
class IFileSystem;
}

struct FDiagnosticsProxy;
struct FVniManifest;

// Helper method needed by both the file writer and the package file generation
uLang::CUTF8String GetDebugReferenceNameForIpp(const uLang::CUTF8String& IppFileName);

//-------------------------------------------------------------------------------------------------
// FFileWriter
//-------------------------------------------------------------------------------------------------

class FFileWriter : public IFileWriter
{
	friend struct FFileWriterRollback;

public:
	FFileWriter(ETarget InTarget, uLang::CUTF8String&& InHeaderName, uLang::CUTF8String&& InCppName);
	virtual ~FFileWriter() = default;

	//~ Begin IFileWriter interface
	virtual void CommitOutput() override { ++CommittedBlocks; }
	virtual bool HasHeader() const override { return HeaderName.IsFilled(); }
	virtual bool HasBody() const override { return CppName.IsFilled(); }
	virtual FVniBlockWriter& GetCurrentHWriter() override { return HWriter; }
	virtual FVniBlockWriter& GetCurrentCppWriter() override { return CppWriter; }
	//~ End IFileWriter interface

	bool SaveOutput(uLang::IFileSystem& FileSystem, FDiagnosticsProxy& Diagnostics, FVniManifest& PackageManifest);

protected:
	void StartOutput();
	virtual void EndOutput();

	const uLang::CUTF8String HeaderName;
	const uLang::CUTF8String CppName;

	FVniBlockWriter HWriter;
	FVniBlockWriter CppWriter;

	int CommittedBlocks = 0;

	static uLang::CUTF8StringView GeneratedFileHeader;
};

//-------------------------------------------------------------------------------------------------
// FVniFileWriter
//-------------------------------------------------------------------------------------------------

class FVniFileWriter : public FFileWriter
{
public:
	FVniFileWriter(uLang::CUTF8String&& InHeaderName, uLang::CUTF8String&& InCppName);
	virtual ~FVniFileWriter() = default;

	void StartOutput();
	virtual void EndOutput() override;

	static FVniFileWriter MakeForDefinition(
		const uLang::CDefinition& Definition,
		const uLang::CUTF8String& DefinitionName);

	static FVniFileWriter MakeForPackage(
		const uLang::CUTF8String& CppModuleName);

	static FVniFileWriter MakeForModule(
		const uLang::CModulePart& Part);
};

//-------------------------------------------------------------------------------------------------
// FUhtFileWriter
//-------------------------------------------------------------------------------------------------

class FUhtFileWriter : public FFileWriter
{
public:
	FUhtFileWriter(uLang::CUTF8String&& InHeaderName);
	virtual ~FUhtFileWriter() = default;

	void StartOutput();
};

//-------------------------------------------------------------------------------------------------
// FUhtFileWriter
//
// Helper structure that will automatically remove any generated output if it wasn't committed.
//-------------------------------------------------------------------------------------------------

struct FFileWriterRollback
{
	FFileWriterRollback(FFileWriter& InWriter)
		: Writer(InWriter)
		, CommittedBlocks(InWriter.CommittedBlocks)
		, HWriterLength(InWriter.HWriter.ByteLen())
		, CppWriterLength(InWriter.CppWriter.ByteLen())
	{}

	~FFileWriterRollback()
	{
		if (CommittedBlocks == Writer.CommittedBlocks)
		{
			Writer.HWriter.Truncate(HWriterLength);
			Writer.CppWriter.Truncate(CppWriterLength);
		}
	}

	FFileWriter& Writer;
	int CommittedBlocks;
	int HWriterLength;
	int CppWriterLength;
};

