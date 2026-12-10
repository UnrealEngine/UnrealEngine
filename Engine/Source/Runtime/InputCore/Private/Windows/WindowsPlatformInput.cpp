// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Windows/WindowsPlatformInput.h"
#include "InputCoreTypes.h"
#include "Windows/WindowsHWrapper.h"

uint32 FWindowsPlatformInput::GetKeyMap( uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings )
{
#define ADDKEYMAP(KeyCode, KeyName)		if (NumMappings<MaxMappings) { KeyCodes[NumMappings]=KeyCode; KeyNames[NumMappings]=KeyName; ++NumMappings; };

	uint32 NumMappings = 0;

	if ( KeyCodes && KeyNames && (MaxMappings > 0) )
	{
		ADDKEYMAP( VK_LBUTTON, TEXT("LeftMouseButton") );
		ADDKEYMAP( VK_RBUTTON, TEXT("RightMouseButton") );
		ADDKEYMAP( VK_MBUTTON, TEXT("MiddleMouseButton") );

		ADDKEYMAP( VK_XBUTTON1, TEXT("ThumbMouseButton") );
		ADDKEYMAP( VK_XBUTTON2, TEXT("ThumbMouseButton2") );

		ADDKEYMAP( VK_BACK, TEXT("BackSpace") );
		ADDKEYMAP( VK_TAB, TEXT("Tab") );
		ADDKEYMAP( VK_RETURN, TEXT("Enter") );
		ADDKEYMAP( VK_PAUSE, TEXT("Pause") );

		ADDKEYMAP( VK_CAPITAL, TEXT("CapsLock") );
		ADDKEYMAP( VK_ESCAPE, TEXT("Escape") );
		ADDKEYMAP( VK_SPACE, TEXT("SpaceBar") );
		ADDKEYMAP( VK_PRIOR, TEXT("PageUp") );
		ADDKEYMAP( VK_NEXT, TEXT("PageDown") );
		ADDKEYMAP( VK_END, TEXT("End") );
		ADDKEYMAP( VK_HOME, TEXT("Home") );

		ADDKEYMAP( VK_LEFT, TEXT("Left") );
		ADDKEYMAP( VK_UP, TEXT("Up") );
		ADDKEYMAP( VK_RIGHT, TEXT("Right") );
		ADDKEYMAP( VK_DOWN, TEXT("Down") );

		ADDKEYMAP( VK_INSERT, TEXT("Insert") );
		ADDKEYMAP( VK_DELETE, TEXT("Delete") );

		ADDKEYMAP( VK_NUMPAD0, TEXT("NumPadZero") );
		ADDKEYMAP( VK_NUMPAD1, TEXT("NumPadOne") );
		ADDKEYMAP( VK_NUMPAD2, TEXT("NumPadTwo") );
		ADDKEYMAP( VK_NUMPAD3, TEXT("NumPadThree") );
		ADDKEYMAP( VK_NUMPAD4, TEXT("NumPadFour") );
		ADDKEYMAP( VK_NUMPAD5, TEXT("NumPadFive") );
		ADDKEYMAP( VK_NUMPAD6, TEXT("NumPadSix") );
		ADDKEYMAP( VK_NUMPAD7, TEXT("NumPadSeven") );
		ADDKEYMAP( VK_NUMPAD8, TEXT("NumPadEight") );
		ADDKEYMAP( VK_NUMPAD9, TEXT("NumPadNine") );

		ADDKEYMAP( VK_MULTIPLY, TEXT("Multiply") );
		ADDKEYMAP( VK_ADD, TEXT("Add") );
		ADDKEYMAP( VK_SUBTRACT, TEXT("Subtract") );
		ADDKEYMAP( VK_DECIMAL, TEXT("Decimal") );
		ADDKEYMAP( VK_DIVIDE, TEXT("Divide") );

		ADDKEYMAP( VK_F1, TEXT("F1") );
		ADDKEYMAP( VK_F2, TEXT("F2") );
		ADDKEYMAP( VK_F3, TEXT("F3") );
		ADDKEYMAP( VK_F4, TEXT("F4") );
		ADDKEYMAP( VK_F5, TEXT("F5") );
		ADDKEYMAP( VK_F6, TEXT("F6") );
		ADDKEYMAP( VK_F7, TEXT("F7") );
		ADDKEYMAP( VK_F8, TEXT("F8") );
		ADDKEYMAP( VK_F9, TEXT("F9") );
		ADDKEYMAP( VK_F10, TEXT("F10") );
		ADDKEYMAP( VK_F11, TEXT("F11") );
		ADDKEYMAP( VK_F12, TEXT("F12") );

		ADDKEYMAP( VK_NUMLOCK, TEXT("NumLock") );

		ADDKEYMAP( VK_SCROLL, TEXT("ScrollLock") );

		ADDKEYMAP( VK_LSHIFT, TEXT("LeftShift") );
		ADDKEYMAP( VK_RSHIFT, TEXT("RightShift") );
		ADDKEYMAP( VK_LCONTROL, TEXT("LeftControl") );
		ADDKEYMAP( VK_RCONTROL, TEXT("RightControl") );
		ADDKEYMAP( VK_LMENU, TEXT("LeftAlt") );
		ADDKEYMAP( VK_RMENU, TEXT("RightAlt") );
		ADDKEYMAP( VK_LWIN, TEXT("LeftCommand") );
		ADDKEYMAP( VK_RWIN, TEXT("RightCommand") );

		TMap<uint32, uint32> ScanToVKMap;
#define MAP_OEM_VK_TO_SCAN(KeyCode) { const uint32 CharCode = MapVirtualKey(KeyCode,2); if (CharCode != 0) { ScanToVKMap.Add(CharCode,KeyCode); } }
		MAP_OEM_VK_TO_SCAN(VK_OEM_1);
		MAP_OEM_VK_TO_SCAN(VK_OEM_2);
		MAP_OEM_VK_TO_SCAN(VK_OEM_3);
		MAP_OEM_VK_TO_SCAN(VK_OEM_4);
		MAP_OEM_VK_TO_SCAN(VK_OEM_5);
		MAP_OEM_VK_TO_SCAN(VK_OEM_6);
		MAP_OEM_VK_TO_SCAN(VK_OEM_7);
		MAP_OEM_VK_TO_SCAN(VK_OEM_8);
		MAP_OEM_VK_TO_SCAN(VK_OEM_PLUS);
		MAP_OEM_VK_TO_SCAN(VK_OEM_COMMA);
		MAP_OEM_VK_TO_SCAN(VK_OEM_MINUS);
		MAP_OEM_VK_TO_SCAN(VK_OEM_PERIOD);
		MAP_OEM_VK_TO_SCAN(VK_OEM_102);
#undef  MAP_OEM_VK_TO_SCAN

		static const uint32 MAX_KEY_MAPPINGS(256);
		uint32 CharCodes[MAX_KEY_MAPPINGS];
		FString CharKeyNames[MAX_KEY_MAPPINGS];
		const int32 CharMappings = GetCharKeyMap(CharCodes, CharKeyNames, MAX_KEY_MAPPINGS);

		for (int32 MappingIndex = 0; MappingIndex < CharMappings; ++MappingIndex)
		{
			ScanToVKMap.Remove(CharCodes[MappingIndex]);
		}

		for (auto It(ScanToVKMap.CreateConstIterator()); It; ++It)
		{
			ADDKEYMAP(It.Value(), FString::Chr((TCHAR)It.Key()));
		}
	}

	check(NumMappings < MaxMappings);
	return NumMappings;

#undef ADDKEYMAP
}

