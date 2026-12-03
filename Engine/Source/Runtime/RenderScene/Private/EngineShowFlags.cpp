// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	EngineShowFlags.cpp: Show Flag Definitions.
=============================================================================*/

#include "EngineShowFlags.h"
#include "HAL/IConsoleManager.h"
#include "Hash/xxhash.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"

static const TCHAR* const ShowFlagConsoleVariableHelp =
	TEXT("Allows to override a specific showflag (works in editor and game, \"show\" only works in game and UI only in editor)\n")
	TEXT("Useful to run a build many time with the same showflags (when put in consolevariables.ini like \"showflag.abc=0\")\n")
	TEXT(" 0: force the showflag to be OFF\n")
	TEXT(" 1: force the showflag to be ON\n")
	TEXT(" 2: do not override this showflag (default)");

static bool IsValidNameChar(TCHAR c)
{
	return (c >= (TCHAR)'a' && c <= (TCHAR)'z')
		|| (c >= (TCHAR)'A' && c <= (TCHAR)'Z')
		|| (c >= (TCHAR)'0' && c <= (TCHAR)'9')
		|| (c == (TCHAR)'_');
}

static void SkipWhiteSpace(const TCHAR*& p)
{
	for(;;)
	{
		if(IsValidNameChar(*p) || *p == (TCHAR)',' || *p == (TCHAR)'=')
		{
			return;
		}

		++p;
	}
}

namespace ForcedShowFlagsInternal
{
	/** Bits that the ShowFlag.* cvars of the engine show flags set */
	struct FForcedShowFlags
	{
		/** 1 bits force the engine show flag to be off */
		FEngineShowFlags Force0Mask = FEngineShowFlags(ESFIM_All0);
		/** 1 bits force the engine show flag to be on */
		FEngineShowFlags Force1Mask = FEngineShowFlags(ESFIM_All0);
	};

	FForcedShowFlags& Get()
	{
		static FForcedShowFlags ForcedShowFlags;
		return ForcedShowFlags;
	}
}

namespace ModularShowFlagsInternal
{
	constexpr uint32 NumBytes = FEngineShowFlags::ModularFlagStorageBytes;

	// Per-flag state for reads by index. Readers take no lock because RegisterModularShowFlags fills an entry before it publishes NumFlags
	struct FFlagBits
	{
		uint32 ByteOffset;
		uint8 Mask; // 0 for a flag fixed in this build
		bool bFixedValue;
		EShowFlagGroup Group;
	};

	struct FFlagName
	{
		FString Name;
		FText DisplayName;
	};

	struct FRegisteredModularFlags
	{
		uint32 Offset;
		uint32 FirstFlag;
	};

	// Fixed size because other threads read these while modular show flags register. Room for one flag per storage bit.
	FFlagBits FlagBits[NumBytes * 8];
	std::atomic<uint32> NumFlags{0};

	uint8 ForceClearBits[NumBytes]; // Bits whose ShowFlag.* cvar is 0
	uint8 ForceSetBits[NumBytes];   // Bits whose ShowFlag.* cvar is 1

	// RegisterModularShowFlags stores this after it writes the new flags' defaults
	std::atomic<uint32> NumModularFlagBytes{0};

	// Hold Lock while using the other members
	struct FRegistry
	{
		FTransactionallySafeRWLock Lock;
		TArray<FFlagName> Names;
		TMap<FString, uint32> NameToIndex;
	};

	// Game thread only. Keyed by a hash of the size and of the entry fields that storage and defaults depend on
	TMap<uint64, FRegisteredModularFlags> RegisteredModularFlags;

	FRegistry& GetRegistry()
	{
		static FRegistry Registry;
		return Registry;
	}

	const FFlagBits* Find(uint32 Index)
	{
		const uint32 FlagIndex = Index - FEngineShowFlags::SF_FirstModularFlag;

		return FlagIndex < NumFlags.load(std::memory_order_acquire) ? &FlagBits[FlagIndex] : nullptr;
	}

	int32 FindIndexByName(const FString& Name)
	{
		FRegistry& Registry = GetRegistry();
		UE::TRWScopeLock Lock(Registry.Lock, SLT_ReadOnly);
		const uint32* Index = Registry.NameToIndex.Find(Name);

		return Index ? (int32)*Index : INDEX_NONE;
	}

	FString GetName(uint32 Index)
	{
		FRegistry& Registry = GetRegistry();
		UE::TRWScopeLock Lock(Registry.Lock, SLT_ReadOnly);
		const uint32 FlagIndex = Index - FEngineShowFlags::SF_FirstModularFlag;

		return Registry.Names.IsValidIndex((int32)FlagIndex) ? Registry.Names[FlagIndex].Name : FString();
	}

