// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkHub/LiveLinkHubSessionExtraData.h"

class UMediaProfile;

/**
 * Manages a transient UMediaProfile for Live Link Hub.
 * Handles session save/load via the ExtraData system, and provides
 * the transient profile to the MediaProfile editor without saving to disk.
 *
 * NOTE: This handler has an implicit ordering dependency with other ExtraData handlers.
 * During session restore, this handler creates the transient UMediaProfile and sets it as
 * the current profile via IMediaProfileManager. Other handlers (e.g. LiveLinkDevice streaming)
 * may inject their own media sources into the active profile during or after their own restore.
 * The current design is order-independent because device sources are injected via the device
 * subsystem's own initialization path, not during OnExtraDataSessionLoaded. If that changes,
 * handler ordering (determined by modular feature registration order) may need to be explicit.
 */
class FLiveLinkHubMediaProfileHandler : public ILiveLinkHubSessionExtraDataHandler
{
public:
	FLiveLinkHubMediaProfileHandler();
	virtual ~FLiveLinkHubMediaProfileHandler();

	//~ Begin ILiveLinkHubSessionExtraDataHandler interface
	virtual TSubclassOf<ULiveLinkHubSessionExtraData> GetExtraDataClass() const override;
	virtual void OnExtraDataSessionSaving(ULiveLinkHubSessionExtraData* InExtraData) override;
	virtual void OnExtraDataSessionLoaded(const ULiveLinkHubSessionExtraData* InExtraData) override;
	//~ End ILiveLinkHubSessionExtraDataHandler interface

	/** Get the transient media profile managed by this handler. Creates one if it doesn't exist. */
	UMediaProfile* GetOrCreateTransientMediaProfile();

	/** Get the current transient media profile, or nullptr if not created yet. */
	UMediaProfile* GetTransientMediaProfile() const;

private:
	/** Create a fresh transient UMediaProfile in the transient package. */
	UMediaProfile* CreateTransientMediaProfile();

	/** The transient media profile managed by this handler. Kept alive via AddReferencedObjects pattern. */
	TStrongObjectPtr<UMediaProfile> TransientMediaProfile;

	/** Tracks whether the editor was open when the profile was cleared, so we can reopen on restore. */
	bool bEditorWasOpenBeforeClear = false;
};
