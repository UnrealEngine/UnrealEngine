// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Common/Text/UTF8StringView.h"

/**
 * Sets the intent of the contents of the block writer
 */
enum ETarget
{
	VNI,
	UHT,
};

/**
 * Helper struct -- wraps a CUTF8StringBuilder, and provides functionality for 
 * easily writing lines and indention. Centralizes how the VNI authors indents
 * and newlines.
 */
struct FVniBlockWriter
{
	FVniBlockWriter() = delete;

	FVniBlockWriter(ETarget InTarget, int StartingIndent = 0)
		: WorkingIndent(StartingIndent)
		, Target(InTarget)
	{}

	FVniBlockWriter(const FVniBlockWriter& Source, int IndentBias = 0)
		: WorkingIndent(Source.WorkingIndent + IndentBias)
		, bInMacroScope(Source.bInMacroScope)
		, Target(Source.Target)
	{}

	enum EDelims
	{
		Indent, // Inserts the WorkingIndent level's worth of indentation into the stream
		EndLine, // Ends the current line. To indent the next line, you must stream an Indent command
		EndLineAndKeepIndent // Ends the current line and indents the next line immediately
	};

	FVniBlockWriter& operator<<(EDelims Delim)
	{
		switch(Delim)
		{
		case Indent:
			WriteIndent();
			break;
		case EndLine:
			WriteNewLine();
			break;
        case EndLineAndKeepIndent:
            WriteNewLine();
            WriteIndent();
            break;
		default:
			break;
		}
		return *this;
	}

	FVniBlockWriter& operator<<(const char* Str)
	{
		StrBuilder.Append(Str);
		return *this;
	}

	FVniBlockWriter& operator<<(const uLang::CUTF8StringView& Str)
	{
		StrBuilder.Append(Str);
		return *this;
	}

	FVniBlockWriter& operator<<(const char Char)
	{
		StrBuilder.Append(Char);
		return *this;
	}

	FVniBlockWriter& operator<<(const FVniBlockWriter& Rhs)
	{
		StrBuilder.Append(Rhs.StrBuilder.ToStringView());
		return *this;
	}

	FVniBlockWriter& operator<<(int32_t Integer)
	{
		StrBuilder.AppendFormat("%d", Integer);
		return *this;
	}

	FVniBlockWriter& WriteLine(const uLang::CUTF8StringView& Str)
	{
		FScopedLine ScopedLine = MakeScopedLine();
		StrBuilder.Append(Str);
		return *this;
	}

	FVniBlockWriter& WriteLine(const char Char)
	{
		FScopedLine ScopedLine = MakeScopedLine();
		StrBuilder.Append(Char);
		return *this;
	}

	template<typename... FormatterArgsType>
	FVniBlockWriter& WriteFormattedLine(const char* NullTerminatedFormat, FormatterArgsType&&... FormatterArgs)
	{
		FScopedLine ScopedLine = MakeScopedLine();
		return WriteFormat(NullTerminatedFormat, FormatterArgs...);
	}

	template<typename... FormatterArgsType>
	FVniBlockWriter& WriteFormat(const char* NullTerminatedFormat, FormatterArgsType&&... FormatterArgs)
	{
		StrBuilder.AppendFormat(NullTerminatedFormat, FormatterArgs...);
		return *this;
	}

	struct FScopedIndent
	{
		FScopedIndent(FVniBlockWriter& InOwner, bool bInEmitBraces, bool bInEmitSemicolon)
			: Writer(InOwner)
			, bEmitBraces(bInEmitBraces)
			, bEmitSemicolon(bInEmitSemicolon)
		{
            Writer.IncreaseIndentLevel(bInEmitBraces);
		}

		~FScopedIndent() 
		{ 
			Writer.DecreaseIndentLevel(bEmitBraces, bEmitSemicolon);
		}

		FVniBlockWriter& Writer;
		bool bEmitBraces;
		bool bEmitSemicolon;
	};

	FScopedIndent MakeScopedIndent(bool bEmitBraces = false, bool bEmitSemicolon = false)
	{
		return FScopedIndent(*this, bEmitBraces, bEmitSemicolon);
	}

