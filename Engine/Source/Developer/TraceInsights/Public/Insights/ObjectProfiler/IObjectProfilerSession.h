// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

namespace UE::Insights { class IAsyncOperationStatusProvider; }

namespace UE::Insights::ObjectProfiler
{

/**
 * Session handle passed to IObjectProfilerExtender during OnBeginSession / OnEndSession.
 * Valid only between those two calls.
 */
class IObjectProfilerSession
{
public:
	virtual ~IObjectProfilerSession() = default;

	/** Toggle the "hide objects external to the current project" tree-view filter. */
	virtual void SetHideObjectsExternalToProject(bool bHide) = 0;
	virtual bool IsHideObjectsExternalToProject() const = 0;

	/** The tooltip that describes that filter for the current snapshot (whether it keeps the assets the project's actors use). */
	virtual FText GetHideObjectsExternalToProjectToolTip() const = 0;

	/** Toggle the "show only the objects living in the Persistent Level" tree-view filter. */
	virtual void SetShowOnlyPersistentLevelObjects(bool bShowOnly) = 0;
	virtual bool IsShowOnlyPersistentLevelObjects() const = 0;

	/** Toggle the "show only the Verse Scene Graph objects" tree-view filter. */
	virtual void SetShowOnlySceneGraphObjects(bool bShowOnly) = 0;
	virtual bool IsShowOnlySceneGraphObjects() const = 0;

	/** Shows an operation running outside the Objects view in its floating status while the provider reports it running. Pass nullptr to remove it. */
	virtual void SetExternalOperationStatusProvider(TSharedPtr<UE::Insights::IAsyncOperationStatusProvider> InStatusProvider) = 0;
};

} // namespace UE::Insights::ObjectProfiler