	void SetBit(uint8& Byte, uint8 Mask, bool bValue)
	{
		Byte = bValue ? uint8(Byte | Mask) : uint8(Byte & ~Mask);
	}

	void UpdateForceBits(const FFlagBits& Flag, int32 Value)
	{
		SetBit(ForceClearBits[Flag.ByteOffset], Flag.Mask, Value == 0);
		SetBit(ForceSetBits[Flag.ByteOffset], Flag.Mask, Value == 1);
	}
}

// Counts custom and modular show flag registrations. FShowFlagByName looks up a missed name again when it changes
static std::atomic<uint32> NumShowFlagRegistrations{0};

// ----------------------------------------------------------------------------

FString FEngineShowFlags::ToString() const
{
	struct FIterSink
	{
		FIterSink(const FEngineShowFlags InEngineShowFlags) : EngineShowFlags(InEngineShowFlags)
		{
		}

		bool HandleShowFlag(uint32 InIndex, const FString& InName)
		{
			EShowFlagGroup Group = FEngineShowFlags::FindShowFlagGroup(*InName);
			if (Group != SFG_Transient)
			{
				if (!ret.IsEmpty())
				{
					ret += (TCHAR)',';
				}

				AddNameByIndex(InIndex, ret);

				ret += (TCHAR)'=';
				ret += EngineShowFlags.GetSingleFlag(InIndex) ? (TCHAR)'1' : (TCHAR)'0';
			}

			return true;
		}

		bool OnEngineShowFlag(uint32 InIndex, const FString& InName)
		{
			return HandleShowFlag(InIndex, InName);
		}

		bool OnCustomShowFlag(uint32 InIndex, const FString& InName)
		{
			return HandleShowFlag(InIndex, InName);
		}

		FString ret;
		const FEngineShowFlags EngineShowFlags;
	};

	FIterSink Sink(*this);

	IterateAllFlags(Sink);

	return Sink.ret;
}

bool FEngineShowFlags::SetFromString(const TCHAR* In)
{
	bool bError = false;

	const TCHAR* p = In;

	SkipWhiteSpace(p);

	while(*p)
	{
		FString Name;

		// jump over name
		while(IsValidNameChar(*p))
		{
			Name += *p++;
		}

		int32 Index = FindIndexByName(*Name);

		// true:set false:clear
		bool bSet = true;

		if(*p == (TCHAR)'=')
		{
			++p;
			if(*p == (TCHAR)'0')
			{
				bSet = false;
			}

			if(*p)
			{
				++p;
			}
		}

		if(Index == INDEX_NONE)
		{
			// unknown name but we try to parse further
			bError = true;
		}
		else
		{
			SetSingleFlag(Index, bSet);
		}

		if(*p == (TCHAR)',')
		{
			++p;
		}
		else if(*p)
		{
			// parse error;
			return false;
		}
	}

	return !bError;
}

bool FEngineShowFlags::GetSingleFlag(uint32 Index) const
{
	switch( Index )
	{
	#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) case SF_##a: return a != 0;
	#include "ShowFlagsValues.inl"
	default:
		if (Index >= SF_FirstModularFlag)
		{
			return GetModularFlag(Index);
		}

		if (Index >= SF_FirstCustom)
		{
			ECustomShowFlag CustomShowFlag = ECustomShowFlag(Index - SF_FirstCustom);
			if (CustomShowFlags.IsValidIndex((uint32)CustomShowFlag))
			{
				return CustomShowFlags[(uint32)CustomShowFlag];
			}
			else if (IsRegisteredCustomShowFlag(CustomShowFlag))
			{
				return false;
			}
		}

		{
			checkf(false, TEXT("GetSingleFlag was called with show flag index %u, which is neither an engine nor a registered custom show flag."), Index);
			return false;
		}
	}
}

void FEngineShowFlags::SetSingleFlag(uint32 Index, bool bSet)
{
	switch( Index )
	{
	#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) case SF_##a: a = bSet?1:0; break;
	#if UE_BUILD_OPTIMIZED_SHOWFLAGS
		#define SHOWFLAG_FIXED_IN_SHIPPING(v,a,...) case SF_##a: break;
	#endif // UE_BUILD_OPTIMIZED_SHOWFLAGS
	#include "ShowFlagsValues.inl"
	default:
		if (Index >= SF_FirstModularFlag)
		{
			SetModularFlag(Index, bSet);
			return;
		}

		UpdateNewCustomShowFlags();

		if (Index >= SF_FirstCustom && (Index - SF_FirstCustom) < (uint32)CustomShowFlags.Num())
		{
			CustomShowFlags[Index - SF_FirstCustom] = bSet;
			return;
		}

		{
			checkf(false, TEXT("SetSingleFlag was called with show flag index %u, which is neither an engine nor a registered custom show flag."), Index);
		}
	}
}

