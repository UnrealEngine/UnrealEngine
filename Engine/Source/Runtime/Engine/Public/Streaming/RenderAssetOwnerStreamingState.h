// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"

struct FRenderAssetOwnerStreamingState
{
	FRenderAssetOwnerStreamingState()
		: bAttachedToStreamingManagerAsStatic(0)
		, bAttachedToStreamingManagerAsDynamic(0)
		, bHandledByStreamingManagerAsDynamic(0)
		, bIgnoreStreamingManagerUpdate(0)
	{
	}

	/** Whether this primitive is referenced by a FLevelRenderAssetManager  */
	mutable uint8 bAttachedToStreamingManagerAsStatic : 1;

	/** Whether this primitive is referenced by a FDynamicRenderAssetInstanceManager */
	mutable uint8 bAttachedToStreamingManagerAsDynamic : 1;

	/** Whether this primitive is handled as dynamic, although it could have no references */
	mutable uint8 bHandledByStreamingManagerAsDynamic : 1;

	/** When true, texture streaming manager won't update the component state. Used to perform early exits when updating component. */
	mutable uint8 bIgnoreStreamingManagerUpdate : 1;

	void SetAttachedToStreamingManagerAsStatic(bool bValue) const
	{
		bAttachedToStreamingManagerAsStatic = bValue;
	}

	bool IsAttachedToStreamingManagerAsStatic() const
	{
		return bAttachedToStreamingManagerAsStatic;
	}

	void SetAttachedToStreamingManagerAsDynamic(bool bValue) const
	{
		bAttachedToStreamingManagerAsDynamic = bValue;
	}

	bool IsAttachedToStreamingManagerAsDynamic() const
	{
		return bAttachedToStreamingManagerAsDynamic;
	}

	void SetHandledByStreamingManagerAsDynamic(bool bValue) const
	{
		bHandledByStreamingManagerAsDynamic = bValue;
	}

	bool IsHandledByStreamingManagerAsDynamic() const
	{
		return bHandledByStreamingManagerAsDynamic;
	}

	void SetIgnoreStreamingManagerUpdate(bool bValue) const
	{
		bIgnoreStreamingManagerUpdate = bValue;
	}

	bool IsIgnoreStreamingManagerUpdate() const
	{
		return bIgnoreStreamingManagerUpdate;
	}

	/** Whether this primitive is referenced by the streaming manager and should sent callbacks when detached or destroyed */
	bool IsAttachedToStreamingManager() const
	{
		return IsAttachedToStreamingManagerAsStatic() || IsAttachedToStreamingManagerAsDynamic();
	}
};
