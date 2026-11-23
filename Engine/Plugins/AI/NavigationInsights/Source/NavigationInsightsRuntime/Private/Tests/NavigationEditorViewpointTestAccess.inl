// Copyright Epic Games, Inc. All Rights Reserved.

	uint64 GetNavigationEditorViewpointStorageBytes()
	{
		UE::TScopeLock Lock(Private::EditorViewpointsLock);

		return Private::EditorViewpoints
			? sizeof(*Private::EditorViewpoints) + Private::EditorViewpoints->GetAllocatedSize() : 0;
	}
