// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Memory/MemoryFwd.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
class FUObjectPacketTocBase
{
public:
	using FMagic = uint32;

	struct FTocEntry;

	struct FLocation
	{
		bool		IsValid() const { return Size >= 0; }
		uint64		Offset;
		int64		Size = -1;
	};

	struct FMagicLocation
	{
		FMagic		Magic;
		FLocation	Location;
	};

	int32			Read(FMemoryView Data);
	uint32			Num() const;
	FMagicLocation	Get(uint32 Index) const;
	FLocation		Find(FMagic Magic) const;
	FMemoryView		Find(FMagic Magic, FMemoryView Data) const;

private:
	struct FMark
	{
		uint64		Offset : 61;
		uint64		PadSize : 3;
		char		Magic[3];
		uint8		SpanCount;
	};

	FLocation		GetLocation(uint32 Index) const;
	TArray<FMark>	Marks;
};



////////////////////////////////////////////////////////////////////////////////
class FUObjectPacketBuilder
{
	UE_NONCOPYABLE(FUObjectPacketBuilder);

public:
	class FSection;

	using FDestType = TArray64<uint8>;
	using FMagic = uint32;

	enum : uint8 { Version = 1 };

					FUObjectPacketBuilder(FDestType&);
					~FUObjectPacketBuilder();
	FSection		Enter(FMagic Magic);
	void			Finish();

private:
	friend FSection;

	struct FMark
	{
		uint64		Offset : 56;
		uint64		SpanCount : 5;
		uint64		PadSize : 3;
		FMagic		Magic;
	};

	FDestType*		Dest;
	TArray<FMark>	Marks;
};

////////////////////////////////////////////////////////////////////////////////
class FUObjectPacketBuilder::FSection
{
public:
				FSection()							= default;
				~FSection();
				FSection(const FSection& Rhs)		= delete;
				FSection(FSection&& Rhs)			{ Swap(Builder, Rhs.Builder); Swap(Index, Rhs.Index); }
	FSection&	operator = (const FSection& Rhs)	= delete;
	void		operator = (FSection&& Rhs)			{ Swap(Builder, Rhs.Builder); Swap(Index, Rhs.Index); }
	operator	FDestType& () const					{ check(Builder != nullptr); return *(Builder->Dest); }

private:
	friend FUObjectPacketBuilder;

	FUObjectPacketBuilder*	Builder = nullptr;
	uint32					Index = ~0u;
};

} // namespace UE::Ness
