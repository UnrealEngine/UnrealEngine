// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaTestObjectFile.h"
#include "UbaElf.h"
#include "UbaHash.h"
#include "UbaObjectFile.h"

namespace uba
{
	UBA_DEFINE_TEST_GROUP(ObjectFile, 8);

	Vector<u8> MakeDirectiveObj(const char* directives)
	{
		u32 directivesSize = u32(strlen(directives));
		u32 rawOffset = sizeof(TestCoffHeader) + sizeof(TestCoffSection);
		u32 symbolTableOffset = rawOffset + directivesSize + 1; // Terminator after the directives, the parser scans them as a C string
		Vector<u8> data;
		data.resize(symbolTableOffset + 4); // No symbols, just the size field of an empty string table

		TestCoffHeader header;
		header.sectionCount = 1;
		header.symbolTableOffset = symbolTableOffset;
		WriteTest(data, 0, header);

		TestCoffSection section;
		memcpy(section.name, ".drectve", 8);
		section.rawOffset = rawOffset;
		section.rawSize = directivesSize;
		section.flags = 0x00100A00; // IMAGE_SCN_LNK_INFO | IMAGE_SCN_LNK_REMOVE | IMAGE_SCN_ALIGN_1BYTES
		WriteTest(data, sizeof(header), section);

		memcpy(data.data() + rawOffset, directives, directivesSize);
		u32 stringTableSize = 4;
		WriteTest(data, symbolTableOffset, stringTableSize);
		return data;
	}

	namespace
	{
		const ExportInfo* FindExport(const UnorderedExports& exports, const char* name)
		{
			auto findIt = exports.find(ToStringKeyRaw(name, strlen(name)));
			return findIt != exports.end() ? &findIt->second : nullptr;
		}

		struct ExpectedExport { const char* name; bool isData; };

		bool CheckExports(LoggerWithWriter& logger, const UnorderedExports& exports, const ExpectedExport* expected, u32 expectedCount)
		{
			CHECK_TRUE(exports.size() == expectedCount);
			for (u32 i = 0; i != expectedCount; ++i)
			{
				const ExportInfo* info = FindExport(exports, expected[i].name);
				CHECK_TRUEF(info != nullptr, TC("Export %S missing"), expected[i].name);
				CHECK_TRUEF(info->symbol == expected[i].name, TC("Export %S name mismatch: %S"), expected[i].name, info->symbol.c_str());
				CHECK_TRUEF((info->isData != 0) == expected[i].isData, TC("Export %S isData mismatch: %u"), expected[i].name, u32(info->isData));
			}
			return true;
		}
	}

	UBA_TEST(ObjectFile, CoffExportDirectives)
	{
		(void)subCtx;

		Vector<u8> obj = MakeDirectiveObj("   /DEFAULTLIB:\"libcmt\" /EXPORT:\"?data@@3HA\",DATA /EXPORT:\"?func@@YAXXZ\" /EXPORT:bare,DATA /EXPORT:\"?lower@@3HA\",data /EXPORT:priv,PRIVATE /EXPORT:\"?ord@@3HA\",@5,NONAME,DATA /EXPORT:last,DATA");
		ObjectFile* objectFile = ObjectFile::Parse(logger, ObjectFileParseMode_All, obj.data(), obj.size(), TC("directives.obj"));
		CHECK_TRUE(objectFile != nullptr);
		auto deleteObjectFile = MakeGuard([&]() { delete objectFile; });

		const ExpectedExport expected[] =
		{
			{ "?data@@3HA", true },
			{ "?func@@YAXXZ", false },
			{ "bare", true },
			{ "?lower@@3HA", true },
			{ "priv", false },
			{ "?ord@@3HA", true },
			{ "last", true },
		};
		return CheckExports(logger, objectFile->GetExplicitExports(), expected, sizeof(expected) / sizeof(expected[0]));
	}

	UBA_TEST(ObjectFile, CoffExportsObjDataFlag)
	{
		(void)subCtx;

		// Simulate an older .exi file that lost DATA when parsing a quoted export.
		std::string dataSym = "?data@@3HA";
		std::string funcSym = "?func@@YAXXZ";
		StringKey dataKey = ToStringKeyRaw(dataSym.data(), dataSym.size());
		StringKey funcKey = ToStringKeyRaw(funcSym.data(), funcSym.size());

		AllExports allExports;
		allExports.try_emplace(dataKey, ExportInfo{ dataSym, 1, 0 });
		allExports.try_emplace(funcKey, ExportInfo{ funcSym, 0, 1 });
		AllExports explicitExports;
		explicitExports.try_emplace(dataKey, ExportInfo{ dataSym, 0, 0 });
		explicitExports.try_emplace(funcKey, ExportInfo{ funcSym, 0, 1 });
		AllExternalImports externalImports;
		AllInternalImports internalImports;
		ExtraExports extraExports;

		StringBuffer<> path;
		path.Append(testRootDir).Append(TCV("exports.obj"));
		CHECK_TRUE(ObjectFile::CreateExtraFile(logger, path, TCV("TestModule"), TCV("Win64"), externalImports, internalImports, allExports, explicitExports, extraExports, true));

		ObjectFile* objectFile = ObjectFile::OpenAndParse(logger, ObjectFileParseMode_All, path.data);
		CHECK_TRUE(objectFile != nullptr);
		auto deleteObjectFile = MakeGuard([&]() { delete objectFile; });

		const ExpectedExport expected[] =
		{
			{ "?data@@3HA", true },
			{ "?func@@YAXXZ", false },
		};
		return CheckExports(logger, objectFile->GetExplicitExports(), expected, sizeof(expected) / sizeof(expected[0]));
	}

