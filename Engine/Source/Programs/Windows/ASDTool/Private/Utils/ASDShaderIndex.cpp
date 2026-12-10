// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/ASDShaderIndex.h"
#include "ASDUtils.h"
#include "Algo/AllOf.h"
#include "Containers/Set.h"

#include "Dom/JsonObject.h"
#include "Hash/xxhash.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace ASDTool::ShaderIndex
{

FString GetLibraryPublishDir(const FString& GroupName)
{
	return GroupName.Equals(DefaultGroupName, ESearchCase::IgnoreCase) ? FString() : GroupName;
}

FString GetPublishDirPath(const FString& Root, const FString& Dir)
{
	return Dir.IsEmpty() ? Root : Root / Dir;
}

bool TryParseShaderHash(FStringView Text, FShaderHash& OutHash)
{
	if (Text.Len() != FXxHash64::GetStringLen())
	{
		return false;
	}
	for (const TCHAR Char : Text)
	{
		if (!FChar::IsHexDigit(Char))
		{
			return false;
		}
	}
	FXxHash64 Parsed;
	Parsed.FromString(Text);
	OutHash = Parsed;
	return true;
}

bool IsDefaultGroupLibrary(const FLibraryAssignment& Library)
{
	return Library.bIsGlobal;
}

static bool ParseHashArray(const FJsonObject& Object, const TCHAR* Field, const FString& LibraryName, TArray<FShaderHash>& OutHashes, FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object.TryGetArrayField(Field, Values))
	{
		OutError = FString::Printf(TEXT("library '%s' has no '%s' array"), *LibraryName, Field);
		return false;
	}
	OutHashes.Reserve(Values->Num());
	for (int32 Index = 0; Index < Values->Num(); ++Index)
	{
		FString Text;
		FShaderHash Hash;
		// Typed: TryGetString would also turn a JSON number into text, after it lost precision as a double
		const TSharedPtr<FJsonValue>& Value = (*Values)[Index];
		if (!Value.IsValid() || Value->Type != EJson::String || !Value->TryGetString(Text) || !TryParseShaderHash(Text, Hash))
		{
			OutError = FString::Printf(TEXT("library '%s' %s[%d] is not a 16-character hex shader hash"), *LibraryName, Field, Index);
			return false;
		}
		OutHashes.Add(Hash);
	}
	return true;
}

static bool ParseGroups(const FJsonObject& Object, FLibraryAssignment& Library, FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* GroupValues = nullptr;
	if (!Object.TryGetArrayField(TEXT("Groups"), GroupValues))
	{
		OutError = FString::Printf(TEXT("library '%s' has no 'Groups' array"), *Library.Name);
		return false;
	}
	Library.Groups.Reserve(GroupValues->Num());
	TSet<FIoChunkId> SeenChunkIds;
	SeenChunkIds.Reserve(GroupValues->Num());
	for (int32 GroupIndex = 0; GroupIndex < GroupValues->Num(); ++GroupIndex)
	{
		const TSharedPtr<FJsonObject>* GroupObject = nullptr;
		FString ChunkIdText;
		const TArray<TSharedPtr<FJsonValue>>* ShaderValues = nullptr;
		// HasTypedField: TryGetStringField would also take a number, whose rounded digits parse as another id
		if (!(*GroupValues)[GroupIndex].IsValid() || !(*GroupValues)[GroupIndex]->TryGetObject(GroupObject) || !GroupObject->IsValid()
			|| !(*GroupObject)->HasTypedField<EJson::String>(TEXT("ChunkId")) || !(*GroupObject)->TryGetStringField(TEXT("ChunkId"), ChunkIdText)
			|| !(*GroupObject)->TryGetArrayField(TEXT("Shaders"), ShaderValues))
		{
			OutError = FString::Printf(TEXT("library '%s' Groups[%d] is not an object with a ChunkId string and Shaders"), *Library.Name, GroupIndex);
			return false;
		}

		// FromHex only checks the length
		const bool bIsHex = ChunkIdText.Len() == sizeof(FIoChunkId) * 2
			&& Algo::AllOf(ChunkIdText, [](TCHAR Char) { return FChar::IsHexDigit(Char); });
		FShaderGroupAssignment& Group = Library.Groups.AddDefaulted_GetRef();
		Group.ChunkId = bIsHex ? FIoChunkId::FromHex(ChunkIdText) : FIoChunkId();
		if (!Group.ChunkId.IsValid() || Group.ChunkId.GetChunkType() != EIoChunkType::ShaderCode)
		{
			OutError = FString::Printf(TEXT("library '%s' Groups[%d] has an invalid ShaderCode ChunkId '%s'"), *Library.Name, GroupIndex, *ChunkIdText);
			return false;
		}
		bool bAlreadySeen = false;
		SeenChunkIds.Add(Group.ChunkId, &bAlreadySeen);
		if (bAlreadySeen)
		{
			OutError = FString::Printf(TEXT("library '%s' lists ChunkId '%s' twice"), *Library.Name, *ChunkIdText);
			return false;
		}
		Group.ShaderIndices.Reserve(ShaderValues->Num());
		for (const TSharedPtr<FJsonValue>& Value : *ShaderValues)
		{
			double Number = -1.0;
			if (!Value.IsValid() || Value->Type != EJson::Number || !Value->TryGetNumber(Number)
				|| Number != FMath::FloorToDouble(Number) || Number < 0.0 || Number >= static_cast<double>(Library.Shaders.Num()))
			{
				OutError = FString::Printf(TEXT("library '%s' Groups[%d] has a shader index outside its %d shaders"), *Library.Name, GroupIndex, Library.Shaders.Num());
				return false;
			}
			Group.ShaderIndices.Add(static_cast<int32>(Number));
		}
	}
	return true;
}

