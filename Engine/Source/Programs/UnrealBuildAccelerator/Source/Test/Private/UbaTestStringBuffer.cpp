// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaPathUtils.h"
#if PLATFORM_WINDOWS
#include "UbaDetoursPayload.h"
#endif

UBA_DEFINE_TEST_GROUP(StringBuffer, 15)

namespace uba
{
	UBA_TEST(StringBuffer, Growth)
	{
		StringBuffer<4> text;
		tchar* initial = text.data;
		text.Append(TCV("abc"));
		CHECK_TRUE(text.data == initial && text.capacity == 4);
		text.Append('d');
		CHECK_TRUE(text.data != initial && text.Equals(TCV("abcd")) && text.count == 4);
		for (u32 i = 0; i != 1000; ++i)
			text.Append('x');
		CHECK_TRUE(text.count == 1004 && text.data[text.count] == 0);
		tchar* expanded = text.data;
		text.Clear().AppendValue(~u64(0)).EnsureEndsWithSlash();
		CHECK_TRUE(text.data == expanded && text.count == 21 && text[20] == PathSeparator);
		text.Resize(1);
		CHECK_TRUE(text.Equals(TCV("1")) && text.data == expanded);
		CHECK_TRUE(!text.TryReserve(~u64(0)) && text.Equals(TCV("1")));
		return true;
	}

	UBA_TEST(StringBuffer, Copy)
	{
		for (const tchar* value : { TC("abc"), TC("a string beyond inline capacity") })
		{
			StringBuffer<8> source(value);
			StringBuffer<8> copy(source);
			CHECK_TRUE(copy.Equals(value) && copy.data != source.data);
			StringBuffer<8> moved(static_cast<StringBuffer<8>&&>(source));
			CHECK_TRUE(moved.Equals(value) && moved.data != source.data);
			source.Clear().Append(TCV("reuse"));
			StringBuffer<8> assigned(TCV("previous overflowing allocation"));
			assigned = copy;
			CHECK_TRUE(assigned.Equals(value) && assigned.data != copy.data);
			assigned = static_cast<StringBuffer<8>&&>(moved);
			CHECK_TRUE(assigned.Equals(value) && assigned.data != moved.data);
			StringBufferBase& self = assigned;
			assigned = self;
			CHECK_TRUE(assigned.Equals(value));
			StringBuffer<2> tiny(copy);
			CHECK_TRUE(tiny.Equals(value));
			StringBufferBase& base = tiny;
			base.Append(TCV("!"));
			CHECK_TRUE(tiny.count == copy.count + 1 && copy.Equals(value));
		}
		return true;
	}

	UBA_TEST(StringBuffer, Aliases)
	{
		StringBuffer<4> text(TCV("abc"));
		text.Append(text);
		CHECK_TRUE(text.Equals(TCV("abcabc")));
		text.Append(text.data + 1, 4);
		CHECK_TRUE(text.Equals(TCV("abcabcbcab")));
		for (u32 length = 0; length != 13; ++length)
		for (u32 start = 0; start <= length; ++start)
		for (u32 size = 0; size <= length - start; ++size)
		for (u32 overwrite = 0; overwrite <= length; ++overwrite)
		{
			StringBuffer<4> growing;
			StringBuffer<32, false> fixed;
			for (u32 i = 0; i != length; ++i)
				growing.Append(tchar('a' + i));
			fixed = growing;
			TString expected(growing.data + start, size);
			expected.append(growing.data + overwrite, length - overwrite);
			growing.Prepend(StringView(growing.data + start, size), overwrite);
			tchar* original = fixed.data;
			fixed.Prepend(StringView(fixed.data + start, size), overwrite);
			CHECK_TRUE(growing.Equals(expected.c_str()) && fixed.Equals(expected.c_str()));
			CHECK_TRUE(fixed.data == original);
		}
		return true;
	}

	UBA_TEST(StringBuffer, Formatting)
	{
		StringBuffer<4> text(TCV("abc"));
		text.Appendf(TC("%s:%u"), text.data, 12345u);
		CHECK_TRUE(text.Equals(TCV("abcabc:12345")));
		StringBuffer<4> format(TCV("%s"));
		format.Appendf(format.data, TC("long argument"));
		CHECK_TRUE(format.Equals(TCV("%slong argument")));
		StringBuffer<5> smallFormat(TCV("%s"));
		smallFormat.Appendf(smallFormat.data, TC("a"));
		CHECK_TRUE(smallFormat.Equals(TCV("%sa")));
		StringBuffer<16> fitting(TCV("abc"));
		fitting.Appendf(TC("%s"), fitting.data);
		CHECK_TRUE(fitting.Equals(TCV("abcabc")));
		fitting.Appendf(TC("%s"), TC(""));
		CHECK_TRUE(fitting.Equals(TCV("abcabc")));
		StringBuffer<4, false> fixed;
		CHECK_TRUE(!fixed.TryReserve(4) && fixed.capacity == 4);
		fixed.Appendf(TC("%s"), TC("abc"));
		CHECK_TRUE(fixed.Equals(TCV("abc")) && fixed.capacity == 4);
		fixed.Appendf(TC("%s"), TC(""));
		CHECK_TRUE(fixed.Equals(TCV("abc")));
		fixed.Appendf(TC("%s"), TC("long argument"));
		CHECK_TRUE(fixed.count == 3 && fixed.data[3] == 0);
		return true;
	}

