// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <stdint.h>

#if defined(_MSC_VER)
	#ifdef MLModelParser_EXPORTS
		#define NNECOREML__API __declspec(dllexport)
	#else
		#define NNECOREML__API __declspec(dllimport)
	#endif
	#define NNECOREML__CALL __cdecl
#elif defined(__GNUC__)
	#define NNECOREML__API __attribute__((visibility("default")))
	#define NNECOREML__CALL
#else
	#error "Unsupported platform for NNECOREML export"
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct NNECoreMLFunction
{
	char* Name;
	int32_t InputCount;
	char** InputNames;
	int32_t OutputCount;
	char** OutputNames;
};

struct NNECoreMLModel
{
	const char* Error;

	char* DefaultFunctionName;
	int32_t FunctionCount;
	struct NNECoreMLFunction* Functions;
};

NNECOREML__API struct NNECoreMLModel NNECOREML__CALL NNECoreMLModelParse(const void* Data, int64_t DataSize);
NNECOREML__API void NNECOREML__CALL NNECoreMLModelRelease(struct NNECoreMLModel* Model);

#ifdef __cplusplus
} /* extern "C" */
#endif
