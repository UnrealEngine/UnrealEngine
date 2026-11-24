// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IncludePython.h"
#include "PyPtr.h"
#include "CoreMinimal.h"

#if WITH_PYTHON

struct FPythonContentModuleInfo;

namespace PySlate
{
	void InitializeModule();
	void ShutdownModule();

	/** Remove the Slate tick callbacks that Python code belonging to the given content module registered. */
	void TeardownPythonContentModule(const FPythonContentModuleInfo& InContentModule);
}

#endif	// WITH_PYTHON
