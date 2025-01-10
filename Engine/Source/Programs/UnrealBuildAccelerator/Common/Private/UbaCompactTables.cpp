// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaCompactTables.h"
#include "UbaBinaryReaderWriter.h"

namespace uba
{
	static constexpr u32 PathTableMaxSize = 128*1024*1024; // Max size for string memory
	static constexpr u32 CasKeyTableMaxSize = 256*1024*1024;
	static constexpr u32 CasKeyLookupInitialCount = 1024;
	static constexpr u32 CasKeyArrayMaxSize = 16;


	CompactPathTable::CompactPathTable(bool caseInsensitive, u64 reservePathCount, u64 reserveSegmentCount, u32 version)
	:	m_version(version)
	,	m_caseInsensitive(caseInsensitive)
	{
		m_offsets.Init(reservePathCount);
		m_segmentOffsets.Init(reserveSegmentCount);
	}

	u32 CompactPathTable::Add(const tchar* str, u64 strLen)
	{
		SCOPED_WRITE_LOCK(m_lock, lock);
		u32 res = AddNoLock(str, strLen);
		return res;
	}

	u32 CompactPathTable::Add(const tchar* str, u64 strLen, u32& outRequiredPathTableSize)
	{
		SCOPED_WRITE_LOCK(m_lock, lock);
		u32 res = AddNoLock(str, strLen);
		outRequiredPathTableSize = u32(m_pathTableMem.writtenSize);
		return res;
	}

	u32 CompactPathTable::AddNoLock(const tchar* str, u64 strLen)
	{
		if (!m_pathTableMem.memory)
			m_pathTableMem.Init(PathTableMaxSize);
		if (!m_pathTableMem.writtenSize)
			m_pathTableMem.AllocateNoLock(1, 1, TC("CompactPathTable"));

		const tchar* stringKeyString = str;
		StringBuffer<MaxPath> tempStringKeyStr;
		if (m_caseInsensitive)
			stringKeyString = tempStringKeyStr.Append(str).MakeLower().data;

		return InternalAdd(str, stringKeyString, strLen);
	}

	void CompactPathTable::AddCommonStringSegments()
	{
		const tchar* commonSegments1[] =
		{
			TC("h"),
			TC("cpp"),
			TC("inl"),
			TC("obj"),
			TC("o"),
			TC("c"),
			TC("lib"),
			TC("rsp"),
			TC("dep"),
			TC("json"),
			TC("sarif"),
			TC("d"),
			TC("gen"),
			TC("generated"),
			TC("init"),
			TC("ispc"),
			// If adding more we want these
		};
		// 68 bytes used

		const tchar* commonSegments2[] =
		{
			TC("H"),
			TC("0"),
			TC("1"),
			TC("2"),
			TC("3"),
			TC("Definitions"),
			TC("Private"),
			TC("Shared"),
			TC("Public"),
			TC("Inc"),
			TC("UHT"),
			TC("x64"),
			TC("res"),
		};
		// 124 bytes used

		if (!m_pathTableMem.memory)
			m_pathTableMem.Init(PathTableMaxSize);
		if (!m_pathTableMem.writtenSize)
			m_pathTableMem.AllocateNoLock(1, 1, TC("CompactPathTable"));

		auto addSegments = [this](const tchar** segments, u64 segmentCount)
			{
				for (const tchar** it=segments, **itEnd=it+segmentCount; it!=itEnd; ++it)
				{
					const tchar* seg = *it;
					u32 segLen = TStrlen(seg);
					u64 writtenSize = m_pathTableMem.writtenSize;
					BinaryWriter writer((u8*)m_pathTableMem.AllocateNoLock(segLen+1, 1, TC("CompactPathTable")), 0, segLen+1);
					StringKey segmentKey = ToStringKeyNoCheck(seg, segLen);
					u32& strOffset = m_segmentOffsets.Insert(segmentKey);
					strOffset = u32(writtenSize);
					writer.WriteString(seg, segLen);
				}
			};

		addSegments(commonSegments1, sizeof_array(commonSegments1));
		if (m_version >= 4)
			addSegments(commonSegments2, sizeof_array(commonSegments2));
		m_commonSize = u32(m_pathTableMem.writtenSize);
	}

