// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/Interface.h"
#include "VerseEvent.h"
#include "Listenable.h"
#include "VersePlayable.generated.h"

namespace verse
{

UINTERFACE(Verse = (name = "playable", module = "Verse"), meta = (Valkyrie_DevelopmentStatus = "Experimental", UEFN_DevelopmentStatus = "Experimental"))
class Uplayable : public UInterface
{
	GENERATED_BODY()

	UPROPERTY()
	UE_VERSE_FIELD(bool, IsPlaying, { false });

	UPROPERTY()
	UE_VERSE_FIELD(bool, IsPaused, { false });

	UPROPERTY()
	UE_VERSE_FIELD(TNonNullPtr<event>, SignalablePlayEvent, {EDefaultConstructNonNullPtr::UnsafeDoNotUse});

	UPROPERTY()
	UE_VERSE_FIELD(TNonNullPtr<event>, SignalablePauseEvent, {EDefaultConstructNonNullPtr::UnsafeDoNotUse});

	UPROPERTY()
	UE_VERSE_FIELD(TNonNullPtr<event>, SignalableResumeEvent, {EDefaultConstructNonNullPtr::UnsafeDoNotUse});

	UPROPERTY()
	UE_VERSE_FIELD(TNonNullPtr<event>, SignalableStopEvent, {EDefaultConstructNonNullPtr::UnsafeDoNotUse});

	UPROPERTY()
	UE_VERSE_FIELD(TInterfaceInstance<verse::listenable>, PlayEvent, { EDefaultConstructNonNullPtr::UnsafeDoNotUse });

	UPROPERTY()
	UE_VERSE_FIELD(TInterfaceInstance<verse::listenable>, PauseEvent, { EDefaultConstructNonNullPtr::UnsafeDoNotUse });

	UPROPERTY()
	UE_VERSE_FIELD(TInterfaceInstance<verse::listenable>, ResumeEvent, { EDefaultConstructNonNullPtr::UnsafeDoNotUse });

	UPROPERTY()
	UE_VERSE_FIELD(TInterfaceInstance<verse::listenable>, StopEvent, { EDefaultConstructNonNullPtr::UnsafeDoNotUse });
};

class Iplayable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Play() = 0;

	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Pause() = 0;

	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Resume() = 0;

	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Stop() = 0;
};

} // namespace verse

