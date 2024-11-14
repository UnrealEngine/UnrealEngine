// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

#include "CoreTypes.h"

#include "Instrumentation/Types.h"
#include "Instrumentation/Containers.h"
#include "Async/Fundamental/Scheduler.h"
#include "HAL/PlatformStackWalk.h"
#include "Hash/CityHash.h"

namespace UE::Sanitizer {

	struct FLocation {
		FLocation(const FString& ModuleName, const FString& FunctionName, const FString& Filename, uint32 Line, UPTRINT ProgramCounter)
			: ModuleName(ModuleName), FunctionName(FunctionName), Filename(Filename), Line(Line), ProgramCounter(ProgramCounter)
		{
		}

		const FString ModuleName;
		const FString FunctionName;
		const FString Filename;
		const uint32  Line;
		const UPTRINT ProgramCounter;

		int32 GetAlignment() const
		{
			return Filename.Len() + GetDigits(Line);
		}

		FString ToString(int32 Alignment = 0) const
		{
			Alignment = FMath::Max(0, Alignment - GetAlignment());

			// Format in a way that visual studio can understand so we can click the file and goto source.
			return FString::Printf(TEXT("%s (%d):%s %s 0x%p"), *Filename, Line, FCString::Spc(Alignment), *FunctionName, (void*)ProgramCounter);
		}

	private:
		static int32 GetDigits(int32 Value)
		{
			int32 Digits = 0;
			do
			{
				Value /= 10;
				++Digits;
			} while (Value != 0);

			return Digits;
		};
	};

	struct FFullLocation {
		TArray<FLocation> Locations;

		int32 Num() const { return Locations.Num(); }

		int32 GetAlignment() const
		{
			int32 MaxAlign = 0;
			for (const FLocation& Location : Locations)
			{
				MaxAlign = FMath::Max(MaxAlign, Location.GetAlignment());
			}

			return MaxAlign;
		}

		FString ToString(int32 Alignment = 0) const
		{
			if (Alignment == 0)
			{
				Alignment = GetAlignment();
			}

			TStringBuilder<4096> Buffer;
			for (int32 Index = 0; Index < Locations.Num();)
			{
				const FLocation& Location = Locations[Index];
				Buffer.Append(Location.ToString(Alignment));
				if (++Index < Locations.Num())
				{
					Buffer.AppendChar(TEXT('\n'));
				}
			}
			return Buffer.ToString();
		}
	};


	// ------------------------------------------------------------------------------
	// Callstack.
	// ------------------------------------------------------------------------------
	class FCallstackLocation {
	private:
		static constexpr uint32 NumCallstackFrames = 5;

		static constexpr UPTRINT NoCallstackMarker = 0;
		static constexpr UPTRINT OverflowCallstackMarker = 0x1;

		static constexpr const TCHAR* OverflowString = TEXT("[Uncaptured frames, callstack too deep]");

	public:
		FCallstackLocation()
		{
			Callstack[0] = NoCallstackMarker;
		}

		static FCallstackLocation FromCallstackFrames(const void* InCallstack, uint32 NumFrames, uint32 MaxNumFrames)
		{
			FCallstackLocation Location;

			// Set overflow marker if needed.
			uint32 NumMaxFrames = NumCallstackFrames;
			if (NumFrames >= MaxNumFrames)
			{
				Location.Callstack[NumCallstackFrames - 1] = OverflowCallstackMarker;
				NumMaxFrames--;
			}

			NumFrames = FMath::Min(NumFrames, MaxNumFrames);

			uint32 NumPopulated = FMath::Min(NumFrames, NumMaxFrames);
			const UPTRINT* InCallstackPtrs = (const UPTRINT*)InCallstack;
			InCallstackPtrs += NumFrames - NumPopulated;

			memcpy(Location.Callstack, InCallstackPtrs, sizeof(UPTRINT) * NumPopulated);
			if (NumPopulated < NumMaxFrames)
			{
				memset(Location.Callstack + NumPopulated, 0, sizeof(UPTRINT) * (NumMaxFrames - NumPopulated));
			}
			return Location;
		}

		FFullLocation GetFullLocation() const
		{
			FFullLocation Loc;
			if (Callstack[0] == NoCallstackMarker)
			{
				return Loc;
			}

			// Resolving symbols can cause us to enter a wait that could try to start a new thread
			// and wait for it to be started. We can't allow that since we could deadlock
			// if we're reporting a race while having a lock that the new thread might also need
			// during its initialization. (i.e. Registering new FNames)
			LowLevelTasks::Private::FOversubscriptionAllowedScope AllowOversubscription(false);

			for (int32 Idx = NumCallstackFrames - 1; Idx >= 0; --Idx)
			{
				UPTRINT Frame = Callstack[Idx];
				if (Frame == NoCallstackMarker)
				{
					continue;
				}
				else if (Frame == OverflowCallstackMarker)
				{
					Loc.Locations.Emplace(OverflowString, OverflowString, OverflowString, 0, 0);
				}
				else
				{
					const bool bIncludeInlineFrames = true;
					// We always record the return address of our functions using FuncEntry. What we need to properly decode
					// inline frames is something that points on the address of the actual call, not the return address, otherwise
					// we end up decoding inline frames for what comes after we return from the function, which doesn't make sense.
					// By using Frame - 1, we make sure that we actually point inside the chunk of assembly that represents the function call and it is enough
					// to make symbol decode correct since we only need to point inside a valid range of a symbol entry, not directly at the start of it.
					FPlatformStackWalk::EnumerateSymbolInfosForProgramCounter(Frame - 1, bIncludeInlineFrames, 
						[&Loc, Frame](FProgramCounterSymbolInfo& SymbolInfo)
						{
							Loc.Locations.Emplace(FString(SymbolInfo.ModuleName), FString(SymbolInfo.FunctionName), FString(SymbolInfo.Filename), SymbolInfo.LineNumber, Frame);
						}
					);
				}
			}

			return Loc;
		}

		uint32 GetHash() const
		{
			if (Callstack[0] == NoCallstackMarker)
			{
				return 0;
			}

			return CityHash32((const char*)Callstack, sizeof(UPTRINT) * NumCallstackFrames);
		}

		UPTRINT GetLastFrame() const
		{
			for (int32 Idx = NumCallstackFrames - 1; Idx >= 0; --Idx)
			{
				UPTRINT Frame = Callstack[Idx];
				if (Frame != NoCallstackMarker &&
					Frame != OverflowCallstackMarker)
				{
					return Frame;
				}
			}

			return 0;
		}

	private:
		// Order is outer frames to inner frames.
		// For example, Main -> Fn1 -> Fn2 -> FnLeaf.
		UPTRINT Callstack[NumCallstackFrames];
	};

} // namespace UE::Sanitizer

#endif