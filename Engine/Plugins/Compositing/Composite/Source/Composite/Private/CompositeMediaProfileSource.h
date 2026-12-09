// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UObject;
class UTexture;

namespace UE::Composite::MediaProfileSource
{
	/**
	 * Subscribes to IMediaProfileManager::OnMediaProfileChanged and FCoreDelegates::OnFEngineLoopInitComplete
	 * so Composite consumers loaded before the startup Media Profile is applied (e.g. in -game / packaged
	 * builds) or active across a runtime profile switch have their sources closed on the old profile and
	 * opened on the new one. Safe to call multiple times (idempotent).
	 */
	void RegisterProfileChangeListener();

	/** Unsubscribes the delegates registered by RegisterProfileChangeListener. */
	void UnregisterProfileChangeListener();

	/**
	 * If InTexture is a UMediaTexture backed by a source in the active Media Profile, opens that
	 * source for playback and registers InConsumer so it stays open while in use. No-op otherwise.
	 */
	void TryOpen(UTexture* InTexture, UObject* InConsumer);

	/** Closes any Media Profile sources previously opened by InConsumer. */
	void TryClose(UObject* InConsumer);

	/**
	 * Brings the sources InConsumer has open in line with the set it currently reports active via
	 * ICompositeMediaProfileConsumer::GetActiveMediaProfileTextures: closes the ones it previously
	 * opened and opens the active ones. Close is scoped to InConsumer (see TryClose), so sources
	 * opened by other objects — and sources shared with another consumer — are left untouched.
	 * No-op for CDO / archetype objects or consumers that don't implement the interface. Idempotent
	 * — safe to call from any lifecycle hook (PostLoad, PostEditChangeProperty, PostTransacted).
	 */
	void RefreshOpenSources(UObject* InConsumer);
}
