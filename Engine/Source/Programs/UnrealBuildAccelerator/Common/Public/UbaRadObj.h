// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaBase.h"
#include "radcobj.h"

namespace uba
{
	class Logger;
	class WorkManager;

	bool IsRadObj(const void* data, u64 size);

	// Reconstructs the original object byte stream. On success outData is
	// allocated with malloc and ownership is transferred to the caller.
	bool DecodeRadObj(Logger& logger, const void* data, u64 size, u8*& outData, u64& outSize, const tchar* hint);

	// Encodes with radcobj.lib during Prepare, then copies the owned result to
	// the output in WriteInPlace. The caller may grow/remap the buffer between
	// these calls; no pointers into the input are retained. Requires a radcobj
	// library for the host platform (currently Windows x64).
	class RadObjWriter
	{
	public:
		explicit RadObjWriter(Logger& logger);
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
