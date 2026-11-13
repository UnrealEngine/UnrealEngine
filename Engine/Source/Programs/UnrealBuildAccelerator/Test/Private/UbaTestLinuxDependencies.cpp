// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaTest.h"
#include "UbaBinaryParser.h"

UBA_DEFINE_TEST_GROUP(LinuxDependencies, 50)

namespace uba
{
#if PLATFORM_LINUX
	UBA_TEST(LinuxDependencies, IncludeSystemImports)
	{
		struct Fixture
		{
			Elf64FileHeader header = {};
			Elf64ProgramHeader segments[2] = {};
			Elf64Dyn dynamic[6] = {};
			char strings[40] = "\0libc.so.6\0libstdc++.so.6\0libuba.so";
		} fixture;
		memcpy(fixture.header.e_ident, ELFMAG, SELFMAG);
		fixture.header.e_ident[EI_CLASS] = ELFCLASS64;
		fixture.header.e_ident[5] = 1; // Little endian
		fixture.header.e_ident[6] = 1; // ELF version
		fixture.header.e_type = 3; // Shared object
		fixture.header.e_machine = 62; // x86-64
		fixture.header.e_version = 1;
		fixture.header.e_ehsize = sizeof(Elf64FileHeader);
		fixture.header.e_phoff = offsetof(Fixture, segments);
		fixture.header.e_phentsize = sizeof(Elf64ProgramHeader);
		fixture.header.e_phnum = 2;
		fixture.segments[0].p_type = PT_LOAD;
		fixture.segments[0].p_vaddr = 0x400000;
		fixture.segments[0].p_filesz = sizeof(fixture);
		fixture.segments[0].p_memsz = sizeof(fixture);
		fixture.segments[1].p_type = PT_DYNAMIC;
		fixture.segments[1].p_offset = offsetof(Fixture, dynamic);
		fixture.segments[1].p_vaddr = 0x400000 + offsetof(Fixture, dynamic);
		fixture.segments[1].p_filesz = sizeof(fixture.dynamic);
		fixture.segments[1].p_memsz = sizeof(fixture.dynamic);
		fixture.dynamic[0] = {DT_STRTAB, {0x400000 + offsetof(Fixture, strings)}};
		fixture.dynamic[1] = {DT_STRSZ, {sizeof(fixture.strings)}};
		fixture.dynamic[2] = {DT_NEEDED, {1}};
		fixture.dynamic[3] = {DT_NEEDED, {1 + sizeof("libc.so.6")}};
		fixture.dynamic[4] = {DT_NEEDED, {1 + sizeof("libc.so.6") + sizeof("libstdc++.so.6")}};

		StringBuffer<> path;
		CHECK_TRUE(CreateTestFile(path, logger, testRootDir, TCV("runtime-imports.elf"), StringView((const char*)&fixture, sizeof(fixture))));
		auto cleanup = MakeGuard([&]() { DeleteFileW(path.data); });
		BinaryInfo info;
		StringBuffer<> error;
		for (bool includeSystem : {false, true})
		{
			u32 count = 0, found = 0, known = 0;
			auto onImport = [&](const tchar* name, bool isKnown, const tchar* const*)
			{
				++count;
				u32 bit = Equals(name, "libuba.so", false) ? 1 : Equals(name, "libc.so.6", false) ? 2 : Equals(name, "libstdc++.so.6", false) ? 4 : 8;
				found |= bit;
				if (isKnown)
					known |= bit;
			};
			CHECK_TRUE(includeSystem ? ParseBinary(path, {}, info, onImport, error, true) : ParseBinary(path, {}, info, onImport, error));
			CHECK_TRUE(count == (includeSystem ? 3u : 1u));
			CHECK_TRUE(found == (includeSystem ? 7u : 1u) && known == (includeSystem ? 6u : 0u));
		}
		return true;
	}
#endif
}
