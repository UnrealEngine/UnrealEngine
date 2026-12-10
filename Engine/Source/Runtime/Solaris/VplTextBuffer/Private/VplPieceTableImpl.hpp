// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Misc/MemStack.h"
#include "VplTextBuffer.hpp"
#include "uLang/Common/Common.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/IdxRange.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Common/Text/UTF8StringView.h"
#include "uLang/Common/Text/Unicode.h"
#include "uLang/SourceProject/IFileSystem.h"
#include "uLang/Syntax/VstNode.h"

namespace VplTextBuffer
{
using uLang::CSharedMix;
using uLang::CUTF8String;
using uLang::CUTF8StringBuilder;
using uLang::CUTF8StringView;
using uLang::IFileSystem;
using uLang::SIdxRange;
using uLang::TArray;
using uLang::TSPtr;
using uLang::TSRef;
using uLang::UTF8Char;

/// This is the default maximum amount of memory allowed to be consumed by a piece table. Measured in bytes.
constexpr uint32_t DefaultMemoryLimit = 0x40000000;	   //  1 GB as a sane default.

/// The number of undo/redo "branches" in a single piece edit.
/// We're being conservative here for UX reasons; technically this could be any positive 32-bit signed int barring memory concerns.
constexpr int32_t MaxBranches = 2;

constexpr int32_t IndexNone = -1;
constexpr int32_t IndexEOF = IndexNone;

/// A single node in the piece tree that represents a single edit.
struct VplPieceTablePiece
{
	/// The parent edit.
	VplPieceTablePiece* Parent;

	/// This allows the piece table to become a tree that allows for branching undo history.
	VplPieceTablePiece* Children[MaxBranches];

	/// The current branch to take in the `Children` array.
	int32_t CurrentChildIndex;

	/// The offset from the start of the edits to read from.
	int32_t EditsOffset;	// Since `TArray` max size is 32-bit signed int.

	/// The offset from the start of the buffer where the edit is taking place.
	int32_t RangeStart;

	/// The length of the range that is being edited. (i.e. replaced with)
	int32_t RangeNumChars;

	/// The number of characters in the edit. (i.e. being inserted)
	int32_t NumChars;	 // `int32_t` Because this is the max length in a `CUTF8StringView` anyway.

	/// The type of edit this is.
	EVplTextBufferEditType EditType;
};

/// The data store for the nodes in the piece tree.
struct VplPieceTableData
{
	/// Persistent data for the original text loaded from source.
	TArray<UTF8Char> OrigSource;	// TODO: (YiLiangSiew) Use a separate arena allocator as well?

	/// Array of characters for all edits made to the source text.
	TArray<UTF8Char> Edits;	   // TODO: (yiliang.siew) Use a separate arena allocator as well?

	/// The root of the piece tree. If this is `nullptr`, it means that no edits have been made at all.
	VplPieceTablePiece* Root;

	/// The current node we are pointing at in the piece tree to form the full text during traversal.
	/// When `Root` is set but this is `nullptr` (and assuming we are not at the
	/// end of the redo stack), it means that while edits have been made, the
	/// current undo stack is such that effectively no edits will affect the
	/// full generated text.
	VplPieceTablePiece* Current;

	/// The path to the source file associated with this piece tree.
	/// If this piece table is initialized without a backing file on disk, this will be an empty string.
	// TODO: (YiLiangSiew) Consider using a UUID instead? Then multiple views of the same file can have different undo/redo trees?
	CUTF8String SourceFilePath;

	/// The maximum amount of memory this table should be allowed to consume, in bytes.
	uint32_t MemoryLimit;
};

/// This acts as an opaque resource to the underlying implementation and also manages memory for it.
class VplTextBufferDataOpaque : public CSharedMix
{
public:
	/// This object should not be constructed on its own. Use `InitializeTextBuffer()` instead.
	VplTextBufferDataOpaque() = delete;

private:
	VplTextBufferDataOpaque(const uint32_t MemoryLimit);
	VplTextBufferDataOpaque(const uint32_t MemoryLimit, const CUTF8StringView& SourceFilePath);
	EVplTextBufferStatus InitWithSourceFile(const CUTF8StringView& SourceFilePath, const TSRef<IFileSystem> FileSystem);
	void Deinitialize();
	CUTF8String GetSourceFilePath() const;
	EVplTextBufferStatus CheckMemoryUsageAndPrune(const uint32_t RequestedSize);

