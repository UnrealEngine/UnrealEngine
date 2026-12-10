// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <string>

static int TestVfsBounds(int mode, const char* workingDir)
{
	CHECK_TRUE(chdir(workingDir) == 0);
	char cwd[4096];
	CHECK_TRUE(getcwd(cwd, sizeof(cwd)));
	CHECK_TRUE(mkdir("source", 0755) == 0);
	CHECK_TRUE(mkdir("source/tail", 0755) == 0);
	CHECK_TRUE(symlink("source/tail", "link") == 0);
	int fd = open("source/tail", O_RDONLY | O_DIRECTORY);
	CHECK_TRUE(fd != -1);
	std::string source = std::string(cwd) + "/source";
	std::string expected = source + "/tail";
#if PLATFORM_LINUX
	auto addVfs = (uba_AddVfsEntry_fn)dlsym(RTLD_DEFAULT, "uba_AddVfsEntry");
	CHECK_TRUE(mode == 5 ? !addVfs : addVfs != nullptr);
	if (addVfs)
	{
		unsigned length = mode == 0 ? 505 : mode == 1 ? 506 : mode == 2 ? 507 : 700;
		std::string prefix = "/uba-vfs-bounds";
		while (prefix.size() + 33 <= length)
			prefix += "/abcdefghijklmnopqrstuvwxyzabcdef";
		prefix.append(length - prefix.size(), 'x');
		CHECK_TRUE(addVfs(prefix.c_str(), unsigned(prefix.size()), source.c_str(), unsigned(source.size())) == 1);
		expected = prefix + "/tail";
		if (mode == 4)
		{
			// Grow past inline capacity, then shrink during the same reverse mapping.
			CHECK_TRUE(addVfs("/short-vfs", 10, prefix.c_str(), unsigned(prefix.size())) == 1);
			expected = "/short-vfs/tail";
		}
	}
#endif
	char result[4096];
	memset(result, 0x5a, sizeof(result));
	errno = 0;
	char* resolved = realpath("link", result);
	CHECK_TRUE(resolved == result && expected == result);
	CHECK_TRUE(result[expected.size() + 1] == 0x5a);
	resolved = realpath("link", nullptr);
	CHECK_TRUE(resolved && expected == resolved);
	free(resolved);
	CHECK_TRUE(fchdir(fd) == 0);
	CHECK_TRUE(getcwd(result, sizeof(result)) && expected == result);
	CHECK_TRUE(close(fd) == 0);
	return 0;
}
