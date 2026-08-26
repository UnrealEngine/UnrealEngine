// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantAgentTransBuffer.h"

#include "AIAssistantAgentCaptureTransaction.h"
#include "AIAssistantAgentUndoRecords.h"
#include "AIAssistantLog.h"

void UAIAssistantAgentTransBuffer::SetRecordStore(
	UE::AIAssistant::FAgentUndoRecordStore* InRecordStore)
{
	RecordStore = InRecordStore;
}

int32 UAIAssistantAgentTransBuffer::Begin(const TCHAR* SessionContext, const FText& Description)
{
	const int32 Result =
		BeginInternal<UE::AIAssistant::FAgentCaptureTransaction>(SessionContext, Description);
	// Only the outermost begin creates a transaction; wire it to the store.
	if (Result == 0 && UndoBuffer.Num() > 0)
	{
		static_cast<UE::AIAssistant::FAgentCaptureTransaction&>(UndoBuffer.Last().Get())
			.SetRecordStore(RecordStore);
	}
	return Result;
}

bool UAIAssistantAgentTransBuffer::Undo(bool bCanRedo)
{
	// Flip-applying captured engine records is the reinstancing crash path this
	// buffer exists to avoid; agent rollback goes through the record store.
	UE_LOGF(LogAIAssistant, Warning,
		"Agent transaction buffer: ignoring an undo request made during an agent tool call");
	return false;
}

bool UAIAssistantAgentTransBuffer::Redo()
{
	UE_LOGF(LogAIAssistant, Warning,
		"Agent transaction buffer: ignoring a redo request made during an agent tool call");
	return false;
}
