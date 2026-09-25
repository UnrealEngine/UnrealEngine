// Copyright Epic Games, Inc. All Rights Reserved.
#include "UbaTest.h"
#include "UbaEnvironment.h"

UBA_DEFINE_TEST_GROUP(OrphanReaper, 135)

#if PLATFORM_LINUX
#include <errno.h>
#include <fcntl.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace uba
{
	static bool TestOrphanReaperFds(LoggerWithWriter& logger, bool forceFallback)
	{
		int pipeFds[2];
		CHECK_TRUE(pipe(pipeFds) == 0);
		auto closePipe = MakeGuard([&]() { close(pipeFds[0]); if (pipeFds[1] >= 0) close(pipeFds[1]); });
		int control[2];
		CHECK_TRUE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, control) == 0);
		auto closeControl = MakeGuard([&]() { close(control[0]); if (control[1] >= 0) close(control[1]); });
		pid_t owner = fork();
		CHECK_TRUE(owner >= 0);
		if (owner == 0)
		{
			close(control[0]);
			close(pipeFds[0]);
			if (setsid() < 0) _exit(10); // isolate the test's process groups
			if (forceFallback)
			{
				// Test-only ENOSYS for close_range, inherited by this owner's watchdog.
				sock_filter filter[] = {
					BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 0),
					BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 436, 0, 1),
					BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS),
					BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
				};
				sock_fprog program { u16(sizeof_array(filter)), filter };
				if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program)) _exit(11);
			}
			for (int fd = 0; fd != 3; ++fd)
				if (dup2(pipeFds[1], fd) < 0) _exit(12);
			rlimit limit;
			if (getrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(13);
			int high = fcntl(pipeFds[1], F_DUPFD, limit.rlim_cur > 4096 ? 4096 : 256);
			if (high < 0) _exit(14);
			SetupOrphanReaper();
			char path[96], children[64] = {};
			snprintf(path, sizeof(path), "/proc/self/task/%d/children", int(getpid()));
			int fd = open(path, O_RDONLY);
			if (fd < 0 || read(fd, children, sizeof(children) - 1) <= 0) _exit(15);
			close(fd);
			pid_t watcher = pid_t(strtol(children, nullptr, 10));
			if (watcher <= 1) _exit(16);
			close(pipeFds[1]);
			close(high);
			for (int stdFd = 0; stdFd != 3; ++stdFd) close(stdFd);
			if (send(control[1], &watcher, sizeof(watcher), MSG_NOSIGNAL) != sizeof(watcher)) _exit(17);
			pollfd done {control[1], POLLIN, 0};
			poll(&done, 1, 5000);
			// Keep the owner alive until the parent has checked EOF, then reap its watchdog.
			kill(-watcher, SIGKILL);
			kill(watcher, SIGKILL);
			while (waitpid(watcher, nullptr, 0) < 0 && errno == EINTR) {}
			_exit(0);
		}
		close(control[1]); control[1] = -1;
		close(pipeFds[1]); pipeFds[1] = -1;
		auto stopOwner = MakeGuard([&]()
		{
			send(control[0], "x", 1, MSG_NOSIGNAL);
			while (waitpid(owner, nullptr, 0) < 0 && errno == EINTR) {}
		});
		pollfd ready {control[0], POLLIN, 0};
		CHECK_TRUE(poll(&ready, 1, 3000) == 1);
		pid_t watcher = 0;
		CHECK_TRUE(recv(control[0], &watcher, sizeof(watcher), 0) == sizeof(watcher) && watcher > 1);
		pollfd output {pipeFds[0], POLLIN, 0};
		CHECK_TRUEF(poll(&output, 1, 3000) == 1 && (output.revents & POLLHUP), TC("Watchdog retained inherited pipe descriptors (fallback=%u)"), u32(forceFallback));
		char byte;
		CHECK_TRUE(read(pipeFds[0], &byte, 1) == 0);
		CHECK_TRUE(kill(owner, 0) == 0);
		char path[64], executable[512];
		snprintf(path, sizeof(path), "/proc/%d/exe", int(watcher));
		CHECK_TRUE(readlink(path, executable, sizeof(executable)) > 0); // live watchdog, not a zombie
		return true;
	}

	UBA_TEST(OrphanReaper, CloseInheritedFds)
	{
		return TestOrphanReaperFds(logger, false);
	}

	UBA_TEST(OrphanReaper, CloseInheritedFdsFallback)
	{
		return TestOrphanReaperFds(logger, true);
	}
}
#endif