int32 FEngineShowFlags::FindIndexByName(const TCHAR* Name, const TCHAR* CommaSeparatedNames)
{
	if (!Name)
	{
		// invalid input
		return INDEX_NONE;
	}

	if (CommaSeparatedNames == nullptr)
	{
		// search through all defined show flags.
		FString Search = Name;

		#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) if(Search == UE_STRINGIZE(a)) { return (int32)SF_##a; }

		#include "ShowFlagsValues.inl"

		ECustomShowFlag CustomFlagIndex = FindCustomShowFlagByName(Search);
		if (CustomFlagIndex != ECustomShowFlag::None)
		{
			return SF_FirstCustom + (uint32)CustomFlagIndex;
		}

		return ModularShowFlagsInternal::FindIndexByName(Search);
	}
	else
	{
		// iterate through CommaSeparatedNames and test 'Name' equals one of them.
		struct FIterSink
		{
			FIterSink(const TCHAR* InName)
			{
				SearchName = InName;
				Ret = INDEX_NONE;
			}

			bool OnEngineShowFlag(uint32 InIndex, const FString& InName)
			{
				if (InName == SearchName)
				{
					Ret = InIndex;
					return false;
				}

				return true;
			}

			const TCHAR* SearchName;
			uint32 Ret;
		};

		FIterSink Sink(Name);
		IterateAllFlags(Sink, CommaSeparatedNames);
		return Sink.Ret;
	}
}

// Codegen optimization degenerates for very long functions like FindNameByIndex.
// We don't need this code to be particularly fast anyway.
BEGIN_FUNCTION_BUILD_OPTIMIZATION

FString FEngineShowFlags::FindNameByIndex(uint32 InIndex)
{
	FString Name;

	#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) case SF_##a: Name = UE_STRINGIZE(a); break;

	switch (InIndex)
	{
		#include "ShowFlagsValues.inl"
	default:
		return InIndex >= SF_FirstModularFlag ? ModularShowFlagsInternal::GetName(InIndex) : GetCustomShowFlagName(ECustomShowFlag(InIndex - SF_FirstCustom));
	}

	return Name;
}

END_FUNCTION_BUILD_OPTIMIZATION

void FEngineShowFlags::AddNameByIndex(uint32 InIndex, FString& Out)
{
	#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) case SF_##a: Out += UE_STRINGIZE(a); break;

	switch (InIndex)
	{
		#include "ShowFlagsValues.inl"
		default:
			Out += FindNameByIndex(InIndex);
			break;
	}
}

void FEngineShowFlags::RegisterForceFlagConsoleVariables()
{
	struct FIterSink
	{
		bool OnEngineShowFlag(uint32 InIndex, const FString& InName)
		{
			// Modular show flags have no bits in the masks. RegisterModularShowFlags registers their cvars
			if (InIndex >= SF_FirstModularFlag)
			{
				return true;
			}

			// Note: showflags cvars should not be used as options because they are considered as cheat cvars which cannot be altered by the user
			IConsoleManager::Get().RegisterConsoleVariableBitRef(*(FString("ShowFlag.") + InName),
				*InName,
				InIndex,
				(uint8*)&ForcedShowFlagsInternal::Get().Force0Mask,
				(uint8*)&ForcedShowFlagsInternal::Get().Force1Mask,
				ShowFlagConsoleVariableHelp,
				ECVF_Cheat);

			return true;
		}

		bool OnCustomShowFlag(uint32 InIndex, const FString& InName)
		{
			// FEngineShowFlags registers its own integer console variables for custom show flags as they are registered by modules loading
			return false;
		}
	};

	FIterSink Sink;

	IterateAllFlags(Sink);
}

struct FCustomShowFlagData
{
	FString			Name;
	FText			DisplayName;
	EShowFlagGroup	Group = SFG_Custom;
	IConsoleVariable* CVar = nullptr;
};

namespace CustomShowFlagsInternal
{
	TMap<FString, FEngineShowFlags::ECustomShowFlag>& GetNameToIndex()
	{
		static TMap<FString, FEngineShowFlags::ECustomShowFlag> NameToIndex;
		return NameToIndex;
	}

