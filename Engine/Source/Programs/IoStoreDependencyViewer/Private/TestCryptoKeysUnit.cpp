// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreConfigHelpers.h"
#include "IoStoreDependencyViewer.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AES.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

/**
 * Unit tests for the -cryptokeys / -cryptokey plumbing in IoStoreConfig: inline key parsing and validation,
 * keychain file loading (including the primary key's Guid), command-line keys winning over directory keys,
 * and that no key material reaches the log or an error message.
 *
 * Invoked via -TestCryptoKeysUnit. Uses generated keys and files under the user temp directory.
 */

DEFINE_LOG_CATEGORY_STATIC(LogCryptoKeysTest, Log, All);

namespace CryptoKeysTest
{
	class FLogCapture : public FOutputDevice
	{
	public:
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			FScopeLock Lock(&CapturedLock);
			Captured += Message;
			Captured += TEXT('\n');
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}

		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		void Append(const FString& Text)
		{
			FScopeLock Lock(&CapturedLock);
			Captured += Text;
			Captured += TEXT('\n');
		}

		FString GetCaptured()
		{
			FScopeLock Lock(&CapturedLock);
			return Captured;
		}

	private:
		FCriticalSection CapturedLock;
		FString Captured;
	};

	struct FTestKey
	{
		FGuid Guid;
		FAES::FAESKey Key;
		FString Base64;
	};

	FTestKey MakeTestKey(uint8 Seed)
	{
		FTestKey TestKey;
		TestKey.Guid = FGuid(0x1000u + Seed, 0x2000u + Seed, 0x3000u + Seed, 0x4000u + Seed);
		for (int32 ByteIndex = 0; ByteIndex < FAES::FAESKey::KeySize; ++ByteIndex)
		{
			TestKey.Key.Key[ByteIndex] = static_cast<uint8>(Seed * 31 + ByteIndex * 7 + 1);
		}
		TestKey.Base64 = FBase64::Encode(TestKey.Key.Key, FAES::FAESKey::KeySize);
		return TestKey;
	}

	// FBase64::Decode strips trailing '=' and accepts unpadded input, so every key has a second
	// spelling that DecodeAesKey -- and therefore ParseInlineCryptoKeys -- accepts. Searching for
	// this one also catches the padded form, which has it as a prefix.
	FString MakeUnpaddedBase64(const FString& Base64)
	{
		FString Unpadded = Base64;
		Unpadded.RemoveFromEnd(TEXT("="));
		return Unpadded;
	}

	// The whole key AND the pieces a '+' split would leave. -cryptokeys separates entries with
	// '+', which is also a base64 character, so a leak of a key containing '+' naturally shows
	// one piece rather than the whole string -- searching only for the whole key would pass while
	// half of it sat in the log.
	TArray<FString> MakeKeyTextFragments(const FString& Base64)
	{
		TArray<FString> Fragments;
		Fragments.Add(MakeUnpaddedBase64(Base64));

		TArray<FString> Pieces;
		Base64.ParseIntoArray(Pieces, TEXT("+"), /*InCullEmpty*/ true);
		for (const FString& Piece : Pieces)
		{
			// Short pieces collide with ordinary words; only judge substantial ones.
			if (Piece.Len() >= 8)
			{
				Fragments.Add(Piece);
			}
		}
		return Fragments;
	}

	FString MakeInlineEntry(const FTestKey& TestKey)
	{
		return TestKey.Guid.ToString(EGuidFormats::DigitsWithHyphens) + TEXT(":") + TestKey.Base64;
	}

	bool HasKey(const TMap<FGuid, FAES::FAESKey>& Keys, const FGuid& Guid, const FAES::FAESKey& Expected)
	{
		const FAES::FAESKey* Found = Keys.Find(Guid);
		return Found && *Found == Expected;
	}

	struct FTestContext
	{
		int32 NumPassed = 0;
		int32 NumFailed = 0;
		FString TempDir;
		FLogCapture LogCapture;

		void Report(const FString& TestName, bool bPassed)
		{
			if (bPassed)
			{
				UE_LOGF(LogCryptoKeysTest, Display, "  [PASS] %ls", *TestName);
				++NumPassed;
			}
			else
			{
				UE_LOGF(LogCryptoKeysTest, Error, "  [FAIL] %ls", *TestName);
				++NumFailed;
			}
		}

		FString WriteFile(const FString& RelativePath, const FString& Contents)
		{
			const FString FilePath = FPaths::Combine(TempDir, RelativePath);
			FFileHelper::SaveStringToFile(Contents, *FilePath);
			return FilePath;
		}

		// Error strings are logged by callers, so they are checked for key material alongside the log.
		bool ParseInline(const FString& KeySpec, TMap<FGuid, FAES::FAESKey>& OutKeys)
		{
			FString Error;
			const bool bOk = IoStoreConfig::ParseInlineCryptoKeys(KeySpec, OutKeys, Error);
			LogCapture.Append(Error);
			return bOk;
		}

		bool LoadKeyChain(const FString& FilePath, TMap<FGuid, FAES::FAESKey>& OutKeys)
		{
			FString Error;
			const bool bOk = IoStoreConfig::LoadKeyChainFile(FilePath, OutKeys, Error);
			LogCapture.Append(Error);
			return bOk;
		}

		bool SetCommandLine(const FString& KeyChainFiles, const FString& InlineKeys, FString& OutError)
		{
			// Callers reuse one Error across a run of checks, so clear it here: a check must see
			// this call's output, never the previous call's.
			OutError.Reset();
			const bool bOk = IoStoreConfig::SetCommandLineEncryptionKeys(KeyChainFiles, InlineKeys, OutError);
			LogCapture.Append(OutError);
			return bOk;
		}

		bool SetCommandLine(const FString& KeyChainFiles, const FString& InlineKeys)
		{
			FString Error;
			return SetCommandLine(KeyChainFiles, InlineKeys, Error);
		}
	};

	FString MakeSecondaryKeyChainJson(const TArray<FTestKey>& TestKeys)
	{
		TArray<FString> Entries;
		for (const FTestKey& TestKey : TestKeys)
		{
			Entries.Add(FString::Printf(TEXT("{\"Name\":\"test\",\"Guid\":\"%s\",\"Key\":\"%s\"}"), *TestKey.Guid.ToString(), *TestKey.Base64));
		}
		return FString::Printf(TEXT("{\"SecondaryEncryptionKeys\":[%s]}"), *FString::Join(Entries, TEXT(",")));
	}

	void RunInlineTests(FTestContext& Context, const FTestKey& KeyA, const FTestKey& KeyB)
	{
		TMap<FGuid, FAES::FAESKey> Keys;

		const bool bSingle = Context.ParseInline(MakeInlineEntry(KeyA), Keys);
		Context.Report(TEXT("Inline: single valid key"), bSingle && Keys.Num() == 1 && HasKey(Keys, KeyA.Guid, KeyA.Key));

		const bool bMultiple = Context.ParseInline(MakeInlineEntry(KeyA) + TEXT(",") + KeyB.Guid.ToString() + TEXT(":") + KeyB.Base64, Keys);
		Context.Report(TEXT("Inline: multiple keys, mixed GUID formats"),
			bMultiple && Keys.Num() == 2 && HasKey(Keys, KeyA.Guid, KeyA.Key) && HasKey(Keys, KeyB.Guid, KeyB.Key));

		Context.Report(TEXT("Inline: bad GUID rejected"), !Context.ParseInline(TEXT("not-a-guid:") + KeyA.Base64, Keys));
		Context.Report(TEXT("Inline: key and GUID swapped rejected"), !Context.ParseInline(KeyA.Base64 + TEXT(":") + KeyA.Guid.ToString(), Keys));

		const uint8 ShortKey[16] = {};
		const FString ShortKeyBase64 = FBase64::Encode(ShortKey, UE_ARRAY_COUNT(ShortKey));
		Context.Report(TEXT("Inline: 16-byte key rejected"), !Context.ParseInline(KeyA.Guid.ToString() + TEXT(":") + ShortKeyBase64, Keys));

		uint8 LongKey[FAES::FAESKey::KeySize + 1] = {};
		FMemory::Memcpy(LongKey, KeyA.Key.Key, FAES::FAESKey::KeySize);
		const FString LongKeyBase64 = FBase64::Encode(LongKey, UE_ARRAY_COUNT(LongKey));
		Context.Report(TEXT("Inline: 33-byte key rejected"), !Context.ParseInline(KeyA.Guid.ToString() + TEXT(":") + LongKeyBase64, Keys));

		Context.Report(TEXT("Inline: non-base64 key rejected"), !Context.ParseInline(KeyA.Guid.ToString() + TEXT(":!!not base64!!"), Keys));
		Context.Report(TEXT("Inline: missing separator rejected"), !Context.ParseInline(KeyA.Guid.ToString() + KeyA.Base64, Keys));
		Context.Report(TEXT("Inline: empty list rejected"), !Context.ParseInline(TEXT(","), Keys));
		Context.Report(TEXT("Inline: empty entry after a valid key rejected"), !Context.ParseInline(MakeInlineEntry(KeyA) + TEXT(","), Keys));
		Context.Report(TEXT("Inline: one bad entry fails the whole list"),
			!Context.ParseInline(MakeInlineEntry(KeyA) + TEXT(",") + KeyB.Guid.ToString() + TEXT(":") + ShortKeyBase64, Keys) && Keys.IsEmpty());
		Context.Report(TEXT("Inline: same GUID with different keys rejected"),
			!Context.ParseInline(MakeInlineEntry(KeyA) + TEXT(",") + KeyA.Guid.ToString() + TEXT(":") + KeyB.Base64, Keys));
	}

	void RunKeyChainFileTests(FTestContext& Context, const FTestKey& KeyA, const FTestKey& KeyB)
	{
		TMap<FGuid, FAES::FAESKey> Keys;

		const FString SecondaryFile = Context.WriteFile(TEXT("secondary.json"), MakeSecondaryKeyChainJson({ KeyA, KeyB }));
		const bool bSecondary = Context.LoadKeyChain(SecondaryFile, Keys);
		Context.Report(TEXT("Keychain: SecondaryEncryptionKeys keep their GUIDs"),
			bSecondary && Keys.Num() == 2 && HasKey(Keys, KeyA.Guid, KeyA.Key) && HasKey(Keys, KeyB.Guid, KeyB.Key));

		const FString PrimaryWithGuidFile = Context.WriteFile(TEXT("primary_guid.json"),
			FString::Printf(TEXT("{\"EncryptionKey\":{\"Name\":\"Default\",\"Guid\":\"%s\",\"Key\":\"%s\"}}"), *KeyA.Guid.ToString(), *KeyA.Base64));
		const bool bPrimaryWithGuid = Context.LoadKeyChain(PrimaryWithGuidFile, Keys);
		Context.Report(TEXT("Keychain: EncryptionKey with Guid registered under zero GUID and its GUID"),
			bPrimaryWithGuid && Keys.Num() == 2 && HasKey(Keys, FGuid(), KeyA.Key) && HasKey(Keys, KeyA.Guid, KeyA.Key));

		const FString PrimaryNoGuidFile = Context.WriteFile(TEXT("primary_noguid.json"),
			FString::Printf(TEXT("{\"EncryptionKey\":{\"Name\":\"Default\",\"Key\":\"%s\"}}"), *KeyA.Base64));
		const bool bPrimaryNoGuid = Context.LoadKeyChain(PrimaryNoGuidFile, Keys);
		Context.Report(TEXT("Keychain: EncryptionKey without Guid registered under zero GUID only"),
			bPrimaryNoGuid && Keys.Num() == 1 && HasKey(Keys, FGuid(), KeyA.Key));

		const FString PrimaryBadGuidFile = Context.WriteFile(TEXT("primary_badguid.json"),
			FString::Printf(TEXT("{\"EncryptionKey\":{\"Guid\":\"not-a-guid\",\"Key\":\"%s\"},\"SecondaryEncryptionKeys\":[{\"Guid\":\"%s\",\"Key\":\"%s\"}]}"),
				*KeyA.Base64, *KeyB.Guid.ToString(), *KeyB.Base64));
		const bool bPrimaryBadGuid = Context.LoadKeyChain(PrimaryBadGuidFile, Keys);
		Context.Report(TEXT("Keychain: unparseable EncryptionKey.Guid keeps the zero-GUID and secondary keys"),
			bPrimaryBadGuid && Keys.Num() == 2 && HasKey(Keys, FGuid(), KeyA.Key) && HasKey(Keys, KeyB.Guid, KeyB.Key));

		// Pins the @return contract of LoadKeyChainFile. The primary is in the map under the zero
		// GUID -- and under its own Guid -- before any secondary is read, so the duplicate-GUID
		// check fires between primary and secondary, not just between two secondaries.
		const FString PrimaryGuidClashFile = Context.WriteFile(TEXT("primary_guid_clash.json"),
			FString::Printf(TEXT("{\"EncryptionKey\":{\"Guid\":\"%s\",\"Key\":\"%s\"},\"SecondaryEncryptionKeys\":[{\"Guid\":\"%s\",\"Key\":\"%s\"}]}"),
				*KeyA.Guid.ToString(), *KeyA.Base64, *KeyA.Guid.ToString(), *KeyB.Base64));
		Context.Report(TEXT("Keychain: a secondary entry reusing EncryptionKey.Guid with a different key fails the load"),
			!Context.LoadKeyChain(PrimaryGuidClashFile, Keys) && Keys.IsEmpty());

		const FString PrimaryZeroGuidClashFile = Context.WriteFile(TEXT("primary_zero_guid_clash.json"),
			FString::Printf(TEXT("{\"EncryptionKey\":{\"Key\":\"%s\"},\"SecondaryEncryptionKeys\":[{\"Guid\":\"%s\",\"Key\":\"%s\"}]}"),
				*KeyA.Base64, *FGuid().ToString(), *KeyB.Base64));
		Context.Report(TEXT("Keychain: a secondary entry reusing the primary's zero GUID with a different key fails the load"),
			!Context.LoadKeyChain(PrimaryZeroGuidClashFile, Keys) && Keys.IsEmpty());

		// Bounds the two above: AddUniqueKey treats a repeat of the same key as agreement.
		const FString PrimaryGuidRepeatFile = Context.WriteFile(TEXT("primary_guid_repeat.json"),
			FString::Printf(TEXT("{\"EncryptionKey\":{\"Guid\":\"%s\",\"Key\":\"%s\"},\"SecondaryEncryptionKeys\":[{\"Guid\":\"%s\",\"Key\":\"%s\"}]}"),
				*KeyA.Guid.ToString(), *KeyA.Base64, *KeyA.Guid.ToString(), *KeyA.Base64));
		const bool bRepeat = Context.LoadKeyChain(PrimaryGuidRepeatFile, Keys);
		Context.Report(TEXT("Keychain: a secondary entry repeating EncryptionKey.Guid with the SAME key is accepted"),
			bRepeat && Keys.Num() == 2 && HasKey(Keys, FGuid(), KeyA.Key) && HasKey(Keys, KeyA.Guid, KeyA.Key));

		const FString BadLengthFile = Context.WriteFile(TEXT("bad_length.json"),
			FString::Printf(TEXT("{\"SecondaryEncryptionKeys\":[{\"Guid\":\"%s\",\"Key\":\"AAAA\"}]}"), *KeyA.Guid.ToString()));
		Context.Report(TEXT("Keychain: wrong key length is an error, not a crash"), !Context.LoadKeyChain(BadLengthFile, Keys) && Keys.IsEmpty());

		const FString MissingGuidFile = Context.WriteFile(TEXT("missing_guid.json"),
			FString::Printf(TEXT("{\"SecondaryEncryptionKeys\":[{\"Key\":\"%s\"}]}"), *KeyA.Base64));
		Context.Report(TEXT("Keychain: secondary key without Guid rejected"), !Context.LoadKeyChain(MissingGuidFile, Keys));

		const FString MalformedFile = Context.WriteFile(TEXT("malformed.json"), TEXT("{ not json"));
		Context.Report(TEXT("Keychain: malformed JSON rejected"), !Context.LoadKeyChain(MalformedFile, Keys));

		Context.Report(TEXT("Keychain: missing file rejected"), !Context.LoadKeyChain(FPaths::Combine(Context.TempDir, TEXT("does_not_exist.json")), Keys));
	}

	// -cryptokeys never echoes an unresolved value, because no content test can separate a key
	// from a dense path. These pin that structurally: nothing the caller passed comes back, and
	// the message still says enough to act on. Resolved paths ARE named -- see the keychain tests.
	void RunErrorTextTests(FTestContext& Context, const FTestKey& KeyA, const FTestKey& KeyB)
	{
		FString Error;

		// KeyB's base64 contains '+', the list separator, which is exactly why a filter cannot work.
		Context.Report(TEXT("Test fixture: KeyB's base64 contains the '+' list separator"),
			KeyB.Base64.Contains(TEXT("+")));

		const TArray<FString> LeakyValues = {
			KeyA.Guid.ToString() + TEXT(":") + KeyA.Base64,
			KeyA.Base64,
			MakeUnpaddedBase64(KeyA.Base64),
			FString(TEXT("keys.json+")) + KeyA.Base64,
			FString(TEXT("keys.json+")) + KeyB.Base64,
			KeyB.Base64,
		};

		bool bNoValueEchoed = true;
		for (const FString& Value : LeakyValues)
		{
			bNoValueEchoed &= !Context.SetCommandLine(Value, FString(), Error) && !Error.Contains(Value);
			for (const FTestKey* TestKey : { &KeyA, &KeyB })
			{
				for (const FString& Fragment : MakeKeyTextFragments(TestKey->Base64))
				{
					bNoValueEchoed &= !Error.Contains(Fragment);
				}
			}
		}
		Context.Report(TEXT("Error text: an unresolved -cryptokeys value is never echoed, including a key containing '+'"),
			bNoValueEchoed);

		// A path is withheld too -- that is the cost of having no heuristic -- so the message has
		// to carry enough to act on without it.
		const bool bPath = !Context.SetCommandLine(TEXT("D:\\nope\\missing.json"), FString(), Error);
		Context.Report(TEXT("Error text: the message says how many entries resolved and why the value is withheld"),
			bPath && Error.Contains(TEXT("resolved")) && Error.Contains(TEXT("not echoed")));

		IoStoreConfig::SetCommandLineEncryptionKeys(FString(), FString(), Error);
	}

	void RunCommandLineTests(FTestContext& Context, const FTestKey& KeyA, const FTestKey& KeyB, const FTestKey& KeyC)
	{
		const FString FileA = Context.WriteFile(TEXT("cli_a.json"), MakeSecondaryKeyChainJson({ KeyA }));
		const FString FileB = Context.WriteFile(TEXT("cli_b.json"), MakeSecondaryKeyChainJson({ KeyB }));

		const bool bFiles = Context.SetCommandLine(FileA + TEXT("+") + FileB, FString());
		const TMap<FGuid, FAES::FAESKey>& CommandLineKeys = IoStoreConfig::GetCommandLineEncryptionKeys();
		Context.Report(TEXT("Command line: -cryptokeys with two files"),
			bFiles && CommandLineKeys.Num() == 2 && HasKey(CommandLineKeys, KeyA.Guid, KeyA.Key) && HasKey(CommandLineKeys, KeyB.Guid, KeyB.Key));

		const FString PlusDirFile = Context.WriteFile(TEXT("++Build+Main-CL-1/crypto.json"), MakeSecondaryKeyChainJson({ KeyC }));
		const bool bPlusPath = Context.SetCommandLine(PlusDirFile + TEXT("+") + FileA, FString());
		Context.Report(TEXT("Command line: -cryptokeys path containing '+' followed by another file"),
			bPlusPath && IoStoreConfig::GetCommandLineEncryptionKeys().Num() == 2
			&& HasKey(IoStoreConfig::GetCommandLineEncryptionKeys(), KeyC.Guid, KeyC.Key) && HasKey(IoStoreConfig::GetCommandLineEncryptionKeys(), KeyA.Guid, KeyA.Key));

		Context.Report(TEXT("Command line: missing -cryptokeys file fails"), !Context.SetCommandLine(FileA + TEXT("+") + FPaths::Combine(Context.TempDir, TEXT("missing.json")), FString()));

		const FString PrimaryFileA = Context.WriteFile(TEXT("cli_primary_a.json"),
			FString::Printf(TEXT("{\"EncryptionKey\":{\"Guid\":\"%s\",\"Key\":\"%s\"}}"), *KeyA.Guid.ToString(), *KeyA.Base64));
		const FString PrimaryFileB = Context.WriteFile(TEXT("cli_primary_b.json"),
			FString::Printf(TEXT("{\"EncryptionKey\":{\"Guid\":\"%s\",\"Key\":\"%s\"}}"), *KeyB.Guid.ToString(), *KeyB.Base64));
		const bool bTwoPrimaries = Context.SetCommandLine(PrimaryFileA + TEXT("+") + PrimaryFileB, FString());
		const TMap<FGuid, FAES::FAESKey>& PrimaryKeys = IoStoreConfig::GetCommandLineEncryptionKeys();
		Context.Report(TEXT("Command line: two keychain files with different primary keys (first wins for zero GUID)"),
			bTwoPrimaries && PrimaryKeys.Num() == 3 && HasKey(PrimaryKeys, FGuid(), KeyA.Key)
			&& HasKey(PrimaryKeys, KeyA.Guid, KeyA.Key) && HasKey(PrimaryKeys, KeyB.Guid, KeyB.Key));

		const bool bZeroOverride = Context.SetCommandLine(PrimaryFileA, FGuid().ToString() + TEXT(":") + KeyC.Base64);
		Context.Report(TEXT("Command line: inline zero-GUID key replaces a keychain primary key"),
			bZeroOverride && HasKey(IoStoreConfig::GetCommandLineEncryptionKeys(), FGuid(), KeyC.Key)
			&& HasKey(IoStoreConfig::GetCommandLineEncryptionKeys(), KeyA.Guid, KeyA.Key));

		const bool bInvalid = Context.SetCommandLine(FileA, KeyB.Guid.ToString() + TEXT(":AAAA"));
		Context.Report(TEXT("Command line: invalid -cryptokey fails and sets no keys"), !bInvalid && IoStoreConfig::GetCommandLineEncryptionKeys().IsEmpty());

		const bool bConflict = Context.SetCommandLine(FileA, KeyA.Guid.ToString() + TEXT(":") + KeyB.Base64);
		Context.Report(TEXT("Command line: same GUID from -cryptokeys and -cryptokey with different keys fails"), !bConflict);

		// Pins the @return contract of SetCommandLineEncryptionKeys. ParseInlineCryptoKeys runs
		// AddUniqueKey on EVERY guid, so the zero guid is not exempt from the duplicate check --
		// the doc used to imply only a non-zero duplicate could fail the call.
		const FString ZeroGuidText = FGuid().ToString();
		const bool bZeroDuplicate = Context.SetCommandLine(FString(),
			ZeroGuidText + TEXT(":") + KeyA.Base64 + TEXT(",") + ZeroGuidText + TEXT(":") + KeyB.Base64);
		Context.Report(TEXT("Command line: duplicate zero-GUID inline keys with different values fail, and set no keys"),
			!bZeroDuplicate && IoStoreConfig::GetCommandLineEncryptionKeys().IsEmpty());

		// Same guid, same key, twice -- AddUniqueKey must treat that as agreement, not a conflict.
		const bool bZeroDuplicateSame = Context.SetCommandLine(FString(),
			ZeroGuidText + TEXT(":") + KeyA.Base64 + TEXT(",") + ZeroGuidText + TEXT(":") + KeyA.Base64);
		Context.Report(TEXT("Command line: duplicate zero-GUID inline keys with the SAME value succeed"),
			bZeroDuplicateSame && HasKey(IoStoreConfig::GetCommandLineEncryptionKeys(), FGuid(), KeyA.Key));

		// Directory holds A->KeyA and C->KeyC; the command line supplies A->KeyB, so A must resolve to KeyB and C stays.
		const FString LoadDir = FPaths::Combine(Context.TempDir, TEXT("LoadDir"));
		Context.WriteFile(TEXT("LoadDir/Windows/Metadata/crypto.json"), MakeSecondaryKeyChainJson({ KeyA, KeyC }));
		const bool bOverride = Context.SetCommandLine(FString(), KeyA.Guid.ToString() + TEXT(":") + KeyB.Base64);

		TMap<FGuid, FAES::FAESKey> Keys;
		IoStoreConfig::LoadEncryptionKeysFromDirectory(LoadDir, Keys);
		const bool bDirectoryLoaded = HasKey(Keys, KeyA.Guid, KeyA.Key) && HasKey(Keys, KeyC.Guid, KeyC.Key);
		IoStoreConfig::MergeEncryptionKeys(IoStoreConfig::GetCommandLineEncryptionKeys(), Keys);
		Context.Report(TEXT("Command line: -cryptokey wins over crypto.json in the load directory"),
			bOverride && bDirectoryLoaded && Keys.Num() == 2 && HasKey(Keys, KeyA.Guid, KeyB.Key) && HasKey(Keys, KeyC.Guid, KeyC.Key));

		FString Error;
		IoStoreConfig::SetCommandLineEncryptionKeys(FString(), FString(), Error);
	}
}

