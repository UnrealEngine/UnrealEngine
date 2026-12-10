// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LineEditor.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

#include <cstdio>

namespace UE::LineEditor
{
	// ---------------- shared utilities ----------------

	static void WriteStdout(const FString& Str)
	{
		FTCHARToUTF8 Utf8(*Str);
		std::fwrite(Utf8.Get(), 1, (size_t)Utf8.Length(), stdout);
		std::fflush(stdout);
	}

	// direct fgetc-loop reading method - used when piping stdin, or what on a platform doesn't
	// support RawMode input (for cursor control, tab completion, etc).
	// stdin is UTF-8 (mirroring WriteStdout); buffer raw bytes and decode the line via FUTF8ToTCHAR.
	bool ReadLine(FString& OutLine)
	{
		OutLine.Reset();
		TArray<uint8> Utf8Bytes;
		bool bAnyByte = false;
		while (true)
		{
			int Ch = std::fgetc(stdin);
			if (Ch == EOF)
			{
				if (!bAnyByte)
				{
					return false;
				}
				break;
			}
			bAnyByte = true;
			if (Ch == '\n')
			{
				break;
			}
			if (Ch == '\r')
			{
				continue;
			}
			Utf8Bytes.Add((uint8)Ch);
		}
		if (Utf8Bytes.Num() > 0)
		{
			FUTF8ToTCHAR Converter(reinterpret_cast<const ANSICHAR*>(Utf8Bytes.GetData()), Utf8Bytes.Num());
			OutLine.AppendChars(Converter.Get(), Converter.Length());
		}
		return true;
	}

	// finds the longest string shared by all items, for tab completion to complets
	// as much as it can before printing possible completions
	static FString LongestCommonPrefix(const TArray<FString>& Items)
	{
		if (Items.Num() == 0) return FString();
		FString Prefix = Items[0];
		for (int32 i = 1; i < Items.Num(); ++i)
		{
			const FString& S = Items[i];
			int32 N = FMath::Min(Prefix.Len(), S.Len());
			int32 K = 0;
			while (K < N && FChar::ToLower(Prefix[K]) == FChar::ToLower(S[K])) ++K;
			Prefix = Prefix.Left(K);
			if (Prefix.IsEmpty()) break;
		}
		return Prefix;
	}

	// ---------------- FHistory ----------------

	void FHistory::Append(const FString& Line)
	{
		if (Line.IsEmpty()) return;
		if (Entries.Num() > 0 && Entries.Last() == Line) return;
		Entries.Add(Line);
		if (Entries.Num() > MaxEntries)
		{
			Entries.RemoveAt(0, Entries.Num() - MaxEntries);
		}
	}

	void FHistory::Load(const FString& IniPath)
	{
		Entries.Empty();
		FConfigFile Cfg;
		Cfg.Read(IniPath);
		Cfg.GetArray(TEXT("History"), TEXT("Entry"), Entries);
		if (Entries.Num() > MaxEntries)
		{
			Entries.RemoveAt(0, Entries.Num() - MaxEntries);
		}
	}

	void FHistory::Save(const FString& IniPath) const
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(IniPath), /*Tree*/ true);
		FConfigFile Cfg;
		Cfg.Read(IniPath);  // preserve any unrelated content the user added by hand
		Cfg.SetArray(TEXT("History"), TEXT("Entry"), Entries);
		Cfg.Dirty = true;
		Cfg.Write(IniPath);
	}
}

#if PLATFORM_WINDOWS
// must be outside of the namespace
#include "Windows/AllowWindowsPlatformTypes.h"

namespace UE::LineEditor
{
	bool IsInteractiveConsole()
	{
		HANDLE H = ::GetStdHandle(STD_INPUT_HANDLE);
		DWORD Mode = 0;
		return H != INVALID_HANDLE_VALUE && ::GetConsoleMode(H, &Mode) != 0;
	}

	FRawModeScope::FRawModeScope()
	{
		HANDLE InputHandle = ::GetStdHandle(STD_INPUT_HANDLE);
		HANDLE OutputHandle = ::GetStdHandle(STD_OUTPUT_HANDLE);
		InHandle = (void*)InputHandle;
		OutHandle = (void*)OutputHandle;

		DWORD InMode = 0;
		if (InputHandle != INVALID_HANDLE_VALUE && ::GetConsoleMode(InputHandle, &InMode))
		{
			bConsole = true;
			OriginalInMode = (uint32)InMode;
			
			// disable line/echo on stdin so Tab, Backspace, arrow keys arrive as raw events. ENABLE_PROCESSED_INPUT 
			// stays on, which means Ctrl-C will still terminate the process
			DWORD NewInMode = InMode & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
			::SetConsoleMode(InputHandle, NewInMode);

			// enable VT processing on stdout so the ANSI escape codes used (cursor movement, erase-to-EOL) actually take effect
			constexpr DWORD VtOutputFlag = 0x0004;  // ENABLE_VIRTUAL_TERMINAL_PROCESSING
			DWORD OutMode = 0;
			if (OutputHandle != INVALID_HANDLE_VALUE && ::GetConsoleMode(OutputHandle, &OutMode))
			{
				OriginalOutMode = (uint32)OutMode;
				if (::SetConsoleMode(OutputHandle, OutMode | VtOutputFlag))
				{
					bOutModeChanged = true;
				}
			}
		}
	}