	TArray<FCustomShowFlagData>& GetRegisteredCustomShowFlags()
	{
		static TArray<FCustomShowFlagData> RegisteredCustomShowFlags;
		return RegisteredCustomShowFlags;
	}

	FTransactionallySafeRWLock& GetLock()
	{
		static FTransactionallySafeRWLock Lock;
		return Lock;
	}

	TBitArray<>& GetDefaultState()
	{
		static TBitArray<> DefaultState;
		return DefaultState;
	}
}


// Public custom show flags functions
FEngineShowFlags::ECustomShowFlag FEngineShowFlags::RegisterCustomShowFlag(const TCHAR* InName, bool DefaultEnabled, EShowFlagGroup Group, FText DisplayName)
{
	checkf(IsInGameThread(), TEXT("Custom show flag %s was registered off the game thread. OnCustomShowFlagRegistered is only safe on the game thread."), InName);

	// Sanitize names, only keeping valid characters. Required for FEngineShowFlags::SetFromString() to work.
	const TCHAR* CurrentChar = InName;
	FString Name;

	while (*CurrentChar)
	{
		if (ensureAlwaysMsgf(IsValidNameChar(*CurrentChar), TEXT("Custom showflag \"%s\" contains invalid characters"), InName))
		{
			Name += *CurrentChar;
		}

		++CurrentChar;
	}

	FEngineShowFlags::ECustomShowFlag ReturnIndex;
	{
		const uint32 CurrentIndex = (uint32)FindIndexByName(*Name, nullptr);
		// Check if already exists
		if (CurrentIndex != INDEX_NONE)
		{
			if (ensureAlwaysMsgf(CurrentIndex >= SF_FirstCustom && CurrentIndex < SF_FirstModularFlag, TEXT("Attempted to register a custom showflag with the same name as an engine or modular showflag: %s"), InName))
			{
				return (FEngineShowFlags::ECustomShowFlag)(CurrentIndex - SF_FirstCustom);
			}
			else
			{
				return ECustomShowFlag::None;
			}
		}

		UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_Write);
		TArray<FCustomShowFlagData>& RegisteredCustomShowFlags = CustomShowFlagsInternal::GetRegisteredCustomShowFlags();
		TBitArray<>& DefaultState = CustomShowFlagsInternal::GetDefaultState();

		checkf(RegisteredCustomShowFlags.Num() < int32(SF_FirstModularFlag - SF_FirstCustom), TEXT("Custom show flag %s would get the index of a modular show flag. %d custom show flags are registered."), InName, RegisteredCustomShowFlags.Num());
		ReturnIndex = (FEngineShowFlags::ECustomShowFlag)RegisteredCustomShowFlags.AddDefaulted(1);
		DefaultState.Add(1);
		CustomShowFlagsInternal::GetNameToIndex().Add(Name, ReturnIndex);

		FCustomShowFlagData* Data = &RegisteredCustomShowFlags[(int32)ReturnIndex];
		Data->Name = MoveTemp(Name);
		Data->DisplayName = DisplayName.IsEmpty() ? FText::FromString(Data->Name) : DisplayName;
		Data->Group = Group;

		if (Data->CVar == nullptr)
		{
			Data->CVar = IConsoleManager::Get().RegisterConsoleVariable(*FString::Printf(TEXT("ShowFlag.%s"), *Data->Name), 2,
				ShowFlagConsoleVariableHelp,
				ECVF_Default
			);
		}

		DefaultState[(int32)ReturnIndex] = DefaultEnabled;
	}

	NumShowFlagRegistrations.fetch_add(1, std::memory_order_release);
	FEngineShowFlags::OnCustomShowFlagRegistered.Broadcast();

	return ReturnIndex;
}

void FEngineShowFlags::IterateCustomFlags(TFunctionRef<bool(uint32, const FString&)> Functor)
{
	checkf(IsInGameThread(), TEXT("IterateCustomFlags was called off the game thread, where custom show flags register."));

	const TArray<FCustomShowFlagData>& RegisteredCustomShowFlags = CustomShowFlagsInternal::GetRegisteredCustomShowFlags();

	for (int32 Idx = 0; Idx < RegisteredCustomShowFlags.Num(); ++Idx)
	{
		if (!Functor(Idx + SF_FirstCustom, RegisteredCustomShowFlags[Idx].Name))
		{
			return;
		}
	}
}

uint32 FEngineShowFlags::GetNumModularFlags()
{
	return ModularShowFlagsInternal::NumFlags.load(std::memory_order_acquire);
}