	u32 CompactPathTable::InternalAdd(const tchar* str, const tchar* stringKeyString, u64 strLen)
	{
		StringKey key = ToStringKeyNoCheck(stringKeyString, strLen);
		bool added = false;
		u32 offsetIndex = m_offsets.InsertIndex(key, added); // m_offsets might re-allocate so we need to track index instead
		if (!added)
			return m_offsets.GetValueFromIndex(offsetIndex);
			
		const tchar* seg = str;
		u32 parentOffset = 0;
		
		if (m_version >= 3)
		{
			tchar parentSeparator = 0;
			for (const tchar* it = str + strLen - 1; it > str; --it)
			{
				if (*it != PathSeparator && *it != '.')
					continue;
				parentOffset = InternalAdd(str, stringKeyString, it - str);
				parentSeparator = *it;
				seg = it + 1;
				break;
			}

			u64 segLen = strLen - (seg - str);
			u32& offset = m_offsets.GetValueFromIndex(offsetIndex);

			StringKey segmentKey = ToStringKeyNoCheck(seg, segLen);
			added = false;
			u32& strOffset = m_segmentOffsets.Insert(segmentKey, added);
			if (added)
			{
				offset = u32(m_pathTableMem.writtenSize);
				u32 parentRelativeOffset = ((offset - parentOffset) << 1) + (parentSeparator == '.');

				// Put string directly after current element and set segment offset to 0
				u64 bytesForString = GetStringWriteSize(seg, segLen);
				u8 bytesForParent = Get7BitEncodedCount(parentRelativeOffset);
				u64 memSize = bytesForParent + 1 + bytesForString;
			
				BinaryWriter writer((u8*)m_pathTableMem.AllocateNoLock(memSize, 1, TC("CompactPathTable")), 0, memSize);
				writer.Write7BitEncoded(parentRelativeOffset);
				writer.Write7BitEncoded(0);
				writer.WriteString(seg, segLen);
				strOffset = offset + bytesForParent + 1;
				return offset;
			}

			offset = u32(m_pathTableMem.writtenSize);
			u32 parentRelativeOffset = ((offset - parentOffset) << 1) + (parentSeparator == '.');

			u8 bytesForParent = Get7BitEncodedCount(parentRelativeOffset);
			u64 memSize = bytesForParent + Get7BitEncodedCount(strOffset);
			BinaryWriter writer((u8*)m_pathTableMem.AllocateNoLock(memSize, 1, TC("CompactPathTable")), 0, memSize);
			writer.Write7BitEncoded(parentRelativeOffset);
			writer.Write7BitEncoded(strOffset);
			return offset;
		}

		if (m_version >= 2)
		{
			for (const tchar* it = str + strLen - 1; it > str; --it)
			{
				if (*it != PathSeparator && *it != '.')
					continue;

				parentOffset = InternalAdd(str, stringKeyString, it - str);

				parentOffset = (parentOffset << 1);
				if (*it == '.')
					++parentOffset;


				seg = it + 1;
				break;
			}
		}
		else
		{
			for (const tchar* it = str + strLen - 1; it > str; --it)
			{
				if (*it != PathSeparator)
					continue;
				parentOffset = InternalAdd(str, stringKeyString, it - str);
				seg = it + 1;
				break;
			}
		}

		u64 segLen = strLen - (seg - str);
		u8 bytesForParent = Get7BitEncodedCount(parentOffset);

		u32& offset = m_offsets.GetValueFromIndex(offsetIndex);

		StringKey segmentKey = ToStringKeyNoCheck(seg, segLen);
		added = false;
		u32& strOffset = m_segmentOffsets.Insert(segmentKey, added);
		if (added)
		{
			// Put string directly after current element and set segment offset to 0
			u64 bytesForString = GetStringWriteSize(seg, segLen);
			u64 memSize = bytesForParent + 1 + bytesForString;
			u8* mem = (u8*)m_pathTableMem.AllocateNoLock(memSize, 1, TC("CompactPathTable"));
			BinaryWriter writer(mem, 0, memSize);
			writer.Write7BitEncoded(parentOffset);
			writer.Write7BitEncoded(0);
			writer.WriteString(seg, segLen);
			offset = u32(mem - m_pathTableMem.memory);
			strOffset = offset + bytesForParent + 1;
			return offset;
		}

		#if 0
		StringBuffer<> temp;
		BinaryReader reader(m_pathTableMem.memory, insres2.first->second, 1000);
		reader.ReadString(temp);
		UBA_ASSERT(temp.count == segLen && wcsncmp(temp.data, seg, segLen) == 0);
		#endif

		u64 memSize = bytesForParent + Get7BitEncodedCount(strOffset);
		u8* mem = (u8*)m_pathTableMem.AllocateNoLock(memSize, 1, TC("CompactPathTable"));
		BinaryWriter writer(mem, 0, memSize);
		writer.Write7BitEncoded(parentOffset);
		writer.Write7BitEncoded(strOffset);
		offset = u32(mem - m_pathTableMem.memory);
		return offset;
	}

