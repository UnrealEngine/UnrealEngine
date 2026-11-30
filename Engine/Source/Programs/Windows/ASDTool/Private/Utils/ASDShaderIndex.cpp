// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/ASDShaderIndex.h"

#include "Dom/JsonObject.h"
#include "Hash/xxhash.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace ASDTool::ShaderIndex
{

static bool IsWindowsDeviceName(FStringView Stem)
{
	static const TCHAR* const DeviceNames[] = { TEXT("CON"), TEXT("PRN"), TEXT("AUX"), TEXT("NUL") };
	for (const TCHAR* DeviceName : DeviceNames)
	{
		if (Stem.Equals(DeviceName, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	// COM1-9 and LPT1-9
	return Stem.Len() == 4
		&& (Stem.StartsWith(TEXT("COM"), ESearchCase::IgnoreCase) || Stem.StartsWith(TEXT("LPT"), ESearchCase::IgnoreCase))
		&& Stem[3] >= TEXT('1') && Stem[3] <= TEXT('9');
}

bool IsSafeGroupFileName(const FString& Name)
{
	// Leading or trailing dots would allow '.' and '..' (escaping the output directory) and Windows strips trailing dots
	if (Name.IsEmpty() || Name.StartsWith(TEXT(".")) || Name.EndsWith(TEXT(".")))
	{
		return false;
	}
	for (const TCHAR Char : Name)
	{
		const bool bAllowed = FChar::IsAlnum(Char) || Char == TEXT('_') || Char == TEXT('-') || Char == TEXT('.');
		if (!bAllowed || Char > 0x7F)
		{
			return false;
		}
	}
	int32 DotIndex = INDEX_NONE;
	const FStringView NameView(Name);
	const FStringView Stem = NameView.FindChar(TEXT('.'), DotIndex) ? NameView.Left(DotIndex) : NameView;
	return !IsWindowsDeviceName(Stem);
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

bool IsSharedLibrary(const FLibraryAssignment& Library)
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

bool ParseLibraryAssignment(const FString& JsonText, FString& OutFormatAndPlatform, TArray<FLibraryAssignment>& OutLibraries, FString& OutError)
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
		|| Version != static_cast<double>(LibraryAssignmentVersion))
	{
		OutError = FString::Printf(TEXT("unsupported Version %g (expected %d)"), Version, LibraryAssignmentVersion);
		return false;
	}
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
		// Library names become SODB/PSDB file names
		if (!IsSafeGroupFileName(Library.Name) || Library.Name.Equals(SharedGroupName, ESearchCase::IgnoreCase))
		{
			OutError = FString::Printf(TEXT("library '%s' has an invalid name (allowed: [A-Za-z0-9_.-], not '%s')"), *Library.Name, SharedGroupName);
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
	}
	return true;
}

bool LoadLibraryAssignment(const FString& Path, FString& OutFormatAndPlatform, TArray<FLibraryAssignment>& OutLibraries, FString& OutError)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		OutError = FString::Printf(TEXT("cannot read library assignment '%s'"), *Path);
		return false;
	}
	if (!ParseLibraryAssignment(Text, OutFormatAndPlatform, OutLibraries, OutError))
	{
		OutError = FString::Printf(TEXT("'%s': %s"), *Path, *OutError);
		return false;
	}
	return true;
}

void BuildLibraryGroups(TConstArrayView<FLibraryAssignment> Libraries, TMap<FString, TSet<FShaderHash>>& OutGroups)
{
	// Shared always exists: it is also where shaders in no library go
	OutGroups.FindOrAdd(SharedGroupName);
	for (const FLibraryAssignment& Library : Libraries)
	{
		OutGroups.FindOrAdd(IsSharedLibrary(Library) ? FString(SharedGroupName) : Library.Name).Append(Library.Shaders);
	}
}

} // namespace ASDTool::ShaderIndex