bool FEngineShowFlags::IterateModularFlags(TFunctionRef<bool(uint32, const FString&)> Functor)
{
	checkf(IsInGameThread(), TEXT("IterateModularFlags was called off the game thread, where modular show flags register."));

	const TArray<ModularShowFlagsInternal::FFlagName>& Names = ModularShowFlagsInternal::GetRegistry().Names;

	for (int32 Idx = 0; Idx < Names.Num(); ++Idx)
	{
		if (!Functor(Idx + SF_FirstModularFlag, Names[Idx].Name))
		{
			return false;
		}
	}

	return true;
}

void FEngineShowFlags::RegisterModularShowFlags(uint32 Size, const TCHAR* NamePrefix, EShowFlagGroup Group, TConstArrayView<FModularShowFlagEntry> Entries, uint32& OutStorageOffset)
{
	using namespace ModularShowFlagsInternal;

	checkf(IsInGameThread(), TEXT("The %s modular show flags were registered off the game thread. OnCustomShowFlagRegistered is only safe on the game thread."), NamePrefix);
	checkf(Entries.Num() > 0, TEXT("The %s modular show flags have no flags."), NamePrefix);

	TArray<FFlagName, TInlineAllocator<32>> Names;
	Names.Reserve(Entries.Num());

	const auto ResolveGroup = [Group](const FModularShowFlagEntry& Entry) { return Entry.Group == SFG_Max ? Group : Entry.Group; };

	FXxHash64Builder HashBuilder;
	HashBuilder.Update(&Size, sizeof(Size));

	for (const FModularShowFlagEntry& Entry : Entries)
	{
		// The main switch is the Enabled member and takes the bare prefix as its name
		const bool bMainSwitch = FCString::Strcmp(Entry.Member, TEXT("Enabled")) == 0;
		checkf(!bMainSwitch || *NamePrefix, TEXT("Modular show flags without a name prefix have an Enabled member, which would have no name."));

		FString Name = bMainSwitch ? FString(NamePrefix) : FString(NamePrefix) + Entry.Member;
		const uint8 Attributes[] = { uint8(ResolveGroup(Entry)), uint8(Entry.bFixedValue), uint8(Entry.Set != nullptr), uint8(Entry.DefaultOn) };

		HashBuilder.Update(*Name, (Name.Len() + 1) * sizeof(TCHAR));
		HashBuilder.Update(Attributes, sizeof(Attributes));

		FText DisplayName = Entry.DisplayName.IsEmpty() ? FText::FromString(Name) : Entry.DisplayName;
		Names.Add({ MoveTemp(Name), MoveTemp(DisplayName) });
	}

	const uint64 Hash = HashBuilder.Finalize().Hash;
	FRegistry& Registry = GetRegistry();

	// A reloaded module registers its flags again. They get the same storage only if nothing about them changed
	if (const FRegisteredModularFlags* Existing = RegisteredModularFlags.Find(Hash))
	{
		{
			// A reload may change display names because they don't affect storage
			UE::TRWScopeLock Lock(Registry.Lock, SLT_Write);

			for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
			{
				Registry.Names[Existing->FirstFlag + EntryIndex].DisplayName = Names[EntryIndex].DisplayName;
			}
		}

		OutStorageOffset = Existing->Offset;
		OnCustomShowFlagRegistered.Broadcast();
		return;
	}

	for (const FFlagName& Flag : Names)
	{
		if (FindIndexByName(*Flag.Name) != INDEX_NONE)
		{
			LowLevelFatalError(TEXT("Show flag %s is already registered. Either another flag has this name, or the %s modular show flags registered again with different flags, attributes or size. Restart instead of reloading their module."), *Flag.Name, NamePrefix);
		}
	}

	uint32 ModularFlagsOffset = 0;
	uint32 FirstFlag = 0;
	{
		UE::TRWScopeLock Lock(Registry.Lock, SLT_Write);

		ModularFlagsOffset = NumModularFlagBytes.load(std::memory_order_relaxed);
		FirstFlag = NumFlags.load(std::memory_order_relaxed);

		if (ModularFlagsOffset + Size > ModularFlagStorageBytes)
		{
			LowLevelFatalError(TEXT("The %s modular show flags need %u bytes at offset %u, past FEngineShowFlags::ModularFlagStorageBytes (%u)."), NamePrefix, Size, ModularFlagsOffset, ModularFlagStorageBytes);
		}

		// The byte check above doesn't bound the flag count because fixed flags take no storage in optimized Shipping builds
		if (FirstFlag + Entries.Num() > UE_ARRAY_COUNT(FlagBits))
		{
			LowLevelFatalError(TEXT("The %s modular show flags add %d flags, past the %u that all modular show flags can have together."), NamePrefix, Entries.Num(), (uint32)UE_ARRAY_COUNT(FlagBits));
		}

		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			const FModularShowFlagEntry& Entry = Entries[EntryIndex];
			const FString& Name = Names[EntryIndex].Name;
			const uint32 FlagIndex = FirstFlag + EntryIndex;

			IConsoleVariable* CVar = IConsoleManager::Get().RegisterConsoleVariable(*(TEXT("ShowFlag.") + Name), 2, ShowFlagConsoleVariableHelp, ECVF_Cheat);
			FFlagBits& Flag = FlagBits[FlagIndex];
			Flag.bFixedValue = Entry.bFixedValue;
			Flag.Group = ResolveGroup(Entry);

			Registry.NameToIndex.Add(Name, SF_FirstModularFlag + FlagIndex);

			// A flag fixed in this build has no bit
			if (!Entry.Set)
			{
				continue;
			}

			// Setting the flag in an empty struct shows its bit for any member layout
			uint8 Probe[ModularFlagStorageBytes] = {};
			Entry.Set(Probe, true /*bValue*/);

			int32 ByteIndex = INDEX_NONE;

			for (uint32 Index = 0; Index < Size; ++Index)
			{
				if (Probe[Index] != 0)
				{
					checkf(ByteIndex == INDEX_NONE && FMath::CountBits(Probe[Index]) == 1, TEXT("Setting show flag %s changed more than one bit of its struct."), *Name);
					ByteIndex = (int32)Index;
				}
			}

			checkf(ByteIndex != INDEX_NONE, TEXT("Setting show flag %s changed no bit of its struct."), *Name);

			Flag.ByteOffset = ModularFlagsOffset + (uint32)ByteIndex;
			Flag.Mask = Probe[ByteIndex];

			// Set the force bits before publishing. Otherwise a view family could apply the new flags without their ConsoleVariables.ini value
			UpdateForceBits(Flag, CVar->GetInt());
			CVar->OnChangedDelegate().AddLambda([FlagIndex](IConsoleVariable* Changed) { UpdateForceBits(FlagBits[FlagIndex], Changed->GetInt()); });

			for (int32 Mode = 0; Mode < ESFIM_All0; ++Mode)
			{
				SetBit(ModularFlagDefaults[Mode][Flag.ByteOffset], Flag.Mask, EnumHasAnyFlags(Entry.DefaultOn, EShowFlagInitModes(1 << Mode)));
			}
		}

		Registry.Names.Append(MoveTemp(Names));
		// Publish the storage first. A thread that sees a new flag index then also sees its bytes
		NumModularFlagBytes.store(ModularFlagsOffset + Size, std::memory_order_release);
		NumFlags.store(FirstFlag + Entries.Num(), std::memory_order_release);
	}

	RegisteredModularFlags.Add(Hash, { ModularFlagsOffset, FirstFlag });

	// Set the output before the broadcast because listeners may read the new flags
	OutStorageOffset = ModularFlagsOffset;

	NumShowFlagRegistrations.fetch_add(1, std::memory_order_release);
	OnCustomShowFlagRegistered.Broadcast();
}

