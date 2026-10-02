// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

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

	/** Toggle the "show only the objects living in the Persistent Level" tree-view filter. */
	virtual void SetShowOnlyPersistentLevelObjects(bool bShowOnly) = 0;
	virtual bool IsShowOnlyPersistentLevelObjects() const = 0;

	/** Toggle the "show only the Verse Scene Graph objects" tree-view filter. */
	virtual void SetShowOnlySceneGraphObjects(bool bShowOnly) = 0;
	virtual bool IsShowOnlySceneGraphObjects() const = 0;
};

} // namespace UE::Insights::ObjectProfiler