uint32 FWindowsPlatformInput::GetCharKeyMap(uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings)
{
	return FGenericPlatformInput::GetStandardPrintableKeyMap(KeyCodes, KeyNames, MaxMappings, true, false);
}

namespace UE::WindowsPlatformInput::Private
{
	/**
	 * The scancode of the physical key that produces each US-QWERTY character, for the printable keys the
	 * engine's character map covers.
	 */
	static uint32 GetUSScanCodeForChar(uint32 USChar)
	{
		static const TMap<uint32, uint32> ScanCodeByUSChar =
		{
			{'`', 0x29}, {'1', 0x02}, {'2', 0x03}, {'3', 0x04}, {'4', 0x05}, {'5', 0x06}, {'6', 0x07},
			{'7', 0x08}, {'8', 0x09}, {'9', 0x0A}, {'0', 0x0B}, {'-', 0x0C}, {'=', 0x0D},

			{'Q', 0x10}, {'W', 0x11}, {'E', 0x12}, {'R', 0x13}, {'T', 0x14}, {'Y', 0x15}, {'U', 0x16},
			{'I', 0x17}, {'O', 0x18}, {'P', 0x19}, {'[', 0x1A}, {']', 0x1B}, {'\\', 0x2B},

			{'A', 0x1E}, {'S', 0x1F}, {'D', 0x20}, {'F', 0x21}, {'G', 0x22}, {'H', 0x23}, {'J', 0x24},
			{'K', 0x25}, {'L', 0x26}, {';', 0x27}, {'\'', 0x28},

			{'Z', 0x2C}, {'X', 0x2D}, {'C', 0x2E}, {'V', 0x2F}, {'B', 0x30}, {'N', 0x31}, {'M', 0x32},
			{',', 0x33}, {'.', 0x34}, {'/', 0x35},

			{' ', 0x39},
		};

		const uint32* ScanCode = ScanCodeByUSChar.Find(USChar);
		return ScanCode != nullptr ? *ScanCode : 0;
	}

