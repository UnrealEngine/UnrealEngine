// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Colors/VerseColor.h"
#include "Misc/Optional.h"
#include "VerseString.h"

// Forward declarations
template<typename ObjectType>
class TNonNullPtr;
namespace verse
{
	class message;
}

/**
 * Represents a system that can receive and process Print requests
 */
class IVersePrintHandler
{
public:
	/**
	 * Provide a custom implementation for print with the provided parameters
	 */
	virtual void Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color) = 0;
	virtual void Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color, const UObject* WorldContext) = 0;
};