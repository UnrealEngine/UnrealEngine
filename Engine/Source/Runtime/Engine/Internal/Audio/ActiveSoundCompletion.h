// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "HAL/Platform.h"

namespace Audio
{
	/**
	 * Raised once the device has finished with one sound playing under an audio component id.
	 * bFailedToStart is true only for a sound the device turned away before it became active: one that is not playable,
	 * out of range, filtered out for debugging, or refused by concurrency without virtualizing. A sound the device took
	 * reports false however it ended, including when its voices failed to initialize, as UAudioComponent has always been told.
	 */
	DECLARE_DELEGATE_TwoParams(FOnActiveSoundComplete, uint64 /*AudioComponentID*/, bool /*bFailedToStart*/);

	/**
	 * Routes every completion the device reports for the id to Delegate, on the game thread, until UnregisterOnActiveSoundComplete.
	 * Keyed by id, so a completion reaches the one listener that owns the id rather than every listener filtering every completion.
	 *
	 * Held for the id's lifetime rather than for one playback: a stop is asynchronous, so a stopped playback's completion
	 * arrives after the stop was asked for, and a restart leaves two playbacks under one id, each reporting its own.
	 * Register before the first playback starts under the id and unregister once nothing will be reported for it.
	 *
	 * Delivered on the game thread under the same terms as UAudioComponent::OnAudioFinished, right after the component
	 * registered under the id hears of it, if there is one. With no audio thread running (e.g. in the editor) the device
	 * reports inline, so the callback runs inside the FAudioDevice call that finished the sound (AddNewActiveSound, or
	 * the device's own stop processing): a listener that has to call back into the device should defer that work.
	 * A completion goes to the delegate that was registered for the id when the report reached the game thread, if it is
	 * still registered once the component has heard of it. The callback may unregister the id it was called for, and
	 * register others.
	 *
	 * The id is the one a sound is addressed by across FAudioDevice. A caller that starts sounds with no UAudioComponent
	 * creates it through FActiveSound::CreateComponentlessAudioComponentID and assigns it through
	 * FActiveSound::SetComponentlessAudioComponentID. Such a caller has no other completion signal and is otherwise not
	 * informed of the play state of any executed sound post request. A UAudioComponent's own id needs no registration:
	 * ReportActiveSoundComplete reaches the component directly. Never 0, which every sound started with no id reports under.
	 *
	 * Game thread only. One delegate per id.
	 */
	ENGINE_API void RegisterOnActiveSoundComplete(uint64 AudioComponentID, FOnActiveSoundComplete Delegate);

	/** Drops the delegate registered for the id, if there is one. Game thread only. */
	ENGINE_API void UnregisterOnActiveSoundComplete(uint64 AudioComponentID);

	/**
	 * Delivers one completion, on the game thread, to the UAudioComponent registered under the id, if there is one, then to
	 * the delegate registered for it through RegisterOnActiveSoundComplete, if there is one.
	 * Called from the audio thread; both are reached inline when no audio thread is running.
	 */
	ENGINE_API void ReportActiveSoundComplete(uint64 AudioComponentID, bool bFailedToStart);
}
