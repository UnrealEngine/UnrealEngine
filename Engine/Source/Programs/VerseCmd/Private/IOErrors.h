// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Verse.access_error.gen.h"
#include "Verse.io_error.gen.h"
#include "Verse.not_found_error.gen.h"

namespace verse {
class io_error : public UObject
{
    IO_ERROR_BODY()
};

class access_error : public io_error
{
    ACCESS_ERROR_BODY()
};

class not_found_error : public io_error
{
    NOT_FOUND_ERROR_BODY()
};
}