	FRawModeScope::~FRawModeScope()
	{
		if (bConsole)
		{
			::SetConsoleMode((HANDLE)InHandle, (DWORD)OriginalInMode);
		}
		if (bOutModeChanged)
		{
			::SetConsoleMode((HANDLE)OutHandle, (DWORD)OriginalOutMode);
		}
	}

	// Raw Windows VT cursor/erase support:
	//   ESC [ N D  -> move cursor left N cols  (wraps to prev row)
	//   ESC [ N C  -> move cursor right N cols (wraps to next row)
	//   ESC [ K    -> erase from cursor to end of line
	// NOTE: per-cell left/right wraps correctly on modern conhost, but erase-to-EOL only clears
	// the current row. For buffers that fit in one row (the common case) everything works, may be ugly
	// for multi-line.
	static void MoveCursorLeft(int32 N)
	{
		if (N <= 0)
		{
			return;
		}

		if (N == 1)
		{
			WriteStdout(TEXT("\b"));
		}
		else
		{
			WriteStdout(FString::Printf(TEXT("\033[%dD"), N));
		}
	}

	static void MoveCursorRight(int32 N)
	{
		if (N <= 0)
		{
			return;
		}

		WriteStdout(FString::Printf(TEXT("\033[%dC"), N));
	}

	static void EraseToEol()
	{
		WriteStdout(TEXT("\033[K"));
	}

	void FLineEditor::InsertAtCursor(const FString& Text)
	{
		const FString Tail = Buffer.Mid(Cursor);
		Buffer = Buffer.Left(Cursor) + Text + Tail;
		WriteStdout(Text + Tail);
		MoveCursorLeft(Tail.Len());
		Cursor += Text.Len();
	}

	void FLineEditor::Backspace()
	{
		if (Cursor == 0)
		{
			return;
		}

		const FString Tail = Buffer.Mid(Cursor);
		Buffer = Buffer.Left(Cursor - 1) + Tail;
		WriteStdout(TEXT("\b"));
		EraseToEol();
		WriteStdout(Tail);
		MoveCursorLeft(Tail.Len());
		--Cursor;
	}

	void FLineEditor::DeleteAtCursor()
	{
		if (Cursor >= Buffer.Len())
		{
			return;
		}

		const FString Tail = Buffer.Mid(Cursor + 1);
		Buffer = Buffer.Left(Cursor) + Tail;
		EraseToEol();
		WriteStdout(Tail);
		MoveCursorLeft(Tail.Len());
	}

	// Replace [Start, Start+Len) with Replacement. Caller guarantees
	// Cursor == Start + Len on entry (true for all Tab-completion flows
	// which operate on the token whose end is the cursor).
	void FLineEditor::ReplaceRange(int32 Start, int32 Len, const FString& Replacement)
	{
		MoveCursorLeft(Cursor - Start);
		const FString Tail = Buffer.Mid(Start + Len);
		Buffer = Buffer.Left(Start) + Replacement + Tail;
		EraseToEol();
		WriteStdout(Replacement + Tail);
		MoveCursorLeft(Tail.Len());
		Cursor = Start + Replacement.Len();
	}

	void FLineEditor::ReplaceBuffer(const FString& NewContent)
	{
		MoveCursorLeft(Cursor);
		EraseToEol();
		WriteStdout(NewContent);
		Buffer = NewContent;
		Cursor = NewContent.Len();
	}

