// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Memory/MemoryView.h"

class FArchive;
class FLinkerLoad;
class FLinkerSave;
class FPackageOffsetTable;

namespace Ness::UE
{

class FUObjectPacket;

////////////////////////////////////////////////////////////////////////////////

inline consteval uint32 MakeMagic(const char (&Value)[4])
{
	return uint32(Value[0]) | (Value[1] << 8) | (Value[2] << 16);
}

struct FMagics
{
	enum { MagicSize = 3 };

	// Section magics.
	static constexpr uint32 Names		= MakeMagic("nam"); // Stable names
	static constexpr uint32 Schemas		= MakeMagic("sch"); // Schemas
	static constexpr uint32 Values		= MakeMagic("obj"); // Objects
	static constexpr uint32 ObjectMap	= MakeMagic("map"); // Object map
	static constexpr uint32 Defaults	= MakeMagic("def"); // Default instances
	static constexpr uint32 PropBags	= MakeMagic("bag"); // Property bags
	enum { MagicNum = 6 };

	// Mechanical magics.
	static constexpr uint32 SliceMarker	= MakeMagic("mrk"); // Per-object slice marker
	static constexpr uint32 End			= MakeMagic("end"); // Packet terminal
	static constexpr uint32 Footer		= MakeMagic("nss"); // ToC footer magic

	FMagics() = delete;
};

////////////////////////////////////////////////////////////////////////////////

class FUObjectPacketToc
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

	bool			Read(FMemoryView Data);
	uint32			Num() const;
	FMagicLocation	Get(uint32 Index) const;
	FLocation		Find(FMagic Magic) const;
	FMemoryView		Find(FMagic Magic, FMemoryView Data) const;

private:
	bool			Validate() const;
	FLocation		GetLocation(uint32 Index) const;
	mutable PTRINT	Start = 0;
	mutable PTRINT	End = 0;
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

	struct FMark;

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



////////////////////////////////////////////////////////////////////////////////
void			WriteUObjectPacket(FLinkerSave&, const FUObjectPacket&);
int64			FindUObjectPacket(const FLinkerLoad&);
FUObjectPacket	ReadUObjectPacket(const FLinkerSave&);
FUObjectPacket	ReadUObjectPacket(FLinkerLoad&, int64 Pos=-1);





////////////////////////////////////////////////////////////////////////////////
// Owns the serialized packet bytes and knows their section layout. Callers ask for a specific
// section (GetSchemas/GetValueStream/...); each accessor returns a fresh reader/view that is
// valid for as long as this packet is alive.
class FUObjectPacket
{
public:
	using FBufferType = TArray64<uint8>;

					FUObjectPacket() = default;
					FUObjectPacket(FBufferType&& Rhs);
					FUObjectPacket(FUObjectPacket&& Rhs) = default;
	FUObjectPacket& operator = (FUObjectPacket&& Rhs) = default;
	bool			IsValid() const			{ return !Data.IsEmpty(); }
	int64			GetSize() const			{ return IsValid() ? Data.Num() : -1ll; }
	operator		FBufferType& ()			{ return Data; }
	operator		FMemoryView () const	{ return FMemoryView(Data); }

	// Section accessors. Each returns a reader/view into the owned buffer positioned at that section.
	FMemoryView		GetSchemas() const;
	FMemoryView		GetNameStream() const;
	FMemoryView		GetValueStream() const;
	FMemoryView		GetObjectMapStream() const;
	FMemoryView		GetDefaultInstanceStream() const;
	FMemoryView		GetPropertyBagStream() const;

private:
					FUObjectPacket(const FUObjectPacket&) = delete;
					FUObjectPacket& operator = (const FUObjectPacket&) = delete;

	FBufferType			Data;
	FUObjectPacketToc	Toc;
};

} // namespace Ness::UE
