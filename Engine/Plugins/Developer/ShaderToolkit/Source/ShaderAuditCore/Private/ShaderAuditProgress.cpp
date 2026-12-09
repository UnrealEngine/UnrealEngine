// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderAuditProgress.h"

std::atomic<int32>& FScopedProgressTask::GetActiveCount()
{
	static std::atomic<int32> ActiveCount{ 0 };
	return ActiveCount;
}
