// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreConfigHelpers.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MessageDialog.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Dom/JsonObject.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogIoStoreConfig, Log, All);

namespace
{
	bool DecodeAesKey(const FString& KeyBase64, FAES::FAESKey& OutKey)
	{
		TArray<uint8> KeyBytes;
		if (!FBase64::Decode(KeyBase64, KeyBytes) || KeyBytes.Num() != FAES::FAESKey::KeySize)
		{
			return false;
		}
		FMemory::Memcpy(OutKey.Key, KeyBytes.GetData(), FAES::FAESKey::KeySize);
		return true;
	}

	bool AddUniqueKey(const FGuid& Guid, const FAES::FAESKey& Key, TMap<FGuid, FAES::FAESKey>& InOutKeys, FString& OutError)
	{
		if (const FAES::FAESKey* ExistingKey = InOutKeys.Find(Guid))
		{
			if (!(*ExistingKey == Key))
			{
				OutError = FString::Printf(TEXT("GUID %s is given more than once with different keys"), *Guid.ToString());
				return false;
			}
			return true;
		}
		InOutKeys.Add(Guid, Key);
		return true;
	}

	// Build-share paths contain '+' (e.g. "++Fortnite+Main-CL-<cl>"), so a '+' only separates files where the text
	// before it names an existing file.
	bool SplitKeyChainFileList(const FString& FileList, TArray<FString>& OutFiles, FString& OutError)
	{
		TArray<FString> Segments;
		FileList.ParseIntoArray(Segments, TEXT("+"), /*InCullEmpty*/ false);

		FString Pending;
		bool bHasPending = false;
		for (const FString& Segment : Segments)
		{
			if (bHasPending)
			{
				Pending += TEXT("+");
				Pending += Segment;
			}
			else
			{
				Pending = Segment;
				bHasPending = true;
			}

			if (!Pending.IsEmpty() && FPaths::FileExists(Pending))
			{
				OutFiles.Add(Pending);
				bHasPending = false;
			}
		}

		if (bHasPending && !Pending.IsEmpty())
		{
			// Deliberately does NOT echo the value. -cryptokeys is one letter from -cryptokey, so
			// an unresolved value may be an inline key, and this text is logged at Error. There is
			// no way to tell the two apart by content -- any 43 base64 characters decode to a
			// KeySize key, so a dense path IS a valid key, and '+' is both the list separator and a
			// base64 character. The caller typed the value, so naming the counts costs them nothing
			// and keeps key material structurally out of the log.
			// Only OutFiles.Num() is a meaningful count. Segments.Num() counts raw '+'-split
			// pieces, and a resolved path may have consumed several of them -- build-share paths
			// like "++Fortnite+Main-CL-<n>" are the reason this splitter rejoins at all -- so any
			// arithmetic between the two would overstate how many entries are bad.
			OutError = FString::Printf(
				TEXT("Cannot read keychain file: %d -cryptokeys entr%s resolved, then the rest of the value did not name an existing file. ")
				TEXT("It is not echoed because an unresolved value may be an inline key; check the path."),
				OutFiles.Num(), OutFiles.Num() == 1 ? TEXT("y") : TEXT("ies"));
			return false;
		}
		return true;
	}

	TMap<FGuid, FAES::FAESKey>& GetMutableCommandLineEncryptionKeys()
	{
		static TMap<FGuid, FAES::FAESKey> CommandLineKeys;
		return CommandLineKeys;
	}
}

namespace IoStoreConfig
{
	bool FindZenExePath(FString& OutPath)
	{
		// Priority 1: Config setting (Engine.ini [IoStoreDependencyViewer] ZenExePath)
		FString CustomZenPath;
		if (GConfig && GConfig->GetString(TEXT("IoStoreDependencyViewer"), TEXT("ZenExePath"), CustomZenPath, GEngineIni))
		{
			OutPath = FPaths::ConvertRelativePathToFull(CustomZenPath);
			UE_LOGF(LogIoStoreConfig, Log, "Using zen.exe path from config: %ls", *OutPath);
			return true;
		}

		// Priority 2: Same directory as executable
		FString ExeDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
		OutPath = FPaths::Combine(ExeDir, TEXT("zen.exe"));

		if (!FPaths::FileExists(OutPath))
		{
			// Priority 3: Check -projectdir= command line argument
			FString ProjectDir;
			if (FParse::Value(FCommandLine::Get(), TEXT("projectdir="), ProjectDir))
			{
				ProjectDir = FPaths::ConvertRelativePathToFull(ProjectDir);
				OutPath = FPaths::Combine(ProjectDir, TEXT("Engine"), TEXT("Binaries"), TEXT("Win64"), TEXT("zen.exe"));
				UE_LOGF(LogIoStoreConfig, Log, "Checking for zen.exe using -projectdir: %ls", *OutPath);
			}
		}

		return true;
	}

