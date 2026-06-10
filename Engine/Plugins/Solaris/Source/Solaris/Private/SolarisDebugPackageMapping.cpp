// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "SolarisDebugPackageMapping.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/JSON/JSON.h"


uLang::CUTF8String FSolarisDebugPackageMapping::MapPathToClient(FName VersePackageName, const uLang::CUTF8String& PackageRelativePath) const
{
	const uLang::CUTF8String* ClientDirPath = PackageNameToClientDirPath.Find(VersePackageName);
	if (ClientDirPath)
	{
		return uLang::CUTF8String("%s/%s", **ClientDirPath, *PackageRelativePath);
	}

	// Couldn't substitute the path, return empty string
	return uLang::CUTF8String();
}

FSolarisDebugSnippetPath FSolarisDebugPackageMapping::MapPathFromClient(const uLang::CUTF8StringView& ClientPath) const
{
	uLang::CUTF8String NormalizedClientPath = uLang::FilePathUtils::NormalizePath(ClientPath);
	const uLang::CUTF8StringView& NormalizedClientPathView = NormalizedClientPath.ToStringView();
	for (const TPair<FName, uLang::CUTF8String>& Entry : PackageNameToClientDirPath)
	{
		if (NormalizedClientPathView.StartsWith(Entry.Value))
		{
			return { Entry.Key, NormalizedClientPathView.SubViewTrimBegin(Entry.Value.ByteLen() + 1) };
		}
	}

	// Couldn't substitute the path, return empty struct
	return {};
}

bool FSolarisDebugPackageMapping::Serialize(TArray<uint8>& OutPackageMappingJsonUTF8) const
{
	// The format of the mapping is
	// { "mapping": [{"packageName": "MyPackage1", "dirPath": "My/Dir/Path1"}, ...] } 

	uLang::CUTF8StringBuilder Result;
	Result.Append(R"({ "mapping": [)");
	const char* Separator = "";
	for (const TPair<FName, uLang::CUTF8String>& Entry : PackageNameToClientDirPath)
	{
		ANSICHAR VersePackageName[NAME_SIZE];
		Entry.Key.GetPlainANSIString(VersePackageName);
		Result.AppendFormat(R"(%s{"packageName": "%s", "dirPath": "%s"})", Separator, *uLang::EscapeJSON(VersePackageName), *uLang::EscapeJSON(Entry.Value));
		Separator = ", ";
	}
	Result.Append("]}");
	OutPackageMappingJsonUTF8.Reset();
	OutPackageMappingJsonUTF8.AddUninitialized(Result.ByteLen());
	FMemory::Memcpy(&OutPackageMappingJsonUTF8[0], &Result[0], Result.ByteLen());

	return true;
}

bool FSolarisDebugPackageMapping::UnSerialize(const TArray<uint8>& PackageMappingJsonUTF8)
{
	// Set up RapidJSON document
	uLang::JSONAllocator Allocator;
	uLang::JSONMemoryPoolAllocator MemoryPoolAllocator(RAPIDJSON_ALLOCATOR_DEFAULT_CHUNK_CAPACITY, &Allocator);
	const size_t StackCapacity = 1024;
	uLang::JSONDocument MessageDocument(&MemoryPoolAllocator, StackCapacity, &Allocator);

	// Parse request message into document
	MessageDocument.Parse((const char*)PackageMappingJsonUTF8.GetData(), PackageMappingJsonUTF8.Num());
	if (MessageDocument.HasParseError())
	{
		return false;
	}

	// Decode mapping
	auto MappingArray = MessageDocument.FindMember("mapping");
	if (MappingArray == MessageDocument.MemberEnd() || !MappingArray->value.IsArray())
	{
		return false;
	}

	// Decode array of map entries
	PackageNameToClientDirPath.Reset();
	PackageNameToClientDirPath.Reserve(MappingArray->value.Size());
	for (uint32_t Index = 0; Index < MappingArray->value.Size(); ++Index)
	{
		const uLang::JSONValue& Entry = MappingArray->value[Index];
		if (!Entry.IsObject())
		{
			return false;
		}

		auto PackageName = Entry.FindMember("packageName");
		auto DirPath = Entry.FindMember("dirPath");
		if (PackageName == Entry.MemberEnd() || !PackageName->value.IsString()
			|| DirPath == Entry.MemberEnd() || !DirPath->value.IsString())
		{
			return false;
		}

		PackageNameToClientDirPath.Add(PackageName->value.GetString(), DirPath->value.GetString());
	}

	return true;
}

