// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

	uint64 GetNavigationEditorViewpointStorageBytes()
	{
		UE::TScopeLock Lock(Private::EditorViewpointsLock);

		return Private::EditorViewpoints
			? sizeof(*Private::EditorViewpoints) + Private::EditorViewpoints->GetAllocatedSize() : 0;
	}