EShowFlagGroup FEngineShowFlags::GetModularShowFlagGroup(uint32 Index)
{
	const ModularShowFlagsInternal::FFlagBits* Flag = ModularShowFlagsInternal::Find(Index);

	return Flag ? Flag->Group : SFG_Normal;
}

uint8 FEngineShowFlags::ModularFlagDefaults[ESFIM_All0 + 1][ModularFlagStorageBytes];

void FEngineShowFlags::InitModularShowFlags(EShowFlagInitMode InInitMode)
{
	ModularFlagInitMode = (uint8)InInitMode;
	NumInitializedModularFlagBytes = 0;
	UpdateNewModularShowFlags();
}

void FEngineShowFlags::UpdateNewModularShowFlags()
{
	const uint32 NumModularFlagBytes = ModularShowFlagsInternal::NumModularFlagBytes.load(std::memory_order_acquire);

	FMemory::Memcpy(ModularFlagStorage + NumInitializedModularFlagBytes, GetModularFlagDefaults() + NumInitializedModularFlagBytes, NumModularFlagBytes - NumInitializedModularFlagBytes);
	NumInitializedModularFlagBytes = (uint16)NumModularFlagBytes;
}

bool FEngineShowFlags::GetModularFlag(uint32 Index) const
{
	const ModularShowFlagsInternal::FFlagBits* Flag = ModularShowFlagsInternal::Find(Index);

	checkf(Flag, TEXT("GetSingleFlag was called with show flag index %u, which is past the registered modular show flags."), Index);

	return Flag && (Flag->Mask ? (*GetModularFlagBytes(Flag->ByteOffset) & Flag->Mask) != 0 : Flag->bFixedValue);
}