	bool CompactPathTable::GetString(StringBufferBase& out, u64 offset) const
	{
		#if UBA_DEBUG
		{
			SCOPED_READ_LOCK(const_cast<CompactPathTable*>(this)->m_lock, lock)
			UBA_ASSERTF(offset < m_pathTableMem.writtenSize, TC("Reading path key from offset %llu which is out of bounds (Max %llu)"), offset, m_pathTableMem.writtenSize);
		}
		#endif

		enum { MaxSegments = 50 }; // This number is arbitrary.. don't know how many folders/dots deep something can be. We want it to be as low as possible to catch corrupt tables
		u32 offsets[MaxSegments + 1];
		bool separators[MaxSegments + 1];
		offsets[0] = u32(offset);
		u32 offsetCount = 0;

		BinaryReader reader(m_pathTableMem.memory, offset, m_pathTableMem.writtenSize);

		if (m_version >= 3)
		{
			offsetCount = 1;
			while (true)
			{
				UBA_ASSERT(offsetCount < sizeof_array(offsets));
				reader.SetPosition(offset);
				u64 parentRelativeOffset = reader.Read7BitEncoded();
				separators[offsetCount] = parentRelativeOffset & 1;
				parentRelativeOffset >>= 1;
				if (parentRelativeOffset == offset || offsetCount == MaxSegments)
					break;
				offset -= parentRelativeOffset;
				offsets[offsetCount] = u32(offset);
				++offsetCount;
			}
		}
		else
		{
			while (offset || offsetCount == MaxSegments)
			{
				++offsetCount;
				UBA_ASSERT(offsetCount < sizeof_array(offsets));
				reader.SetPosition(offset);
				offset = (u32)reader.Read7BitEncoded();
				separators[offsetCount] = 0;
				if (m_version >= 2)
				{
					separators[offsetCount] = offset & 1;
					offset >>= 1;
				}
				offsets[offsetCount] = u32(offset);
			}
		}
		if (offsetCount == MaxSegments)
			return false;

		{
			bool isFirst = true;
			for (u32 i=offsetCount;i; --i)
			{
				reader.SetPosition(offsets[i-1]);
				reader.Read7BitEncoded();
				u32 strOffset = u32(reader.Read7BitEncoded());
				if (strOffset != 0)
					reader.SetPosition(strOffset);

				if (!isFirst)
					out.Append(separators[i] ? '.' : PathSeparator);
				isFirst = false;
				reader.ReadString(out);
			}
		}
		return true;
	}

	u8* CompactPathTable::GetMemory()
	{
		return m_pathTableMem.memory;
	}

	u32 CompactPathTable::GetSize()
	{
		SCOPED_READ_LOCK(m_lock, lock2)
		return u32(m_pathTableMem.writtenSize);
	}

	u32 CompactPathTable::GetCommonSize()
	{
		return m_commonSize;
	}

	bool CompactPathTable::GetCaseInsensitive()
	{
		return m_caseInsensitive;
	}

	u32 CompactPathTable::GetVersion()
	{
		return m_version;
	}

