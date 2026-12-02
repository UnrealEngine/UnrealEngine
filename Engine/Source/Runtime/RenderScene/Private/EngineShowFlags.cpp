// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	EngineShowFlags.cpp: Show Flag Definitions.
=============================================================================*/

#include "EngineShowFlags.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"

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

		return INDEX_NONE;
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
		return GetCustomShowFlagName(ECustomShowFlag(InIndex - SF_FirstCustom));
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
			FString Name = GetCustomShowFlagName(ECustomShowFlag(InIndex - SF_FirstCustom));
			if (Name.IsEmpty() == false)
			{
				Out += Name;
			}

			break;
	}
}

void FEngineShowFlags::RegisterForceFlagConsoleVariables()
{
	struct FIterSink
	{
		bool OnEngineShowFlag(uint32 InIndex, const FString& InName)
		{
			// Note: showflags cvars should not be used as options because they are considered as cheat cvars which cannot be altered by the user
			IConsoleManager::Get().RegisterConsoleVariableBitRef(*(FString("ShowFlag.") + InName),
				*InName,
				InIndex,
				(uint8*)&ForcedShowFlagsInternal::Get().Force0Mask,
				(uint8*)&ForcedShowFlagsInternal::Get().Force1Mask,
				TEXT("Allows to override a specific showflag (works in editor and game, \"show\" only works in game and UI only in editor)\n")
				TEXT("Useful to run a build many time with the same showflags (when put in consolevariables.ini like \"showflag.abc=0\")\n")
				TEXT(" 0: force the showflag to be OFF\n")
				TEXT(" 1: force the showflag to be ON\n")
				TEXT(" 2: do not override this showflag (default)"),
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
			if (ensureAlwaysMsgf(CurrentIndex >= SF_FirstCustom, TEXT("Attempted to register a custom showflag with the same name as an engine showflag: %s"), InName))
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
				TEXT("Allows to override a specific showflag (works in editor and game, \"show\" only works in game and UI only in editor)\n")
				TEXT("Useful to run a build many time with the same showflags (when put in consolevariables.ini like \"showflag.abc=0\")\n")
				TEXT(" 0: force the showflag to be OFF\n")
				TEXT(" 1: force the showflag to be ON\n")
				TEXT(" 2: do not override this showflag (default)"),
				ECVF_Default
			);
		}

		DefaultState[(int32)ReturnIndex] = DefaultEnabled;
	}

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
	UE::TRWScopeLock Lock(CustomShowFlagsInternal::GetLock(), SLT_ReadOnly);

	if (FEngineShowFlags::ECustomShowFlag* Existing = CustomShowFlagsInternal::GetNameToIndex().Find(Name))
	{
		OutText = CustomShowFlagsInternal::GetRegisteredCustomShowFlags()[(int32)*Existing].DisplayName;
		return true;
	}

	return false;
}

bool FEngineShowFlags::IsForceFlagSet(uint32 Index)
{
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
