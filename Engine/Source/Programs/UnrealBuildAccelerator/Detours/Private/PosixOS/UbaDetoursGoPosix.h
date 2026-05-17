// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaDefinitions.h"
#include "UbaPlatform.h"
#include <sys/stat.h>

namespace uba
{
#if UBA_SUPPORTS_GO

	bool IsGoBinary(const char* path);
	void PatchGoSyscalls();
	void PatchGoExit();

	// Each function returns true if the syscall was intercepted (caller should use *result/*errOut), or false to pass the syscall through to the kernel.
	bool GoHandleOpenat(int dirfd, const char* path, int flags, int mode, long* result, int* errOut);
	bool GoHandleNewfstatat(int dirfd, const char* path, struct stat* buf, int flags, long* result, int* errOut);
	bool GoHandleStatx(int dirfd, const char* path, int flags, unsigned int mask, struct statx* buf, long* result, int* errOut);
	bool GoHandleUnlinkat(int dirfd, const char* path, int flags, long* result, int* errOut);
	bool GoHandleClose(int fd, long* result, int* errOut);
	bool GoHandleGetdents64(int fd, void* buf, unsigned int count, long* result, int* errOut);

#endif
}
