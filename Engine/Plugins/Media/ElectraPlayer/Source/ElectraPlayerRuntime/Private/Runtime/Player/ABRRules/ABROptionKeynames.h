// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PlayerCore.h"

namespace Electra
{
namespace ABR
{
	//! (int) HTTP status code if returned by CDN for any segment request will take that stream permanently offline.
	const FName OptionKeyABR_CDNSegmentDenyHTTPStatus(TEXT("abr:cdn_deny_httpstatus"));
}
} // namespace Electra


