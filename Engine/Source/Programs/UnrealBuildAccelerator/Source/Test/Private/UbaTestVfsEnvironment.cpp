// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaVfsEnvironment.h"

UBA_DEFINE_TEST_GROUP(VfsEnvironment, 50)

namespace uba
{
	UBA_TEST(VfsEnvironment, Entries)
	{
		StringView input = TCV("1:/:5:/root;6:/a:; b:5:/real;0::0:;");
		StringView vfs, local;
		CHECK_TRUE(ReadVfsEntry(input, vfs, local));
		CHECK_TRUE(vfs.Equals(TCV("/"), false) && local.Equals(TCV("/root"), false));
		CHECK_TRUE(ReadVfsEntry(input, vfs, local));
		CHECK_TRUE(vfs.Equals(TCV("/a:; b"), false) && local.Equals(TCV("/real"), false));
		CHECK_TRUE(ReadVfsEntry(input, vfs, local));
		CHECK_TRUE(vfs.IsEmpty() && local.IsEmpty() && input.IsEmpty());
		CHECK_TRUE(!ReadVfsEntry(input, vfs, local));
		return true;
	}

	UBA_TEST(VfsEnvironment, Truncated)
	{
		constexpr StringView entry = TCV("1:/:5:/root;");
		for (u32 length = 0; length != entry.count; ++length)
		{
			StringView input = entry.SubStr(0, length);
			StringView vfs = TCV("vfs"), local = TCV("local");
			CHECK_TRUE(!ReadVfsEntry(input, vfs, local));
			CHECK_TRUE(input.data == entry.data && input.count == length);
			CHECK_TRUE(vfs.Equals(TCV("vfs")) && local.Equals(TCV("local")));
		}
		StringView input = entry;
		StringView vfs, local;
		CHECK_TRUE(ReadVfsEntry(input, vfs, local) && input.IsEmpty());
		return true;
	}

	UBA_TEST(VfsEnvironment, Malformed)
	{
		for (StringView value : {TCV(":/:1:/;"), TCV("1:/: :/;"), TCV("1:/;1:/;"),
			TCV("1:/:1:/:"), TCV("2:/:1:/;"), TCV("1:/:9:/;"),
			TCV("18446744073709551617:/:1:/;"), TCV("1:/:18446744073709551617:/;"),
			TCV("999999999999999999999999999999999999999999:/:1:/;"), TCV("junk")})
		{
			StringView input = value;
			StringView vfs, local;
			CHECK_TRUE(!ReadVfsEntry(input, vfs, local));
			CHECK_TRUE(input.data == value.data && input.count == value.count);
		}
		StringView input = TCV("01:/:01:/;junk");
		StringView vfs, local;
		CHECK_TRUE(ReadVfsEntry(input, vfs, local));
		CHECK_TRUE(vfs.Equals(TCV("/")) && local.Equals(TCV("/")));
		CHECK_TRUE(input.Equals(TCV("junk")) && !ReadVfsEntry(input, vfs, local));
		return true;
	}
}