	bool CompactPathTable::ReadMem(BinaryReader& reader, bool populateLookup)
	{
		if (!m_pathTableMem.memory)
			m_pathTableMem.Init(PathTableMaxSize);

		u64 writtenSize = m_pathTableMem.writtenSize;
		u64 left = reader.GetLeft();
		void* mem = m_pathTableMem.AllocateNoLock(left, 1, TC("CompactPathTable"));
		reader.ReadBytes(mem, left);

		if (!populateLookup)
			return true;

		BinaryReader reader2(m_pathTableMem.memory, writtenSize, m_pathTableMem.writtenSize);
		if (!writtenSize)
			reader2.Skip(1);

		while (reader2.GetLeft())
		{
			u32 offset = u32(reader2.GetPosition());
			reader2.Read7BitEncoded();
			u64 stringOffset = reader2.Read7BitEncoded();
			if (!stringOffset)
			{
				u32 strOffset = u32(reader2.GetPosition());
				StringBuffer<> seg;
				reader2.ReadString(seg);
				m_segmentOffsets.Insert(ToStringKeyNoCheck(seg.data, seg.count)) = strOffset;
			}
			StringBuffer<> str;
			if (!GetString(str, offset))
				return false;
			if (m_caseInsensitive)
				str.MakeLower();
			m_offsets.Insert(ToStringKeyNoCheck(str.data, str.count)) = offset;
		}
		return true;
	}

	u8* CompactPathTable::BeginCommit(u64 size)
	{
		if (!m_pathTableMem.memory)
			m_pathTableMem.Init(PathTableMaxSize);
		m_pathTableMem.ReserveNoLock(size, TC("CompactPathTable::BeginCommit"));
		return (u8*)m_pathTableMem.memory + m_pathTableMem.writtenSize;
	}

	void CompactPathTable::EndCommit(u8* data, u64 written)
	{
		m_pathTableMem.AllocateNoLock(written, 1, TC("CompactPathTable::EndCommit"));
	}

	void CompactPathTable::Swap(CompactPathTable& other)
	{
		m_offsets.Swap(other.m_offsets);
		m_segmentOffsets.Swap(other.m_segmentOffsets);
		m_pathTableMem.Swap(other.m_pathTableMem);
		bool ci = m_caseInsensitive;
		m_caseInsensitive = other.m_caseInsensitive;
		other.m_caseInsensitive = ci;
	}

	CompactCasKeyTable::CompactCasKeyTable(u64 reserveOffsetsCount)
	{
		if (reserveOffsetsCount)
			m_offsets.Init(reserveOffsetsCount);
	}

	CompactCasKeyTable::~CompactCasKeyTable()
	{
		if (m_offsets.IsInitialized())
			for (auto i = m_offsets.ValuesBegin(), e = m_offsets.ValuesEnd(); i!=e; ++i)
			{
				if (i->count > CasKeyArrayMaxSize)
					delete i->stringLookup;
				else if (i->count > 1)
					delete[] i->array;
			}
	}

	u32 CompactCasKeyTable::Add(const CasKey& casKey, u64 stringOffset, u32& outRequiredCasTableSize)
	{
		SCOPED_WRITE_LOCK(m_lock, lock2)
		if (!m_casKeyTableMem.memory)
			m_casKeyTableMem.Init(CasKeyTableMaxSize);
		if (!m_offsets.IsInitialized())
			m_offsets.Init(CasKeyLookupInitialCount);

		bool added = false;
		u32* casKeyOffset = InternalAdd(casKey, stringOffset, added);

		if (added)
		{
			u8 bytesForStringOffset = Get7BitEncodedCount(stringOffset);
			u8* mem = (u8*)m_casKeyTableMem.AllocateNoLock(bytesForStringOffset + sizeof(CasKey), 1, TC("CompactCasKeyTable"));
			BinaryWriter writer(mem, 0, 1000);
			writer.Write7BitEncoded(stringOffset);
			writer.WriteCasKey(casKey);
			*casKeyOffset = u32(mem - m_casKeyTableMem.memory);
			outRequiredCasTableSize = (u32)m_casKeyTableMem.writtenSize;
		}
		else
		{
			BinaryReader reader(m_casKeyTableMem.memory, *casKeyOffset, ~0u);
			reader.Read7BitEncoded();
			outRequiredCasTableSize = Max(outRequiredCasTableSize, u32(reader.GetPosition() + sizeof(CasKey)));
		}
		return *casKeyOffset;
	}