bool RunTestCryptoKeysUnit()
{
	using namespace CryptoKeysTest;

	UE_LOGF(LogCryptoKeysTest, Display, "========================================");
	UE_LOGF(LogCryptoKeysTest, Display, "Crypto key unit tests");
	UE_LOGF(LogCryptoKeysTest, Display, "========================================");

	FTestContext Context;
	Context.TempDir = FPaths::Combine(FPlatformProcess::UserTempDir(), FString::Printf(TEXT("IoStoreDependencyViewerCryptoKeysTest-%s"), *FGuid::NewGuid().ToString()));
	IFileManager::Get().MakeDirectory(*Context.TempDir, true);

	const FTestKey KeyA = MakeTestKey(1);
	const FTestKey KeyB = MakeTestKey(2);
	const FTestKey KeyC = MakeTestKey(3);

	GLog->AddOutputDevice(&Context.LogCapture);
	RunInlineTests(Context, KeyA, KeyB);
	RunKeyChainFileTests(Context, KeyA, KeyB);
	RunCommandLineTests(Context, KeyA, KeyB, KeyC);
	RunErrorTextTests(Context, KeyA, KeyB);
	GLog->Flush();
	GLog->RemoveOutputDevice(&Context.LogCapture);

	const FString Captured = Context.LogCapture.GetCaptured();
	Context.Report(TEXT("Log capture received the key-loading log lines"), Captured.Contains(FString::Printf(TEXT("Loaded key %s from -cryptokeys file"), *KeyA.Guid.ToString())));
	bool bNoKeyMaterial = true;
	const FTestKey* AllKeys[] = { &KeyA, &KeyB, &KeyC };
	for (const FTestKey* TestKey : AllKeys)
	{
		bNoKeyMaterial &= !Captured.Contains(BytesToHex(TestKey->Key.Key, FAES::FAESKey::KeySize), ESearchCase::IgnoreCase);
		for (const FString& Fragment : MakeKeyTextFragments(TestKey->Base64))
		{
			bNoKeyMaterial &= !Captured.Contains(Fragment);
		}
	}
	// The fixture appends every OutError to the captured text, so this searches both real log
	// lines and every error the suite produced. It asserts the broader property the per-case tests
	// cannot: across every call made here, no key reaches either channel, in base64 or in hex.
	Context.Report(TEXT("No key material survives the log filter, across every call in the suite"), bNoKeyMaterial);

	IFileManager::Get().DeleteDirectory(*Context.TempDir, false, true);

	UE_LOGF(LogCryptoKeysTest, Display, "========================================");
	UE_LOGF(LogCryptoKeysTest, Display, "Summary: %d passed, %d failed", Context.NumPassed, Context.NumFailed);
	UE_LOGF(LogCryptoKeysTest, Display, "========================================");
	return Context.NumFailed == 0;
}