	/** FKey -> US character, inverted from the engine's canonical printable-key table. */
	static TMap<FKey, uint32> BuildKeyToUSCharMap()
	{
		constexpr uint32 MaxMappings = 256;
		uint32 CharCodes[MaxMappings];
		FString CharKeyNames[MaxMappings];
		const uint32 NumMappings = FWindowsPlatformInput::GetCharKeyMap(CharCodes, CharKeyNames, MaxMappings);

		TMap<FKey, uint32> KeyToUSChar;
		KeyToUSChar.Reserve(NumMappings);
		for (uint32 Index = 0; Index < NumMappings; ++Index)
		{
			KeyToUSChar.Add(FKey(*CharKeyNames[Index]), CharCodes[Index]);
		}

		return KeyToUSChar;
	}

	/** Resolve the physical key at USScanCode to the key it produces on TargetLayout. */
	static FKey RemapScanCodeToLayout(uint32 USScanCode, HKL TargetLayout)
	{
		const uint32 TargetVk = ::MapVirtualKeyEx(USScanCode, MAPVK_VSC_TO_VK_EX, TargetLayout);
		if (TargetVk == 0)
		{
			return FKey();
		}

		constexpr uint32 DeadKeyFlag = 0x80000000u;
		const uint32 TargetCharResult = ::MapVirtualKeyEx(TargetVk, MAPVK_VK_TO_CHAR, TargetLayout);
		if ((TargetCharResult & DeadKeyFlag) != 0)
		{
			return FKey();
		}

		const uint32 TargetChar = TargetCharResult & 0xFFFFu;
		// Resolved the way a key press on the active layout is, so a converted bind matches what the key sends.
		const FKey Remapped = FInputKeyManager::Get().FindKeyFromCodes(TargetVk, TargetChar);
		if (!Remapped.IsValid() || !Remapped.IsBindableToActions())
		{
			return FKey();
		}

		return Remapped;
	}

	/**
	 * Keep the table one-to-one. A key whose target position yields nothing stays where it is, and nothing stops
	 * another key from landing on it; where two keys would end up on the same key, leave the remapped ones in place.
	 * Repeats because a dropped remap turns its key back into itself, which can collide with a remap in turn.
	 */
	static void RemoveCollidingRemaps(TMap<FKey, FKey>& InOutRemapTable, const TSet<FKey>& RemappableKeys)
	{
		bool bRemovedAny = true;
		while (bRemovedAny)
		{
			bRemovedAny = false;

			TMap<FKey, int32> SourceCountByResult;
			SourceCountByResult.Reserve(RemappableKeys.Num());
			for (const FKey& Key : RemappableKeys)
			{
				const FKey* Remapped = InOutRemapTable.Find(Key);
				++SourceCountByResult.FindOrAdd(Remapped != nullptr ? *Remapped : Key);
			}

			for (TMap<FKey, FKey>::TIterator It = InOutRemapTable.CreateIterator(); It; ++It)
			{
				if (SourceCountByResult.FindChecked(It.Value()) > 1)
				{
					It.RemoveCurrent();
					bRemovedAny = true;
				}
			}
		}
	}

	/** Build the complete US -> TargetLayout key table. */
	static void BuildRemapTable(HKL TargetLayout, TMap<FKey, FKey>& OutRemapTable)
	{
		OutRemapTable.Reset();

		const TMap<FKey, uint32> KeyToUSChar = BuildKeyToUSCharMap();
		TSet<FKey> RemappableKeys;
		RemappableKeys.Reserve(KeyToUSChar.Num());
		for (const TPair<FKey, uint32>& KeyAndUSChar : KeyToUSChar)
		{
			const uint32 USScanCode = GetUSScanCodeForChar(KeyAndUSChar.Value);
			if (USScanCode == 0)
			{
				continue;
			}

			RemappableKeys.Add(KeyAndUSChar.Key);

			const FKey Remapped = RemapScanCodeToLayout(USScanCode, TargetLayout);
			if (Remapped.IsValid() && Remapped != KeyAndUSChar.Key)
			{
				OutRemapTable.Add(KeyAndUSChar.Key, Remapped);
			}
		}

		RemoveCollidingRemaps(OutRemapTable, RemappableKeys);
	}
}

bool FWindowsPlatformInput::BuildKeyRemapTableFromUSToCurrentKeyboardLayout(TMap<FKey, FKey>& OutRemapTable)
{
	using namespace UE::WindowsPlatformInput::Private;

	check(IsInGameThread());

	BuildRemapTable(::GetKeyboardLayout(0), OutRemapTable);
	return true;
}

FString FWindowsPlatformInput::GetCurrentKeyboardLayoutId()
{
	check(IsInGameThread());

	WCHAR LayoutId[KL_NAMELENGTH] = {};
	if (::GetKeyboardLayoutName(LayoutId) == 0)
	{
		return FString();
	}

	return FString(LayoutId);
}