void FEngineShowFlags::SetModularFlag(uint32 Index, bool bValue)
{
	const ModularShowFlagsInternal::FFlagBits* Flag = ModularShowFlagsInternal::Find(Index);

	checkf(Flag, TEXT("SetSingleFlag was called with show flag index %u, which is past the registered modular show flags."), Index);

	if (Flag)
	{
		ModularShowFlagsInternal::SetBit(*GetMutableModularFlagBytes(Flag->ByteOffset), Flag->Mask, bValue);
	}
}

FSimpleMulticastDelegate FEngineShowFlags::OnCustomShowFlagRegistered;

// Private custom show flags functions
FEngineShowFlags::ECustomShowFlag FEngineShowFlags::FindCustomShowFlagByName(const FString& Name)
{
	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);

	if (FEngineShowFlags::ECustomShowFlag* Existing = CustomShowFlagsInternal::GetNameToIndex().Find(Name))
	{
		return *Existing;
	}

	return ECustomShowFlag::None;
}

bool FEngineShowFlags::IsRegisteredCustomShowFlag(ECustomShowFlag Index)
{
	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);
	return CustomShowFlagsInternal::GetRegisteredCustomShowFlags().IsValidIndex((uint32)Index);
}

FString FEngineShowFlags::GetCustomShowFlagName(ECustomShowFlag Index)
{
	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);
	const TArray<FCustomShowFlagData>& RegisteredCustomShowFlags = CustomShowFlagsInternal::GetRegisteredCustomShowFlags();

	if (RegisteredCustomShowFlags.IsValidIndex((uint32)Index))
	{
		return RegisteredCustomShowFlags[(uint32)Index].Name;
	}

	return FString();
}

FText FEngineShowFlags::GetCustomShowFlagDisplayName(ECustomShowFlag Index)
{
	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);
	const TArray<FCustomShowFlagData>& RegisteredCustomShowFlags = CustomShowFlagsInternal::GetRegisteredCustomShowFlags();

	if (RegisteredCustomShowFlags.IsValidIndex((uint32)Index))
	{
		return RegisteredCustomShowFlags[(uint32)Index].DisplayName;
	}

	return FText();
}

EShowFlagGroup FEngineShowFlags::GetCustomShowFlagGroup(ECustomShowFlag Index)
{
	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);
	const TArray<FCustomShowFlagData>& RegisteredCustomShowFlags = CustomShowFlagsInternal::GetRegisteredCustomShowFlags();

	if (RegisteredCustomShowFlags.IsValidIndex((uint32)Index))
	{
		return RegisteredCustomShowFlags[(uint32)Index].Group;
	}

	return SFG_Normal;
}

void FEngineShowFlags::InitCustomShowFlags(EShowFlagInitMode InitMode)
{
	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);
	const TBitArray<>& DefaultState = CustomShowFlagsInternal::GetDefaultState();

	if (InitMode == ESFIM_All0)
	{
		CustomShowFlags.Init(false, DefaultState.Num());
	}
	else
	{
		CustomShowFlags = DefaultState;
	}
}

void FEngineShowFlags::UpdateNewCustomShowFlags()
{
	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);
	const TBitArray<>& DefaultState = CustomShowFlagsInternal::GetDefaultState();

	for (int32 i = CustomShowFlags.Num(); i < DefaultState.Num(); ++i)
	{
		CustomShowFlags.Add(DefaultState[i]);
	}
}

bool FEngineShowFlags::FindCustomShowFlagDisplayName(const FString& Name, FText& OutText)
{
	{
		UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);

		if (FEngineShowFlags::ECustomShowFlag* Existing = CustomShowFlagsInternal::GetNameToIndex().Find(Name))
		{
			OutText = CustomShowFlagsInternal::GetRegisteredCustomShowFlags()[(int32)*Existing].DisplayName;
			return true;
		}
	}

	ModularShowFlagsInternal::FRegistry& Registry = ModularShowFlagsInternal::GetRegistry();
	UE::TRWScopeLock ModularFlagsLock(Registry.Lock, SLT_ReadOnly);

	if (const uint32* ModularFlagIndex = Registry.NameToIndex.Find(Name))
	{
		OutText = Registry.Names[*ModularFlagIndex - SF_FirstModularFlag].DisplayName;
		return true;
	}

	return false;
}

