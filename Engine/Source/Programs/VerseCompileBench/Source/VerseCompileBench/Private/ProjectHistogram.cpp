// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ProjectHistogram.h"

#include "Containers/StringConv.h"
#include "VerseProjectTypes.h"

namespace
{
// Counts non-overlapping occurrences of Needle in Haystack.
int32 CountOccurrences(const FString& Haystack, const TCHAR* Needle)
{
	int32 Count = 0;
	int32 From = 0;
	const int32 NeedleLen = FCString::Strlen(Needle);
	for (;;)
	{
		// FString::Find clamps its start position to Len()-1, so once From reaches the end it would re-scan the
		// last character forever (e.g. a trailing "\n"). Stop explicitly once there is nothing left to search.
		if (From >= Haystack.Len()) { break; }
		const int32 At = Haystack.Find(Needle, ESearchCase::CaseSensitive, ESearchDir::FromStart, From);
		if (At == INDEX_NONE) { break; }
		++Count;
		From = At + NeedleLen;
	}
	return Count;
}
} // namespace

FProjectHistogram ComputeProjectHistogram(const FVerseProjectContainer& Container)
{
	FProjectHistogram H;
	H.Packages = Container.Packages.Num();
	for (const FVersePackageContainer& Package : Container.Packages)
	{
		for (const FVerseSourceFile& File : Package.SourceFiles)
		{
			++H.Files;
			TArray<uint8> Bytes;
			Bytes.AddUninitialized(File.GetSourceCodeSize());
			File.GetSourceCode(Bytes);
			const FString Text = FString(FUTF8ToTCHAR(reinterpret_cast<const char*>(Bytes.GetData()), Bytes.Num()));

			H.Lines += CountOccurrences(Text, TEXT("\n")) + 1;
			H.Classes += CountOccurrences(Text, TEXT(":= class")) + CountOccurrences(Text, TEXT(":=class"));
			H.Structs += CountOccurrences(Text, TEXT(":= struct")) + CountOccurrences(Text, TEXT(":=struct"));
			H.Interfaces += CountOccurrences(Text, TEXT(":= interface")) + CountOccurrences(Text, TEXT(":=interface"));
			H.Enums += CountOccurrences(Text, TEXT(":= enum")) + CountOccurrences(Text, TEXT(":=enum"));
			H.Editables += CountOccurrences(Text, TEXT("@editable"));
			H.Localizes += CountOccurrences(Text, TEXT("<localizes>"));
			H.FuncDefs += CountOccurrences(Text, TEXT(")<"));
		}
	}
	return H;
}

FString FProjectHistogram::ToString() const
{
	const int32 AvgLines = Files > 0 ? Lines / Files : 0;
	return FString::Printf(
		TEXT("packages=%d files=%d lines=%d avg_lines/file=%d classes=%d structs=%d interfaces=%d enums=%d @editable=%d localizes=%d funcdefs=%d"),
		Packages, Files, Lines, AvgLines, Classes, Structs, Interfaces, Enums, Editables, Localizes, FuncDefs);
}
