// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// HEADER_UNIT_SKIP - Deprecated

#include "CoreTypes.h"

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_6
#include "Misc/OptionalFwd.h"
#include "Templates/UnrealTemplate.h"
#endif

/**
 * gsl::not_null is deprecated for reason explain in the TNotNull header file.
 * If you would like to use gsl in your project, you can add the GuidelinesSupportLibrary module in your project build.cs file.
 * Ex:
 * 	public class MyModule : ModuleRules
 *	{
 *		public MyModule(ReadOnlyTargetRules Target) : base(Target)
 *		{
 *			PublicDependencyModuleNames.Add("GuidelinesSupportLibrary");
 *			...
 */
UE_DEPRECATED_HEADER(5.6, "Including Templates/GSLNotNull.h is deprecated. Use TNotNull instead.")
