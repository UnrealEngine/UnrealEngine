// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#if defined(UBA_TEST_USER_PROVIDER) || defined(UBA_TEST_USER_PROBE)
#define _GNU_SOURCE
#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if UBA_TEST_USER_PROVIDER
#include <dlfcn.h>
static pid_t g_hostPid;
static int IsHost(void)
{
	return getpid() == g_hostPid;
}

// Restrict the synthetic account database to the build host.
__attribute__((constructor)) static void ClearPreload(void) { g_hostPid = getpid(); unsetenv("LD_PRELOAD"); }
uid_t getuid(void) { return IsHost() ? 42424 : ((uid_t (*)(void))dlsym(RTLD_NEXT, "getuid"))(); }
gid_t getgid(void) { return IsHost() ? 42425 : ((gid_t (*)(void))dlsym(RTLD_NEXT, "getgid"))(); }

static int GetFixture(struct passwd* entry, char* buffer, size_t size, struct passwd** result)
{
	*result = NULL;
	const char* fields[] = { "uba-fixture-user", "not-transported", "/uba-fixture-home", "/bin/sh", "Host identity: caf\xc3\xa9" };
	size_t required = 0;
	for (int i = 0; i != 5; ++i) required += strlen(fields[i]) + 1;
	if (size < required) return ERANGE;
	char** outputs[] = { &entry->pw_name, &entry->pw_passwd, &entry->pw_dir, &entry->pw_shell, &entry->pw_gecos };
	for (int i = 0; i != 5; ++i)
	{
		size_t length = strlen(fields[i]) + 1;
		*outputs[i] = buffer;
		memcpy(buffer, fields[i], length);
		buffer += length;
	}
	entry->pw_uid = 42424;
	entry->pw_gid = 42426;
	*result = entry;
	return 0;
}

int getpwuid_r(uid_t uid, struct passwd* entry, char* buffer, size_t size, struct passwd** result)
{
	if (IsHost() && uid == 42424) return GetFixture(entry, buffer, size, result);
	return ((int (*)(uid_t, struct passwd*, char*, size_t, struct passwd**))dlsym(RTLD_NEXT, "getpwuid_r"))(uid, entry, buffer, size, result);
}

int getpwnam_r(const char* name, struct passwd* entry, char* buffer, size_t size, struct passwd** result)
{
	if (IsHost())
	{
		*result = NULL;
		if (!strcmp(name, "uba-error-user")) return EIO;
		if (!strcmp(name, "uba-large-user")) return ERANGE;
		if (strlen(name) == 32768) return 0;
		if (!strcmp(name, "uba-fixture-user")) return GetFixture(entry, buffer, size, result);
		if (!strcmp(name, "uba-fixture-alias"))
		{
			int error = GetFixture(entry, buffer, size, result);
			if (!error) entry->pw_name = "uba-fixture-alias";
			return error;
		}
	}
	return ((int (*)(const char*, struct passwd*, char*, size_t, struct passwd**))dlsym(RTLD_NEXT, "getpwnam_r"))(name, entry, buffer, size, result);
}
#else
#define CHECK(expression) do { if (!(expression)) { fprintf(stderr, "Failed %s:%d: %s (errno %d)\n", __FILE__, __LINE__, #expression, errno); return 1; } } while (0)
int main(void)
{
	CHECK(!getenv("LD_PRELOAD") || !strstr(getenv("LD_PRELOAD"), "provider"));
	CHECK(getuid() == 42424 && geteuid() == 42424 && getgid() == 42425 && getegid() == 42425);
	struct passwd* entry = getpwnam("uba-fixture-alias");
	CHECK(entry && !strcmp(entry->pw_name, "uba-fixture-alias"));
	entry = getpwuid(42424);
	CHECK(entry && !strcmp(entry->pw_name, "uba-fixture-user") && entry->pw_gid == 42426);
	CHECK(!strcmp(entry->pw_passwd, "x") && !strcmp(entry->pw_gecos, "Host identity: caf\xc3\xa9"));
	entry = getpwnam("uba-fixture-user");
	CHECK(entry && !strcmp(entry->pw_name, "uba-fixture-user"));
	struct passwd storage;
	char buffer[65536];
	CHECK(getpwnam_r("uba-error-user", &storage, buffer, sizeof(buffer), &entry) == EIO && !entry);
	CHECK(getpwnam_r("uba-large-user", &storage, buffer, sizeof(buffer), &entry) == EOVERFLOW && !entry);
	char name[32770];
	memset(name, 'n', sizeof(name));
	name[32768] = 0;
	CHECK(getpwnam_r(name, &storage, buffer, sizeof(buffer), &entry) == 0 && !entry);
	name[32768] = 'n';
	name[32769] = 0;
	CHECK(getpwnam_r(name, &storage, buffer, sizeof(buffer), &entry) == EOVERFLOW && !entry);
	puts("PASS build-host identity, lookup isolation and bounds");
	return 0;
}
#endif

#endif