	VplPieceTablePiece* MakeEdit(const EVplTextBufferEditType EditType, const int32_t Index, const int32_t RangeSize, const CUTF8StringView& Text);
	EVplTextBufferStatus ReplaceRange(const int32_t Index, const int32_t NumChars, const CUTF8StringView& Replace);
	EVplTextBufferStatus Insert(const int32_t Index, const CUTF8StringView& Text);
	EVplTextBufferStatus Delete(const int32_t Index, const int32_t NumChars);
	EVplTextBufferStatus Append(const CUTF8StringView& Text);
	EVplTextBufferStatus Replace(const CUTF8StringView& Text);

	EVplTextBufferStatus Undo();
	EVplTextBufferStatus Redo();
	// TODO: (YiLiangSiew) These undo branch functions aren't exposed as client-side functions yet.
	// When they are, they will need to be rigorously tested as well.
	EVplTextBufferStatus SwitchToBranch(const int32_t BranchIndex);
	int32_t GetCurrentBranch() const;

	CUTF8String GenerateFullText() const;
	CUTF8StringView GetOriginalText() const;
	size_t GetNumLines() const;
	TArray<VplTextBufferRegionEditInfo> GetEdits() const;
	VplTextBufferRegionEditInfo GetPreviousEdit() const;
	VplTextBufferRegionEditInfo GetNextEdit() const;
	bool HasEdits() const;
	SIdxRange GetLineRangeOfEdit(const VplPieceTablePiece& Edit) const;
	TArray<SIdxRange> GetLinesForEditType(const EVplTextBufferEditType EditType) const;

	/// The actual underlying data structure. Right now, that's a piece tree.
	VplPieceTableData _Data;

	/// Linear allocator for storing the piece tree nodes themselves.
	FMemStackBase _Alloc;
	uint32_t NumPieceAllocations;

	/// Only expose the public API calls as friends; nothing else should have access to the internal functions in here.
	/// Do not over-expose; make only granular functions friends as needed.
	friend VPLTEXTBUFFER_API TSPtr<VplTextBuffer::VplTextBufferDataOpaque>;
	friend VPLTEXTBUFFER_API const TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(
		const uint32_t MemoryLimit, const CUTF8StringView& SourceFilePath, const TSRef<IFileSystem> FileSystem, EVplTextBufferStatus& IsInitialized);
	friend VPLTEXTBUFFER_API const TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(
		const uint32_t MemoryLimit, const CUTF8StringView& SourceFilePath, const TSRef<IFileSystem> FileSystem);
	friend VPLTEXTBUFFER_API const TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(
		const CUTF8StringView& SourceFilePath, const TSRef<IFileSystem> FileSystem);
	friend VPLTEXTBUFFER_API const TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(const uint32_t MemoryLimit);
	friend VPLTEXTBUFFER_API const TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer();
	friend VPLTEXTBUFFER_API void DeinitializeTextBuffer(VplTextBufferDataOpaque* TextBuffer);
	friend VPLTEXTBUFFER_API CUTF8String GetTextBufferSourceFilePath(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API CUTF8StringView GetTextBufferOriginalText(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API CUTF8String GenerateTextBufferFullText(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferReplaceRange(
		VplTextBufferDataOpaque* Data, const int32_t Index, const int32_t NumChars, const CUTF8StringView& Replace);
	friend VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferInsert(VplTextBufferDataOpaque* Data, const int32_t Index, const CUTF8StringView& Text);
	friend VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferDelete(VplTextBufferDataOpaque* Data, const int32_t Index, const int32_t NumChars);
	friend VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferAppend(VplTextBufferDataOpaque* Data, const CUTF8StringView& Text);
	friend VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferReplace(VplTextBufferDataOpaque* Data, const CUTF8StringView& Text);
	friend VPLTEXTBUFFER_API size_t GetTextBufferNumLines(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferUndo(VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API EVplTextBufferStatus DoTextBufferRedo(VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API TArray<VplTextBufferRegionEditInfo> GetTextBufferEdits(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API VplTextBufferRegionEditInfo GetPreviousEditForTextBuffer(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API VplTextBufferRegionEditInfo GetNextEditForTextBuffer(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API bool HasTextBufferBeenEdited(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API TArray<SIdxRange> GetTextBufferLinesAdded(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API TArray<SIdxRange> GetTextBufferLinesDeleted(const VplTextBufferDataOpaque* Data);
	friend VPLTEXTBUFFER_API TArray<SIdxRange> GetTextBufferLinesReplaced(const VplTextBufferDataOpaque* Data);
};

};	  // namespace VplTextBuffer