bool FEngineShowFlags::IsForceFlagSet(uint32 Index)
{
	if (Index >= SF_FirstModularFlag)
	{
		const ModularShowFlagsInternal::FFlagBits* Flag = ModularShowFlagsInternal::Find(Index);

		return !Flag || !((ModularShowFlagsInternal::ForceClearBits[Flag->ByteOffset] | ModularShowFlagsInternal::ForceSetBits[Flag->ByteOffset]) & Flag->Mask);
	}

	// Custom flags have no bits in the masks. Their own ShowFlag.* cvar forces them unless it is 2.
	if (Index >= SF_FirstCustom)
	{
		UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);
		const TArray<FCustomShowFlagData>& RegisteredCustomShowFlags = CustomShowFlagsInternal::GetRegisteredCustomShowFlags();
		const int32 CustomIndex = int32(Index - SF_FirstCustom);

		return !RegisteredCustomShowFlags.IsValidIndex(CustomIndex) || RegisteredCustomShowFlags[CustomIndex].CVar->GetInt() == 2;
	}

	const uint8* Force0Ptr = (const uint8*)&ForcedShowFlagsInternal::Get().Force0Mask;
	const uint8* Force1Ptr = (const uint8*)&ForcedShowFlagsInternal::Get().Force1Mask;

	bool Force0Set = *(Force0Ptr + Index / CHAR_BIT) & (1 << Index % CHAR_BIT);
	bool Force1Set = *(Force1Ptr + Index / CHAR_BIT) & (1 << Index % CHAR_BIT);

	return !Force0Set && !Force1Set;
}

void FEngineShowFlags::ApplyForcedFlags()
{
	{
		const uint8* Force0Ptr = (const uint8*)&ForcedShowFlagsInternal::Get().Force0Mask;
		const uint8* Force1Ptr = (const uint8*)&ForcedShowFlagsInternal::Get().Force1Mask;
		uint8* Ptr = (uint8*)this;

		// Only the flag bits, not the CustomShowFlags bit array after them
		for (uint32 Iter = 0; Iter < STRUCT_OFFSET(FEngineShowFlags, CustomShowFlags); ++Iter)
		{
			uint8 Value = *Ptr;

			Value &= ~(*Force0Ptr);
			Value |= *Force1Ptr;
			*Ptr++ = Value;
			++Force0Ptr;
			++Force1Ptr;
		}
	}

	UpdateNewModularShowFlags();

	for (uint32 Byte = 0; Byte < NumInitializedModularFlagBytes; ++Byte)
	{
		ModularFlagStorage[Byte] = uint8((ModularFlagStorage[Byte] & ~ModularShowFlagsInternal::ForceClearBits[Byte]) | ModularShowFlagsInternal::ForceSetBits[Byte]);
	}

	// Custom flags registered after these flags were made
	UpdateNewCustomShowFlags();

	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);
	const TArray<FCustomShowFlagData>& RegisteredCustomShowFlags = CustomShowFlagsInternal::GetRegisteredCustomShowFlags();

	// A flag registered since UpdateNewCustomShowFlags released the lock has no storage here yet
	const int32 NumCustomShowFlags = FMath::Min(RegisteredCustomShowFlags.Num(), CustomShowFlags.Num());
	for (int32 i = 0; i < NumCustomShowFlags; ++i)
	{
		const int32 Val = RegisteredCustomShowFlags[i].CVar->GetInt();

		if (Val != 2)
		{
			CustomShowFlags[i] = !!Val;
		}
	}
}

int32 FShowFlagByName::GetIndex() const
{
	const int32 CachedIndex = ResolvedIndex.load(std::memory_order_relaxed);

	if (CachedIndex != INDEX_NONE)
	{
		return CachedIndex;
	}

	// Look the name up again only after a flag registered since the last miss
	const uint32 NumRegistrations = NumShowFlagRegistrations.load(std::memory_order_acquire);

	if (ResolvedRegistrationCount.load(std::memory_order_relaxed) == NumRegistrations)
	{
		return INDEX_NONE;
	}

	const int32 FoundIndex = FEngineShowFlags::FindIndexByName(Name);

	// Store only hits so a racing miss can't overwrite an index another thread found
	if (FoundIndex != INDEX_NONE)
	{
		ResolvedIndex.store(FoundIndex, std::memory_order_relaxed);
	}
	else
	{
		ResolvedRegistrationCount.store(NumRegistrations, std::memory_order_relaxed);
	}

	return FoundIndex;
}
