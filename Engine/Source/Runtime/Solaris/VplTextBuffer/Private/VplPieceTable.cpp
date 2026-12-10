// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VplPieceTableImpl.hpp"
#include "VplTextBuffer.hpp"
#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/EnumUtils.h"

namespace VplTextBuffer
{

using uLang::Enum_HasAnyFlags;
using uLang::SIdxRange;

VplTextBufferDataOpaque::VplTextBufferDataOpaque(const uint32_t MemoryLimit) : _Data{{}, {}, nullptr, nullptr, "", MemoryLimit}, NumPieceAllocations(0)
{
}

VplTextBufferDataOpaque::VplTextBufferDataOpaque(const uint32_t MemoryLimit, const CUTF8StringView& SourceFilePath)
	: _Data{{}, {}, nullptr, nullptr, SourceFilePath, MemoryLimit}, NumPieceAllocations(0)
{
}

EVplTextBufferStatus VplTextBufferDataOpaque::InitWithSourceFile(const CUTF8StringView& SourceFilePath, const TSRef<IFileSystem> FileSystem)
{
	CUTF8StringBuilder SourceFileContents;
	const bool bReadSuccess = FileSystem->FileRead(
		CUTF8String(SourceFilePath).AsCString(), [&SourceFileContents](size_t ByteSize) { return (void*) SourceFileContents.AppendBuffer(ByteSize); });
	if (!bReadSuccess)
	{
		return EVplTextBufferStatus::FileReadFailure;
	}
	const CUTF8StringView& SourceFileContentsView = SourceFileContents.ToStringView();
	this->_Data.OrigSource = TArray<UTF8Char>(SourceFileContentsView.Data(), SourceFileContentsView.ByteLen());

	return EVplTextBufferStatus::Success;
}

void VplTextBufferDataOpaque::Deinitialize()
{
	this->_Data.Edits.Empty();
	this->_Data.OrigSource.Empty();
	this->_Data.Root = nullptr;
	this->_Data.Current = nullptr;
	this->_Data.MemoryLimit = 0;
	this->_Data.SourceFilePath.Empty();
	this->_Alloc.Flush();
	return;
}

CUTF8String VplTextBufferDataOpaque::GetSourceFilePath() const
{
	return this->_Data.SourceFilePath;
}

EVplTextBufferStatus VplTextBufferDataOpaque::CheckMemoryUsageAndPrune(const uint32_t RequestedSize)
{
	// NOTE: (yiliang.siew) If the requested size could never be accommodated in the first place, deny it.
	if (RequestedSize > this->_Data.MemoryLimit)
	{
		return EVplTextBufferStatus::OutOfMemory;
	}

	// NOTE: (YiLiangSiew) If we are at the limit of memory usage, must prune the piece tree. These sizes are in bytes.
	const uint32_t CurrentEditsMemoryUsage = this->_Data.Edits.Num() * this->_Data.Edits.GetTypeSize();
	const uint32_t PiecesMemoryUsage = this->NumPieceAllocations * sizeof(VplPieceTablePiece);
	const uint32_t MemoryRequired = CurrentEditsMemoryUsage + PiecesMemoryUsage + RequestedSize;
	if (MemoryRequired <= this->_Data.MemoryLimit)
	{
		return EVplTextBufferStatus::Success;
	}

	// TODO: (YiLiangSiew) Instead of immediately pruning the roots, we should prune unused branches first.
	// Only when we have exhausted all unused branches and still need memory, then we should prune the roots.
	// Or should we? Maybe it makes sense to prune roots first before unused branches? Because maybe a client would rather
	// have LRU entries in branches rather than un-doing all the way to the root?

	// NOTE: (YiLiangSiew) Walk the piece tree and prune nodes (and subtrees) until we free up enough memory.
	const uint32_t ExtraMemoryRequired = MemoryRequired - this->_Data.MemoryLimit;
	ULANG_ASSERTF(ExtraMemoryRequired < this->_Data.MemoryLimit, "Too much memory requested for allocation!");
	int32_t MemoryStillRequired = ExtraMemoryRequired;
	VplPieceTablePiece* CurPiece = this->_Data.Root;
	while (CurPiece != nullptr && CurPiece != this->_Data.Current)
	{
		// NOTE: (YiLiangSiew) First, dealloc the memory used for the edit of the piece.
		const uint32_t CurPieceEditMemoryUsage = CurPiece->NumChars * this->_Data.Edits.GetTypeSize();
		this->_Data.Edits.RemoveAt(0, CurPiece->NumChars, true);
		// NOTE: (YiLiangSiew) Now update the piece tree pointers.
		this->_Data.Root = CurPiece->Children[CurPiece->CurrentChildIndex];
		MemoryStillRequired -= CurPieceEditMemoryUsage;
		if (MemoryStillRequired <= 0)
		{
			break;
		}

		// TODO: (yiliang.siew) BFS here and dealloc each of the branches as well?
		if (CurPiece->Children[CurPiece->CurrentChildIndex] != nullptr)
		{
			CurPiece = CurPiece->Children[CurPiece->CurrentChildIndex];
		}
		// TODO: (YiLiangSiew) The linear allocator doesn't allow for individual deallocation of piece nodes.
		// This is where we would deallocate `CurPiece`. Which would avoid the below nuclear dealloc.
	}
	// We defer this call till we've finished deallocating all pieces required so that it just makes one `realloc` call.
	this->_Data.Edits.Shrink();

	// NOTE: (YiLiangSiew) If we got here, means even the piece tree itself is taking up too much memory.
	// Which means we _have_ to dealloc the whole arena and start over; there's no other salve.
	if (MemoryStillRequired > 0)
	{
		this->_Alloc.Flush();
		this->_Data.Root = nullptr;
		this->_Data.Current = nullptr;
		this->_Data.Edits.Empty();
		this->NumPieceAllocations = 0;
	}

	return EVplTextBufferStatus::Success;
}

VplPieceTablePiece* VplTextBufferDataOpaque::MakeEdit(
	const EVplTextBufferEditType EditType, const int32_t Index, const int32_t RangeSize, const CUTF8StringView& Text)
{
	static constexpr size_t SizeOfPiece = sizeof(VplPieceTablePiece);
	VplPieceTablePiece* Edit = reinterpret_cast<VplPieceTablePiece*>(this->_Alloc.PushBytes(SizeOfPiece, alignof(VplPieceTablePiece)));
	if (Edit == nullptr)
	{
		return nullptr;
	}
	++this->NumPieceAllocations;
	memset(Edit, 0, SizeOfPiece);
	Edit->CurrentChildIndex = 0;
	Edit->EditsOffset = this->_Data.Edits.Num();
	Edit->RangeStart = Index;
	Edit->RangeNumChars = RangeSize;
	Edit->NumChars = Text.ByteLen();
	Edit->EditType = EditType;
	this->_Data.Edits.Append(Text.Data(), Text.ByteLen());
	// NOTE: (YiLiangSiew) If this is the first-ever edit, update the root/current piece pointers.
	if (this->_Data.Root == nullptr)
	{
		Edit->Parent = nullptr;
		this->_Data.Root = Edit;
		this->_Data.Current = this->_Data.Root;
	}
	else
	{
		// NOTE: (YiLiangSiew) We need to switch branches and allow for the previous edits to remain in the other subtree.
		VplPieceTablePiece* NewParent = nullptr;
		if (this->_Data.Current == nullptr)
		{
			// NOTE: (YiLiangSiew) If we undid back to the beginning (no edits), we need to preserve the other undo tree's
			// root, but also have it not act as an edit. So we have a new no-op parent for both it and the current edit we
			// are making. If there already is a no-op node; we can just re-use it.
			if (this->_Data.Root->EditType != EVplTextBufferEditType::NoOp)
			{
				VplPieceTablePiece* BlankEdit = reinterpret_cast<VplPieceTablePiece*>(this->_Alloc.PushBytes(SizeOfPiece, alignof(VplPieceTablePiece)));
				if (BlankEdit == nullptr)
				{
					return nullptr;
				}
				++this->NumPieceAllocations;
				memset(BlankEdit, 0, SizeOfPiece);
				BlankEdit->EditType = EVplTextBufferEditType::NoOp;

				BlankEdit->Children[BlankEdit->CurrentChildIndex] = this->_Data.Root;
				this->_Data.Root->Parent = BlankEdit;
				this->_Data.Root = BlankEdit;
				NewParent = this->_Data.Root;
			}
			else
			{
				NewParent = this->_Data.Root;
			}
		}
		else
		{
			NewParent = this->_Data.Current;
		}
		Edit->Parent = NewParent;
		int32_t ChildIndex = 0;
		for (; ChildIndex < MaxBranches; ++ChildIndex)
		{
			if (NewParent->Children[ChildIndex] == nullptr)
			{
				break;
			}
		}
		// NOTE: (YiLiangSiew) Wrap around the child index if we have exhausted all undo branches.
		const bool bExhaustedBranches = (ChildIndex >= MaxBranches) || (NewParent->Children[ChildIndex] != nullptr);
		ChildIndex = bExhaustedBranches ? 0 : ChildIndex;
		NewParent->Children[ChildIndex] = Edit;
		NewParent->CurrentChildIndex = ChildIndex;
	}
	// NOTE: (YiLiangSiew) Finally, update the "current piece pointer" to point to our newly-created edit.
	this->_Data.Current = Edit;
	return Edit;
}

EVplTextBufferStatus VplTextBufferDataOpaque::ReplaceRange(const int32_t Index, const int32_t NumChars, const CUTF8StringView& Replace)
{
	const EVplTextBufferStatus MemCheckStat = this->CheckMemoryUsageAndPrune(Replace.ByteLen());
	if (MemCheckStat != EVplTextBufferStatus::Success)
	{
		return MemCheckStat;
	}
	// TODO: (YiLiangSiew) Need bounds checking here to ensure that the insert index requested is not out of range.
	// But this requires generating the full text which is expensive; might finally warrant caching this on each generation call.
	// Need to profile.
	const VplPieceTablePiece* NewEdit = this->MakeEdit(EVplTextBufferEditType::ReplaceRange, Index, NumChars, Replace);
	return NewEdit == nullptr ? EVplTextBufferStatus::InsertionFailed : EVplTextBufferStatus::Success;
}

EVplTextBufferStatus VplTextBufferDataOpaque::Insert(const int32_t Index, const CUTF8StringView& Text)
{
	const EVplTextBufferStatus MemCheckStat = this->CheckMemoryUsageAndPrune(Text.ByteLen());
	if (MemCheckStat != EVplTextBufferStatus::Success)
	{
		return MemCheckStat;
	}
	// TODO: (YiLiangSiew) Need bounds checking here to ensure that the insert index requested is not out of range.
	const VplPieceTablePiece* NewEdit = this->MakeEdit(EVplTextBufferEditType::Insert, Index, 0, Text);
	return NewEdit == nullptr ? EVplTextBufferStatus::InsertionFailed : EVplTextBufferStatus::Success;
}

EVplTextBufferStatus VplTextBufferDataOpaque::Delete(const int32_t Index, const int32_t NumChars)
{
	// NOTE: (YiLiangSiew) Deletion doesn't affect the edits buffer
	// directly, but it does still need a new piece added to the piece
	// chain...that could still cause a re-allocation to be required.
	const EVplTextBufferStatus MemCheckStat = this->CheckMemoryUsageAndPrune(0);
	if (MemCheckStat != EVplTextBufferStatus::Success)
	{
		return MemCheckStat;
	}
	// TODO: (YiLiangSiew) Need bounds checking here to ensure that the delete index requested is not out of range.
	const VplPieceTablePiece* NewEdit = this->MakeEdit(EVplTextBufferEditType::Delete, Index, NumChars, "");
	return NewEdit == nullptr ? EVplTextBufferStatus::InsertionFailed : EVplTextBufferStatus::Success;
}

EVplTextBufferStatus VplTextBufferDataOpaque::Append(const CUTF8StringView& Text)
{
	const EVplTextBufferStatus MemCheckStat = this->CheckMemoryUsageAndPrune(Text.ByteLen());
	if (MemCheckStat != EVplTextBufferStatus::Success)
	{
		return MemCheckStat;
	}
	// NOTE: (YiLiangSiew) An append happens at the end of the file, so the index is basically the
	// last index of the current view. However, when we generate the text by walking the piece table, we
	// don't really care about the index since it's always appending to the end of the currently-built string.
	const VplPieceTablePiece* NewEdit = this->MakeEdit(EVplTextBufferEditType::Append, IndexEOF, 0, Text);
	return NewEdit == nullptr ? EVplTextBufferStatus::InsertionFailed : EVplTextBufferStatus::Success;
}

EVplTextBufferStatus VplTextBufferDataOpaque::Replace(const CUTF8StringView& Text)
{
	const EVplTextBufferStatus MemCheckStat = this->CheckMemoryUsageAndPrune(Text.ByteLen());
	if (MemCheckStat != EVplTextBufferStatus::Success)
	{
		return MemCheckStat;
	}

	const CUTF8String CurrentFullText = this->GenerateFullText();
	const VplPieceTablePiece* NewEdit = this->MakeEdit(EVplTextBufferEditType::ReplaceRange, 0, CurrentFullText.ByteLen(), Text);
	return NewEdit == nullptr ? EVplTextBufferStatus::InsertionFailed : EVplTextBufferStatus::Success;
}

EVplTextBufferStatus VplTextBufferDataOpaque::Undo()
{
	if (this->_Data.Root == nullptr)
	{
		return EVplTextBufferStatus::NoEditsMadeYet;
	}
	if (this->_Data.Current == nullptr)
	{
		return EVplTextBufferStatus::UndoLimitReached;
	}
	this->_Data.Current = this->_Data.Current->Parent;
	return EVplTextBufferStatus::Success;
}

EVplTextBufferStatus VplTextBufferDataOpaque::Redo()
{
	if (this->_Data.Root == nullptr)
	{
		return EVplTextBufferStatus::NoEditsMadeYet;
	}
	if (this->_Data.Current == nullptr)	   // NOTE: (YiLiangSiew) Means that we have undone all the way to the beginning.
	{
		this->_Data.Current = this->_Data.Root;
		return EVplTextBufferStatus::Success;
	}
	ULANG_ASSERTF(this->_Data.Current->CurrentChildIndex < MaxBranches, "Attempt to access an invalid redo branch!");
	VplPieceTablePiece* NextPiece = this->_Data.Current->Children[this->_Data.Current->CurrentChildIndex];
	if (NextPiece == nullptr)
	{
		return EVplTextBufferStatus::RedoLimitReached;
	}
	this->_Data.Current = NextPiece;
	return EVplTextBufferStatus::Success;
}

EVplTextBufferStatus VplTextBufferDataOpaque::SwitchToBranch(const int32_t BranchIndex)
{
	VplPieceTablePiece* CurPiece = this->_Data.Current;
	if (CurPiece == nullptr)
	{
		CurPiece = this->_Data.Root;
	}
	if (CurPiece == nullptr)
	{
		// NOTE: (YiLiangSiew) We haven't made any edits yet, so no branches to switch.
		return EVplTextBufferStatus::NoEditsMadeYet;
	}
	if (BranchIndex >= MaxBranches)
	{
		return EVplTextBufferStatus::InvalidParameter;
	}
	CurPiece->CurrentChildIndex = BranchIndex;
	return EVplTextBufferStatus::Success;
}

int32_t VplTextBufferDataOpaque::GetCurrentBranch() const
{
	if (this->_Data.Root == nullptr)
	{
		return IndexNone;
	}
	if (this->_Data.Current == nullptr)
	{
		return this->_Data.Root->CurrentChildIndex;
	}
	else
	{
		return this->_Data.Current->CurrentChildIndex;
	}
}

CUTF8String VplTextBufferDataOpaque::GenerateFullText() const
{
	// NOTE: (YiLiangSiew) If we have no edits made thus far or we have undid edits all the way to the beginning,
	// just return the original text.
	if (this->_Data.Root == nullptr || this->_Data.Current == nullptr)
	{
		return this->GetOriginalText();
	}
	CUTF8StringBuilder FullText(this->GetOriginalText());
	VplPieceTablePiece* CurPiece = this->_Data.Root;
	while (CurPiece != nullptr)
	{
		if (CurPiece->EditType != EVplTextBufferEditType::NoOp)
		{
			const UTF8Char* EditsData = this->_Data.Edits.GetData();
			const UTF8Char* EditStart = EditsData + CurPiece->EditsOffset;
			const UTF8Char* EditEnd = EditStart + CurPiece->NumChars;
			const CUTF8StringView PieceText(EditStart, EditEnd);
			switch (CurPiece->EditType)
			{
				case EVplTextBufferEditType::Insert:
					FullText.InsertAt(CurPiece->RangeStart, PieceText);
					break;
				case EVplTextBufferEditType::ReplaceRange:
					FullText.ReplaceRange(SIdxRange(CurPiece->RangeStart, CurPiece->RangeStart + CurPiece->RangeNumChars), PieceText);
					break;
				case EVplTextBufferEditType::Delete:
					FullText.ReplaceRange(SIdxRange(CurPiece->RangeStart, CurPiece->RangeStart + CurPiece->RangeNumChars), "");
					break;
				case EVplTextBufferEditType::Append:
					FullText.Append(PieceText);
					break;
				case EVplTextBufferEditType::NoOp:
					break;
				default:
					ULANG_ASSERTF(true, "Unsupported piece edit type!");
					break;
			}
		}
		if (CurPiece == this->_Data.Current)
		{
			break;
		}
		ULANG_ASSERTF(CurPiece->CurrentChildIndex < MaxBranches, "Invalid branch index specified!");
		CurPiece = CurPiece->Children[CurPiece->CurrentChildIndex];
	}
	return FullText.MoveToString();
}

CUTF8StringView VplTextBufferDataOpaque::GetOriginalText() const
{
	const UTF8Char* RawUnicode = this->_Data.OrigSource.GetData();
	return CUTF8StringView(RawUnicode, &(RawUnicode[this->_Data.OrigSource.Num()]));
}

size_t VplTextBufferDataOpaque::GetNumLines() const
{
	const CUTF8String CurrentText = this->GenerateFullText();
	if (CurrentText.ByteLen() == 0)
	{
		return 0;
	}
	size_t NumNewlinesFound = 1;
	for (CUTF8StringView::UnicodeConstIterator it = CurrentText.begin(); it != CurrentText.end(); ++it)
	{
		if (*it.CurrentByte() == '\n')
		{
			++NumNewlinesFound;
		}
	}
	return NumNewlinesFound;
}

TArray<VplTextBufferRegionEditInfo> VplTextBufferDataOpaque::GetEdits() const
{
	TArray<VplTextBufferRegionEditInfo> Result;
	if (this->_Data.Root == nullptr || this->_Data.Current == nullptr)
	{
		return Result;
	}
	VplPieceTablePiece* CurPiece = this->_Data.Root;
	while (CurPiece != nullptr)
	{
		if (CurPiece->EditType == EVplTextBufferEditType::NoOp)
		{
			CurPiece = CurPiece->Children[CurPiece->CurrentChildIndex];
			continue;
		}
		const UTF8Char* EditsData = this->_Data.Edits.GetData();
		const UTF8Char* EditStart = EditsData + CurPiece->EditsOffset;
		const UTF8Char* EditEnd = EditStart + CurPiece->NumChars;
		const CUTF8StringView PieceText(EditStart, EditEnd);
		Result.Add({CUTF8String(PieceText), CurPiece->RangeStart, CurPiece->RangeNumChars, CurPiece->EditType});
		ULANG_ASSERTF(CurPiece->CurrentChildIndex < MaxBranches, "Invalid branch index specified!");
		if (CurPiece == this->_Data.Current)
		{
			break;
		}
		CurPiece = CurPiece->Children[CurPiece->CurrentChildIndex];
	}
	return Result;
}

VplTextBufferRegionEditInfo VplTextBufferDataOpaque::GetPreviousEdit() const
{
	VplTextBufferRegionEditInfo Result = {};
	VplPieceTablePiece* LastEdit = this->_Data.Current;
	if (LastEdit == nullptr)
	{
		LastEdit = this->_Data.Root;
		if (LastEdit == nullptr)
		{
			return Result;
		}
	}
	if (LastEdit->EditType == EVplTextBufferEditType::NoOp)
	{
		return Result;
	}
	const UTF8Char* EditsData = this->_Data.Edits.GetData();
	const UTF8Char* EditStart = EditsData + LastEdit->EditsOffset;
	const UTF8Char* EditEnd = EditStart + LastEdit->NumChars;
	const CUTF8StringView PieceText(EditStart, EditEnd);

	return {CUTF8String(PieceText), LastEdit->RangeStart, LastEdit->RangeNumChars, LastEdit->EditType};
}

VplTextBufferRegionEditInfo VplTextBufferDataOpaque::GetNextEdit() const
{
	VplTextBufferRegionEditInfo Result = {};
	VplPieceTablePiece* NextEdit = this->_Data.Current;
	if (NextEdit == nullptr)
	{
		NextEdit = this->_Data.Root;
		if (NextEdit == nullptr)
		{
			return Result;
		}
	}
	else
	{
		ULANG_ASSERTF(NextEdit->CurrentChildIndex < MaxBranches, "Invalid branch index specified!");
		NextEdit = NextEdit->Children[NextEdit->CurrentChildIndex];
		if (NextEdit == nullptr)
		{
			return Result;
		}
	}
	if (NextEdit->EditType == EVplTextBufferEditType::NoOp)
	{
		return Result;
	}
	const UTF8Char* EditsData = this->_Data.Edits.GetData();
	const UTF8Char* EditStart = EditsData + NextEdit->EditsOffset;
	const UTF8Char* EditEnd = EditStart + NextEdit->NumChars;
	const CUTF8StringView PieceText(EditStart, EditEnd);

	return {CUTF8String(PieceText), NextEdit->RangeStart, NextEdit->RangeNumChars, NextEdit->EditType};
}

bool VplTextBufferDataOpaque::HasEdits() const
{
	// NOTE: (YiLiangSiew) Since any first edit will initialize the root piece,
	// and undo-ing back to the beginning causes the current pointer to be a nullptr, this works.
	if (this->_Data.Root == nullptr || this->_Data.Current == nullptr)
	{
		return false;
	}
	// NOTE: (YiLiangSiew) Just because have an empty edits buffer, doesn't mean we have no edits; must take the undo/redo
	// stack into account as well since we could be in an edit that makes it the same as the beginning of the file.
	const CUTF8String CurrentFullText = this->GenerateFullText();
	if (CurrentFullText == CUTF8String(this->GetOriginalText()))
	{
		return false;
	}
	else
	{
		return true;
	}
}

SIdxRange VplTextBufferDataOpaque::GetLineRangeOfEdit(const VplPieceTablePiece& Edit) const
{
	if (this->_Data.Root == nullptr || this->_Data.Current == nullptr)
	{
		return {0, 0};
	}
	uint32_t CurLine = 0;
	uint32_t NumNewlinesFound = 0;
	VplPieceTablePiece* CurPiece = this->_Data.Root;
	while (CurPiece != nullptr)
	{
		NumNewlinesFound = 0;
		const UTF8Char* EditsData = this->_Data.Edits.GetData();
		const UTF8Char* EditStart = EditsData + CurPiece->EditsOffset;
		const UTF8Char* EditEnd = EditStart + CurPiece->NumChars;
		const CUTF8StringView PieceText(EditStart, EditEnd);
		for (CUTF8StringView::UnicodeConstIterator it = PieceText.begin(); it != PieceText.end(); ++it)
		{
			if (*it.CurrentByte() == '\n')
			{
				++NumNewlinesFound;
			}
		}
		// TODO: (YiLiangSiew) This might be a bad comparison overall since it assumes unique-ness of a pointer to each edit
		// which isn't enforced. But since this is opaque-ly managed it's OK for now. We could avoid this by caching
		// the number of newlines per edit to avoid a re-scan of the whole text each time...but let's only do that if
		// we really need to.
		if (&Edit == CurPiece)
		{
			break;
		}

		CurLine += NumNewlinesFound;
		ULANG_ASSERTF(CurPiece->CurrentChildIndex < MaxBranches, "Invalid branch index specified!");
		CurPiece = CurPiece->Children[CurPiece->CurrentChildIndex];
	}
	return {CurLine, CurLine + NumNewlinesFound};
}

TArray<SIdxRange> VplTextBufferDataOpaque::GetLinesForEditType(const EVplTextBufferEditType EditType) const
{
	TArray<SIdxRange> Result = {};
	if (this->_Data.Root == nullptr || this->_Data.Current == nullptr)
	{
		return Result;
	}
	uint32_t CurLine = 0;
	uint32_t NumNewlinesFound = 0;
	VplPieceTablePiece* CurPiece = this->_Data.Root;
	while (CurPiece != nullptr)
	{
		NumNewlinesFound = 0;
		const UTF8Char* EditsData = this->_Data.Edits.GetData();
		const UTF8Char* EditStart = EditsData + CurPiece->EditsOffset;
		const UTF8Char* EditEnd = EditStart + CurPiece->NumChars;
		const CUTF8StringView PieceText(EditStart, EditEnd);
		for (CUTF8StringView::UnicodeConstIterator it = PieceText.begin(); it != PieceText.end(); ++it)
		{
			if (*it.CurrentByte() == '\n')
			{
				++NumNewlinesFound;
			}
		}
		if (Enum_HasAnyFlags(CurPiece->EditType, EditType))
		{
			Result.Add({CurLine, CurLine + NumNewlinesFound});
		}
		CurLine += NumNewlinesFound;
		ULANG_ASSERTF(CurPiece->CurrentChildIndex < MaxBranches, "Invalid branch index specified!");
		CurPiece = CurPiece->Children[CurPiece->CurrentChildIndex];
	}
	return Result;
}

/// Public API for `VplTextBuffer`

const TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(
	const uint32_t MemoryLimit, const CUTF8StringView& SourceFilePath, const TSRef<IFileSystem> FileSystem, EVplTextBufferStatus& IsInitialized)
{
	const TSPtr<VplTextBufferDataOpaque> Context = TSPtr<VplTextBufferDataOpaque>::New(MemoryLimit, SourceFilePath);
	IsInitialized = Context->InitWithSourceFile(SourceFilePath, FileSystem);
	if (IsInitialized != EVplTextBufferStatus::Success)
	{
		return nullptr;
	}
	return Context;
}

const TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(
	const uint32_t MemoryLimit, const CUTF8StringView& SourceFilePath, const TSRef<IFileSystem> FileSystem)
{
	EVplTextBufferStatus DidInitialize = EVplTextBufferStatus::UnknownFailure;
	return InitializeTextBuffer(MemoryLimit, SourceFilePath, FileSystem, DidInitialize);
}

const TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(const CUTF8StringView& SourceFilePath, const TSRef<IFileSystem> FileSystem)
{
	return InitializeTextBuffer(DefaultMemoryLimit, SourceFilePath, FileSystem);
}

const uLang::TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer(const uint32_t MemoryLimit)
{
	const TSPtr<VplTextBufferDataOpaque> Context = TSPtr<VplTextBufferDataOpaque>::New(MemoryLimit);
	return Context;
}

const uLang::TSPtr<VplTextBufferDataOpaque> InitializeTextBuffer()
{
	return InitializeTextBuffer(DefaultMemoryLimit);
}

EVplTextBufferStatus ReInitializeTextBuffer(TSPtr<VplTextBufferDataOpaque>& TextBuffer, const uint32_t MemoryLimit,
	const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem)
{
	EVplTextBufferStatus IsInitialized = EVplTextBufferStatus::UnknownFailure;
	TextBuffer = InitializeTextBuffer(MemoryLimit, SourceFilePath, FileSystem, IsInitialized);
	return IsInitialized;
}

EVplTextBufferStatus ReInitializeTextBuffer(
	TSPtr<VplTextBufferDataOpaque>& TextBuffer, const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem)
{
	return ReInitializeTextBuffer(TextBuffer, DefaultMemoryLimit, SourceFilePath, FileSystem);
}

EVplTextBufferStatus ReInitializeTextBuffer(VplTextBufferDataOpaque* TextBuffer, const uint32_t MemoryLimit, const uLang::CUTF8StringView& SourceFilePath,
	const uLang::TSRef<uLang::IFileSystem> FileSystem)
{
	ULANG_ASSERTF(TextBuffer != nullptr, "Invalid text buffer passed to ReInitializeTextBuffer!");
	EVplTextBufferStatus IsInitialized = EVplTextBufferStatus::UnknownFailure;
	TextBuffer = InitializeTextBuffer(MemoryLimit, SourceFilePath, FileSystem, IsInitialized);
	return IsInitialized;
}

EVplTextBufferStatus ReInitializeTextBuffer(
	VplTextBufferDataOpaque* TextBuffer, const uLang::CUTF8StringView& SourceFilePath, const uLang::TSRef<uLang::IFileSystem> FileSystem)
{
	return ReInitializeTextBuffer(TextBuffer, DefaultMemoryLimit, SourceFilePath, FileSystem);
}

EVplTextBufferStatus ReInitializeTextBuffer(VplTextBufferDataOpaque* TextBuffer)
{
	ULANG_ASSERTF(TextBuffer != nullptr, "Invalid text buffer passed to ReInitializeTextBuffer!");
	TextBuffer = InitializeTextBuffer();
	const EVplTextBufferStatus IsInitialized = TextBuffer == nullptr ? EVplTextBufferStatus::UnknownFailure : EVplTextBufferStatus::Success;
	return IsInitialized;
}

void DeinitializeTextBuffer(VplTextBufferDataOpaque* TextBuffer)
{
	ULANG_ASSERTF(TextBuffer != nullptr, "Invalid piece table pointer passed to DeinitializeTextBuffer!");
	TextBuffer->Deinitialize();
	return;
}

CUTF8String GetTextBufferSourceFilePath(const VplTextBufferDataOpaque* TextBuffer)
{
	ULANG_ASSERTF(TextBuffer != nullptr, "Invalid piece table pointer passed to GetTextBufferSourceFilePath!");
	return TextBuffer->GetSourceFilePath();
}

CUTF8StringView GetTextBufferOriginalText(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GetTextBufferOriginalText!");
	return Data->GetOriginalText();
}

CUTF8String GenerateTextBufferFullText(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GenerateTextBufferFullText!");
	return Data->GenerateFullText();
}

EVplTextBufferStatus DoTextBufferReplaceRange(VplTextBufferDataOpaque* Data, const int32_t Index, const int32_t NumChars, const CUTF8StringView& Replace)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to DoTextBufferReplaceRange!");
	return Data->ReplaceRange(Index, NumChars, Replace);
}