	EProcessInputResult FLineEditor::ProcessPendingInput(void* InputHandle, int32 MaxRecords, const FString& Prompt, const FHistory& History, FCompletionCallback CompleteFn)
	{
		HANDLE Input = static_cast<HANDLE>(InputHandle);
		if (Input == INVALID_HANDLE_VALUE || Input == nullptr)
		{
			return EProcessInputResult::InputClosed;
		}

		// Read one record at a time so input after Enter remains queued for the next command.
		for (int32 RecordIndex = 0; RecordIndex < MaxRecords; ++RecordIndex)
		{
			DWORD PendingRecords = 0;
			if (::GetNumberOfConsoleInputEvents(Input, &PendingRecords) == 0)
			{
				return EProcessInputResult::InputClosed;
			}

			if (PendingRecords == 0)
			{
				break;
			}

			INPUT_RECORD Record;
			DWORD ReadCount = 0;
			if (::ReadConsoleInputW(Input, &Record, 1, &ReadCount) == 0 || ReadCount != 1)
			{
				return EProcessInputResult::InputClosed;
			}

			if (Record.EventType == KEY_EVENT && Record.Event.KeyEvent.bKeyDown)
			{
				if (HandleKey(Record.Event.KeyEvent.wVirtualKeyCode, Record.Event.KeyEvent.uChar.UnicodeChar, Prompt, History, CompleteFn))
				{
					return EProcessInputResult::LineComplete;
				}
			}
		}

		return EProcessInputResult::Pending;
	}

	bool FLineEditor::HandleKey(uint32 VK, TCHAR Ch, const FString& Prompt, const FHistory& History, FCompletionCallback CompleteFn)
	{
		if (VK == VK_RETURN)
		{
			WriteStdout(TEXT("\n"));
			return true;
		}

		if (VK == VK_BACK)   { Backspace(); return false; }
		if (VK == VK_DELETE) { DeleteAtCursor(); return false; }
		if (VK == VK_LEFT)   { if (Cursor > 0) { MoveCursorLeft(1); --Cursor; } return false; }
		if (VK == VK_RIGHT)  { if (Cursor < Buffer.Len()) { MoveCursorRight(1); ++Cursor; } return false; }
		if (VK == VK_HOME)   { MoveCursorLeft(Cursor); Cursor = 0; return false; }
		if (VK == VK_END)    { MoveCursorRight(Buffer.Len() - Cursor); Cursor = Buffer.Len(); return false; }

		if (VK == VK_UP)
		{
			if (HistoryCursor > 0)
			{
				if (HistoryCursor == History.Num())
				{
					DraftSnapshot = Buffer;
				}

				--HistoryCursor;
				ReplaceBuffer(History.Get(HistoryCursor));
			}

			return false;
		}

		if (VK == VK_DOWN)
		{
			if (HistoryCursor < History.Num())
			{
				++HistoryCursor;
				ReplaceBuffer(HistoryCursor == History.Num()
					? DraftSnapshot
					: History.Get(HistoryCursor));
			}

			return false;
		}

		if (VK == VK_TAB)
		{
			int32 TokenStart = Cursor;
			while (TokenStart > 0 && !FChar::IsWhitespace(Buffer[TokenStart - 1]))
			{
				--TokenStart;
			}

			const int32 PrefixLen = Cursor - TokenStart;

			TArray<FString> Candidates = CompleteFn(Buffer.Left(Cursor));
			if (Candidates.Num() == 0)
			{
				return false;
			}

			// checking for first token are all chars before TokenStart whitespace?
			// Used below to append a trailing space on a single-candidate
			// command completion so the user can type args immediately.
			bool bIsFirstToken = true;
			for (int32 j = 0; j < TokenStart; ++j)
			{
				if (!FChar::IsWhitespace(Buffer[j]))
				{
					bIsFirstToken = false;
					break;
				}
			}

			if (Candidates.Num() == 1)
			{
				FString Replacement = Candidates[0];
				if (bIsFirstToken && !Replacement.EndsWith(TEXT("/")))
				{
					Replacement += TEXT(' ');
				}

				ReplaceRange(TokenStart, PrefixLen, Replacement);
			}
			else
			{
				const FString Common = LongestCommonPrefix(Candidates);
				const FString Prefix = Buffer.Mid(TokenStart, PrefixLen);
				if (Common.Len() > Prefix.Len())
				{
					ReplaceRange(TokenStart, PrefixLen, Common);
				}
				else
				{
					MoveCursorRight(Buffer.Len() - Cursor);
					WriteStdout(TEXT("\n"));
					for (const FString& C : Candidates)
					{
						WriteStdout(C + TEXT("\n"));
					}

					WriteStdout(TEXT("\n"));
					WriteStdout(Prompt + Buffer);
					Cursor = Buffer.Len();
				}
			}

			return false;
		}

		if (Ch >= 0x20)
		{
			FString S; S.AppendChar((TCHAR)Ch);
			InsertAtCursor(S);
		}

		return false;
	}
}

#include "Windows/HideWindowsPlatformTypes.h"

#else // !PLATFORM_WINDOWS

namespace UE::LineEditor
{
	bool IsInteractiveConsole() 
	{
		return false; 
	}

	FRawModeScope::FRawModeScope()  {}
	FRawModeScope::~FRawModeScope() {}

}

#endif
