// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include <limits.h>
#include <uLang/Common/Containers/Array.h>
#include <uLang/Common/Containers/SharedPointer.h>
#include <uLang/Common/Misc/EnumUtils.h>
#include <uLang/Common/Text/UTF8String.h>
#include <uLang/SourceProject/IFileSystem.h>

namespace VplTextBuffer
{

/// Forward declarations
class VplTextBufferDataOpaque;

enum class EVplTextBufferStatus : int32_t
{
	UnknownFailure = INT_MIN,
	NotImplemented,
	OutOfMemory,
	FileReadFailure,
	InvalidParameter,

	InsertionFailed,
	NoEditsMadeYet,
	UndoLimitReached,
	RedoLimitReached,

	Success = 0
};

enum class EVplTextBufferEditType : uint8_t
{
	// Really this is the main type operation; the other enums are just convenience identifiers around it.
	NoOp = 1 << 0,
	ReplaceRange = 1 << 1,
	Insert = 1 << 2,
	Delete = 1 << 3,
	Append = 1 << 4,
};
ULANG_ENUM_BIT_FLAGS(EVplTextBufferEditType, inline);

struct VplTextBufferRegionEditInfo
{
	uLang::CUTF8String Edit;
	int32_t RangeStart;
	int32_t RangeNumChars;
	EVplTextBufferEditType EditType;
};

/**
 * Initializes a new text buffer. This should be the first thing you call when loading a new source file to allocate
 * memory and initialize the underlying data structures for the document.
 *
 * @param MemoryLimit 			The maximum amount of memory that your document and edits will contain before memory
 *                              management gets applied (which will start pruning the undo history). Measured in bytes.
 * @param SourceFilePath        The fully-qualified path to the source file on disk to load.
 * @param FileSystem            A shared reference to the filesystem interface that will be used for loading and reading the
 *                              source file's content.
 * @param IsInitialized        The status code that represents the result of the initialization operation.
 *
 * @return                     A shared pointer to the text buffer object that can be used in subsequent text buffer operations.
 */
VPLTEXTBUFFER_API const uLang::TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(const uint32_t MemoryLimit, const uLang::CUTF8StringView& SourceFilePath,
	const uLang::TSRef<uLang::IFileSystem> FileSystem, EVplTextBufferStatus& IsInitialized);

/// @overload
VPLTEXTBUFFER_API const uLang::TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(
	const uint32_t MemoryLimit, const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem);

/// @overload
VPLTEXTBUFFER_API const uLang::TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(
	const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem);

/// @overload
VPLTEXTBUFFER_API const uLang::TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(const uint32_t MemoryLimit);

/// @overload
VPLTEXTBUFFER_API const uLang::TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer();

VPLTEXTBUFFER_API EVplTextBufferStatus ReInitializeTextBuffer(uLang::TSPtr<VplTextBufferDataOpaque>& TextBuffer, const uint32_t MemoryLimit,
	const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem);

VPLTEXTBUFFER_API EVplTextBufferStatus ReInitializeTextBuffer(
	uLang::TSPtr<VplTextBufferDataOpaque>& TextBuffer, const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem);

VPLTEXTBUFFER_API EVplTextBufferStatus ReInitializeTextBuffer(VplTextBufferDataOpaque* TextBuffer, const uint32_t MemoryLimit,
	const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem);

VPLTEXTBUFFER_API EVplTextBufferStatus ReInitializeTextBuffer(
	VplTextBufferDataOpaque* TextBuffer, const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem);

VPLTEXTBUFFER_API EVplTextBufferStatus ReInitializeTextBuffer(VplTextBufferDataOpaque* TextBuffer);

/**
 * De-allocates all memory being used by the given text buffer and returns it to the operating system.
 * After calling this function, any attempt to access the memory stored in the text buffer or the object itself
 * is considered illegal and may result in an access violation.
 *
 * @param TextBuffer 	The text buffer object to stop using.
 */
VPLTEXTBUFFER_API void DeinitializeTextBuffer(VplTextBufferDataOpaque* TextBuffer);

VPLTEXTBUFFER_API uLang::CUTF8String GetTextBufferSourceFilePath(const VplTextBufferDataOpaque* TextBuffer);

/**
 * Gets the original text when the text buffer was first initialized, without any edits made to it.
 *
 * @param Data       A pointer to the text buffer object.
 *
 * @return           The original text of the snippet.
 */
VPLTEXTBUFFER_API uLang::CUTF8StringView GetTextBufferOriginalText(const VplTextBufferDataOpaque* Data);

/**
 * Formats the final text of the text buffer, taking all edits into account.
 * Since this is potentially expensive, this must be called manually after any edit is made
 * if you want to get an accurate representation of the current text.
 *
 * @param Data      A pointer to the text buffer object.
 *
 * @return          The full text of the snippet.
 */
VPLTEXTBUFFER_API uLang::CUTF8String GenerateTextBufferFullText(const VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferReplaceRange(
	VplTextBufferDataOpaque* Data, const int32_t Index, const int32_t NumChars, const uLang::CUTF8StringView& Replace);

VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferInsert(VplTextBufferDataOpaque* Data, const int32_t Index, const uLang::CUTF8StringView& Text);

VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferDelete(VplTextBufferDataOpaque* Data, const int32_t Index, const int32_t NumChars);

VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferAppend(VplTextBufferDataOpaque* Data, const uLang::CUTF8StringView& Text);

VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferReplace(VplTextBufferDataOpaque* Data, const uLang::CUTF8StringView& Text);

VPLTEXTBUFFER_API size_t GetTextBufferNumLines(const VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferUndo(VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferRedo(VplTextBufferDataOpaque* Data);

/**
 * Gets all the current edits made to the text buffer. This only includes the current transforms to the file
 * such that it creates the resulting text when `GetTextBufferOriginalText` is called, not _all_ edits
 * that may be stored in memory for undo/redo purposes.
 *
 * @param Data 	The text buffer to get the current edits made for.
 *
 * @return 		An array of the edits made.
 */
VPLTEXTBUFFER_API uLang::TArray<VplTextBufferRegionEditInfo> GetTextBufferEdits(const VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API VplTextBufferRegionEditInfo GetPreviousEditForTextBuffer(const VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API VplTextBufferRegionEditInfo GetNextEditForTextBuffer(const VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API bool HasTextBufferBeenEdited(const VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API uLang::TArray<uLang::SIdxRange> GetTextBufferLinesAdded(const VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API uLang::TArray<uLang::SIdxRange> GetTextBufferLinesDeleted(const VplTextBufferDataOpaque* Data);

VPLTEXTBUFFER_API uLang::TArray<uLang::SIdxRange> GetTextBufferLinesReplaced(const VplTextBufferDataOpaque* Data);

};	  // namespace VplTextBuffer
