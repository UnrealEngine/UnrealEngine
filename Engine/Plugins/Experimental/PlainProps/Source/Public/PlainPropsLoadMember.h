// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsLoad.h"

namespace PlainProps 
{

class FNestedRangeLoadIterator;
class FRangeLoader;
class FRangeBinding;
class FStructRangeLoadIterator;

struct FSchemaLoadHandle
{
	FStructSchemaId						LoadId;
	const FLoadBatch&					Batch;
};

// Usable via FMemberLoader or [ConstructAnd]LoadStruct()
struct FStructLoadView
{
	FSchemaLoadHandle					Schema;
	FByteReader							Values;
};

PLAINPROPS_API void	LoadStruct(void* Dst, FStructLoadView Src);
PLAINPROPS_API void	ConstructAndLoadStruct(void* Dst, FStructLoadView Src);

//////////////////////////////////////////////////////////////////////////

struct FRangeLoadSchema
{
	FMemberType						ItemType;
	FOptionalSchemaId				InnermostId;
	const FMemberType*				NestedItemTypes; // For nested ranges, can be out-of-bounds otherwise
	const FLoadBatch&				Batch;
};

using FStructRangeLoadView = TStructuralRangeView<FStructRangeLoadIterator>;
using FNestedRangeLoadView = TStructuralRangeView<FNestedRangeLoadIterator>;

class FRangeLoadView
{
public:
	FRangeLoadView(FRangeLoadSchema S, uint64 N, FMemoryView V) : Schema(S), NumItems(N), Values(V)  {}

	uint64								Num() const				{ return NumItems;}
	bool								IsEmpty() const			{ return NumItems == 0; }
	bool								IsLeafRange() const		{ return Schema.ItemType.GetKind() == EMemberKind::Leaf; }
	bool								IsStructRange() const	{ return Schema.ItemType.GetKind() == EMemberKind::Struct; }
	bool								IsNestedRange() const	{ return Schema.ItemType.GetKind() == EMemberKind::Range; }

	PLAINPROPS_API FLeafRangeView		AsLeaves() const;		// @pre IsLeafRange()
	PLAINPROPS_API FStructRangeLoadView	AsStructs() const;		// @pre IsStructRange()
	PLAINPROPS_API FNestedRangeLoadView	AsRanges() const;		// @pre IsNestedRange()

private:
	friend FRangeLoader;

	FRangeLoadSchema				Schema;
	uint64							NumItems;
	FMemoryView						Values;
};

PLAINPROPS_API void	LoadRange(void* Dst, FRangeLoadView Src, TConstArrayView<FRangeBinding> InnerBindings);

//////////////////////////////////////////////////////////////////////////

class FNestedRangeLoadIterator
{
	friend FNestedRangeLoadView;
	FRangeLoadSchema		Schema;
	FByteReader				ByteIt;
	FBitCacheReader			BitIt;

public:
	FNestedRangeLoadIterator(const FRangeLoadSchema& InSchema, FMemoryView Data)
	: Schema(InSchema) 
	, ByteIt(Data)
	{}

	PLAINPROPS_API FRangeLoadView	operator*() const;
	bool							operator!=(const FNestedRangeLoadIterator& Rhs) const { return ByteIt.Peek() != Rhs.ByteIt.Peek(); };
	PLAINPROPS_API void				operator++();
};

class FStructRangeLoadIterator
{
	friend FStructRangeLoadView;
	FSchemaLoadHandle		Schema;
	FByteReader				ByteIt;

public:
	FStructRangeLoadIterator(const FSchemaLoadHandle& InSchema, FMemoryView Data)
	: Schema(InSchema) 
	, ByteIt(Data)
	{}

	FStructLoadView operator*() const { return { Schema, FByteReader(ByteIt.PeekSkippableSlice()) }; }
	bool operator!=(const FStructRangeLoadIterator& Rhs) const { return ByteIt.Peek() != Rhs.ByteIt.Peek(); };
	void operator++() { (void)ByteIt.GrabSkippableSlice(); }
};

//////////////////////////////////////////////////////////////////////////

class FMemberLoader
{
public:
	explicit FMemberLoader(FStructLoadView Struct);

	bool					HasMore() const				{ return Reader.HasMore(); }
	
	FOptionalMemberId		PeekName() const			{ return Reader.PeekName(); }
	FOptionalMemberId		PeekNameUnchecked() const	{ return Reader.PeekNameUnchecked(); }
	EMemberKind				PeekKind() const			{ return Reader.PeekKind(); }
	FMemberType				PeekType() const			{ return Reader.PeekType(); }

	FLeafView				GrabLeaf()					{ return Reader.GrabLeaf(); }
	FRangeLoadView			GrabRange();				// @pre PeekKind() == EMemberKind::Range
	FStructLoadView			GrabStruct();				// @pre PeekKind() == EMemberKind::Struct

private:
	FMemberReader			Reader;
	const FStructSchemaId*	LoadIdIt;
	const FLoadBatch&		Batch;
};

} // namespace PlainProps