	u32 CompactCasKeyTable::AddNoLock(const CasKey& casKey, u64 stringOffset)
	{
		if (!m_casKeyTableMem.memory)
			m_casKeyTableMem.Init(CasKeyTableMaxSize);
		if (!m_offsets.IsInitialized())
			m_offsets.Init(CasKeyLookupInitialCount);

		bool added = false;
		u32* casKeyOffset = InternalAdd(casKey, stringOffset, added);
		if (added)
		{
			u8 bytesForStringOffset = Get7BitEncodedCount(stringOffset);
			u8* mem = (u8*)m_casKeyTableMem.AllocateNoLock(bytesForStringOffset + sizeof(CasKey), 1, TC("CompactCasKeyTable"));
			BinaryWriter writer(mem, 0, 1000);
			writer.Write7BitEncoded(stringOffset);
			writer.WriteCasKey(casKey);
			*casKeyOffset = u32(mem - m_casKeyTableMem.memory);
		}
		return *casKeyOffset;
	}

	u32 NextPow2(u32 v)
	{
		v--;
		v |= v >> 1;
		v |= v >> 2;
		v |= v >> 4;
		v |= v >> 8;
		v |= v >> 16;
		v++;
		return v;
	}


	u32* CompactCasKeyTable::InternalAdd(const CasKey& casKey, u64 stringOffset, bool& outAdded)
	{
		bool added = false;
		Value& value = m_offsets.Insert(casKey, added);
		if (added)
		{
			value.count = 1;
			value.single.stringOffset = u32(stringOffset);
			outAdded = true;
			return &value.single.casKeyOffset;
		}
		
		if (value.count == 1)
		{
			if (value.single.stringOffset == stringOffset)
				return &value.single.casKeyOffset;

			auto newOffsets = new StringAndKey[2];
			newOffsets[0].stringOffset = value.single.stringOffset;
			newOffsets[0].casKeyOffset = value.single.casKeyOffset;
			newOffsets[1].stringOffset = u32(stringOffset);
			value.array = newOffsets;
			value.count = 2;
			outAdded = true;
			return &newOffsets[1].casKeyOffset;
		}

		if (value.count <= CasKeyArrayMaxSize)
		{
			for (u32 i=0, e=value.count; i!=e; ++i)
				if (value.array[i].stringOffset == stringOffset)
					return &value.array[i].casKeyOffset;

			outAdded = true;

			u32 index = value.count;
			u32 newCount = index + 1;

			if (newCount <= CasKeyArrayMaxSize)
			{
				u32 capacity = NextPow2(index);
				u32 newCapacity = NextPow2(newCount);

				if (capacity == newCapacity)
				{
					value.array[index].stringOffset = u32(stringOffset);
					value.count = newCount;
					return &value.array[index].casKeyOffset;
				}

				auto newArray = new StringAndKey[newCapacity];
				memcpy(newArray, value.array, index*sizeof(StringAndKey));

				newArray[index].stringOffset = u32(stringOffset);
				delete[] value.array;
				value.array = newArray;
				value.count = newCount;
				return &newArray[index].casKeyOffset;
			}

			auto& lookup = *new UnorderedMap<u32, u32>();
			for (u32 i=0, e=value.count; i!=e; ++i)
				lookup[value.array[i].stringOffset] = value.array[i].casKeyOffset;
			delete[] value.array;

			value.stringLookup = &lookup;
			value.count = newCount;

			return &lookup[u32(stringOffset)];
		}

		auto& lookup = *value.stringLookup;
		auto insres = lookup.try_emplace(u32(stringOffset));
		outAdded = insres.second;
		return &insres.first->second;
	}

	void CompactCasKeyTable::GetKey(CasKey& outKey, u64 offset) const
	{
		BinaryReader reader(m_casKeyTableMem.memory, offset, ~0u);
		reader.Read7BitEncoded();
		outKey = reader.ReadCasKey();
	}

