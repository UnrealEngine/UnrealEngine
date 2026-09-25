// Copyright Epic Games, Inc. All Rights Reserved.
// Statically linked glibc probe; the host verifies symlink text and output publication.
#if defined(UBA_TEST_GLIBC_SYMLINK)
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if !defined(__GLIBC__) || !defined(__linux__) || !defined(__x86_64__)
#error This probe requires Linux/amd64 glibc
#endif

int main(int argc, char** argv)
{
	if (argc != 3) return 2; // API (symlink/symlinkat), original working directory
	int at = strcmp(argv[1], "symlinkat") == 0;
	int dirfd = open("dir", O_RDONLY | O_DIRECTORY);
	int filefd = open("file", O_RDONLY);
	if (dirfd < 0 || filefd < 0) return 3;
	char absoluteTarget[4096], absolutePath[4096], longTarget[608];
	if (snprintf(absoluteTarget, sizeof(absoluteTarget), "%s/file", argv[2]) >= (int)sizeof(absoluteTarget) ||
		snprintf(absolutePath, sizeof(absolutePath), "%s/absolute-path", argv[2]) >= (int)sizeof(absolutePath)) return 4;
	for (int i = 0; i != 120; ++i) memcpy(longTarget + i * 5, "part/", 5);
	memcpy(longTarget + 600, "missing", 8);
	struct TestCase
	{
		const char* name;
		const char* target;
		const char* path;
		int fd, error, readThrough;
	} cases[] = {
		{"relative", "file", "relative", AT_FDCWD, 0, 1},
		{"absolute-target", absoluteTarget, "absolute", AT_FDCWD, 0, 1},
		{"dangling", "missing", "new-dangling", AT_FDCWD, 0, 0},
		{"parent", "../file", "alias/parent", AT_FDCWD, 0, 1},
		{"long-target", longTarget, "long", AT_FDCWD, 0, 0},
		{"existing-file", "missing", "file", AT_FDCWD, EEXIST, 0},
		{"existing-link", "missing", "alias", AT_FDCWD, EEXIST, 0},
		{"existing-dangling", "file", "dangling", AT_FDCWD, EEXIST, 0},
		{"missing-parent", "file", "missing/new", AT_FDCWD, ENOENT, 0},
		{"file-parent", "file", "file/new", AT_FDCWD, ENOTDIR, 0},
		{"empty-target", "", "empty-target", AT_FDCWD, ENOENT, 0},
		{"empty-path", "file", "", AT_FDCWD, ENOENT, 0},
		{"null-target", NULL, "null-target", AT_FDCWD, EFAULT, 0},
		{"null-path", "file", NULL, AT_FDCWD, EFAULT, 0},
		{"dirfd", "../file", "dirfd", dirfd, 0, 1},
		{"invalid-fd", "file", "new", -1, EBADF, 0},
		{"file-fd", "file", "new", filefd, ENOTDIR, 0},
		{"absolute-ignores-fd", "file", absolutePath, -1, 0, 1},
	};
	int checks = 0, failures = 0;
	for (unsigned i = 0; i != sizeof(cases) / sizeof(cases[0]); ++i)
	{
		const struct TestCase* tc = &cases[i];
		if (!at && tc->fd != AT_FDCWD) continue;
		errno = 0;
		int rc = at ? symlinkat(tc->target, tc->fd, tc->path) : symlink(tc->target, tc->path);
		int error = errno;
		++checks;
		if (rc != (tc->error ? -1 : 0) || (tc->error && error != tc->error))
		{
			printf("FAIL %s %s: rc=%d errno=%d expected=%d\n", argv[1], tc->name, rc, error, tc->error);
			++failures;
		}
		if (rc != 0 || tc->error || !tc->readThrough) continue;
		const char* path = tc->fd == dirfd ? "dir/dirfd" : tc->path;
		struct stat st;
		++checks;
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != 7)
		{
			printf("FAIL %s %s: followed stat\n", argv[1], tc->name);
			++failures;
		}
		int fd = open(path, O_RDONLY);
		char data[8] = {0};
		++checks;
		if (fd < 0 || read(fd, data, sizeof(data)) != 7 || memcmp(data, "payload", 7) != 0)
		{
			printf("FAIL %s %s: read-through\n", argv[1], tc->name);
			++failures;
		}
		if (fd >= 0) close(fd);
	}
	close(filefd);
	close(dirfd);
	if (failures) return 1;
	printf("PASS static glibc %s: %d checks\n", argv[1], checks);
	return 0;
}
#endif
