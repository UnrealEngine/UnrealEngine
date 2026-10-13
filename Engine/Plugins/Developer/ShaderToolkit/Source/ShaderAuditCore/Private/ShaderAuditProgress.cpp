// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderAuditProgress.h"

std::atomic<int32>& FScopedProgressTask::GetActiveCount()
{
	static std::atomic<int32> ActiveCount{ 0 };
	return ActiveCount;
}
