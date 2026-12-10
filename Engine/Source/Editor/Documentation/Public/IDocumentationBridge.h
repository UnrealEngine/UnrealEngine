// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"

class UObject;

/**
 * Documentation-owned bridge to editor services (UEditorPerProjectUserSettings, asset editor,
 * content browser) that live in modules Documentation must not depend on. UnrealEd registers a
 * concrete implementation at startup; Get() returns null before that (callers must null-guard).
 */
class IDocumentationBridge
{
public:
	virtual ~IDocumentationBridge() = default;

	/** Whether documentation links/errors should be surfaced (UEditorPerProjectUserSettings::bDisplayDocumentationLink). */
	virtual bool IsDisplayingDocumentationLinks() const = 0;

	/** Open the asset editor for the given object. */
	virtual void OpenEditorForAsset(UObject* Asset) const = 0;

	/** Sync the content browser to the given assets. */
	virtual void SyncBrowserToAssets(const TArray<UObject*>& Assets) const = 0;

	/** Show a suppressable confirmation before opening an external URL. Returns true if the user chose to proceed. */
	virtual bool ConfirmOpenExternalUrl(const FText& Message, const FText& Title) const = 0;

	static DOCUMENTATION_API void Set(IDocumentationBridge* InBridge);
	static DOCUMENTATION_API IDocumentationBridge* Get();
};
