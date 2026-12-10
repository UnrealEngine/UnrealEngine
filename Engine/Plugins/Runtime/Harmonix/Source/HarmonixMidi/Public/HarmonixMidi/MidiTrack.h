// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "HarmonixMidi/MidiEvent.h"
#include "HarmonixMidi/MidiMsg.h"

#include "MidiTrack.generated.h"

#define UE_API HARMONIXMIDI_API

using FMidiEventList = TArray<FMidiEvent>;
class FMidiWriter;

/**
	* An FMidiTrack is a collection of FMidiEvents in chronological order.  
	* 
	* It can be created dynamically or be the end result of importing a 
	* standard midi file.
	*/
USTRUCT(BlueprintType, Meta = (DisplayName = "MIDI Track"))
struct FMidiTrack
{
	GENERATED_BODY()

public:
	UE_API FMidiTrack();
	UE_API FMidiTrack(const FString& name);

	UE_API bool operator==(const FMidiTrack& Other) const;

	UE_API const FMidiEventList& GetEvents() const;  		// this will ASSERT if events aren't sorted!
	UE_API const FMidiEventList& GetUnsortedEvents() const; // this won't sort

	/** Do not call unless you know what you're doing! */
	UE_API FMidiEventList& GetRawEvents();

	int32 GetNumEvents() const { return (int32)Events.Num(); }
	const FMidiEvent* GetEvent(int32 index) const { return &Events[index]; }

	UE_API void SetName(const FString& InName);
	UE_API const FString* GetName() const;

	UE_API bool AddEvent(const FMidiEvent& Event);
	UE_API bool AddTextEvent(int32 Tick, const FString& Text, uint8 TextType);

	/**
		* This will not move the event's location in the list so that iterators into
		* Events do note get screwed up, BUT it CAN result in the midi events not being 
		* sorted. So if you call this function one or more times you should call Sort()
		* after doing so.
		* @see Sort
		*/
	UE_API void ChangeTick(FMidiEventList::TIterator Iterator, int32 NewTick);

	UE_API void WriteStdMidi(FMidiWriter& writer) const;

	UE_API void Sort();

	void Empty() { Events.Empty(); }
	UE_API void ClearEventsAfter(int32 Tick, bool IncludeTick);
	UE_API void ClearEventsBefore(int32 Tick, bool IncludeTick);

	int32 GetPrimaryMidiChannel() const { return PrimaryMidiChannel; }

	UE_API int32 CopyEvents(FMidiTrack& SourceTrack, int32 FromTick, int32 ThruTick, int32 TickOffset = 0,
		bool Clear = true, int32 MinNote = 0, int32 MaxNote = 127, int32 NoteTranspose = 0, bool FilterTrackName = true);

	const FString& GetTextAtIndex(int32 Index) const
	{
		return Strings[Index];
	}

	/** Max strings per track; text indices are uint16. */
	static constexpr int32 MaxNumStrings = MAX_uint16 + 1;

	/** @return String's index, INDEX_NONE if table full. */
	int32 AddText(const FString& Str)
	{
		int32 Index = INDEX_NONE;
		for (int32 Idx = 0; Idx < Strings.Num(); ++Idx)
		{
			if (Strings[Idx].Equals(Str, ESearchCase::CaseSensitive))
			{
				Index = Idx;
				break;
			}
		}

		if (Index != INDEX_NONE)
		{
			return Index;
		}

		if (Strings.Num() >= MaxNumStrings)
		{
			return INDEX_NONE;
		}

		return Strings.Add(Str);
	}

	bool IsValidTextIndex(int32 Index) const { return Index < MaxNumStrings && Strings.IsValidIndex(Index); }

	/** @return Message's string, null if not Text or index not in this track's strings. */
	UE_API const FString* FindTextForMsg(const FMidiMsg& Message) const;

	FString GetTextForMsg(const FMidiMsg& Message) const
	{
		const FString* Text = FindTextForMsg(Message);
		return Text ? *Text : FString();
	}

	FMidiTextRepository* GetTextRepository() { return &Strings; }
	const FMidiTextRepository* GetTextRepository() const { return &Strings; }

	UE_API SIZE_T GetAllocatedSize() const;

private:
	friend struct FMidiFileData;

	/**
	 * Removes every Text event whose string index is past the end of this track's string table.
	 * @return The number of events that were removed.
	 */
	UE_API int32 RemoveInvalidTextEvents();

	UPROPERTY()
	TArray<FMidiEvent> Events; // All the midi events
	UPROPERTY()
	bool Sorted;               // Are the events sorted.
	UPROPERTY()
	int32 PrimaryMidiChannel;  // The midi channel of the first event on the track!
	UPROPERTY()
	TArray<FString> Strings;
};

#undef UE_API
