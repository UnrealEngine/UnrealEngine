// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaBinaryParser.h"
#include "UbaSession.h"
#include "UbaStorageServer.h"

#if PLATFORM_LINUX
#include "UbaNetworkBackendMemory.h"
#include "UbaNetworkMessage.h"
#include "UbaSessionServer.h"
#include <limits.h>
#endif

UBA_DEFINE_TEST_GROUP(LinuxDependencies, 50)

namespace uba
{
#if PLATFORM_LINUX
	template<u32 DynamicCount = 16, u32 StringSize = 512, typename Imports = std::initializer_list<const char*>>
	static bool CreateElfImports(StringBufferBase& path, LoggerWithWriter& logger, StringView root, StringView name, const Imports& imports, const char* searchPath = nullptr, const char* runPath = nullptr)
	{
		struct Fixture
		{
			Elf64FileHeader header = {};
			Elf64ProgramHeader segments[2] = {};
			Elf64Dyn dynamic[DynamicCount] = {};
			char strings[StringSize] = {};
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
		u32 dynamicCount = 2, stringSize = 1;
		auto add = [&](u64 tag, const char* value)
		{
			u32 size = u32(strlen(value)) + 1;
			CHECK_TRUE(dynamicCount + 1 < sizeof_array(fixture.dynamic) && size <= sizeof(fixture.strings) - stringSize);
			fixture.dynamic[dynamicCount++] = {s64(tag), {stringSize}};
			memcpy(fixture.strings + stringSize, value, size);
			stringSize += size;
			return true;
		};
		for (const char* import : imports)
			CHECK_TRUE(add(DT_NEEDED, import));
		if (searchPath)
			CHECK_TRUE(add(DT_RPATH, searchPath));
		if (runPath)
			CHECK_TRUE(add(DT_RUNPATH, runPath));
		return CreateTestFile(path, logger, root, name, StringView((const char*)&fixture, sizeof(fixture)));
	}

	UBA_TEST(LinuxDependencies, SystemLibraryNames)
	{
		CHECK_TRUE(IsKnownSystemFile("ld-linux-x86-64.so.2"));
		CHECK_TRUE(IsKnownSystemFile("ld-linux-aarch64.so.1"));
		CHECK_TRUE(!IsKnownSystemFile("ld-linux-custom.so.1"));
		CHECK_TRUE(IsKnownSystemFile("libz.so"));
		CHECK_TRUE(IsKnownSystemFile("libz.so.1.3.1"));
		CHECK_TRUE(IsKnownSystemFile("libglib-2.0.so.0"));
		CHECK_TRUE(IsKnownSystemFile("libnss_files.so.2"));
		CHECK_TRUE(!IsKnownSystemFile("libZ.so.1"));
		CHECK_TRUE(!IsKnownSystemFile("libz.software.so"));
		CHECK_TRUE(!IsKnownSystemFile("libz.so.private.1"));
		return true;
	}

	UBA_TEST(LinuxDependencies, IncludeSystemImports)
	{
		StringBuffer<> path;
		CHECK_TRUE(CreateElfImports(path, logger, testRootDir, TCV("runtime-imports.elf"), {"libc.so.6", "libstdc++.so.6", "libuba.so"}));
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

	UBA_TEST(LinuxDependencies, CompleteSearchList)
	{
		Vector<const char*> imports(512, "liba.so");
		imports.push_back("liblast.so");
		StringBuffer<> runPath;
		for (u32 i = 0; i != 300; ++i)
			runPath.Append(TCV("a:"));
		runPath.Append(TCV("$ORIGIN/last"));
		StringBuffer<> path;
		CHECK_TRUE((CreateElfImports<520, 8192>(path, logger, testRootDir, TCV("search-list.elf"), imports, "/ignored", runPath.data)));
		auto cleanup = MakeGuard([&]() { DeleteFileW(path.data); });
		BinaryInfo info;
		StringBuffer<> error;
		u32 count = 0;
		bool valid = true;
		CHECK_TRUE(ParseBinary(path, TCV("/origin"), info, [&](const char* name, bool, const char* const* paths)
		{
			if (!count)
			{
				u32 i = 0;
				for (; paths[i]; ++i)
					valid &= Equals(paths[i], i < 300 ? "a" : "/origin/last", false);
				valid &= i == 301;
			}
			valid &= count < imports.size() && Equals(name, imports[count], false);
			++count;
		}, error));
		CHECK_TRUE(valid && count == imports.size());
		return true;
	}

	UBA_TEST(LinuxDependencies, OriginSearchPaths)
	{
		const char* search = "$ORIGIN:${ORIGIN}-deps:$ORIGIN/lib:$ORIGIN-deps:/pre${ORIGIN}$ORIGIN:$origin:$ORIGINAL:$ORIGIN_2:$ORIGIN9:${ORIGIN:$";
		StringBuffer<> path;
		CHECK_TRUE(CreateElfImports(path, logger, testRootDir, TCV("origin.elf"), {"liba.so"}, search));
		auto cleanup = MakeGuard([&]() { DeleteFileW(path.data); });
		for (StringView origin : {TCV("/bin"), TCV("/bin/"), TCV("/")})
		{
			bool root = origin.count == 1;
			const char* expected[] = {root ? "/" : "/bin", root ? "/-deps" : "/bin-deps", root ? "//lib" : "/bin/lib", root ? "/-deps" : "/bin-deps",
				root ? "/pre//" : "/pre/bin/bin", "$origin", "$ORIGINAL", "$ORIGIN_2", "$ORIGIN9", "${ORIGIN", "$"};
			bool valid = false;
			BinaryInfo info;
			StringBuffer<> error;
			CHECK_TRUE(ParseBinary(path, origin, info, [&](const char*, bool, const char* const* paths)
			{
				u32 i = 0;
				while (i < sizeof_array(expected) && paths[i] && Equals(paths[i], expected[i], false))
					++i;
				valid = i == sizeof_array(expected) && !paths[i];
			}, error));
			CHECK_TRUE(valid);
		}
		return true;
	}

	UBA_TEST(LinuxDependencies, StringTableTermination)
	{
		StringBuffer<> path;
		CHECK_TRUE(CreateElfImports(path, logger, testRootDir, TCV("string-table.elf"), {"liba.so"}));
		auto cleanup = MakeGuard([&]() { DeleteFileW(path.data); });
		int fd = open(path.data, O_RDWR);
		CHECK_TRUE(fd != -1);
		auto closeFile = MakeGuard([&]() { close(fd); });
		// The fixture's string table occupies the remainder of the file.
		off_t end = lseek(fd, 0, SEEK_END);
		CHECK_TRUE(end > 0 && pwrite(fd, "x", 1, end - 1) == 1);
		bool visited = false;
		BinaryInfo info;
		StringBuffer<> error;
		CHECK_TRUE(!ParseBinary(path, {}, info, [&](auto...) { visited = true; }, error));
		CHECK_TRUE(!visited && error.Equals(TCV("Unterminated ELF string table")));
		return true;
	}

	UBA_TEST(LinuxDependencies, ModuleReplyCapacity)
	{
		NetworkBackendMemory backend(logger.m_writer);
		bool success = true;
		NetworkServerCreateInfo networkInfo(logger.m_writer);
		networkInfo.sendSize = 4096;
		NetworkServer server(success, networkInfo);
		StorageImpl storage({testRootDir.data, logger.m_writer, server});
		SessionServerCreateInfo info(storage, server, logger.m_writer);
		info.rootDir = testRootDir.data;
		SessionServer session(info);
		NetworkClient client(success, logger.m_writer);
		auto disconnect = MakeGuard([&]() { client.Disconnect(); server.DisconnectClients(); backend.StopListen(); });
		CHECK_TRUE(success && server.StartListen(backend, 1234) && client.Connect(backend, TC("127.0.0.1"), 1234));

		StringBuffer<> dir(testRootDir);
		dir.EnsureEndsWithSlash().Append(TCV("reply-libraries"));
		CHECK_TRUE(storage.CreateDirectory(dir.data));
		auto cleanup = MakeGuard([&]() { DeleteAllFiles(logger, dir.data); });
		Vector<TString> names;
		StringBuffer<> path;
		for (u32 i = 0; i != 32; ++i)
		{
			StringBuffer<> name;
			name.AppendValue(i).Append(TString(128, 'x')).Append(TCV(".so"));
			names.push_back(name.ToString());
			CHECK_TRUE(CreateElfImports(path, logger, dir, name, {}));
		}
		Vector<const char*> imports;
		for (const auto& name : names)
			imports.push_back(name.c_str());
		for (bool oversized : {true, false})
		{
			if (!oversized)
				imports.clear();
			CHECK_TRUE((CreateElfImports<40, 8192>(path, logger, dir, oversized ? TCV("large-app") : TCV("small-app"), imports)));
			StackBinaryWriter<1024> writer;
			NetworkMessage message(client, SessionServiceId, SessionMessageType_GetApplication, writer);
			writer.WriteBool(true);
			writer.WriteBool(IsRunningArm());
			writer.WriteByte(u8(HostOperatingSystem));
			writer.WriteString(path);
			writer.WriteString(dir);
			StackBinaryReader<4096> reader;
			CHECK_TRUE(message.Send(reader));
			CHECK_TRUE(!reader.ReadBool());
			reader.ReadU32(); // System path length
			CHECK_TRUE(reader.ReadU32() == (oversized ? ModuleListTooLarge : 1u));
			if (oversized)
				CHECK_TRUE(!reader.GetLeft());
			else
				CHECK_TRUE(reader.ReadString() == path.data);
		}
		return true;
	}

	struct ImportSession : Session
	{
		ImportSession(const SessionCreateInfo& info, WorkManager& work) : Session(info, TC(""), false, work) {}
		using Session::BinaryAndDeps;
		using Session::Create;
		using Session::GetBinaryModules;
	};

	UBA_TEST(LinuxDependencies, DirectImportPrecedence)
	{
		bool success = true;
		NetworkServer server(success, {logger.m_writer});
		CHECK_TRUE(success);
		StorageImpl storage({testRootDir.data, logger.m_writer, server});
		SessionCreateInfo info(storage, g_nullLogWriter);
		info.rootDir = testRootDir.data;
		ImportSession session(info, server);
		CHECK_TRUE(session.Create(info));

		StringBuffer<> root(testRootDir);
		root.EnsureEndsWithSlash().Append(TCV("direct-imports"));
		StringBuffer<> direct(root), indirect(root);
		direct.Append(TCV("/direct"));
		indirect.Append(TCV("/indirect"));
		CHECK_TRUE(storage.CreateDirectory(direct.data));
		auto cleanup = MakeGuard([&]() { DeleteAllFiles(logger, root.data); });
		CHECK_TRUE(storage.CreateDirectory(indirect.data));
		StringBuffer<> leaf, middle, app;
		CHECK_TRUE(CreateElfImports(leaf, logger, indirect, TCV("libuba_leaf.so"), {}));
		CHECK_TRUE(CreateElfImports(leaf, logger, direct, TCV("libuba_leaf.so"), {}));
		CHECK_TRUE(CreateElfImports(middle, logger, root, TCV("libuba_middle.so"), {"libuba_leaf.so"}, indirect.data));
		CHECK_TRUE(CreateElfImports(app, logger, root, TCV("app"), {"libuba_middle.so", "libuba_leaf.so"}, direct.data));

		ImportSession::BinaryAndDeps deps;
		CHECK_TRUE(session.GetBinaryModules(deps, app.data, true));
		CHECK_TRUE(deps.modules.size() == 3 && deps.modules[2].path == leaf.data);
		return true;
	}

	UBA_TEST(LinuxDependencies, ScriptInterpreterDepth)
	{
		bool success = true;
		NetworkServer server(success, {logger.m_writer});
		CHECK_TRUE(success);
		StorageImpl storage({testRootDir.data, logger.m_writer, server});
		SessionCreateInfo info(storage, g_nullLogWriter);
		info.rootDir = testRootDir.data;
		ImportSession session(info, server);
		CHECK_TRUE(session.Create(info));

		// Interpreter paths in shebangs must fit on the first line without quoting.
		char root[] = "/tmp/uba-script-XXXXXX";
		CHECK_TRUE(mkdtemp(root));
		auto cleanup = MakeGuard([&]() { DeleteAllFiles(logger, root); });
		StringBuffer<> leaf;
		CHECK_TRUE(CreateElfImports(leaf, logger, ToView(root), TCV("leaf.elf"), {}));
		StringBuffer<> path(leaf);
		for (u32 depth = 1; depth <= 6; ++depth)
		{
			StringBuffer<> line(TCV("#!"));
			line.Append(path).Append('\n');
			StringBuffer<> name(TCV("script"));
			name.AppendValue(depth);
			CHECK_TRUE(CreateTestFile(path, logger, ToView(root), name, line));
			ImportSession::BinaryAndDeps deps;
			CHECK_TRUE(session.GetBinaryModules(deps, path.data, true) == (depth <= 5));
			if (depth <= 5)
				CHECK_TRUE(deps.isShebang && deps.modules.size() == 1 && deps.modules[0].path == leaf.data);
		}
		return true;
	}

	UBA_TEST(LinuxDependencies, CanonicalPathBounds)
	{
		char temporary[] = "/tmp/uba-import-XXXXXX";
		CHECK_TRUE(mkdtemp(temporary));
		auto cleanup = MakeGuard([&]() { DeleteAllFiles(logger, temporary); });
		StringBuffer<PATH_MAX> root;
		CHECK_TRUE(realpath(temporary, root.data));
		root.count = TStrlen(root.data);
		bool success = true;
		NetworkServer server(success, {logger.m_writer});
		CHECK_TRUE(success);
		StorageCreateInfo storageInfo(testRootDir.data, logger.m_writer, server);
		StorageImpl storage(storageInfo);
		SessionCreateInfo sessionInfo(storage, logger.m_writer);
		sessionInfo.rootDir = root.data;
		ImportSession session(sessionInfo, server);
		CHECK_TRUE(session.Create(sessionInfo));

		StringBuffer<PATH_MAX> directory(root);
		while (directory.count < 450)
			directory.Append(TCV("/abcdefghijklmnopqrstuvwxyz0123456789"));
		CHECK_TRUE(storage.CreateDirectory(directory.data));
		StringBuffer<256> name;
		for (u32 i = 0; i != 96; ++i)
			name.Append('x');
		StringBuffer<PATH_MAX> target;
		CHECK_TRUE(CreateElfImports(target, logger, directory, name, {}));
		CHECK_TRUE(target.count > 512 && directory.count + 1 < 512);
		StringBuffer<> link(root);
		link.Append(TCV("/long-file"));
		CHECK_TRUE(symlink(target.data, link.data) == 0);
		ImportSession::BinaryAndDeps deps;
		CHECK_TRUE(session.GetBinaryModules(deps, link.data, true));
		CHECK_TRUE(deps.modules.size() == 1 && deps.modules[0].path == link.data);

		StringBuffer<128> importName;
		for (u32 i = directory.count + 1; i < 511; ++i)
			importName.Append('l');
		StringBuffer<PATH_MAX> imported;
		CHECK_TRUE(CreateElfImports(imported, logger, directory, importName, {}));
		CHECK_TRUE(imported.count == 511);
		CHECK_TRUE(CreateElfImports(target, logger, directory, name, {importName.data}, "$ORIGIN/"));
		deps.modules.clear();
		CHECK_TRUE(session.GetBinaryModules(deps, link.data, true));
		CHECK_TRUE(deps.modules.size() == 2 && deps.modules[1].path == imported.data);

		StringBuffer<PATH_MAX> leaf;
		StringBuffer<128> leafName(name);
		leafName.Append(TCV("-leaf"));
		CHECK_TRUE(CreateElfImports(leaf, logger, root, leafName, {}));
		CHECK_TRUE(CreateElfImports(imported, logger, directory, importName, {leafName.data}, root.data));
		StringBuffer<128> truncated;
		truncated.Append(leafName.data, importName.count);
		StringBuffer<PATH_MAX> decoy;
		CHECK_TRUE(CreateElfImports(decoy, logger, directory, truncated, {}));
		deps.modules.clear();
		CHECK_TRUE(session.GetBinaryModules(deps, link.data, true));
		CHECK_TRUE(deps.modules.size() == 3 && deps.modules[2].path == leaf.data);
		CHECK_TRUE(CreateElfImports(target, logger, directory, name, {importName.data}, "$ORIGIN/overflow"));
		StringBuffer<> overflowDir(directory);
		overflowDir.Append(TCV("/overflow"));
		CHECK_TRUE(storage.CreateDirectory(overflowDir.data));
		CHECK_TRUE(CreateElfImports(imported, logger, overflowDir, importName, {}));
		deps.modules.clear();
		CHECK_TRUE(session.GetBinaryModules(deps, link.data, true));
		CHECK_TRUE(deps.modules.size() == 2 && deps.modules[1].path == imported.data);

		while (directory.count < 600)
			directory.Append(TCV("/abcdefghijklmnopqrstuvwxyz0123456789"));
		CHECK_TRUE(storage.CreateDirectory(directory.data));
		CHECK_TRUE(CreateElfImports(target, logger, directory, TCV("long-directory.elf"), {}));
		link.Clear().Append(root).Append(TCV("/long-directory"));
		CHECK_TRUE(symlink(target.data, link.data) == 0);
		deps.modules.clear();
		CHECK_TRUE(session.GetBinaryModules(deps, link.data, true));
		CHECK_TRUE(deps.modules.size() == 1 && deps.modules[0].path == link.data);
		while (directory.count < 1100)
			directory.Append(TCV("/abcdefghijklmnopqrstuvwxyz0123456789"));
		CHECK_TRUE(storage.CreateDirectory(directory.data));
		CHECK_TRUE(CreateElfImports(target, logger, directory, TCV("long-directory.elf"), {}));
		deps.modules.clear();
		CHECK_TRUE(session.GetBinaryModules(deps, target.data, true));
		CHECK_TRUE(deps.modules.size() == 1 && deps.modules[0].path == target.data);
		return true;
	}
#endif
}