	UBA_TEST(StringBuffer, BinaryReads)
	{
		StackBinaryWriter<128> writer;
		writer.WriteString(TCV("a string beyond inline capacity"));
		writer.WriteString(TCV("\u00e4\u4e00"));
		StringBuffer<4> text(TCV("pre"));
		BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
		reader.ReadString(text);
		CHECK_TRUE(text.Equals(TCV("prea string beyond inline capacity")));
		CHECK_TRUE(reader.TryReadString(text));
		CHECK_TRUE(text.EndsWith(TCV("\u00e4\u4e00")) && !reader.GetLeft());
		StringBuffer<4, false> fixed;
		BinaryReader bounded(writer.GetData(), 0, writer.GetPosition());
		CHECK_TRUE(!bounded.TryReadString(fixed) && fixed.IsEmpty());
		writer.Reset();
		writer.Write7BitEncoded(1000000);
		BinaryReader malformed(writer.GetData(), 0, writer.GetPosition());
		StringBuffer<4> inlineOnly;
		CHECK_TRUE(!malformed.TryReadString(inlineOnly) && inlineOnly.capacity == 4);
		return true;
	}

	#if PLATFORM_WINDOWS
	UBA_TEST(StringBuffer, WindowsBounds)
	{
		StringBuffer<4, false> text;
		text.Append("ab", 4);
		CHECK_TRUE(text.Equals(TCV("ab")));
		StackBinaryWriter<1024> writer;
		writer.Write7BitEncoded(512);
		for (u32 i = 0; i != 511; ++i)
			writer.WriteByte('a');
		writer.WriteByte(0xc2);
		BinaryReader reader(writer.GetData(), 0, writer.GetPosition());
		StringBuffer<4> growing(TCV("pre"));
		CHECK_TRUE(!reader.TryReadString(growing));
		CHECK_TRUE(growing.Equals(TCV("pre")) && growing.count == 3 && growing.data[3] == 0);
		DetoursPayload payload;
		TStrcpy_s(payload.logFile, sizeof_array(payload.logFile), TC("log.txt"));
		DetoursPayload copied;
		memcpy(&copied, &payload, sizeof(payload));
		payload.logFile[0] = 0;
		CHECK_TRUE(Equals(copied.logFile, TC("log.txt")));
		return true;
	}
	#endif

	UBA_TEST(StringBuffer, Paths)
	{
		StringBuffer<4> exact;
		tchar* initial = exact.data;
		CHECK_TRUE(FixPath(exact, IsWindows ? TCV("C:\\") : TCV("/ab"), {}));
		CHECK_TRUE(exact.count == 3 && exact.data == initial);
		#if PLATFORM_WINDOWS
		StringBuffer<5> driveRelative;
		CHECK_TRUE(FixPath(driveRelative, TCV("D:ab"), {}) && driveRelative.Equals(TCV("D:\\ab")));
		StringBuffer<> dir(TCV("C:\\root\\"));
		#else
		StringBuffer<> dir(TCV("/root/"));
		#endif
		for (u32 i = 0; i != 25; ++i)
			dir.Append(TCV("abcdefghijklmnopqrstuvwxyz")).EnsureEndsWithSlash();
		StringBuffer<4> path;
		CHECK_TRUE(FixPath(path, TCV("tail"), dir));
		StringBuffer<> expected(dir);
		expected.Append(TCV("tail"));
		CHECK_TRUE(path.Equals(expected));
		StringBuffer<4, false> fixed;
		CHECK_TRUE(!FixPath(fixed, TCV("tail"), dir) && fixed.capacity == 4);
		StringBuffer<4> alias(dir);
		CHECK_TRUE(FixPath(alias, TCV("tail"), alias));
		CHECK_TRUE(alias.count == dir.count + expected.count && alias.EndsWith(expected));
		#if !PLATFORM_WINDOWS
		const char* home = getenv("HOME");
		TString oldHome(home ? home : "");
		auto restore = MakeGuard([&]() { if (home) setenv("HOME", oldHome.c_str(), 1); else unsetenv("HOME"); });
		CHECK_TRUE(setenv("HOME", dir.data, 1) == 0);
		path.Clear();
		CHECK_TRUE(FixPath(path, TCV("~/tail"), TCV("/")) && path.Equals(expected));
		#endif
		return true;
	}
}
