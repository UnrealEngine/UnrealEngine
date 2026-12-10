// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#if defined(UBA_TEST_GLIBC_VFS_BOUNDS)
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char** argv)
{
	if (argc != 2) return 1;
	int directoryFd = open("source/tail", O_RDONLY | O_DIRECTORY);
	if (directoryFd < 0) return 2;
	if (fchdir(directoryFd)) return 3;
	char cwd[4096];
	ssize_t length = readlink("/proc/self/cwd", cwd, sizeof(cwd) - 1);
	if (length < 0) return 6;
	cwd[length] = 0;
	const char* expected = argv[1];
	if (strcmp(cwd, expected))
	{
		printf("FAIL cwd='%s' expected='%s'\n", cwd, expected);
		return 7;
	}
	if (close(directoryFd)) return 8;
	puts("PASS static fchdir bounds");
	return 0;
}
#endif