	bool FindOidcTokenExePath(FString& OutPath, const FString& ZenExePath)
	{
		// Priority 1: Config setting (Engine.ini [IoStoreDependencyViewer] OidcTokenExePath)
		FString CustomOidcPath;
		if (GConfig && GConfig->GetString(TEXT("IoStoreDependencyViewer"), TEXT("OidcTokenExePath"), CustomOidcPath, GEngineIni))
		{
			OutPath = FPaths::ConvertRelativePathToFull(CustomOidcPath);
			UE_LOGF(LogIoStoreConfig, Log, "Using OidcToken.exe path from config: %ls", *OutPath);
			return true;
		}

		// Priority 2: Standard Unreal Engine location relative to executable
		OutPath = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPlatformProcess::BaseDir(), TEXT(".."), TEXT("DotNET"), TEXT("OidcToken"), TEXT("win-x64"), TEXT("OidcToken.exe")));

		if (!FPaths::FileExists(OutPath))
		{
			// Priority 3: Check -projectdir= for OidcToken.exe
			FString ProjectDir;
			bool bCheckedProjectDir = FParse::Value(FCommandLine::Get(), TEXT("projectdir="), ProjectDir);
			if (bCheckedProjectDir)
			{
				ProjectDir = FPaths::ConvertRelativePathToFull(ProjectDir);
				OutPath = FPaths::Combine(ProjectDir, TEXT("Engine"), TEXT("Binaries"), TEXT("DotNET"), TEXT("OidcToken"), TEXT("win-x64"), TEXT("OidcToken.exe"));
				UE_LOGF(LogIoStoreConfig, Log, "OidcToken.exe not found in standard location, checking -projectdir: %ls", *OutPath);
			}

			if (!FPaths::FileExists(OutPath))
			{
				// Priority 4: Same directory as zen.exe (only if zen.exe path provided and exists)
				if (!ZenExePath.IsEmpty() && FPaths::FileExists(ZenExePath))
				{
					FString ZenDir = FPaths::GetPath(ZenExePath);
					OutPath = FPaths::Combine(ZenDir, TEXT("OidcToken.exe"));
					if (bCheckedProjectDir)
					{
						UE_LOGF(LogIoStoreConfig, Log, "OidcToken.exe not found in project directory, checking zen.exe directory: %ls", *OutPath);
					}
					else
					{
						UE_LOGF(LogIoStoreConfig, Log, "OidcToken.exe not found in standard location, checking zen.exe directory: %ls", *OutPath);
					}
				}
			}
		}

		return true;
	}

	bool ValidateZenExe(const FString& ZenExePath, bool bShowDialog)
	{
		if (FPaths::FileExists(ZenExePath))
		{
			return true;
		}

		// zen.exe not found
		UE_LOGF(LogIoStoreConfig, Error, "zen.exe not found at: %ls", *ZenExePath);
		UE_LOGF(LogIoStoreConfig, Error, "Cannot proceed without zen.exe. Please:");
		UE_LOGF(LogIoStoreConfig, Error, "  1. Place zen.exe in %ls, or", *FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir()));
		UE_LOGF(LogIoStoreConfig, Error, "  2. Set ZenExePath in Engine.ini [IoStoreDependencyViewer] section");

		if (bShowDialog)
		{
			FMessageDialog::Open(EAppMsgType::Ok,
				FText::FromString(FString::Printf(
					TEXT("zen.exe not found at:\n%s\n\nCannot proceed without zen.exe.\n\nPlease place zen.exe in the application directory or configure ZenExePath in Engine.ini."),
					*ZenExePath)));
		}

		return false;
	}

	bool ValidateOidcTokenExe(const FString& OidcExePath, bool bShowWarning)
	{
		if (FPaths::FileExists(OidcExePath))
		{
			return true;
		}

		// OidcToken.exe not found - warning only (not fatal)
		if (bShowWarning)
		{
			UE_LOGF(LogIoStoreConfig, Warning, "OidcToken.exe not found at: %ls", *OidcExePath);
			UE_LOGF(LogIoStoreConfig, Warning, "Cloud authentication may fail without OidcToken.exe");
			UE_LOGF(LogIoStoreConfig, Warning, "Continuing anyway - zen.exe may handle authentication internally");
		}

		return false;
	}

	FString EscapeCommandLineArgument(const FString& Argument)
	{
		FString Result;
		Result.Reserve(Argument.Len() * 2);

		for (int32 i = 0; i < Argument.Len(); ++i)
		{
			int32 NumBackslashes = 0;

			// Count consecutive backslashes
			while (i < Argument.Len() && Argument[i] == TEXT('\\'))
			{
				++NumBackslashes;
				++i;
			}

			if (i == Argument.Len())
			{
				// Trailing backslashes before the closing quote - must be doubled
				for (int32 j = 0; j < NumBackslashes * 2; ++j)
				{
					Result.AppendChar(TEXT('\\'));
				}
				break;
			}
			else if (Argument[i] == TEXT('"'))
			{
				// Backslashes before a quote - double them and escape the quote
				// (numBackslashes * 2 + 1) backslashes, then the quote
				for (int32 j = 0; j < NumBackslashes * 2 + 1; ++j)
				{
					Result.AppendChar(TEXT('\\'));
				}
				Result.AppendChar(TEXT('"'));
			}
			else
			{
				// Normal character - backslashes are literal
				for (int32 j = 0; j < NumBackslashes; ++j)
				{
					Result.AppendChar(TEXT('\\'));
				}
				Result.AppendChar(Argument[i]);
			}
		}

		return Result;
	}

	bool IsFullyQualifiedPath(const FString& Path)
	{
		// Stated positively, per platform, rather than as exceptions to FPaths::IsRelative. That
		// function has no platform conditionals (Misc/Paths.cpp): it calls any "<letter>:" prefix
		// rooted on every platform, so building on it made this both too strict on POSIX (where a
		// leading '/' is the only absolute form) and too permissive (where "D:foo" is an ordinary
		// relative filename, ':' being a legal character).
		if (Path.IsEmpty())
		{
			return false;
		}

		const auto IsSeparator = [](TCHAR C) { return C == TEXT('\\') || C == TEXT('/'); };

#if PLATFORM_WINDOWS
		// "\\server\share" -- two leading separators name a fixed host and share. One does not:
		// it resolves against whatever drive the process started on.
		//
		// Both names are required. Callers append their own leaf to whatever passes here, so a
		// bare "//" would become "//<leaf>/<subdir>" -- read by Windows as a server and share,
		// sending a --clean download to a host nobody named.
		if (Path.Len() >= 2 && IsSeparator(Path[0]) && IsSeparator(Path[1]))
		{
			int32 ShareSeparator = INDEX_NONE;
			for (int32 Index = 2; Index < Path.Len(); ++Index)
			{
				if (IsSeparator(Path[Index]))
				{
					ShareSeparator = Index;
					break;
				}
			}

			// Server name non-empty (separator past index 2), and a share name that is itself a
			// name -- not another separator, which would leave the share empty.
			return ShareSeparator > 2
				&& ShareSeparator + 1 < Path.Len()
				&& !IsSeparator(Path[ShareSeparator + 1]);
		}

		// "D:\foo" -- the separator is required. "D:" and "D:foo" resolve against the current
		// directory ON drive D, which is not a fixed location.
		return Path.Len() > 2 && FChar::IsAlpha(Path[0]) && Path[1] == TEXT(':') && IsSeparator(Path[2]);
#else
		return Path[0] == TEXT('/');
#endif
	}

	namespace
	{
		struct FValidCommand
		{
			const TCHAR* Name;
			/** Null for a bare switch; otherwise the switch is Name=<value> and this names the value. */
			const TCHAR* ValuePlaceholder;
		};

		// The branches in IoStoreDependencyViewer.cpp that claim a headless run.
		constexpr FValidCommand ValidCommands[] =
		{
			{ TEXT("ListBuckets"), nullptr },
			{ TEXT("ListBuilds"), nullptr },
			{ TEXT("ExportAssets"), nullptr },
			{ TEXT("ExportDeps"), nullptr },
			{ TEXT("ExportContainerGraph"), nullptr },
			{ TEXT("ExportEdgeAssets"), nullptr },
			{ TEXT("ExportContainerAssets"), TEXT("<container>") },
		};
	}

	const FString& GetValidCommandsText()
	{
		static const FString Text = []()
		{
			FString Result;
			for (const FValidCommand& Command : ValidCommands)
			{
				if (!Result.IsEmpty())
				{
					Result += TEXT(", ");
				}
				Result += TEXT("-");
				Result += Command.Name;
				if (Command.ValuePlaceholder)
				{
					Result += TEXT("=");
					Result += Command.ValuePlaceholder;
				}
			}
			return Result;
		}();
		return Text;
	}

	FString FindUnclaimedCommand(const TCHAR* CommandLine)
	{
		// FParse::Token, not a whitespace split: a quoted value such as -Path="D:/My Exports/x"
		// splits into bare words, and one of them starting with Export would reject a valid run.
		const TCHAR* Stream = CommandLine;
		FString Token;
		while (FParse::Token(Stream, Token, /*UseEscape=*/false))
		{
			if (!Token.StartsWith(TEXT("-")) && !Token.StartsWith(TEXT("/")))
			{
				continue;
			}

			// Case-insensitive, matching how the switch parsing treats flags: -exportTypo must be
			// rejected too, not waved through into GUI mode.
			const FString Flag = Token.RightChop(1);
			if (Flag.StartsWith(TEXT("List"), ESearchCase::IgnoreCase)
				|| Flag.StartsWith(TEXT("Export"), ESearchCase::IgnoreCase))
			{
				return Token;
			}
		}
		return FString();
	}

	FString FindCryptoJsonInSearchPaths(const TMap<FString, FString>& TemplateVars)
	{
		TArray<FString> SearchPaths;
		if (GConfig)
		{
			GConfig->GetArray(TEXT("IoStoreDependencyViewer"), TEXT("CryptoJsonSearchPath"), SearchPaths, GEngineIni);
		}
		if (SearchPaths.Num() == 0)
		{
			return FString();
		}

		for (const FString& Template : SearchPaths)
		{
			FString ResolvedPath = Template;
			for (const auto& Pair : TemplateVars)
			{
				const FString Placeholder = FString::Printf(TEXT("<%s>"), *Pair.Key);
				ResolvedPath.ReplaceInline(*Placeholder, *Pair.Value);
			}

			if (FPaths::FileExists(ResolvedPath))
			{
				return ResolvedPath;
			}
		}
		return FString();
	}

	bool TryLoadCryptoJsonFromSearchPaths(const TMap<FString, FString>& TemplateVars, const FString& DownloadDirectory)
	{
		// Extract platform for local directory structure (required for the destination path).
		const FString* Platform = TemplateVars.Find(TEXT("platform"));
		if (!Platform || Platform->IsEmpty())
		{
			UE_LOGF(LogIoStoreConfig, Warning, "Cannot load crypto.json: 'platform' variable not provided");
			return false;
		}

		UE_LOGF(LogIoStoreConfig, Display, "Searching for crypto.json with variables:");
		for (const auto& Pair : TemplateVars)
		{
			UE_LOGF(LogIoStoreConfig, Display, "  %ls = %ls", *Pair.Key, *Pair.Value);
		}

		const FString ResolvedPath = FindCryptoJsonInSearchPaths(TemplateVars);
		if (ResolvedPath.IsEmpty())
		{
			UE_LOGF(LogIoStoreConfig, Log, "  crypto.json not found in any configured search paths");
			return false;
		}

		UE_LOGF(LogIoStoreConfig, Display, "  Found crypto.json: %ls", *ResolvedPath);

		const FString LocalPlatformMetadataDir = FPaths::Combine(DownloadDirectory, *Platform, TEXT("Metadata"));
		if (!IFileManager::Get().DirectoryExists(*LocalPlatformMetadataDir))
		{
			if (!IFileManager::Get().MakeDirectory(*LocalPlatformMetadataDir, true))
			{
				UE_LOGF(LogIoStoreConfig, Warning, "  Failed to create local Metadata directory: %ls", *LocalPlatformMetadataDir);
				return false;
			}
		}

		const FString LocalCryptoPath = FPaths::Combine(LocalPlatformMetadataDir, TEXT("crypto.json"));
		if (IFileManager::Get().Copy(*LocalCryptoPath, *ResolvedPath, true, true) == COPY_OK)
		{
			UE_LOGF(LogIoStoreConfig, Display, "  Successfully copied crypto.json to: %ls", *LocalCryptoPath);
			return true;
		}

		UE_LOGF(LogIoStoreConfig, Warning, "  Failed to copy crypto.json from %ls to %ls", *ResolvedPath, *LocalCryptoPath);
		return false;
	}

	FString ParseBranchFromBuildName(const FString& BuildName)
	{
		// Parse branch name from build name
		// Examples: "Fortnite-Main-CL-123" → "Main", "Fortnite-Release-40.20-CL-456" → "Release-40.20"
		if (BuildName.Contains(TEXT("-CL-")))
		{
			int32 PrefixEnd = BuildName.Find(TEXT("-"), ESearchCase::IgnoreCase, ESearchDir::FromStart);
			int32 CLStart = BuildName.Find(TEXT("-CL-"), ESearchCase::IgnoreCase);
			if (PrefixEnd != INDEX_NONE && CLStart != INDEX_NONE && CLStart > PrefixEnd)
			{
				// Extract between first dash and "-CL-"
				return BuildName.Mid(PrefixEnd + 1, CLStart - PrefixEnd - 1);
			}
		}

		// Fallback: use entire build name
		return BuildName;
	}

	FString ParseChangelistFromBuildName(const FString& BuildName)
	{
		// Parse changelist number from build name
		// Examples: "Fortnite-Main-CL-12345" → "12345", "Fortnite-Release-40.20-CL-456789" → "456789"
		if (BuildName.Contains(TEXT("-CL-")))
		{
			int32 CLStart = BuildName.Find(TEXT("-CL-"), ESearchCase::IgnoreCase);
			if (CLStart != INDEX_NONE)
			{
				// Extract everything after "-CL-"
				FString CLPart = BuildName.Mid(CLStart + 4); // +4 to skip "-CL-"

				// Find the next non-digit character (if any) to handle cases like "CL-12345-Suffix"
				int32 EndIndex = 0;
				while (EndIndex < CLPart.Len() && FChar::IsDigit(CLPart[EndIndex]))
				{
					EndIndex++;
				}

				if (EndIndex > 0)
				{
					return CLPart.Left(EndIndex);
				}
			}
		}

		// Fallback: return empty string if no CL found
		return FString();
	}

	bool LoadEncryptionKeysFromDirectory(const FString& DirectoryPath, TMap<FGuid, FAES::FAESKey>& OutKeys)
	{
		OutKeys.Empty();

		// Find all crypto.json files recursively
		TArray<FString> CryptoFiles;
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		PlatformFile.FindFilesRecursively(CryptoFiles, *DirectoryPath, TEXT("crypto.json"));

		if (CryptoFiles.Num() == 0)
		{
			UE_LOGF(LogIoStoreConfig, Display, "No crypto.json files found in %ls", *DirectoryPath);
			return false;
		}

		UE_LOGF(LogIoStoreConfig, Display, "Found %d crypto.json file(s), loading encryption keys...", CryptoFiles.Num());

		// Load keys from each crypto.json file and merge
		int32 TotalKeysLoaded = 0;
		for (const FString& CryptoFile : CryptoFiles)
		{
			UE_LOGF(LogIoStoreConfig, Display, "  Loading: %ls", *CryptoFile);

			TMap<FGuid, FAES::FAESKey> FileKeys;
			FString Error;
			if (!LoadKeyChainFile(CryptoFile, FileKeys, Error))
			{
				UE_LOGF(LogIoStoreConfig, Warning, "    Failed to load: %ls", *Error);
				continue;
			}

			for (const TPair<FGuid, FAES::FAESKey>& Pair : FileKeys)
			{
				if (const FAES::FAESKey* ExistingKey = OutKeys.Find(Pair.Key))
				{
					if (!(*ExistingKey == Pair.Value))
					{
						UE_LOGF(LogIoStoreConfig, Warning, "    Key GUID %ls found in multiple crypto.json files with different values! Using first occurrence.", *Pair.Key.ToString());
					}
				}
				else
				{
					OutKeys.Add(Pair.Key, Pair.Value);
					UE_LOGF(LogIoStoreConfig, Display, "    Loaded key: %ls", *Pair.Key.ToString());
					TotalKeysLoaded++;
				}
			}
		}

		UE_LOGF(LogIoStoreConfig, Display, "Successfully loaded %d unique encryption key(s) from %d file(s)", TotalKeysLoaded, CryptoFiles.Num());
		return TotalKeysLoaded > 0;
	}

	bool LoadKeyChainFile(const FString& FilePath, TMap<FGuid, FAES::FAESKey>& OutKeys, FString& OutError)
	{
		OutKeys.Empty();

		FString JsonText;
		if (!FFileHelper::LoadFileToString(JsonText, *FilePath))
		{
			// Not redacted: every caller resolves FilePath first -- a directory scan, or a '+'-list
			// entry that already passed FPaths::FileExists -- so it is never a raw -cryptokeys
			// value. Redacting it here only destroys real paths; the raw value is guarded in
			// SplitKeyChainFileList instead.
			OutError = FString::Printf(TEXT("Cannot read keychain file '%s'"), *FilePath);
			return false;
		}

		TSharedPtr<FJsonObject> RootObject;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), RootObject) || !RootObject.IsValid())
		{
			OutError = FString::Printf(TEXT("Keychain file '%s' is not valid JSON"), *FilePath);
			return false;
		}

		TMap<FGuid, FAES::FAESKey> FileKeys;

		const TSharedPtr<FJsonObject>* PrimaryKeyObject = nullptr;
		if (RootObject->TryGetObjectField(TEXT("EncryptionKey"), PrimaryKeyObject))
		{
			FString KeyBase64;
			// Matches LoadKeyChainFromFileEx, which treats an empty primary key as "no primary key".
			if ((*PrimaryKeyObject)->TryGetStringField(TEXT("Key"), KeyBase64) && !KeyBase64.IsEmpty())
			{
				FAES::FAESKey Key;
				if (!DecodeAesKey(KeyBase64, Key))
				{
					OutError = FString::Printf(TEXT("Keychain file '%s': EncryptionKey.Key is not base64 of %d bytes"), *FilePath, FAES::FAESKey::KeySize);
					return false;
				}
				FileKeys.Add(FGuid(), Key);

				FString GuidText;
				if ((*PrimaryKeyObject)->TryGetStringField(TEXT("Guid"), GuidText) && !GuidText.IsEmpty())
				{
					FGuid Guid;
					if (FGuid::Parse(GuidText, Guid))
					{
						FileKeys.Add(Guid, Key);
					}
					else
					{
						UE_LOGF(LogIoStoreConfig, Warning, "Keychain file '%ls': EncryptionKey.Guid is not a valid GUID; the key is registered under the zero GUID only", *FilePath);
					}
				}
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* SecondaryKeyArray = nullptr;
		if (RootObject->TryGetArrayField(TEXT("SecondaryEncryptionKeys"), SecondaryKeyArray))
		{
			for (int32 EntryIndex = 0; EntryIndex < SecondaryKeyArray->Num(); ++EntryIndex)
			{
				const TSharedPtr<FJsonObject>* EntryObject = nullptr;
				FString GuidText;
				FString KeyBase64;
				FGuid Guid;
				FAES::FAESKey Key;
				if (!(*SecondaryKeyArray)[EntryIndex]->TryGetObject(EntryObject)
					|| !(*EntryObject)->TryGetStringField(TEXT("Guid"), GuidText)
					|| !FGuid::Parse(GuidText, Guid))
				{
					OutError = FString::Printf(TEXT("Keychain file '%s': SecondaryEncryptionKeys[%d] has no valid Guid"), *FilePath, EntryIndex);
					return false;
				}
				if (!(*EntryObject)->TryGetStringField(TEXT("Key"), KeyBase64) || !DecodeAesKey(KeyBase64, Key))
				{
					OutError = FString::Printf(TEXT("Keychain file '%s': SecondaryEncryptionKeys[%d] (GUID %s) Key is not base64 of %d bytes"),
						*FilePath, EntryIndex, *Guid.ToString(), FAES::FAESKey::KeySize);
					return false;
				}
				if (!AddUniqueKey(Guid, Key, FileKeys, OutError))
				{
					OutError = FString::Printf(TEXT("Keychain file '%s': %s"), *FilePath, *OutError);
					return false;
				}
			}
		}

		OutKeys = MoveTemp(FileKeys);
		return true;
	}

	bool ParseInlineCryptoKeys(const FString& KeySpec, TMap<FGuid, FAES::FAESKey>& OutKeys, FString& OutError)
	{
		OutKeys.Empty();

		TArray<FString> Entries;
		KeySpec.ParseIntoArray(Entries, TEXT(","), /*InCullEmpty*/ false);
		if (Entries.IsEmpty())
		{
			OutError = TEXT("-cryptokey has no keys; expected <GUID>:<base64 key>[,<GUID>:<base64 key>...]");
			return false;
		}

		TMap<FGuid, FAES::FAESKey> ParsedKeys;
		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			FString GuidText;
			FString KeyBase64;
			if (!Entries[EntryIndex].Split(TEXT(":"), &GuidText, &KeyBase64))
			{
				OutError = FString::Printf(TEXT("-cryptokey entry %d is not <GUID>:<base64 key>"), EntryIndex);
				return false;
			}

			FGuid Guid;
			if (!FGuid::Parse(GuidText.TrimStartAndEnd(), Guid))
			{
				OutError = FString::Printf(TEXT("-cryptokey entry %d has an invalid GUID"), EntryIndex);
				return false;
			}

			FAES::FAESKey Key;
			if (!DecodeAesKey(KeyBase64.TrimStartAndEnd(), Key))
			{
				OutError = FString::Printf(TEXT("-cryptokey entry %d (GUID %s): key is not base64 of %d bytes"),
					EntryIndex, *Guid.ToString(), FAES::FAESKey::KeySize);
				return false;
			}

			if (!AddUniqueKey(Guid, Key, ParsedKeys, OutError))
			{
				OutError = FString::Printf(TEXT("-cryptokey: %s"), *OutError);
				return false;
			}
		}

		OutKeys = MoveTemp(ParsedKeys);
		return true;
	}

	bool SetCommandLineEncryptionKeys(const FString& KeyChainFiles, const FString& InlineKeys, FString& OutError)
	{
		TMap<FGuid, FAES::FAESKey>& CommandLineKeys = GetMutableCommandLineEncryptionKeys();
		CommandLineKeys.Empty();

		TMap<FGuid, FAES::FAESKey> Keys;

		TArray<FString> Files;
		if (!SplitKeyChainFileList(KeyChainFiles, Files, OutError))
		{
			return false;
		}
		for (const FString& File : Files)
		{
			TMap<FGuid, FAES::FAESKey> FileKeys;
			if (!LoadKeyChainFile(File, FileKeys, OutError))
			{
				return false;
			}
			for (const TPair<FGuid, FAES::FAESKey>& Pair : FileKeys)
			{
				// Every keychain has a primary key under the zero GUID, so differing primaries across files are
				// expected; only a clash on a real GUID is ambiguous.
				const FAES::FAESKey* ExistingKey = Keys.Find(Pair.Key);
				if (!Pair.Key.IsValid() && ExistingKey && !(*ExistingKey == Pair.Value))
				{
					UE_LOGF(LogIoStoreConfig, Warning, "-cryptokeys file %ls has a different primary key; keeping the earlier file's key for the zero GUID", *File);
					continue;
				}
				if (!AddUniqueKey(Pair.Key, Pair.Value, Keys, OutError))
				{
					OutError = FString::Printf(TEXT("-cryptokeys '%s': %s"), *File, *OutError);
					return false;
				}
				UE_LOGF(LogIoStoreConfig, Display, "Loaded key %ls from -cryptokeys file %ls", *Pair.Key.ToString(), *File);
			}
		}

		if (!InlineKeys.IsEmpty())
		{
			TMap<FGuid, FAES::FAESKey> ParsedKeys;
			if (!ParseInlineCryptoKeys(InlineKeys, ParsedKeys, OutError))
			{
				return false;
			}
			for (const TPair<FGuid, FAES::FAESKey>& Pair : ParsedKeys)
			{
				// An explicit zero-GUID key overrides the keychain files' primary key.
				const FAES::FAESKey* ExistingKey = Keys.Find(Pair.Key);
				if (!Pair.Key.IsValid() && ExistingKey && !(*ExistingKey == Pair.Value))
				{
					UE_LOGF(LogIoStoreConfig, Warning, "-cryptokey zero-GUID key replaces the primary key from -cryptokeys");
					Keys.Add(Pair.Key, Pair.Value);
				}
				else if (!AddUniqueKey(Pair.Key, Pair.Value, Keys, OutError))
				{
					OutError = FString::Printf(TEXT("-cryptokey: %s"), *OutError);
					return false;
				}
				UE_LOGF(LogIoStoreConfig, Display, "Loaded key %ls from -cryptokey", *Pair.Key.ToString());
			}
		}

		CommandLineKeys = MoveTemp(Keys);
		return true;
	}

	const TMap<FGuid, FAES::FAESKey>& GetCommandLineEncryptionKeys()
	{
		return GetMutableCommandLineEncryptionKeys();
	}

	void MergeEncryptionKeys(const TMap<FGuid, FAES::FAESKey>& Overrides, TMap<FGuid, FAES::FAESKey>& InOutKeys)
	{
		for (const TPair<FGuid, FAES::FAESKey>& Pair : Overrides)
		{
			if (const FAES::FAESKey* ExistingKey = InOutKeys.Find(Pair.Key))
			{
				if (!(*ExistingKey == Pair.Value))
				{
					UE_LOGF(LogIoStoreConfig, Warning, "Command-line key %ls replaces the crypto.json key with the same GUID", *Pair.Key.ToString());
				}
			}
			InOutKeys.Add(Pair.Key, Pair.Value);
		}
	}

	bool ParseDownloadIni(const FString& IniPath, FCloudBuildConfig& OutConfig)
	{
		FConfigFile DownloadConfig;
		DownloadConfig.Read(IniPath);

		DownloadConfig.GetString(TEXT("CloudBuild"), TEXT("Namespace"), OutConfig.Namespace);
		DownloadConfig.GetString(TEXT("CloudBuild"), TEXT("BucketId"), OutConfig.BucketId);
		DownloadConfig.GetString(TEXT("CloudBuild"), TEXT("BuildId"), OutConfig.BuildId);
		DownloadConfig.GetString(TEXT("CloudBuild"), TEXT("Host"), OutConfig.Host);
		DownloadConfig.GetString(TEXT("CloudBuild"), TEXT("BuildName"), OutConfig.BuildName);
		DownloadConfig.GetString(TEXT("CloudBuild"), TEXT("Changelist"), OutConfig.Changelist);
		DownloadConfig.GetString(TEXT("CloudBuild"), TEXT("Platforms"), OutConfig.Platforms);

		FString PartialStr;
		DownloadConfig.GetString(TEXT("CloudBuild"), TEXT("PartialDownloadsEnabled"), PartialStr);
		OutConfig.bPartialDownload = PartialStr.Equals(TEXT("true"), ESearchCase::IgnoreCase);

		OutConfig.DownloadDirectory = FPaths::GetPath(IniPath);

		if (OutConfig.Namespace.IsEmpty() || OutConfig.BucketId.IsEmpty() || OutConfig.BuildId.IsEmpty())
		{
			UE_LOGF(LogIoStoreConfig, Error, "download.ini missing required fields (Namespace, BucketId, BuildId): %ls", *IniPath);
			return false;
		}

		return true;
	}

	TArray<FString> ScanPlatformDirectories(const FString& DownloadPath)
	{
		TArray<FString> PlatformDirs;
		IFileManager::Get().IterateDirectory(*DownloadPath, [&PlatformDirs](const TCHAR* Path, bool bIsDirectory) -> bool
		{
			if (bIsDirectory)
			{
				FString DirName = FPaths::GetCleanFilename(Path);
				if (!DirName.StartsWith(TEXT(".")) && !DirName.Equals(TEXT("PartCache")) && !DirName.Equals(TEXT("FortniteGame")))
				{
					FString MetadataPath = FPaths::Combine(Path, TEXT("Metadata"));
					if (IFileManager::Get().DirectoryExists(*MetadataPath))
					{
						PlatformDirs.Add(DirName);
					}
				}
			}
			return true;
		});
		return PlatformDirs;
	}

	bool WriteDownloadIni(const FString& DownloadPath, const FCloudBuildConfig& Config)
	{
		FString DownloadIniPath = FPaths::Combine(DownloadPath, TEXT("download.ini"));
		FConfigFile DownloadConfig;
		DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BuildName"), *Config.BuildName);
		DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BuildId"), *Config.BuildId);
		DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Changelist"), *Config.Changelist);
		DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Namespace"), *Config.Namespace);
		DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BucketId"), *Config.BucketId);
		DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Host"), *Config.Host);
		DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("PartialDownloadsEnabled"), Config.bPartialDownload ? TEXT("true") : TEXT("false"));
		if (!Config.Platforms.IsEmpty())
		{
			DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Platforms"), *Config.Platforms);
		}
		return DownloadConfig.Write(DownloadIniPath);
	}

	void CleanupPartCache(const FString& BaseDownloadDirectory)
	{
		if (BaseDownloadDirectory.IsEmpty())
		{
			return;
		}

		FString PartCacheDir = FPaths::Combine(BaseDownloadDirectory, TEXT("PartCache"));
		if (FPaths::DirectoryExists(PartCacheDir))
		{
			IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
			if (PlatformFile.DeleteDirectoryRecursively(*PartCacheDir))
			{
				UE_LOGF(LogIoStoreConfig, Display, "Cleaned up PartCache directory: %ls", *PartCacheDir);
			}
			else
			{
				UE_LOGF(LogIoStoreConfig, Warning, "Failed to delete PartCache directory: %ls", *PartCacheDir);
			}
		}
	}

	void LoadCryptoKeysForBuild(const FCloudBuildConfig& Config)
	{
		if (Config.BuildName.IsEmpty() || Config.Platforms.IsEmpty())
		{
			return;
		}

		FString ChangelistNumber = ParseChangelistFromBuildName(Config.BuildName);
		if (ChangelistNumber.IsEmpty())
		{
			ChangelistNumber = Config.Changelist;
		}

		TArray<FString> PlatformList;
		Config.Platforms.ParseIntoArray(PlatformList, TEXT(","));
		for (FString& Platform : PlatformList)
		{
			Platform.TrimStartAndEndInline();
			TMap<FString, FString> TemplateVars;
			TemplateVars.Add(TEXT("buildname"), Config.BuildName);
			TemplateVars.Add(TEXT("branchname"), ParseBranchFromBuildName(Config.BuildName));
			TemplateVars.Add(TEXT("cl"), ChangelistNumber);
			TemplateVars.Add(TEXT("platform"), Platform);
			TryLoadCryptoJsonFromSearchPaths(TemplateVars, Config.DownloadDirectory);
		}
	}
}
