// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UbaBase.h"
#include "radcobj.h"

namespace uba
{
	class Logger;
	class WorkManager;

	// Returns 0 for unknown input.
	u8 GetRadObjVersion(const void* data, u64 size);

	bool IsRadObj(const void* data, u64 size);

	// Reconstructs the original object byte stream. On success outData is
	// allocated with malloc and ownership is transferred to the caller.
	bool DecodeRadObj(Logger& logger, const void* data, u64 size, u8*& outData, u64& outSize, const tchar* hint);

	// Version 1 builds the legacy layout during Prepare and encodes over the
	// original input buffer in WriteInPlace.
	// 
	// Version 2 encodes with radcobj.lib
	// during Prepare and copies the owned result in WriteInPlace.
	class RadObjWriter
	{
	public:
		explicit RadObjWriter(Logger& logger, u8 version = 1);
		~RadObjWriter();

		bool Prepare(const void* data, u64 size, const tchar* hint);
		u64 GetRequiredCapacity() const;
		bool WriteInPlace(void* data, u64 capacity, u64& outSize, const tchar* hint, WorkManager* workManager = nullptr);

	private:
		struct Impl;
		Impl* m_impl;

		RadObjWriter(const RadObjWriter&) = delete;
		RadObjWriter& operator=(const RadObjWriter&) = delete;
	};
}