	bool CompactCasKeyTable::GetPathAndKey(StringBufferBase& outPath, CasKey& outKey, const CompactPathTable& pathTable, u64 offset) const
	{
		#if UBA_DEBUG
		{
			SCOPED_READ_LOCK(const_cast<CompactCasKeyTable*>(this)->m_lock, lock)
			UBA_ASSERTF(offset + sizeof(CasKey) < m_casKeyTableMem.writtenSize, TC("Reading cas key from offset %llu which is out of bounds (Max %llu)"), offset + sizeof(CasKey), m_casKeyTableMem.writtenSize);
		}
		#endif

		BinaryReader reader(m_casKeyTableMem.memory, offset, ~0u);
		u32 stringOffset = (u32)reader.Read7BitEncoded();
		outKey = reader.ReadCasKey();
		return pathTable.GetString(outPath, stringOffset);
	}

	u8* CompactCasKeyTable::GetMemory()
	{
		return m_casKeyTableMem.memory;
	}

	u32 CompactCasKeyTable::GetSize()
	{
		SCOPED_READ_LOCK(m_lock, lock2)
		return u32(m_casKeyTableMem.writtenSize);
	}

	void CompactCasKeyTable::ReadMem(BinaryReader& reader, bool populateLookup)
	{
		if (!m_casKeyTableMem.memory)
			m_casKeyTableMem.Init(CasKeyTableMaxSize);
		if (!m_offsets.IsInitialized())
			m_offsets.Init(CasKeyLookupInitialCount);

		u64 writtenSize = m_casKeyTableMem.writtenSize;

		u64 left = reader.GetLeft();
		void* mem = m_casKeyTableMem.AllocateNoLock(left, 1, TC("CompactCasKeyTable"));
		reader.ReadBytes(mem, left);

		if (!populateLookup)
			return;

		BinaryReader reader2(m_casKeyTableMem.memory, writtenSize, m_casKeyTableMem.writtenSize);
		while (reader2.GetLeft())
		{
			u32 offset = u32(reader2.GetPosition());
			u64 stringOffset = reader2.Read7BitEncoded();
			CasKey casKey = reader2.ReadCasKey();
			bool added = false;
			u32* casKeyOffset = InternalAdd(casKey, stringOffset, added);
			UBA_ASSERT(added);
			*casKeyOffset = offset;
		}
	}

	u8* CompactCasKeyTable::BeginCommit(u64 size)
	{
		if (!m_casKeyTableMem.memory)
			m_casKeyTableMem.Init(CasKeyTableMaxSize);
		if (!m_offsets.IsInitialized())
			m_offsets.Init(CasKeyLookupInitialCount);
		m_casKeyTableMem.ReserveNoLock(size, TC("CompactCasKeyTable::BeginCommit"));
		return (u8*)m_casKeyTableMem.memory + m_casKeyTableMem.writtenSize;
	}

	void CompactCasKeyTable::EndCommit(u8* data, u64 written)
	{
		m_casKeyTableMem.AllocateNoLock(written, 1, TC("CompactCasKeyTable::EndCommit"));
	}

	void CompactCasKeyTable::Debug(const CompactPathTable& pathTable)
	{
		#if 0
		for (auto vi=m_offsets.ValuesBegin(), ve=m_offsets.ValuesEnd(); vi!=ve; ++vi)
		{
			auto& value = *vi;
			if (value.count < 2)
				continue;

			if (value.count <= CasKeyArrayMaxSize)
			{
				printf("COUNT: %u\n", value.count);
				for (u32 i=0, e=value.count; i!=e; ++i)
				{
					StringBuffer<> str;
					pathTable.GetString(str, value.array[i].stringOffset);
					wprintf(L"   %s\n", str.data);
				}
			}
			else
			{
				printf("COUNT: %u\n", u32(value.stringLookup->size()));
				for (auto& kv : *value.stringLookup)
				{
					StringBuffer<> str;
					pathTable.GetString(str, kv.first);
					wprintf(L"   %s\n", str.data);
				}
			}
		}
		#endif
	}

	void CompactCasKeyTable::Swap(CompactCasKeyTable& other)
	{
		m_offsets.Swap(other.m_offsets);
		m_casKeyTableMem.Swap(other.m_casKeyTableMem);
	}
}
