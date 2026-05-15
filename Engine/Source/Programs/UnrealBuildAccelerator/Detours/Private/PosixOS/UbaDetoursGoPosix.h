// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaDefinitions.h"
#include "UbaPlatform.h"
#include <sys/stat.h>

namespace uba
{
	// Raw Linux syscall with no glibc involvement (no errno TLS, no wrappers).
	// Safe to call from any thread, including goroutine OS threads that lack a
	// proper glibc TCB (the original motivation for this helper).
	// On error: r1 is -errno (negative), r2 is 0.
	// On success: r1 is the return value, r2 is rdx after syscall (usually 0).
	struct RawSyscallResult { long r1; long r2; };
	inline RawSyscallResult RawSyscallDirect(long nr, long a1, long a2, long a3, long a4 = 0, long a5 = 0, long a6 = 0)
	{
		#if PLATFORM_CPU_ARM_FAMILY
			register long x8 __asm__("x8") = nr;
			register long x0 __asm__("x0") = a1;
			register long x1 __asm__("x1") = a2;
			register long x2 __asm__("x2") = a3;
			register long x3 __asm__("x3") = a4;
			register long x4 __asm__("x4") = a5;
			register long x5 __asm__("x5") = a6;
			__asm__ volatile (
				"svc #0"
				: "+r" (x0), "+r" (x1)
				: "r" (x8), "r" (x2), "r" (x3), "r" (x4), "r" (x5)
				: "memory"
			);
			return { x0, x1 };
		#else
			register long rax __asm__("rax") = nr;
			register long rdx __asm__("rdx") = a3;
			register long r10 __asm__("r10") = a4;
			register long r8  __asm__("r8")  = a5;
			register long r9  __asm__("r9")  = a6;
			__asm__ volatile (
				"syscall"
				: "+a" (rax), "+d" (rdx)
				: "D" (a1), "S" (a2), "r" (r10), "r" (r8), "r" (r9)
				: "memory", "rcx", "r11"
			);
			return { rax, rdx };
		#endif
	}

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
