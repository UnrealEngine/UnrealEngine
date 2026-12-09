// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MuCOP/CustomizableObjectPopulationSamplers.h"

class UCustomizableObjectInstance;
using namespace CustomizableObjectPopulation;

class FCustomizableObjectPopulationClassGenerator
{
public:

	// Bool samplers
	TArray<FBoolSampler> BoolSamplers;

	// Int samplers
	TArray<FOptionSampler> IntSamplers;

	// Float samplers
	TArray<FFloatUniformSampler> UniformFloatSamplers;
	TArray<FRangesSampler>       RangesSamplers;
	TArray<FCurveSampler>        CurveSamplers;

	// Color samplers
	TArray<FColorCurveUniformSampler> UniformColorSamplers;
	TArray<FLinearColor> ConstantColors;

	// Characteristic samplers
	TArray<FConstraintSampler> ConstraintSamplers;

	void GenerateParameters(FRandomStream& Rand, UCustomizableObjectInstance* Instance);

	friend FArchive& operator<<(FArchive& Ar, FCustomizableObjectPopulationClassGenerator& ClassGenerator);
};


struct FCustomizableObjectPopulationGeneratorPrivate
{
	FPopulationClassSampler ClassSampler;
	bool bPopulationCompiledForCook = false;
	TArray<FCustomizableObjectPopulationClassGenerator> ClassGenerators;

	friend FArchive& operator<<( FArchive& Ar, FCustomizableObjectPopulationGeneratorPrivate& Private );
};

