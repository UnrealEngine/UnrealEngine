// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"


namespace UE::Subsonic::Editor::Test
{
	/**
	 * Points the editor at a fresh transaction buffer for the scope and restores the editor's own on exit,
	 * including when a failed assert returns early, so a test's transactions never touch the user's undo or
	 * redo history, and its counts start from an empty queue that never purges.
	 */
	class FScopedTestTransactionBuffer
	{
	public:
		UE_NONCOPYABLE(FScopedTestTransactionBuffer);

		FScopedTestTransactionBuffer()
			: EditorBuffer(GEditor->Trans)
			, TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()))
		{
			TestBuffer->Initialize(1024 * 1024);
			GEditor->Trans = TestBuffer.Get();
		}

		~FScopedTestTransactionBuffer()
		{
			GEditor->Trans = EditorBuffer.Get();
		}

		// Transactions that an undo would reach. A new transaction discards any undone ones, so the raw queue
		// length can hold steady across it.
		int32 GetUndoableTransactionCount() const
		{
			return TestBuffer->GetQueueLength() - TestBuffer->GetUndoCount();
		}

	private:
		// Strong so a GC while the scope is open cannot destroy the editor's buffer before the destructor restores it.
		TStrongObjectPtr<UTransactor> EditorBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
	};
} // namespace UE::Subsonic::Editor::Test
