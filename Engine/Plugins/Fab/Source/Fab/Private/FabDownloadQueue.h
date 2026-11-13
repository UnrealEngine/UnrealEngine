// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Queue.h"
#include "Containers/Set.h"

class FFabDownloadRequest;

class FFabDownloadQueue
{
private:
	static int32 DownloadQueueLimit;
	static TSet<FFabDownloadRequest*> DownloadQueue;
	static TQueue<FFabDownloadRequest*> WaitingQueue;

public:
	static void AddDownloadToQueue(FFabDownloadRequest* DownloadRequest);
};
