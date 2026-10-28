// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerIngestUtils.h"

namespace UE::CaptureManager::Ingest::Private
{

TFunction<bool(int32)>& GetCancelIngestOverride()
{
	static TFunction<bool(int32)> Override;
	return Override;
}

}