	struct FScopedLine
	{
		FScopedLine(FVniBlockWriter& InOwner)
			: Writer(InOwner)
		{
			InOwner.WriteIndent();
		}
		~FScopedLine() 
		{ 
			Writer.WriteNewLine();
		}
		FVniBlockWriter& Writer;
	};
	// Force inline to prevent multiple instances
	FScopedLine MakeScopedLine()
	{
		return FScopedLine(*this);
	}

	struct FScopedMacro
	{
		FScopedMacro(FVniBlockWriter& InOwner)
			: Writer(InOwner)
		{ 
			InOwner.bInMacroScope = true;
            InOwner.IncreaseIndentLevel(false);
		}
		~FScopedMacro() 
		{
            Writer.DecreaseIndentLevel(false);			
			Writer.bInMacroScope = false;
			// We have to write a closing character, since the last line could have been written with a trailing '\'
			Writer.WriteLine(';');
		}
		FVniBlockWriter& Writer;
	};

	FScopedMacro MakeScopedMacro(const char* MacroDecl)
	{
		ULANG_ENSUREF(!bInMacroScope, "Already within a macro scope");
		bInMacroScope = true;

		WriteFormattedLine("#define %s", MacroDecl);

		return FScopedMacro(*this);
	}

	template<typename... FormatterArgsType>
	FScopedMacro MakeFormattedMacroScope(const char* NullTerminatedFormat, FormatterArgsType&&... FormatterArgs)
	{
		ULANG_ENSUREF(!bInMacroScope, "Already within a macro scope");
		bInMacroScope = true;

		operator<<("#define ");
		WriteFormattedLine(NullTerminatedFormat, FormatterArgs...);

		return FScopedMacro(*this);
	}

	void IncreaseIndentLevel(bool bEmitOpenBrace = false)
    {
        if (bEmitOpenBrace)
        {
			WriteIndent();
            StrBuilder.Append("{");
            WriteNewLine();
		}
		
        WorkingIndent++;
	}

	void DecreaseIndentLevel(bool bEmitCloseBrace, bool bEmitSemicolon = false)
    {
        WorkingIndent--;
        if (bEmitCloseBrace)
        {
            WriteIndent();
            StrBuilder.Append(bEmitSemicolon ? "};" : "}");
            WriteNewLine();
        }
    }

	void Reset(int Indent = 0)
	{
		StrBuilder.Reset();
		WorkingIndent = Indent;
		bInMacroScope = false;
	}

	bool IsEmpty() const
	{
		return StrBuilder.IsEmpty();
	}

	bool IsUHT() const
	{
		return Target == ETarget::UHT;
	}

	bool IsVNI() const
	{
		return Target == ETarget::VNI;
	}

	const uLang::CUTF8StringView& ToStringView() const
	{
		return StrBuilder.ToStringView();
	}

	const char* AsCString() const
	{
		return StrBuilder.AsCString();
	}

	int32_t ByteLen() const
	{
		return StrBuilder.ByteLen();
	}

	void Truncate(int32_t Len)
	{
		ULANG_ENSUREF(ByteLen() >= Len, "Can not truncate a builder while making it longer");
		StrBuilder.ReplaceRange(uLang::SIdxRange(Len, ByteLen()), "");
	}

	int WorkingIndent;
	bool bInMacroScope = false;

private:
	friend struct FScopedLine;

	void WriteIndent()
	{
		StrBuilder.EnsureAllocatedExtra(WorkingIndent);
		for (int i = 0; i < WorkingIndent; ++i)
		{
			StrBuilder.Append('\t');
		}
	}

	void WriteNewLine()
	{
		StrBuilder.EnsureAllocatedExtra(bInMacroScope ? 3 : 1);
		if (bInMacroScope)
		{
			StrBuilder.Append(R"( \)");
		}
		StrBuilder.Append('\n');
	}

protected:
	ETarget Target;
	uLang::CUTF8StringBuilder StrBuilder;
};
