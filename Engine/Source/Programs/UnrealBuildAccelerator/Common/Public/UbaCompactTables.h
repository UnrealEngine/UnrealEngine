// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaHash.h"
#include "UbaHashMap.h"
#include "UbaMemory.h"

namespace uba
{
	struct BinaryReader;
	struct BinaryWriter;
	struct StringKey;

	class CompactPathTable
	{
	public:
		CompactPathTable(bool caseSensitive, u64 reservePathCount, u64 reserveSegmentCount);

		u32 Add(const tchar* str, u64 strLen);
		u32 Add(const tchar* str, u64 strLen, u32& outRequiredPathTableSize);
		u32 AddNoLock(const tchar* str, u64 strLen);

		void GetString(StringBufferBase& out, u64 offset) const;

		u8* GetMemory();
		u32 GetSize();
		bool GetCaseInsensitive();

		void ReadMem(BinaryReader& reader, bool populateLookup);
		void Swap(CompactPathTable& other);

		u64 GetPathCount() { return m_offsets.size(); }
		u64 GetSegmentCount() { return m_segmentOffsets.size(); }

	private:
		u32 InternalAdd(const tchar* str, const tchar* stringKeyString, u64 strLen);
		ReaderWriterLock m_lock;
		MemoryBlock m_pathTableMem;
		UnorderedMap<StringKey, u32> m_offsets;
		UnorderedMap<StringKey, u32> m_segmentOffsets;
		bool m_caseInsensitive;
	};

	class CompactCasKeyTable
	{
	public:
		CompactCasKeyTable(u64 reserveOffsetsCount = 1024);
		~CompactCasKeyTable();

		u32 Add(const CasKey& casKey, u64 stringOffset, u32& outRequiredCasTableSize);
		u32 AddNoLock(const CasKey& casKey, u64 stringOffset);

		template<typename Func>
		void TraverseOffsets(const CasKey& casKey, const Func& func) const;

		void GetKey(CasKey& outKey, u64 offset) const;
		void GetPathAndKey(StringBufferBase& outPath, CasKey& outKey, const CompactPathTable& pathTable, u64 offset) const;

		u8* GetMemory();
		u32 GetSize();
		ReaderWriterLock& GetLock() { return m_lock; }

		void ReadMem(BinaryReader& reader, bool populateLookup);
		void Swap(CompactCasKeyTable& other);

		u64 GetKeyCount() { return m_offsets.Size(); }

	private:
		u32* InternalAdd(const CasKey& casKey, u64 stringOffset, bool& outAdded);

		ReaderWriterLock m_lock;
		MemoryBlock m_casKeyTableMem;
		struct Value
		{
			union
			{
				u32* stringAndCasKeyOffsets;
				struct
				{
					u32 stringOffset;
					u32 casKeyOffset;
				} single;
			};
			u32 count; // If count is 1, single is set, otherwise stringAndCasKeyOffsets is allocated and contains two offsets per entry
		};

		HashMap<CasKey, Value, true> m_offsets;
	};


	template<typename Func>
	void CompactCasKeyTable::TraverseOffsets(const CasKey& casKey, const Func& func) const
	{
		const Value* valuePtr = m_offsets.Find(casKey);
		if (!valuePtr)
			return;
		const Value& value = *valuePtr;
		if (value.count == 1)
			func(value.single.casKeyOffset);
		else
			for (u32 i=1, e=value.count*2+1; i!=e; i+=2)
				func(value.stringAndCasKeyOffsets[i]);
	}
}