	UBA_TEST(ObjectFile, ElfDataExportAlignment)
	{
		(void)subCtx;

		// A relocatable object with an over-aligned global at the start of its section, a global partway into a
		// section, a common symbol, a global whose section index is in the extended index table, and a function.
		struct TestElfSym { u32 name; u8 info; u8 other; u16 section; u64 value; u64 size; };
		static_assert(sizeof(TestElfSym) == 24);
		constexpr u8 Global = 1 << 4;
		constexpr u8 Object = 1;
		constexpr u8 Func = 2;
		constexpr u32 NoBits = 8; // SHT_NOBITS

		const char sectionNames[] = "\0.shstrtab\0.strtab\0.symtab\0.symtab_shndx\0.bss.Big\0.data.Mixed";
		const char symbolNames[] = "\0Big\0Mixed\0Common\0Extended\0Function";
		const TestElfSym symbols[] =
		{
			{},
			{ 1, Global | Object, 0, 6, 0, 256 },
			{ 5, Global | Object, 0, 7, 16, 8 },
			{ 11, Global | Object, 0, 0xfff2, 32, 8 },
			{ 18, Global | Object, 0, 0xffff, 0, 512 },
			{ 27, Global | Func, 0, 7, 0, 4 },
		};
		const u32 extendedIndices[] = { 0, 0, 0, 0, 6, 0 };

		constexpr u32 SectionCount = 8;
		u64 sectionNamesOffset = sizeof(Elf64FileHeader) + SectionCount * sizeof(Elf64SectionHeader);
		u64 symbolNamesOffset = sectionNamesOffset + sizeof(sectionNames);
		u64 symbolsOffset = (symbolNamesOffset + sizeof(symbolNames) + 7) & ~7ull;
		u64 extendedIndicesOffset = symbolsOffset + sizeof(symbols);
		Vector<u8> obj;
		obj.resize(extendedIndicesOffset + sizeof(extendedIndices));

		Elf64FileHeader header = {};
		memcpy(header.e_ident, ELFMAG, SELFMAG);
		header.e_ident[EI_CLASS] = ELFCLASS64;
		header.e_ident[5] = 1; // Little endian
		header.e_ident[6] = 1; // Version
		header.e_type = 1; // Relocatable
		header.e_machine = 62; // x86-64
		header.e_version = 1;
		header.e_shoff = sizeof(Elf64FileHeader);
		header.e_ehsize = sizeof(Elf64FileHeader);
		header.e_shentsize = sizeof(Elf64SectionHeader);
		header.e_shnum = SectionCount;
		header.e_shstrndx = 1;
		WriteTest(obj, 0, header);

		auto writeSection = [&](u32 index, u32 name, u32 type, u64 offset, u64 size, u32 link, u64 alignment, u64 entrySize)
			{
				Elf64SectionHeader section = {};
				section.sh_name = name;
				section.sh_type = type;
				section.sh_offset = offset;
				section.sh_size = size;
				section.sh_link = link;
				section.sh_addralign = alignment;
				section.sh_entsize = entrySize;
				WriteTest(obj, sizeof(Elf64FileHeader) + index * sizeof(Elf64SectionHeader), section);
			};
		writeSection(1, 1, SHT_STRTAB, sectionNamesOffset, sizeof(sectionNames), 0, 1, 0);
		writeSection(2, 11, SHT_STRTAB, symbolNamesOffset, sizeof(symbolNames), 0, 1, 0);
		writeSection(3, 19, SHT_SYMTAB, symbolsOffset, sizeof(symbols), 2, 8, sizeof(TestElfSym));
		writeSection(4, 27, SHT_SYMTAB_SHNDX, extendedIndicesOffset, sizeof(extendedIndices), 3, 4, sizeof(u32));
		writeSection(5, 0, NoBits, 0, 0, 0, 1, 0);
		writeSection(6, 41, NoBits, 0, 768, 0, 128, 0);
		writeSection(7, 50, SHT_PROGBITS, 0, 0, 0, 64, 0);
		memcpy(obj.data() + sectionNamesOffset, sectionNames, sizeof(sectionNames));
		memcpy(obj.data() + symbolNamesOffset, symbolNames, sizeof(symbolNames));
		memcpy(obj.data() + symbolsOffset, symbols, sizeof(symbols));
		memcpy(obj.data() + extendedIndicesOffset, extendedIndices, sizeof(extendedIndices));

		ObjectFile* objectFile = ObjectFile::Parse(logger, ObjectFileParseMode_All, obj.data(), obj.size(), TC("aligned.o"));
		CHECK_TRUE(objectFile != nullptr);
		auto deleteObjectFile = MakeGuard([&]() { delete objectFile; });

		struct ExpectedAlignment { const char* name; bool isData; u32 alignment; };
		const ExpectedAlignment expected[] =
		{
			{ "Big", true, 128 },
			{ "Mixed", true, 16 },
			{ "Common", true, 32 },
			{ "Extended", true, 128 },
			{ "Function", false, 0 },
		};
		for (const ExpectedAlignment& e : expected)
		{
			const ExportInfo* info = FindExport(objectFile->GetExports(), e.name);
			CHECK_TRUEF(info != nullptr, TC("Export %S missing"), e.name);
			CHECK_TRUEF((info->isData != 0) == e.isData, TC("Export %S isData mismatch: %u"), e.name, u32(info->isData));
			CHECK_TRUEF(info->alignment == e.alignment, TC("Export %S alignment %u, expected %u"), e.name, info->alignment, e.alignment);
		}
		return true;
	}
}
