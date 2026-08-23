// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaBase.h"

namespace uba
{
	class Logger;
	class ProcessHandle;

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class StructuredLogWriter
	{
	public:
		StructuredLogWriter(Logger& logger, const tchar* directory, u32 totalProcesses);
		~StructuredLogWriter();

		bool IsOpen() const;
		bool ProcessFinished(u32 processIndex, const ProcessHandle& process);
		bool Finish();

		StructuredLogWriter(const StructuredLogWriter&) = delete;
		StructuredLogWriter& operator=(const StructuredLogWriter&) = delete;

	private:
		struct Impl;
		Impl* m_impl;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