EVplTextBufferStatus DoTextBufferInsert(VplTextBufferDataOpaque* Data, const int32_t Index, const CUTF8StringView& Text)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to DoTextBufferInsert!");
	return Data->Insert(Index, Text);
}

EVplTextBufferStatus DoTextBufferDelete(VplTextBufferDataOpaque* Data, const int32_t Index, const int32_t NumChars)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to DoTextBufferDelete!");
	return Data->Delete(Index, NumChars);
}

EVplTextBufferStatus DoTextBufferAppend(VplTextBufferDataOpaque* Data, const CUTF8StringView& Text)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to DoTextBufferAppend!");
	return Data->Append(Text);
}

EVplTextBufferStatus DoTextBufferReplace(VplTextBufferDataOpaque* Data, const CUTF8StringView& Text)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to DoTextBufferReplace!");
	return Data->Replace(Text);
}

size_t GetTextBufferNumLines(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GetTextBufferNumLines!");
	return Data->GetNumLines();
}

EVplTextBufferStatus DoTextBufferUndo(VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to DoTextBufferUndo!");
	return Data->Undo();
}

EVplTextBufferStatus DoTextBufferRedo(VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to DoTextBufferRedo!");
	return Data->Redo();
}

TArray<VplTextBufferRegionEditInfo> GetTextBufferEdits(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GetTextBufferEdits!");
	return Data->GetEdits();
}

VplTextBufferRegionEditInfo GetPreviousEditForTextBuffer(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GetTextBufferEdits!");
	return Data->GetPreviousEdit();
}

VplTextBufferRegionEditInfo GetNextEditForTextBuffer(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GetTextBufferEdits!");
	return Data->GetNextEdit();
}

bool HasTextBufferBeenEdited(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to HasTextBufferBeenEdited!");
	return Data->HasEdits();
}

TArray<SIdxRange> GetTextBufferLinesAdded(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GetTextBufferLinesAdded!");
	return Data->GetLinesForEditType(EVplTextBufferEditType::Insert | EVplTextBufferEditType::Append);
}

TArray<SIdxRange> GetTextBufferLinesDeleted(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GetTextBufferLinesDeleted!");
	return Data->GetLinesForEditType(EVplTextBufferEditType::Delete);
}

TArray<SIdxRange> GetTextBufferLinesReplaced(const VplTextBufferDataOpaque* Data)
{
	ULANG_ASSERTF(Data != nullptr, "Invalid piece table pointer passed to GetTextBufferLinesReplaced!");
	return Data->GetLinesForEditType(EVplTextBufferEditType::ReplaceRange);
}

};	  // namespace VplTextBuffer