bool ParseLibraryAssignment(const FString& JsonText, FString& OutFormatAndPlatform, TArray<FLibraryAssignment>& OutLibraries, FString& OutError, int32* OutVersion)
{
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("not valid JSON");
		return false;
	}

	// Typed and exact: TryGetNumberField alone would round 1.4 and accept the string "1"
	double Version = 0.0;
	if (!Root->HasTypedField<EJson::Number>(TEXT("Version")) || !Root->TryGetNumberField(TEXT("Version"), Version)
		|| Version != FMath::FloorToDouble(Version) || Version < MinLibraryAssignmentVersion || Version > LibraryAssignmentVersion)
	{
		OutError = FString::Printf(TEXT("unsupported Version %g (expected %d to %d)"), Version, MinLibraryAssignmentVersion, LibraryAssignmentVersion);
		return false;
	}
	if (OutVersion)
	{
		*OutVersion = static_cast<int32>(Version);
	}
	const bool bHasGroups = Version >= LibraryAssignmentGroupsVersion;
	if (!Root->TryGetStringField(TEXT("FormatAndPlatform"), OutFormatAndPlatform) || OutFormatAndPlatform.IsEmpty())
	{
		OutError = TEXT("missing FormatAndPlatform");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* LibraryValues = nullptr;
	if (!Root->TryGetArrayField(TEXT("Libraries"), LibraryValues))
	{
		OutError = TEXT("missing Libraries array");
		return false;
	}

	OutLibraries.Reset(LibraryValues->Num());
	for (int32 Index = 0; Index < LibraryValues->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!(*LibraryValues)[Index].IsValid() || !(*LibraryValues)[Index]->TryGetObject(Object) || !Object->IsValid())
		{
			OutError = FString::Printf(TEXT("Libraries[%d] is not an object"), Index);
			return false;
		}

		FLibraryAssignment& Library = OutLibraries.AddDefaulted_GetRef();
		const FJsonObject& Fields = **Object;
		const bool bHasRequiredFields =
			Fields.TryGetStringField(TEXT("Library"), Library.Name) &&
			Fields.TryGetStringField(TEXT("CodeContainer"), Library.CodeContainer) &&
			Fields.TryGetBoolField(TEXT("IsGlobal"), Library.bIsGlobal) &&
			Fields.TryGetBoolField(TEXT("IsIAD"), Library.bIsIAD) &&
			Fields.TryGetBoolField(TEXT("IsOnDemand"), Library.bIsOnDemand) &&
			Fields.TryGetBoolField(TEXT("IsEncrypted"), Library.bIsEncrypted);
		if (!bHasRequiredFields)
		{
			OutError = FString::Printf(TEXT("Libraries[%d] is missing Library, CodeContainer or a flag"), Index);
			return false;
		}
		// Library names become SODB/PSDB file names and, per library, publish folder names
		if (!ASDCore::IsValidPSDBLibraryName(Library.Name) || Library.Name.Equals(DefaultGroupName, ESearchCase::IgnoreCase))
		{
			OutError = FString::Printf(TEXT("library '%s' has an invalid name (allowed: [A-Za-z0-9_-], not '%s')"), *Library.Name, DefaultGroupName);
			return false;
		}
		for (int32 Previous = 0; Previous < OutLibraries.Num() - 1; ++Previous)
		{
			if (OutLibraries[Previous].Name.Equals(Library.Name, ESearchCase::IgnoreCase))
			{
				OutError = FString::Printf(TEXT("libraries '%s' and '%s' have the same name"), *OutLibraries[Previous].Name, *Library.Name);
				return false;
			}
		}

		TArray<FShaderHash> ShaderMaps;
		if (!ParseHashArray(Fields, TEXT("ShaderMaps"), Library.Name, ShaderMaps, OutError) ||
			!ParseHashArray(Fields, TEXT("Shaders"), Library.Name, Library.Shaders, OutError))
		{
			return false;
		}
		Library.NumShaderMaps = ShaderMaps.Num();

		if (bHasGroups && !ParseGroups(Fields, Library, OutError))
		{
			return false;
		}
	}
	return true;
}

bool LoadLibraryAssignment(const FString& Path, FString& OutFormatAndPlatform, TArray<FLibraryAssignment>& OutLibraries, FString& OutError, int32* OutVersion)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		OutError = FString::Printf(TEXT("cannot read library assignment '%s'"), *Path);
		return false;
	}
	if (!ParseLibraryAssignment(Text, OutFormatAndPlatform, OutLibraries, OutError, OutVersion))
	{
		OutError = FString::Printf(TEXT("'%s': %s"), *Path, *OutError);
		return false;
	}
	return true;
}

void BuildLibraryGroups(TConstArrayView<FLibraryAssignment> Libraries, TMap<FString, TSet<FShaderHash>>& OutGroups)
{
	// The default group always exists: it is also where shaders in no library go
	OutGroups.FindOrAdd(DefaultGroupName);
	for (const FLibraryAssignment& Library : Libraries)
	{
		OutGroups.FindOrAdd(IsDefaultGroupLibrary(Library) ? FString(DefaultGroupName) : Library.Name).Append(Library.Shaders);
	}
}

} // namespace ASDTool::ShaderIndex
