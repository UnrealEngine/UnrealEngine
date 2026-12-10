// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <pwd.h>
#include <vector>
#include <thread>

static int TestUserIdentity(const char* infoFile, bool mapHome)
{
	FILE* file = fopen(infoFile, "rb");
	CHECK_TRUE(file);
	unsigned int ids[4];
	CHECK_TRUE(fread(ids, sizeof(ids), 1, file) == 1);
	std::vector<char> contents(32768);
	size_t bytes = fread(contents.data(), 1, contents.size(), file);
	CHECK_TRUE(fclose(file) == 0);
	const char* fields[4];
	size_t pos = 0;
	for (const char*& field : fields)
	{
		CHECK_TRUE(pos < bytes);
		field = contents.data() + pos;
		const char* end = (const char*)memchr(field, 0, bytes - pos);
		CHECK_TRUE(end);
		pos = end - contents.data() + 1;
	}
	CHECK_TRUE(getuid() == ids[0] && geteuid() == ids[0]);
	CHECK_TRUE(getgid() == ids[1] && getegid() == ids[1]);
	CHECK_TRUE(syscall(SYS_getuid) == ids[0] && syscall(SYS_geteuid) == ids[0]);
	CHECK_TRUE(syscall(SYS_getgid) == ids[1] && syscall(SYS_getegid) == ids[1]);
	auto matches = [&](const struct passwd* entry, const char* home)
	{
		return entry && entry->pw_uid == ids[2] && entry->pw_gid == ids[3]
			&& !strcmp(entry->pw_name, fields[0]) && !strcmp(entry->pw_dir, home)
			&& !strcmp(entry->pw_shell, fields[2]) && !strcmp(entry->pw_gecos, fields[3]);
	};
	bool translated = getenv("UBA_REMOTE") && !strcmp(getenv("UBA_REMOTE"), "1");
	auto check = [&](const char* home) -> int
	{
		const passwd* first = getpwuid(ids[2]);
		if (!matches(first, home)) return LogError("User lookup:uid=%u gid=%u name='%s' home='%s' shell='%s' gecos='%s'; expected uid=%u gid=%u name='%s' home='%s' shell='%s' gecos='%s'; errno=%d", first ? first->pw_uid : 0, first ? first->pw_gid : 0, first ? first->pw_name : "<null>", first ? first->pw_dir : "<null>", first ? first->pw_shell : "<null>", first ? first->pw_gecos : "<null>", ids[2], ids[3], fields[0], home, fields[2], fields[3], errno);
		CHECK_TRUE(matches(getpwnam(fields[0]), home));
		if (!translated)
		{
			char buffer[32768];
			struct passwd entry, *result;
			CHECK_TRUE(getpwuid_r(ids[2], &entry, buffer, sizeof(buffer), &result) == 0 && matches(result, home));
			CHECK_TRUE(getpwnam_r(fields[0], &entry, buffer, sizeof(buffer), &result) == 0 && matches(result, home));
			return 0;
		}
		size_t required = strlen(fields[0]) + strlen(home) + strlen(fields[2]) + strlen(fields[3]) + 6;
		std::vector<char> buffer(required + 2, char(0x5a));
		struct passwd entry, *result = &entry;
		CHECK_TRUE(getpwuid_r(ids[2], &entry, buffer.data() + 1, required - 1, &result) == ERANGE);
		CHECK_TRUE(!result && buffer.front() == 0x5a && buffer[required] == 0x5a && buffer.back() == 0x5a);
		CHECK_TRUE(getpwuid_r(ids[2], &entry, buffer.data() + 1, required, &result) == 0);
		CHECK_TRUE(result == &entry && matches(result, home));
		CHECK_TRUE(!strcmp(result->pw_passwd, "x"));
		CHECK_TRUE(buffer.front() == 0x5a && buffer.back() == 0x5a);
		result = &entry;
		buffer[required] = 0x5a;
		CHECK_TRUE(getpwnam_r(fields[0], &entry, buffer.data() + 1, required - 1, &result) == ERANGE);
		CHECK_TRUE(!result && buffer.front() == 0x5a && buffer[required] == 0x5a && buffer.back() == 0x5a);
		CHECK_TRUE(getpwnam_r(fields[0], &entry, buffer.data() + 1, required, &result) == 0);
		CHECK_TRUE(result == &entry && matches(result, home));
		CHECK_TRUE(buffer.front() == 0x5a && buffer.back() == 0x5a);
		CHECK_TRUE(getpwnam_r("uba-missing-user-7982e75c", &entry, buffer.data(), buffer.size(), &result) == 0);
		CHECK_TRUE(!result && !getpwnam("uba-missing-user-7982e75c"));
		return 0;
	};
	CHECK_TRUE(check(fields[1]) == 0);
	if (!mapHome)
		return 0;
	auto addVfs = (uba_AddVfsEntry_fn)dlsym(RTLD_DEFAULT, "uba_AddVfsEntry");
	CHECK_TRUE(addVfs);
	const char* mapped = "/uba-test-user-home";
	CHECK_TRUE(addVfs(mapped, strlen(mapped), fields[1], strlen(fields[1])) == 1);
	translated = true;
	CHECK_TRUE(check(mapped) == 0);
	std::atomic<int> failures{0};
	std::thread threads[4];
	for (auto& thread : threads)
		thread = std::thread([&]() { for (int i = 0; i != 20; ++i) if (check(mapped)) ++failures; });
	for (auto& thread : threads)
		thread.join();
	CHECK_TRUE(failures == 0);
	const char* remapped = "/uba-test-user-home-again";
	CHECK_TRUE(addVfs(remapped, strlen(remapped), mapped, strlen(mapped)) == 1);
	CHECK_TRUE(check(remapped) == 0);
	std::vector<char> longName(32770, 'a');
	longName.back() = 0;
	struct passwd entry, *result = &entry;
	char buffer[1024];
	errno = EDOM;
	CHECK_TRUE(getpwnam_r(longName.data(), &entry, buffer, sizeof(buffer), &result) == EOVERFLOW);
	CHECK_TRUE(!result && errno == EDOM);
	CHECK_TRUE(!getpwnam(longName.data()) && errno == EOVERFLOW);
	// Expand past MaxPath, then shrink through a further binding.
	std::string first = "/" + std::string(1500, 'a') + "/tail";
	CHECK_TRUE(addVfs(first.c_str(), first.size(), remapped, strlen(remapped)) == 1);
	std::string prefix = "/" + std::string(1500, 'a');
	std::string second = "/" + std::string(2044, 'b');
	CHECK_TRUE(addVfs(second.c_str(), second.size(), prefix.c_str(), prefix.size()) == 1);
	std::string largeHome = second + "/tail";
	CHECK_TRUE(check(largeHome.c_str()) == 0);
	CHECK_TRUE(addVfs("/short-home", 11, second.c_str(), second.size()) == 1);
	CHECK_TRUE(check("/short-home/tail") == 0);
	return 0;
}
