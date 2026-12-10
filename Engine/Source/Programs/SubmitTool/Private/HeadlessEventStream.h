// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;

// Machine-readable JSON Lines event stream for the headless modes (-events-file=<path>). One JSON
// object per line, flushed per event, so an agent can tail it live or read it whole at exit. Lines
// are UTF-8 JSONL and carry an envelope of {event, seq, utc}; `seq` is a 0-based counter stamped at
// emit time. The per-mode schemas are documented in HeadlessEvents.h (-validate) and HeadlessUpdate.cpp.
class FHeadlessEventStream
{
public:
	explicit FHeadlessEventStream(const FString& InPath);

	bool HasOpenFailed() const { return bOpenFailed; }

	void Emit(const TSharedRef<FJsonObject>& Event);

	static TSharedRef<FJsonObject> MakeEvent(const TCHAR* Type);

private:
	TUniquePtr<FArchive> Writer;
	int64 Sequence = 0;
	bool bOpenFailed = false;
};
