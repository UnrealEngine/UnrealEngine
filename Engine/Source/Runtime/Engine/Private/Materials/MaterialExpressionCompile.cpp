// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MaterialExpressionCompile.cpp: FMaterialCompiler helpers.
=============================================================================*/

#include "MaterialCompiler.h"

int32 FMaterialCompiler::Errorf(const TCHAR* Format, ...)
{
	TCHAR ErrorText[2048];
	GET_TYPED_VARARGS(TCHAR, ErrorText, UE_ARRAY_COUNT(ErrorText), UE_ARRAY_COUNT(ErrorText) - 1, Format, Format);
	return Error(ErrorText);
}

int32 FMaterialCompiler::ScalarParameter(FName ParameterName, float DefaultValue)
{
	return NumericParameter(EMaterialParameterType::Scalar, ParameterName, DefaultValue);
}

int32 FMaterialCompiler::VectorParameter(FName ParameterName, const FLinearColor& DefaultValue)
{
	return NumericParameter(EMaterialParameterType::Vector, ParameterName, DefaultValue);
}
