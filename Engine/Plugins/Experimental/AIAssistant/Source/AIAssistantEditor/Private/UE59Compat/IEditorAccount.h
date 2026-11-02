// Copyright Epic Games, Inc. All Rights Reserved.

// UE59 compat (MCP-27): copy of //UE6/Main/Engine/Source/Editor/UnrealEd/Public/IEditorAccount.h@59938331, a header 5.8 lacks;
// shipped inside the plugin (lead: no new engine files). Remove when the engine has it.
#pragma once

#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

/**
 * The user's Epic account, for an application hosting the editor that signs the user in itself.
 * The host registers one implementation as a modular feature, so editor
 * features that act for the user can follow its sign-in and start it, instead of running a
 * sign-in of their own.
 *
 * Keep the implementation registered for the rest of the editor session once registered: a
 * feature that has handed its sign-in over may not be able to take it back.
 *
 * Call on the game thread.
 */
class IEditorAccount : public IModularFeature
{
public:
	virtual ~IEditorAccount() = default;

	static FName GetModularFeatureName()
	{
		static const FName FeatureName("EditorAccount");
		return FeatureName;
	}

	virtual bool IsSignedIn() const = 0;

	/** Whether StartSignIn() can start a sign-in now. False while signed in or signing in. */
	virtual bool CanSignIn() const = 0;

	/**
	 * Start the host's interactive sign-in, the same one its own UI offers.
	 *
	 * @return Whether a sign-in started. If it did, OnAccountChanged() is broadcast, possibly
	 *         before this returns.
	 */
	virtual bool StartSignIn() = 0;

	/** Broadcast each time anything this reports may have changed. */
	virtual FSimpleMulticastDelegate& OnAccountChanged() = 0;
};
